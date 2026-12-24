import assert from "node:assert/strict";
import { test } from "node:test";
import {
  DOSA_CLEAR_GAP_MM,
  DOSA_SIZES,
  enumerateRecipeCombinations,
  recipeCommand,
  recipeDispenseMs,
  recipePitches,
  spiralCommand,
} from "./recipeConfig.js";

test("generates all 39 ordered recipe combinations and exact firmware command shapes", () => {
  const combinations = enumerateRecipeCombinations();
  assert.equal(combinations.length, 39);
  assert.equal(new Set(combinations.map((sizes) => sizes.join(","))).size, 39);
  assert.equal(recipeCommand(["MEDIUM", "MEDIUM"], "uniform"), "DOSA 2 MEDIUM");
  assert.equal(recipeCommand(["SMALL", "MEDIUM", "LARGE"], "mixed"), "DOSA MIX SMALL MEDIUM LARGE");
  assert.equal(recipeCommand(["SMALL"], "mixed"), "DOSA MIX SMALL");
  assert.equal(spiralCommand(["SMALL", "LARGE"], "mixed"), "SPIRAL MIX SMALL LARGE");
  assert.equal(spiralCommand(["LARGE"], "uniform"), "SPIRAL LARGE");
});

test("uses firmware recipe diameters, rounded pump timings, and adjacent-size pitch", () => {
  assert.deepEqual(DOSA_SIZES, {
    SMALL: { diameterMm: 75, nominalDispenseMs: 3052 },
    MEDIUM: { diameterMm: 90, nominalDispenseMs: 4395 },
    LARGE: { diameterMm: 100, nominalDispenseMs: 5425 },
  });
  assert.equal(recipeDispenseMs(["SMALL", "MEDIUM", "LARGE"]), 12872);
  assert.deepEqual(recipePitches(["SMALL", "MEDIUM", "LARGE"]), [0, 92.5, 105]);
  assert.equal(DOSA_CLEAR_GAP_MM, 10);
  assert.throws(() => recipeCommand(["SMALL", "LARGE"], "uniform"), /same size/);
  assert.throws(() => recipeCommand(["XL"], "mixed"), /must be SMALL/);
});
