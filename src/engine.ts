/**
 * Core Wordle scoring, decision-tree tracing, Bayesian opponent tracking, and live solver.
 *
 * Authoritative upstream for `site/src/kit/wordle/engine.ts` (vendored into the site repo).
 */

export type CompactTree = string | [string, Record<string, CompactTree>];

export type TreeGroup = "avg" | "adv" | "luck" | "hard" | "adv-hard" | "luck-hard";
export type LiveStrategy = "bayes" | "avg" | "minimax" | "greedy" | "weighted" | "top3" | "uniform" | "p3";
export type AdversaryHypothesis = "uniform" | "linear" | "weighted" | "top3" | "greedy";

export interface BayesBelief {
  logL: Record<AdversaryHypothesis, number>;
  turns: number;
  games: number;
}

export interface LiveRankOptions {
  bayesWeights?: Record<AdversaryHypothesis, number>;
  remainingGuesses?: number;
}

export interface TreeMeta {
  file: string;
  dict: string;
  group: TreeGroup;
  hard: boolean;
  word: string;
  label?: string;
  words: number;
  total: number;
  avg: number;
  stochExp?: number;
  p4?: number;
  maxDepth: number;
  counts: number[];
  exact?: boolean;
  globalOpt?: boolean;
}

export interface TreeFile extends Omit<TreeMeta, "file" | "group"> {
  mode: string;
  tree: CompactTree;
}

export interface DictionaryMeta {
  id: string;
  label: string;
  words: number;
  file: string;
  note: string;
}

export interface Manifest {
  asOf: string;
  updatedAt?: string;
  guesses: number;
  dictionaries: DictionaryMeta[];
  trees: TreeMeta[];
}

export interface SubtreeStats {
  words: number;
  total: number;
  avg: number;
  maxDepth: number;
  worstCount: number;
  colorings: number;
  worstPatterns: Set<string>;
}

export interface LiveSuggestion {
  guess: string;
  entropy: number;
  expectedRemaining: number;
  buckets: number;
  maxBucket: number;
  inCandidates: boolean;
}

export const ALL_GREEN = "22222";
export const ALL_GREEN_INT = 242;
const PATTERNS = 243;

export const ADVERSARY_HYPOTHESES: readonly AdversaryHypothesis[] = [
  "uniform",
  "linear",
  "weighted",
  "top3",
  "greedy",
];

export function createBayesBelief(): BayesBelief {
  return {
    logL: { uniform: 0, linear: 0, weighted: 0, top3: 0, greedy: 0 },
    turns: 0,
    games: 0,
  };
}

const UNIFORM_BAYES_WEIGHTS: Record<AdversaryHypothesis, number> = {
  uniform: 0.2,
  linear: 0.2,
  weighted: 0.2,
  top3: 0.2,
  greedy: 0.2,
};

export function bayesPosterior(belief: BayesBelief): Record<AdversaryHypothesis, number> {
  let maxLL = -Infinity;
  for (const h of ADVERSARY_HYPOTHESES) {
    if (belief.logL[h] > maxLL) maxLL = belief.logL[h];
  }
  const exps: Record<AdversaryHypothesis, number> = {
    uniform: 0,
    linear: 0,
    weighted: 0,
    top3: 0,
    greedy: 0,
  };
  let z = 0;
  for (const h of ADVERSARY_HYPOTHESES) {
    const e = Math.exp(belief.logL[h] - maxLL);
    exps[h] = e;
    z += e;
  }
  if (z <= 0) return { ...UNIFORM_BAYES_WEIGHTS };
  for (const h of ADVERSARY_HYPOTHESES) exps[h] /= z;
  return exps;
}

/**
 * Pure Bayesian likelihood update from one observed non-winning turn (candidates, guess -> pattern).
 * Uses mild floor smoothing (1e-6) so an outlier or minor dictionary mismatch never yields NaN.
 */
