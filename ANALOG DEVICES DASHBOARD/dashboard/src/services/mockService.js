import { getFirmwareDosaCenters } from "./digitalTwinConfig.js";
import { DOSA_SIZES } from "./recipeConfig.js";

const delay = (duration) => new Promise((resolve) => window.setTimeout(resolve, duration));

const HOMING_DELAYS = Object.freeze({ seek: 1400, settle: 350, returnToCentre: 900 });
const SPIRAL_PREVIEW_MS = 4000;

export class MockService {
  constructor(onEvent) {
    this.onEvent = onEvent;
    this.connected = false;
    this.cancelOperation = false;
    this.calibrationAvailable = false;
    this.runtimeOffsetsAvailable = false;
    this.calibrating = false;
  }

  async connect() {
    this.connected = true;
    this.onEvent({ type: "connected", message: "Simulation transport ready; no hardware is connected." });
    this.onEvent({ type: "pong", message: "Simulation controller response: PONG (preview only)." });
  }

  async disconnect() {
    this.cancelOperation = true;
    if (this.calibrating) {
      this.calibrating = false;
      this.calibrationAvailable = false;
      this.runtimeOffsetsAvailable = false;
    }
    this.connected = false;
    this.onEvent({ type: "disconnected", message: "Simulation transport disconnected." });
  }

  async sendCalibration() {
    return this.sendCenter();
  }

  async sendCenter() {
    if (!this.connected) throw new Error("Connect the mock transport first.");
    this.cancelOperation = false;
    this.calibrating = true;
    this.calibrationAvailable = false;
    this.runtimeOffsetsAvailable = false;
    this.onEvent({ type: "sent", message: "Mock command: CENTER (simulation only)" });
    this.onEvent({ type: "center-requested" });
    this.onEvent({ type: "calibration-start" });
    await delay(700);
    if (this.cancelOperation) return;
    this.onEvent({ type: "axis-state", axis: "X", status: "Moving" });
    this.onEvent({ type: "axis-state", axis: "Y", status: "Moving" });
    this.onEvent({ type: "axis-state", axis: "Z", status: "Moving" });
    this.onEvent({ type: "homing-start", axes: ["X", "Y", "Z"] });
    await delay(HOMING_DELAYS.seek);
    if (this.cancelOperation) return;
    this.onEvent({ type: "axis-state", axes: ["X", "Y", "Z"], status: "Limit Detected" });
    await delay(HOMING_DELAYS.settle);
    if (this.cancelOperation) return;
    this.onEvent({ type: "references-confirmed", axes: ["X", "Y", "Z"] });
    this.onEvent({ type: "center-return-start" });
    this.onEvent({ type: "axis-state", axes: ["X", "Y", "Z"], status: "Moving" });
    await delay(HOMING_DELAYS.returnToCentre);
    if (this.cancelOperation) return;
    this.onEvent({ type: "axis-state", axes: ["X", "Y", "Z"], status: "At Centre" });
    this.calibrating = false;
    this.calibrationAvailable = true;
    this.runtimeOffsetsAvailable = true;
    this.onEvent({ type: "calibration-complete" });
  }

  async sendHome() {
    if (!this.connected) throw new Error("Connect the mock transport first.");
    this.onEvent({ type: "sent", message: "Mock command: HOME (simulation only)" });
    this.onEvent({ type: "home-complete" });
  }

  async sendHstat() {
    if (!this.connected) throw new Error("Connect the mock transport first.");
    this.onEvent({ type: "home-configuration", offsetAvailable: this.runtimeOffsetsAvailable });
    this.onEvent({
      type: "controller-calibration",
      available: this.calibrationAvailable,
      status: this.calibrationAvailable ? "SIMULATED VALID" : "NOT FOUND",
      offsets: { X: "—", Y: "—", Z: "—" },
    });
  }

  async sendPing() {
    if (!this.connected) throw new Error("Connect the mock transport first.");
    this.onEvent({ type: "sent", message: "Mock command: PING (simulation only)" });
    this.onEvent({ type: "pong", message: "Simulation controller response: PONG (preview only)." });
  }

