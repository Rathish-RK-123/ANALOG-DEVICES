import { normalizeRecipeSizes, recipeCommand, spiralCommand, sizesForFirmware } from "./recipeConfig.js";

export const FIRMWARE_COMMANDS = Object.freeze({
  ping: "PING",
  teachCenter: "CENTER",
  calibrate: "PY",
  home: "HOME",
  status: "HSTAT",
  stop: "STOP",
});

export function buildDosaCommand(sizes, mode, profile = "dashboard") {
  if (profile === "dashboard") return recipeCommand(sizes, mode);
  if (profile !== "xyz") throw new Error("Refresh HSTAT to identify the firmware before starting.");
  const recipe = normalizeRecipeSizes(sizes);
  if (mode !== "uniform" || !recipe.every(size => size === recipe[0] && size in sizesForFirmware(profile))) {
    throw new Error("This firmware supports uniform SMALL or LARGE batches.");
  }
  return `${recipe.length} ${recipe[0]}`;
}

export function buildSpiralCommand(sizes, mode, profile = "dashboard") {
  if (profile === "xyz") return "SPIRAL";
  if (profile === "dashboard") return spiralCommand(sizes, mode);
  throw new Error("Refresh HSTAT to identify the firmware before starting.");
}