export function updateBayesBelief(
  belief: BayesBelief,
  candidates: readonly string[],
  guess: string,
  observedPattern: string,
): BayesBelief {
  if (candidates.length <= 1 || observedPattern === ALL_GREEN) return belief;
  const obsInt = intFromPattern(observedPattern);
  const counts = new Int32Array(PATTERNS);
  let nonWinCount = 0;
  let sumLinear = 0;
  let sumSq = 0;
  let maxB = 0;

  for (let i = 0; i < candidates.length; i++) {
    const p = computeScoreInt(candidates[i]!, guess);
    if (p === ALL_GREEN_INT) continue;
    const c = (counts[p] ?? 0) + 1;
    counts[p] = c;
    if (c === 1) nonWinCount++;
    sumLinear++;
    if (c > maxB) maxB = c;
  }
  const obsCount = counts[obsInt] ?? 0;
  if (nonWinCount <= 1 || obsCount === 0) return belief;

  let maxTies = 0;
  const sizes: number[] = [];
  for (let p = 0; p < PATTERNS; p++) {
    const c = counts[p] ?? 0;
    if (c === 0) continue;
    sumSq += c * c;
    if (c === maxB) maxTies++;
    sizes.push(c);
  }
  sizes.sort((a, b) => b - a);
  const topK = Math.min(3, sizes.length);
  const thirdThreshold = sizes[topK - 1] ?? 1;
  let topCount = 0;
  for (let i = 0; i < sizes.length; i++) {
    if (sizes[i]! >= thirdThreshold) topCount++;
  }

  const eps = 1e-6;
  const pUniform = 1 / nonWinCount;
  const pLinear = obsCount / sumLinear;
  const pWeighted = (obsCount * obsCount) / sumSq;
  const pTop3 = obsCount >= thirdThreshold ? 1 / topCount : eps;
  const pGreedy = obsCount === maxB ? 1 / maxTies : eps;

  return {
    logL: {
      uniform: belief.logL.uniform + Math.log(Math.max(eps, pUniform)),
      linear: belief.logL.linear + Math.log(Math.max(eps, pLinear)),
      weighted: belief.logL.weighted + Math.log(Math.max(eps, pWeighted)),
      top3: belief.logL.top3 + Math.log(Math.max(eps, pTop3)),
      greedy: belief.logL.greedy + Math.log(Math.max(eps, pGreedy)),
    },
    turns: belief.turns + 1,
    games: belief.games,
  };
}

const scratchRes = new Uint8Array(5);
const scratchRem = new Uint8Array(26);

/** Exact Wordle feedback pattern as base-3 int (0..242): c0 + 3*c1 + 9*c2 + 27*c3 + 81*c4. */
export function computeScoreInt(answer: string, guess: string): number {
  scratchRes.fill(0);
  scratchRem.fill(0);

  for (let i = 0; i < 5; i++) {
    const gc = guess.charCodeAt(i);
    const ac = answer.charCodeAt(i);
    if (gc === ac) {
      scratchRes[i] = 2;
    } else {
      const idx = ac - 97;
      if (idx >= 0 && idx < 26) scratchRem[idx] = (scratchRem[idx] ?? 0) + 1;
    }
  }

  for (let i = 0; i < 5; i++) {
    if (scratchRes[i] === 0) {
      const idx = guess.charCodeAt(i) - 97;
      if (idx >= 0 && idx < 26 && (scratchRem[idx] ?? 0) > 0) {
        scratchRes[i] = 1;
        scratchRem[idx] = (scratchRem[idx] ?? 0) - 1;
      }
    }
  }

  return (
    (scratchRes[0] ?? 0) +
    3 * (scratchRes[1] ?? 0) +
    9 * (scratchRes[2] ?? 0) +
    27 * (scratchRes[3] ?? 0) +
    81 * (scratchRes[4] ?? 0)
  );
}

export function patternFromInt(pat: number): string {
  let v = pat;
  let out = "";
  for (let i = 0; i < 5; i++) {
    out += String(v % 3);
    v = Math.floor(v / 3);
  }
  return out;
}

export function intFromPattern(pat: string): number {
  let mul = 1;
  let sum = 0;
  for (let i = 0; i < 5; i++) {
    const ch = pat.charCodeAt(i) - 48;
    sum += ch * mul;
    mul *= 3;
  }
  return sum;
}

/** Exact Wordle feedback string, e.g. "01200" (0 = absent, 1 = present, 2 = correct). */
export function computeScore(answer: string, guess: string): string {
  return patternFromInt(computeScoreInt(answer, guess));
}

