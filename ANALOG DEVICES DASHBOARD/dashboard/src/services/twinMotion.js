import { FIRMWARE_SPIRAL, getEstimatedDosePose, getEstimatedSpiralPose } from "./digitalTwinConfig.js";
import { sizesForFirmware } from "./recipeConfig.js";

const tau = 2 * Math.PI;
const span = (a, b) => Math.max(
  Math.abs(Math.round((a.jointX - b.jointX) * 27480 / tau)),
  Math.abs(Math.round((a.jointZ - b.jointZ) * 31000 / tau)),
);

function mix(a, b, t) {
  return {
    jointX: a.jointX + (b.jointX - a.jointX) * t,
    jointZ: a.jointZ + (b.jointZ - a.jointZ) * t,
    vertical: 0,
  };
}

// Mirror main.c walk_spiral. Precompute both phases outside the render loop.
export function makePath(sizes, index, centers, profile, dryRun) {
  const radius = profile === "xyz" && dryRun ? 48 : sizesForFirmware(profile)[sizes[index - 1]]?.diameterMm / 2;
  const start = getEstimatedDosePose(sizes, index, "spreader", centers, profile);
  if (!start || !Number.isFinite(radius)) return null;
  const points = [{ ...start, ms: 0, spread: 0 }];
  let x = 0, y = 0;
  for (const rim of [false, true]) {
    const end = tau * (rim ? 1 : FIRMWARE_SPIRAL.turns);
    let prev = 0;
    for (let i = 1; prev < end; i++) {
      const angle = Math.min(end, i * 0.02);
      const p = rim ? 1 : angle / end;
      const spread = p ** FIRMWARE_SPIRAL.pitchExponent;
      const nx = radius * spread * Math.cos(angle);
      const ny = radius * spread * Math.sin(angle);
      const pose = getEstimatedSpiralPose(sizes, index, p, centers, rim ? angle : 0, profile, dryRun);
      if (!pose) return null;
      const last = points.at(-1);
      const ticks = span(last, pose);
      const us = 1e6 * Math.max((angle - prev) / (9 * (1 - 0.85 * p)), Math.hypot(nx - x, ny - y) / 120);
      const duration = ticks ? 20 + ticks * Math.max(110, Math.round(us / ticks)) : Math.round(us);
      points.push({ ...pose, ms: last.ms + duration / 1000, spread });
      x = nx; y = ny; prev = angle;
    }
  }
  return points;
}

export function samplePath(points, elapsed, mock = false) {
  if (!points) return null;
  const end = points.at(-1).ms;
  const ms = Math.max(0, Math.min(end, mock ? elapsed * end / 4000 : elapsed));
  let lo = 0, hi = points.length - 1;
  while (hi - lo > 1) {
    const mid = (lo + hi) >> 1;
    if (points[mid].ms <= ms) lo = mid;
    else hi = mid;
  }
  const a = points[lo], b = points[hi];
  const t = (ms - a.ms) / (b.ms - a.ms);
  return { ...mix(a, b, t), spread: a.spread + t * (b.spread - a.spread) };
}

export function transfer(a, b, ms, requested) {
  if (!a || !b) return null;
  const duration = Math.ceil(Math.max(requested, 1.875 * span(a, b) * 0.13) / 10) * 10;
  const t = Math.min(1, Math.max(0, ms / duration));
  return { ...mix(a, b, t ** 3 * (10 - 15 * t + 6 * t ** 2)), duration };
}
