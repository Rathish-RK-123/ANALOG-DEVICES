// STEP coordinates in mm, +Y up. Each rotary axis is a vertical line (X, Z).
// Measured from pulley, joint and coupler cylinders in the exported pose.
export const axes = {
  shoulder: 955.6801,
  elbow: 675.6801,
  wrist: 502.1801,
  z: 1482.2193
};

// Provisional tool assignments. Measured lower bore of FINALE ED and bottom
// plane of BIG CUP. The head retains its exported angle relative to link 2.
export const nozzle = { x: 551.9058, y: 1028.7893, z: 1473.9824 };
export const spreader = { x: axes.wrist, y: 1010.7893, z: axes.z };

// Demonstration setup, not switch limits or a calibrated machine frame.
// Home is the exported straight pose. Map the firmware centre onto (-X, +Z).
export const setup = {
  center: { u: 161.22, v: 161.22 },
  plateY: 850,
  plateRadius: 112,
  pourGap: 48,
  film: 1.6,
  reachMargin: 5
};

// LARGE recipe from walk_spiral() and DOSA_LARGE_RADIUS_MM.
export const recipe = { radius: 62.5, turns: 2, exponent: 0.5 };

// STEP occurrence numbers. Moving sets inferred from placement, shafts,
// bearings and adjacent housings. The head subassembly travels as a unit.
export const groups = {
  base: [6, 7, 8, 20, 21, 25, 31, 41, 42, 49, 64, 67, 68, 76, 77],
  shoulder: [9, 12, 13, 14, 15, 16, 17, 18, 19, 29, 33, 35, 36, 47,
    51, 52, 53, 54, 55, 56, 58, 69, 78, 79, 80, 81, 82],
  carriage: [10, 22, 24, 26, 30, 37, 38, 43, 44, 45, 46, 48, 57, 59,
    60, 61, 65, 70, 71, 72, 75],
  elbow: [11, 23, 28, 32, 34, 39, 40, 50, 62, 63, 66, 73, 74],
  wrist: [27, 2] // NAUO2 contains NAUO3–5 (coupler, cup and head).
};