/** NYT Wordle Hard Mode legality check for `candidate` given a prior `(prevGuess, pattern)`. */
export function hardCompatible(candidate: string, prevGuess: string, pattern: string): boolean {
  const needed = new Uint8Array(26);
  for (let i = 0; i < 5; i++) {
    const t = pattern[i];
    const ch = prevGuess.charCodeAt(i) - 97;
    if (t === "2") {
      if (candidate.charCodeAt(i) !== prevGuess.charCodeAt(i)) return false;
      if (ch >= 0 && ch < 26) needed[ch] = (needed[ch] ?? 0) + 1;
    } else if (t === "1") {
      if (ch >= 0 && ch < 26) needed[ch] = (needed[ch] ?? 0) + 1;
    }
  }
  const have = new Uint8Array(26);
  for (let i = 0; i < 5; i++) {
    const ch = candidate.charCodeAt(i) - 97;
    if (ch >= 0 && ch < 26) have[ch] = (have[ch] ?? 0) + 1;
  }
  for (let i = 0; i < 5; i++) {
    const ch = prevGuess.charCodeAt(i) - 97;
    if (ch >= 0 && ch < 26 && (have[ch] ?? 0) < (needed[ch] ?? 0)) return false;
  }
  return true;
}

export function filterCandidates(words: readonly string[], guess: string, pattern: string): string[] {
  const target = intFromPattern(pattern);
  const out: string[] = [];
  for (let i = 0; i < words.length; i++) {
    const w = words[i]!;
    if (computeScoreInt(w, guess) === target) out.push(w);
  }
  return out;
}

export function filterHardAllowed(
  words: readonly string[],
  history: readonly { guess: string; pattern: string }[],
): string[] {
  if (history.length === 0) return [...words];
  const out: string[] = [];
  for (let i = 0; i < words.length; i++) {
    const w = words[i]!;
    let ok = true;
    for (let j = 0; j < history.length; j++) {
      const step = history[j]!;
      if (!hardCompatible(w, step.guess, step.pattern)) {
        ok = false;
        break;
      }
    }
    if (ok) out.push(w);
  }
  return out;
}

export function partitionWords(words: readonly string[], guess: string): Map<string, string[]> {
  const buckets = new Map<string, string[]>();
  for (let i = 0; i < words.length; i++) {
    const w = words[i]!;
    const pat = computeScore(w, guess);
    let list = buckets.get(pat);
    if (!list) {
      list = [];
      buckets.set(pat, list);
    }
    list.push(w);
  }
  return buckets;
}

function traceAnswer(root: CompactTree, answer: string): { depth: number; firstPat: string } {
  let cur: CompactTree = root;
  let depth = 0;
  let firstPat = "";
  while (true) {
    depth++;
    const guess = typeof cur === "string" ? cur : cur[0];
    const pat = computeScore(answer, guess);
    if (depth === 1) firstPat = pat;
    if (pat === ALL_GREEN || typeof cur === "string") break;
    const next: CompactTree | undefined = cur[1][pat];
    if (next === undefined) break;
    cur = next;
  }
  return { depth, firstPat };
}

/** Exact subtree statistics for any node in a pre-computed CompactTree given its remaining `candidates`. */
export function computeSubtreeStats(node: CompactTree, candidates: readonly string[]): SubtreeStats {
  if (typeof node === "string") {
    return { words: 1, total: 1, avg: 1, maxDepth: 1, worstCount: 1, colorings: 1, worstPatterns: new Set([ALL_GREEN]) };
  }
  let total = 0;
  let maxDepth = 0;
  let worstCount = 0;
  const firstPatterns = new Set<string>();
  const patMaxDepth = new Map<string, number>();

  for (let i = 0; i < candidates.length; i++) {
    const { depth, firstPat } = traceAnswer(node, candidates[i]!);
    firstPatterns.add(firstPat);
    total += depth;
    const prevPatMax = patMaxDepth.get(firstPat) ?? 0;
    if (depth > prevPatMax) patMaxDepth.set(firstPat, depth);
    if (depth > maxDepth) {
      maxDepth = depth;
      worstCount = 1;
    } else if (depth === maxDepth) {
      worstCount++;
    }
  }

  const worstPatterns = new Set<string>();
  for (const [pat, d] of patMaxDepth) {
    if (d === maxDepth) worstPatterns.add(pat);
  }

  const words = candidates.length;
  return {
    words,
    total,
    avg: words > 0 ? total / words : 0,
    maxDepth,
    worstCount,
    colorings: firstPatterns.size,
    worstPatterns,
  };
}

function estimateRemaining(bucketSize: number): number {
  if (bucketSize <= 1) return bucketSize;
  if (bucketSize === 2) return 1.5;
  return 1 + 0.36 * Math.log2(bucketSize);
}