  async sendDosa(sizes, mode = "uniform") {
    if (!this.connected) throw new Error("Connect the mock transport first.");
    const recipe = Array.isArray(sizes) ? sizes : Array.from({ length: sizes }, () => "MEDIUM");
    this.cancelOperation = false;
    const command = mode === "mixed" ? `DOSA MIX ${recipe.join(" ")}` : `DOSA ${recipe.length} ${recipe[0]}`;
    this.onEvent({ type: "sent", message: `Mock command: ${command} (simulation only)` });
    this.onEvent({ type: "operation-requested", quantity: recipe.length, sizes: recipe, command });
    this.onEvent({ type: "recipe-confirmed", count: recipe.length, sizes: recipe });
    const centers = getFirmwareDosaCenters(recipe);
    centers.forEach((center) => this.onEvent({
      type: "dose-center",
      index: center.index,
      xMm: center.workspaceXmm,
      yMm: center.workspaceYmm,
    }));
    centers.forEach((center, index) => this.onEvent({
      type: "dose-details",
      index: center.index,
      size: center.size,
      diameterMm: DOSA_SIZES[center.size].diameterMm,
      dispenseMs: DOSA_SIZES[center.size].nominalDispenseMs,
      pitchMm: center.distanceMm - (centers[index - 1]?.distanceMm ?? 0),
    }));
    this.onEvent({ type: "operation-start", quantity: recipe.length, sizes: recipe });

    this.onEvent({ type: "operation-stage", stage: "Safety countdown" });
    await delay(900);
    if (this.cancelOperation) return;
    this.onEvent({ type: "operation-stage", stage: "XYZ homing" });
    this.onEvent({ type: "homing-start", axes: ["X", "Y", "Z"] });
    this.onEvent({ type: "axis-state", axes: ["X", "Y", "Z"], status: "Moving" });
    await delay(HOMING_DELAYS.seek);
    if (this.cancelOperation) return;
    this.onEvent({ type: "axis-state", axes: ["X", "Y", "Z"], status: "Limit Detected" });
    await delay(HOMING_DELAYS.settle);
    if (this.cancelOperation) return;
    this.onEvent({ type: "references-confirmed", axes: ["X", "Y", "Z"] });
    this.onEvent({ type: "center-return-start" });
    this.onEvent({ type: "axis-state", axes: ["X", "Y", "Z"], status: "Moving" });
    await delay(HOMING_DELAYS.returnToCentre);
    if (this.cancelOperation) return;
    this.onEvent({ type: "home-complete" });

    for (let currentDosa = 1; currentDosa <= recipe.length; currentDosa += 1) {
      this.onEvent({ type: "operation-dose-start", currentDosa, totalDosas: recipe.length, stage: "Nozzle Positioning" });
      await delay(700);
      if (this.cancelOperation) return;
      this.onEvent({ type: "operation-stage", stage: "Batter Dispensing", dispenseMs: 1600 });
      await delay(1600);
      if (this.cancelOperation) return;
      this.onEvent({ type: "operation-stage", stage: "Spreader Positioning" });
      await delay(700);
      if (this.cancelOperation) return;
      this.onEvent({ type: "operation-stage", stage: "Lowering spreader" });
      await delay(400);
      if (this.cancelOperation) return;
      this.onEvent({ type: "operation-stage", stage: "Spiral Spreading" });
      await delay(SPIRAL_PREVIEW_MS);
      if (this.cancelOperation) return;
      this.onEvent({ type: "operation-stage", stage: "Raising spreader" });
      await delay(400);
      if (this.cancelOperation) return;
      this.onEvent({ type: "operation-stage", stage: "Returning to Start Position" });
      await delay(700);
      if (this.cancelOperation) return;
      this.onEvent({
        type: "operation-dose-complete",
        completedDosa: currentDosa,
        totalDosas: recipe.length,
        stage: currentDosa < recipe.length ? `Moving to Dosa ${currentDosa + 1}` : "Returning to Start Position",
      });
    }
    await delay(500);
    if (!this.cancelOperation) this.onEvent({ type: "operation-complete" });
  }

  async stop() {
    if (!this.connected) throw new Error("Connect the mock transport first.");
    this.cancelOperation = true;
    if (this.calibrating) {
      this.calibrating = false;
      this.calibrationAvailable = false;
      this.runtimeOffsetsAvailable = false;
    }
    this.onEvent({ type: "stop-requested", message: "Mock STOP requested; this was not sent to hardware." });
    this.onEvent({ type: "stop-confirmed", positionUnknown: true, message: "Mock stop confirmation; simulation only." });
  }

  async returnToCentre() {
    if (!this.connected) throw new Error("Connect the mock transport first.");
    this.onEvent({ type: "sent", message: "Mock return-to-centre requested; no hardware command was sent." });
  }

  async sendSpiral(sizes, mode = "uniform") {
    if (!this.connected) throw new Error("Connect the mock transport first.");
    const recipe = Array.isArray(sizes) ? sizes : [sizes];
    this.onEvent({ type: "sent", message: `Mock command: ${mode === "mixed" ? `SPIRAL MIX ${recipe.join(" ")}` : `SPIRAL ${recipe[0]}`} (simulation only)` });
  }

  async sendCommand(command) {
    if (command === "PING") return this.sendPing();
    if (command === "HSTAT") return this.sendHstat();
    if (command === "HOME") return this.sendHome();
    if (command === "STOP") return this.stop();
    if (command === "STATUS") {
      this.onEvent({ type: "machine-status", status: "Ready" });
      return;
    }
    if (!command.startsWith("SPIRAL ")) throw new Error("Unsupported preview command.");
    if (!this.connected) throw new Error("Connect the mock transport first.");
    this.cancelOperation = false;
    this.onEvent({ type: "sent", message: `Mock command: ${command} (simulation only)` });
    this.onEvent({ type: "operation-stage", stage: "Safety countdown" });
    this.onEvent({ type: "operation-stage", stage: "XYZ homing" });
    await delay(500);
    if (!this.cancelOperation) this.onEvent({ type: "spiral-complete" });
  }
}
