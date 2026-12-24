import { recipePitches, sizesForFirmware } from "./recipeConfig.js";

export const FIRMWARE_COOKING_CENTER = Object.freeze({ x: 161.22, y: 161.22 });
export const FIRMWARE_LINK_LENGTHS = Object.freeze({ firstMm: 228, secondMm: 144 });
export const FIRMWARE_NOZZLE_LATERAL_MM = -50.4;
export const FIRMWARE_SPIRAL = Object.freeze({ turns: 2, pitchExponent: 0.5 });
export const FIRMWARE_DOSA_DIRECTION = Object.freeze({
  x: 53.4246575 / 156,
  y: -146.5667287 / 156,
});
export const FIRMWARE_AXIS_MAPPING = Object.freeze({
  X: "J1 rotary",
  Z: "J2 rotary",
  Y: "Vertical carriage",
});

export function getFirmwareDosaCenters(sizes, profile) {
  const pitches = recipePitches(sizes, profile);
  let distance = 0;
  let xMm = 0, yMm = 0;
  return sizes.map((size, index) => {
    const heading = (profile === "xyz" && index === 2 && size === "LARGE" ? -105 : -70) * Math.PI / 180;
    const pitch = pitches[index];
    distance += pitch;
    xMm += pitch * Math.cos(heading);
    yMm += pitch * Math.sin(heading);
    return {
      index: index + 1, size, distanceMm: distance, xMm, yMm,
      workspaceXmm: FIRMWARE_COOKING_CENTER.x + xMm,
      workspaceYmm: FIRMWARE_COOKING_CENTER.y + yMm,
    };
  });
}

function solvePlanarIk(xMm, yMm, firstMm, secondMm) {
  const cosine = (xMm ** 2 + yMm ** 2 - firstMm ** 2 - secondMm ** 2)
    / (2 * firstMm * secondMm);
  if (!Number.isFinite(cosine) || cosine < -1 || cosine > 1) return null;
  const elbow = Math.acos(cosine);
  const shoulder = Math.atan2(yMm, xMm) - Math.atan2(
    secondMm * Math.sin(elbow), firstMm + secondMm * Math.cos(elbow),
  );
  return { shoulder, elbow };
}

export function solveFirmwareIk(xMm, yMm, secondLinkMm = FIRMWARE_LINK_LENGTHS.secondMm) {
  return solvePlanarIk(xMm, yMm, FIRMWARE_LINK_LENGTHS.firstMm, secondLinkMm);
}

// The archive's station IK uses the visual link geometry and tool offset.
// These measurements come from our dosa CAD, whose reference links lie along -X.
// The outlet is the offset bore in FINALE ED, provisionally used as the nozzle.
const CAD_FIRST_MM = 280;
const CAD_SECOND_MM = 173.5;
const CAD_NOZZLE = { u: -49.7257, v: -8.2369 };
export const VISUAL_DROP_M = 0.035;

function solveTwinIk(xMm, yMm, tool = "spreader") {
  const u = CAD_SECOND_MM + (tool === "nozzle" ? CAD_NOZZLE.u : 0);
  const v = tool === "nozzle" ? CAD_NOZZLE.v : 0;
  const pose = solvePlanarIk(xMm, yMm, CAD_FIRST_MM, Math.hypot(u, v));
  return pose ? { jointX: pose.shoulder, jointZ: pose.elbow - Math.atan2(v, u), vertical: 0 } : null;
}

export function getEstimatedDosePose(sizes, index, tool = "spreader", reportedCenters = [], profile) {
  if (!Number.isInteger(index) || index < 1 || index > sizes.length) return null;
  const fallback = getFirmwareDosaCenters(sizes, profile)[index - 1];
  const reported = reportedCenters.find(center => center.index === index);
  return solveTwinIk(reported?.xMm ?? fallback.workspaceXmm, reported?.yMm ?? fallback.workspaceYmm, tool);
}

export function getEstimatedSpiralPose(sizes, index, progress, reportedCenters = [], rimAngle = 0, profile, dryRun) {
  const configured = getFirmwareDosaCenters(sizes, profile)[index - 1];
  if (!configured || !(progress >= 0 && progress <= 1)) return null;
  const reported = reportedCenters.find(center => center.index === index);
  const centerXmm = reported?.xMm ?? configured.workspaceXmm;
  const centerYmm = reported?.yMm ?? configured.workspaceYmm;
  const radiusMm = (profile === "xyz" && dryRun ? 48 : sizesForFirmware(profile)[configured.size].diameterMm / 2)
    * progress ** FIRMWARE_SPIRAL.pitchExponent;
  const angle = rimAngle + progress * FIRMWARE_SPIRAL.turns * 2 * Math.PI;
  return solveTwinIk(centerXmm + radiusMm * Math.cos(angle), centerYmm + radiusMm * Math.sin(angle));
}

export function twinToolPoint(pose, tool = "spreader") {
  const u = CAD_SECOND_MM + (tool === "nozzle" ? CAD_NOZZLE.u : 0);
  const v = tool === "nozzle" ? CAD_NOZZLE.v : 0;
  const yaw = pose.jointX + pose.jointZ;
  return {
    x: CAD_FIRST_MM * Math.cos(pose.jointX) + u * Math.cos(yaw) - v * Math.sin(yaw),
    y: CAD_FIRST_MM * Math.sin(pose.jointX) + u * Math.sin(yaw) + v * Math.cos(yaw),
  };
}