interface RankedCandidate extends LiveSuggestion {
  maxBucketTies: number;
  weightedExp: number;
  top3Exp: number;
  uniformExp: number;
  singletons: number;
  bayesP4: number;
}

const BAYES_ANCHOR_GUESSES = [
  "layer",
  "shunt",
  "clamp",
  "jambu",
  "taler",
  "rated",
  "ratel",
  "alter",
  "tarse",
  "salet",
  "wizzo",
];

// When candidate pool is huge (> 800), pre-score guesses by letter-position frequency to keep JS < 40 ms.
function prefilterGuessPool(
  candidates: readonly string[],
  allowedGuesses: readonly string[],
  strategy: LiveStrategy,
): readonly string[] {
  if (candidates.length <= 800 || allowedGuesses.length <= 600) return allowedGuesses;

  const posFreq = new Int32Array(5 * 26);
  const anyFreq = new Int32Array(26);
  for (let i = 0; i < candidates.length; i++) {
    const w = candidates[i]!;
    let seenMask = 0;
    for (let p = 0; p < 5; p++) {
      const ch = w.charCodeAt(p) - 97;
      posFreq[p * 26 + ch] = (posFreq[p * 26 + ch] ?? 0) + 1;
      const bit = 1 << ch;
      if ((seenMask & bit) === 0) {
        seenMask |= bit;
        anyFreq[ch] = (anyFreq[ch] ?? 0) + 1;
      }
    }
  }

  const scored = new Array<{ w: string; s: number }>(allowedGuesses.length);
  for (let i = 0; i < allowedGuesses.length; i++) {
    const w = allowedGuesses[i]!;
    let seenMask = 0;
    let s = 0;
    for (let p = 0; p < 5; p++) {
      const ch = w.charCodeAt(p) - 97;
      s += (posFreq[p * 26 + ch] ?? 0) * 1.4;
      const bit = 1 << ch;
      if ((seenMask & bit) === 0) {
        seenMask |= bit;
        s += anyFreq[ch] ?? 0;
      }
    }
    scored[i] = { w, s };
  }
  scored.sort((a, b) => b.s - a.s);

  if (strategy === "uniform") {
    // Uniform-pattern adversaries reward rare-letter words with high singleton fractions (e.g. JAMBU, ZANJA, WIZZO).
    const topHigh = scored.slice(0, 150).map((x) => x.w);
    const topRare = scored.slice(-300).map((x) => x.w);
    return [...new Set([...topRare, ...topHigh])];
  }
  if (strategy === "bayes") {
    const topHigh = scored.slice(0, 260).map((x) => x.w);
    const topRare = scored.slice(-140).map((x) => x.w);
    const allowSet = new Set(allowedGuesses);
    return [...new Set([...BAYES_ANCHOR_GUESSES.filter((w) => allowSet.has(w)), ...topHigh, ...topRare])];
  }
  return scored.slice(0, 400).map((x) => x.w);
}

function bucketWinProb(bucketSize: number, remainingGuesses: number): number {
  if (bucketSize <= 1) return 1;
  if (remainingGuesses <= 2) return 0; // exact r=2: only singletons win on the final guess
  if (bucketSize === 2) return 1;
  if (remainingGuesses === 3) {
    return bucketSize <= 10 ? 0.985 - 0.004 * (bucketSize - 2) : Math.max(0.05, 1 - 0.013 * (bucketSize - 6));
  }
  return Math.max(0.1, 1 - 0.0014 * bucketSize);
}

function computeBayesWinProb(
  counts: Int32Array,
  nonWinCount: number,
  maxBucket: number,
  maxBucketTies: number,
  wDenom: number,
  topSizes: readonly [number, number, number],
  topK: number,
  remBudget: number,
  weights: Record<AdversaryHypothesis, number>,
): number {
  if (nonWinCount === 0) return 0;
  let uWin = 0;
  let lWin = 0;
  let lDen = 0;
  let wWin = 0;
  let gWin = 0;
  for (let p = 0; p < PATTERNS; p++) {
    if (p === ALL_GREEN_INT) continue;
    const c = counts[p] ?? 0;
    if (c === 0) continue;
    const v = bucketWinProb(c, remBudget);
    uWin += v;
    lDen += c;
    lWin += c * v;
    wWin += c * c * v;
    if (c === maxBucket) gWin += v;
  }
  const [t1, t2, t3] = topSizes;
  const pU = uWin / nonWinCount;
  const pL = lDen > 0 ? lWin / lDen : 1;
  const pW = wDenom > 0 ? wWin / wDenom : 1;
  const pT =
    topK > 0
      ? ((t1 > 0 ? bucketWinProb(t1, remBudget) : 0) +
          (t2 > 0 ? bucketWinProb(t2, remBudget) : 0) +
          (t3 > 0 ? bucketWinProb(t3, remBudget) : 0)) /
        topK
      : 1;
  const pG = maxBucketTies > 0 ? gWin / maxBucketTies : 1;
  return (
    weights.uniform * pU +
    weights.linear * pL +
    weights.weighted * pW +
    weights.top3 * pT +
    weights.greedy * pG
  );
}

