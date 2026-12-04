import { expect, test } from "bun:test";
import {
  computeScore,
  computeScoreInt,
  computeSubtreeStats,
  filterCandidates,
  filterHardAllowed,
  hardCompatible,
  intFromPattern,
  patternFromInt,
  rankLiveGuesses,
  type CompactTree,
} from "../src/engine.ts";

test("computeScore handles duplicate letters according to official Wordle rules", () => {
  // Exact match
  expect(computeScore("crane", "crane")).toBe("22222");
  // No matches
  expect(computeScore("plumb", "tarse")).toBe("00000");
  // Repeated letter in guess, only one in answer (second 'e' must be absent)
  expect(computeScore("abide", "speed")).toBe("00101");
  expect(computeScore("abide", "eerie")).toBe("00012");
  // One green and one extra duplicate in guess -> extra is absent
  expect(computeScore("abbey", "keeps")).toBe("01000");
  expect(computeScore("abbey", "babes")).toBe("11220");
  expect(computeScore("mummy", "myths")).toBe("21000");
  expect(computeScore("mummy", "mimic")).toBe("20200");
});

test("int/string pattern conversions round-trip across all 243 patterns", () => {
  for (let i = 0; i < 243; i++) {
    const s = patternFromInt(i);
    expect(s.length).toBe(5);
    expect(intFromPattern(s)).toBe(i);
  }
  expect(computeScoreInt("crane", "crane")).toBe(242);
});

test("hardCompatible enforces exact NYT Hard Mode constraints", () => {
  // Green 'a' at 1, yellow 'r' at 2 -> candidate must have 'a' at 1 and at least one 'r'
  expect(hardCompatible("tarse", "tarse", "02100")).toBe(true);
  expect(hardCompatible("carom", "tarse", "02100")).toBe(true);
  expect(hardCompatible("camel", "tarse", "02100")).toBe(false); // missing 'r'
  expect(hardCompatible("crane", "tarse", "02100")).toBe(false); // 'a' not at index 1
  // Duplicate yellow requirement: two 'e's required
  expect(hardCompatible("geese", "eerie", "11000")).toBe(true);
  expect(hardCompatible("crane", "eerie", "11000")).toBe(false);
});

test("filterCandidates and filterHardAllowed prune accurately", () => {
  const words = ["cigar", "rebut", "sissy", "humph", "awake", "blush", "focal", "evade"];
  expect(filterCandidates(words, "tarse", "01002")).toEqual(["awake", "evade"]);
  expect(filterHardAllowed(words, [{ guess: "tarse", pattern: "00002" }])).toEqual(["awake", "evade"]);
});

test("computeSubtreeStats calculates exact counts and averages", () => {
  const answers = ["blush", "focal", "humph"];
  const exactTree: CompactTree = [
    "crane",
    {
      "00000": ["blush", { "00102": "humph" }],
      "10100": "focal",
    },
  ];
  // blush: crane(00000)->blush(22222) = 2; humph: crane(00000)->blush(00102)->humph(22222) = 3; focal: crane(10100)->focal(22222) = 2 -> total = 7
  const rootStats = computeSubtreeStats(exactTree, answers);
  expect(rootStats.words).toBe(3);
  expect(rootStats.total).toBe(7);
  expect(rootStats.maxDepth).toBe(3);
  expect(rootStats.colorings).toBe(2);

  const leafStats = computeSubtreeStats("blush", ["blush"]);
  expect(leafStats.words).toBe(1);
  expect(leafStats.total).toBe(1);
  expect(leafStats.maxDepth).toBe(1);
  expect(leafStats.worstCount).toBe(1);

  const twoWordTree: CompactTree = ["blush", { "00102": "humph" }];
  const twoStats = computeSubtreeStats(twoWordTree, ["blush", "humph"]);
  expect(twoStats.words).toBe(2);
  expect(twoStats.total).toBe(3);
  expect(twoStats.avg).toBe(1.5);
  expect(twoStats.colorings).toBe(2);
  expect(twoStats.worstCount).toBe(1);
  expect(twoStats.worstPatterns.has("00102")).toBe(true);
});

test("rankLiveGuesses finds optimal splitting guesses in both average and minimax strategies", () => {
  const candidates = ["batch", "catch", "hatch", "match", "patch", "watch"];
  const allowed = [...candidates, "chomp", "plumb", "brunt", "wimpish".slice(0, 5), "brawp", "chump"];
  const ranked = rankLiveGuesses(candidates, allowed, 3, "avg");
  expect(["chomp", "chump"]).toContain(ranked[0]!.guess);
  expect(ranked[0]!.expectedRemaining).toBeLessThan(2.5);

  const advCands = ["batch", "hatch", "match", "patch", "watch"];
  const minimax = rankLiveGuesses(advCands, [...advCands, "wombs"], 3, "minimax");
  expect(minimax[0]!.guess).toBe("wombs");
  expect(minimax[0]!.maxBucket).toBe(2);
});
