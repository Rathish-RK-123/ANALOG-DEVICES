export const DOSA_SIZES = Object.freeze({
  SMALL: Object.freeze({ diameterMm: 75, nominalDispenseMs: 3052 }),
  MEDIUM: Object.freeze({ diameterMm: 90, nominalDispenseMs: 4395 }),
  LARGE: Object.freeze({ diameterMm: 100, nominalDispenseMs: 5425 }),
});

export const DOSA_SIZE_NAMES = Object.freeze(Object.keys(DOSA_SIZES));
export const MAX_DOSAS = 3;
export const DOSA_CLEAR_GAP_MM = 10;

export function normalizeRecipeSizes(sizes) {
  if (!Array.isArray(sizes) || sizes.length < 1 || sizes.length > MAX_DOSAS) {
    throw new Error("Choose between one and three dosas.");
  }
  const normalized = sizes.map((size) => String(size).toUpperCase());
  if (normalized.some((size) => !DOSA_SIZE_NAMES.includes(size))) {
    throw new Error("Each dosa size must be SMALL, MEDIUM, or LARGE.");
  }
  return normalized;
}

export function recipeCommand(sizes, mode = "uniform") {
  const normalized = normalizeRecipeSizes(sizes);
  if (mode === "mixed") return `DOSA MIX ${normalized.join(" ")}`;
  if (!normalized.every((size) => size === normalized[0])) {
    throw new Error("Uniform recipes must use the same size for every dosa.");
  }
  return `DOSA ${normalized.length} ${normalized[0]}`;
}

export function spiralCommand(sizes, mode = "uniform") {
  const normalized = normalizeRecipeSizes(sizes);
  if (mode === "mixed") return `SPIRAL MIX ${normalized.join(" ")}`;
  if (!normalized.every((size) => size === normalized[0])) {
    throw new Error("Uniform spiral tests must use the same size for every dosa.");
  }
  return `SPIRAL ${normalized[0]}`;
}

export function recipeDispenseMs(sizes, profile) {
  return normalizeRecipeSizes(sizes)
    .reduce((total, size) => total + sizesForFirmware(profile)[size].nominalDispenseMs, 0);
}

export function recipePitches(sizes, profile) {
  const normalized = normalizeRecipeSizes(sizes);
  const catalog = sizesForFirmware(profile);
  return normalized.map((size, index) => index === 0
    ? 0
    : (catalog[normalized[index - 1]].diameterMm
      + catalog[size].diameterMm) / 2 + clearGapForFirmware(profile));
}

export function enumerateRecipeCombinations() {
  const combinations = [];
  for (let count = 1; count <= MAX_DOSAS; count += 1) {
    const add = (current) => {
      if (current.length === count) {
        combinations.push([...current]);
        return;
      }
      for (const size of DOSA_SIZE_NAMES) add([...current, size]);
    };
    add([]);
  }
  return combinations;
}

const XYZ_SIZES = Object.freeze({
  SMALL: Object.freeze({ diameterMm: 100, nominalDispenseMs: 5000 }),
  LARGE: Object.freeze({ diameterMm: 125, nominalDispenseMs: 5000 }),
});

export function sizesForFirmware(profile) {
  return profile === "xyz" ? XYZ_SIZES : DOSA_SIZES;
}

export const clearGapForFirmware = profile => profile === "xyz" ? 25 : DOSA_CLEAR_GAP_MM;
