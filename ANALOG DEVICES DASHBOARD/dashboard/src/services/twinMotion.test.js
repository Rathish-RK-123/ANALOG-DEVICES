import test from "node:test";
import assert from "node:assert/strict";
import { makePath, samplePath, transfer } from "./twinMotion.js";
import { getEstimatedDosePose } from "./digitalTwinConfig.js";

test("positioning targets pass the three-coordinate render guard", () => {
  const a = getEstimatedDosePose(["MEDIUM"], 1);
  const b = getEstimatedDosePose(["MEDIUM"], 1, "nozzle");
  for (const p of [a, b]) assert.ok([p.jointX, p.jointZ, p.vertical].every(Number.isFinite));
  const end = transfer(a, b, 0, 350).duration;
  assert.equal(transfer(a, b, end / 2, 350).jointX, (a.jointX + b.jointX) / 2);
  assert.equal(transfer(a, b, end, 350).jointZ, b.jointZ);
});

test("two outward turns plus full rim for every size and position", () => {
  for (const size of ["SMALL", "MEDIUM", "LARGE"]) {
    for (const index of [1, 2, 3]) {
      const path = makePath([size, size, size], index);
      assert.equal(path.length, 1 + 629 + 315);
      assert.ok(path.every((p, i) => !i || p.ms > path[i - 1].ms));
      const rim = path[629];
      const last = path.at(-1);
      assert.equal(rim.spread, 1);
      assert.ok(last.ms - rim.ms > 4600);
      assert.ok(Math.abs(last.jointX - rim.jointX) < 1e-10);
      assert.ok(Math.abs(last.jointZ - path[786].jointZ) > 0.01);
    }
  }
});

test("late mount and dropped frames sample absolute time, mock ends at four seconds", () => {
  const path = makePath(["MEDIUM"], 1);
  const at = samplePath(path, 5000);
  for (let i = 0; i < 5000; i += 17) samplePath(path, i);
  assert.deepEqual(samplePath(path, 5000), at);
  assert.deepEqual(samplePath(path, 4000, true), samplePath(path, 20000));
  assert.equal(samplePath(path, -1).spread, 0);
  assert.equal(makePath(["MEDIUM"], 1, [{index: 1, xMm: 800, yMm: 800}]), null);
});
