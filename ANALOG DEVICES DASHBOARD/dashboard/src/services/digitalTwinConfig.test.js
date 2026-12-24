import assert from "node:assert/strict";
import { test } from "node:test";
import {
  getEstimatedDosePose,
  getEstimatedSpiralPose,
  getFirmwareDosaCenters,
  solveFirmwareIk,
  twinToolPoint,
} from "./digitalTwinConfig.js";

test("projects firmware dosa centers using recipe-specific pitch and direction", () => {
  const centers = getFirmwareDosaCenters(["SMALL", "MEDIUM", "LARGE"]);
  assert.equal(centers.length, 3);
  assert.deepEqual(centers[0], {
    index: 1,
    size: "SMALL",
    distanceMm: 0,
    xMm: 0,
    yMm: 0,
    workspaceXmm: 161.22,
    workspaceYmm: 161.22,
  });
  assert.ok(Math.abs(Math.hypot(centers[1].xMm, centers[1].yMm) - 92.5) < 1e-9);
  assert.ok(Math.abs(Math.hypot(centers[2].xMm, centers[2].yMm) - 197.5) < 1e-9);
  assert.ok(centers[1].xMm > 0);
  assert.ok(centers[1].yMm < 0);
  assert.ok(Math.abs(centers[2].distanceMm - 197.5) < 1e-9);
});

test("rejects a recipe outside the firmware-supported size range", () => {
  assert.throws(() => getFirmwareDosaCenters(["XL"]), /must be SMALL/);
});

test("firmware inverse kinematics returns finite poses and rejects unreachable targets", () => {
  const pose = solveFirmwareIk(161.22, 161.22);
  assert.ok(Number.isFinite(pose.shoulder));
  assert.ok(Number.isFinite(pose.elbow));
  assert.equal(solveFirmwareIk(500, 500), null);
});

test("estimated dose and spiral poses use controller-reported workspace centers", () => {
  const sizes = ["SMALL", "MEDIUM"];
  const reportedCenters = [{ index: 2, xMm: 226.5, yMm: 117.3 }];
  const pose = getEstimatedDosePose(sizes, 2, "spreader", reportedCenters);
  const spiralPose = getEstimatedSpiralPose(sizes, 2, 0.5, reportedCenters);
  assert.ok(Number.isFinite(pose.jointX));
  assert.ok(Number.isFinite(pose.jointZ));
  assert.ok(Number.isFinite(spiralPose.jointX));
  assert.ok(Number.isFinite(spiralPose.jointZ));
  assert.equal(getEstimatedDosePose(sizes, 3), null);
});


test("CAD forearm and offset bore both follow the reported targets", () => {
  const center = { index: 1, xMm: 210, yMm: 135 };
  for (const tool of ["spreader", "nozzle"]) {
    const pose = getEstimatedDosePose(["LARGE"], 1, tool, [center], "xyz");
    const tip = twinToolPoint(pose, tool);
    assert.ok(Math.hypot(tip.x - center.xMm, tip.y - center.yMm) < 1e-9);
  }
  const rim = getEstimatedSpiralPose(["LARGE"], 1, 1, [center], 0, "xyz");
  const tip = twinToolPoint(rim);
  assert.ok(Math.abs(Math.hypot(tip.x - center.xMm, tip.y - center.yMm) - 62.5) < 1e-9);
  const dry = twinToolPoint(getEstimatedSpiralPose(["LARGE"], 1, 1, [center], 0, "xyz", true));
  assert.ok(Math.abs(Math.hypot(dry.x - center.xMm, dry.y - center.yMm) - 48) < 1e-9);
});