function evaluateLiveGuess(
  guess: string,
  candidates: readonly string[],
  candSet: ReadonlySet<string>,
  counts: Int32Array,
  invN: number,
  strategy: LiveStrategy,
  remBudget: number,
  bayesW: Record<AdversaryHypothesis, number>,
): RankedCandidate | null {
  const n = candidates.length;
  counts.fill(0);
  let maxBucket = 0;
  let bucketCount = 0;

  for (let j = 0; j < n; j++) {
    const p = computeScoreInt(candidates[j]!, guess);
    const next = (counts[p] ?? 0) + 1;
    counts[p] = next;
    if (next === 1) bucketCount++;
    if (p !== ALL_GREEN_INT && next > maxBucket) maxBucket = next;
  }
  if (maxBucket === n) return null;

  let entropy = 0;
  let expRem = 1;
  let maxBucketTies = 0;
  let wDenom = 0;
  let wNumer = 0;
  let unifSum = 0;
  let nonWinCount = 0;
  let singletons = 0;
  let t1 = 0;
  let t2 = 0;
  let t3 = 0;

  for (let p = 0; p < PATTERNS; p++) {
    const c = counts[p] ?? 0;
    if (c === 0) continue;
    const prob = c * invN;
    entropy -= prob * Math.log2(prob);
    if (p === ALL_GREEN_INT) continue;

    const est = estimateRemaining(c);
    expRem += prob * est;
    const w2 = c * c;
    wDenom += w2;
    wNumer += w2 * est;
    unifSum += c === 1 ? 1 : c === 2 ? 2 : 2.15 + 0.06 * Math.log2(c);
    nonWinCount++;
    if (c === 1) singletons++;
    if (c === maxBucket) maxBucketTies++;
    if (c >= t1) {
      t3 = t2;
      t2 = t1;
      t1 = c;
    } else if (c >= t2) {
      t3 = t2;
      t2 = c;
    } else if (c > t3) {
      t3 = c;
    }
  }

  const weightedExp = 1 + (wDenom > 0 ? wNumer / wDenom : 0);
  const uniformExp = 1 + (nonWinCount > 0 ? unifSum / nonWinCount : 0);
  const topK = Math.min(3, nonWinCount);
  const topSum =
    (t1 > 0 ? estimateRemaining(t1) : 0) +
    (t2 > 0 ? estimateRemaining(t2) : 0) +
    (t3 > 0 ? estimateRemaining(t3) : 0);
  const top3Exp = 1 + (topK > 0 ? topSum / topK : 0);
  const bayesP4 =
    strategy === "bayes"
      ? computeBayesWinProb(counts, nonWinCount, maxBucket, maxBucketTies, wDenom, [t1, t2, t3], topK, remBudget, bayesW)
      : 0;

  return {
    guess,
    entropy,
    expectedRemaining: expRem,
    buckets: bucketCount,
    maxBucket,
    inCandidates: candSet.has(guess),
    maxBucketTies,
    weightedExp,
    top3Exp,
    uniformExp,
    singletons,
    bayesP4,
  };
}

function compareRankedCandidates(strategy: LiveStrategy): (a: RankedCandidate, b: RankedCandidate) => number {
  switch (strategy) {
    case "bayes":
      return (a, b) => {
        if (Math.abs(a.bayesP4 - b.bayesP4) > 1e-9) return b.bayesP4 - a.bayesP4;
        if (a.maxBucket !== b.maxBucket) return a.maxBucket - b.maxBucket;
        return b.entropy - a.entropy;
      };
    case "minimax":
    case "greedy":
      return (a, b) => {
        if (a.maxBucket !== b.maxBucket) return a.maxBucket - b.maxBucket;
        if (a.maxBucketTies !== b.maxBucketTies) return a.maxBucketTies - b.maxBucketTies;
        if (Math.abs(a.expectedRemaining - b.expectedRemaining) > 1e-9) return a.expectedRemaining - b.expectedRemaining;
        if (a.inCandidates !== b.inCandidates) return a.inCandidates ? -1 : 1;
        return b.entropy - a.entropy;
      };
    case "weighted":
      return (a, b) => {
        if (Math.abs(a.weightedExp - b.weightedExp) > 1e-9) return a.weightedExp - b.weightedExp;
        if (a.maxBucket !== b.maxBucket) return a.maxBucket - b.maxBucket;
        return b.entropy - a.entropy;
      };
    case "top3":
      return (a, b) => {
        if (Math.abs(a.top3Exp - b.top3Exp) > 1e-9) return a.top3Exp - b.top3Exp;
        if (a.maxBucket !== b.maxBucket) return a.maxBucket - b.maxBucket;
        return b.entropy - a.entropy;
      };
    case "uniform":
      return (a, b) => {
        if (Math.abs(a.uniformExp - b.uniformExp) > 1e-9) return a.uniformExp - b.uniformExp;
        return b.buckets - a.buckets;
      };
    case "p3":
      return (a, b) => {
        const sa = a.singletons + (a.inCandidates ? 1 : 0);
        const sb = b.singletons + (b.inCandidates ? 1 : 0);
        if (sa !== sb) return sb - sa;
        if (Math.abs(a.expectedRemaining - b.expectedRemaining) > 1e-9) return a.expectedRemaining - b.expectedRemaining;
        return b.entropy - a.entropy;
      };
    case "avg":
      return (a, b) => {
        if (Math.abs(a.expectedRemaining - b.expectedRemaining) > 1e-9) return a.expectedRemaining - b.expectedRemaining;
        if (a.inCandidates !== b.inCandidates) return a.inCandidates ? -1 : 1;
        return b.entropy - a.entropy;
      };
  }
}

/**
 * Fast live solver for arbitrary custom guesses or mid-game overrides.
 * - "avg": sorts by expected remaining guesses (then entropy).
 * - "minimax": sorts by smallest worst-case bucket size (then fewest max-size buckets).
 * - "weighted": minimises expected remaining guesses under a size-weighted (|B|^2) adversary.
 * - "top3": minimises expected remaining guesses under a uniform top-3 largest-bucket adversary.
 * - "uniform": minimises expected remaining guesses under a uniform non-winning pattern adversary.
 * - "p3": maximises singleton buckets + in-candidate hit probability (for <=3-guess wins).
 */
export function rankLiveGuesses(
  candidates: readonly string[],
  allowedGuesses: readonly string[],
  limit = 6,
  strategy: LiveStrategy = "avg",
  options?: LiveRankOptions,
): LiveSuggestion[] {
  const n = candidates.length;
  if (n === 0) return [];
  if (n === 1) {
    return [{ guess: candidates[0]!, entropy: 0, expectedRemaining: 1, buckets: 1, maxBucket: 1, inCandidates: true }];
  }
  if (n === 2) {
    return [
      { guess: candidates[0]!, entropy: 1, expectedRemaining: 1.5, buckets: 2, maxBucket: 1, inCandidates: true },
      { guess: candidates[1]!, entropy: 1, expectedRemaining: 1.5, buckets: 2, maxBucket: 1, inCandidates: true },
    ].slice(0, limit);
  }

  const candSet = new Set(candidates);
  const counts = new Int32Array(PATTERNS);
  const invN = 1 / n;
  const pool = prefilterGuessPool(candidates, allowedGuesses, strategy);
  const bayesW = options?.bayesWeights ?? UNIFORM_BAYES_WEIGHTS;
  const remBudget = options?.remainingGuesses ?? 4;

  const results: RankedCandidate[] = [];
  for (let i = 0; i < pool.length; i++) {
    const evaluated = evaluateLiveGuess(pool[i]!, candidates, candSet, counts, invN, strategy, remBudget, bayesW);
    if (evaluated) results.push(evaluated);
  }

  results.sort(compareRankedCandidates(strategy));
  return results.slice(0, limit).map(({ guess, entropy, expectedRemaining, buckets, maxBucket, inCandidates }) => ({
    guess,
    entropy,
    expectedRemaining,
    buckets,
    maxBucket,
    inCandidates,
  }));
}
