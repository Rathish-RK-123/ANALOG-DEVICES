const allAxes = ["X", "Y", "Z"];

const exactStages = new Map([
  ["MOVING NOZZLE TO CENTER", "Nozzle Positioning"],
  ["MOVING SPREADER TO CENTER", "Spreader Positioning"],
  ["MOVING Y CW", "Lowering spreader"],
  ["SPIRAL SPREADING", "Spiral Spreading"],
  ["MOVING Y CCW", "Raising spreader"],
  ["RETURNING TO START", "Returning to Start Position"],
]);

export const controllerProtocol = {
  parseMessage(line) {
    const message = line.trim().toUpperCase();
    if (!message) return null;

    if (message === "PONG") return { type: "pong" };
    if (message.startsWith("MAX32690 READY;")) return { type: "controller-reset" };
    if (message === "READY") {
      return { type: "machine-status", status: "Ready" };
    }
    if (message.startsWith("READY; SEND DOSA")) return { type: "machine-status", status: "Ready" };
    if (message === "IDLE; POSITION INVALIDATED") {
      return { type: "stop-confirmed", positionUnknown: true };
    }
    if (message === "IDLE") return { type: "stop-confirmed", positionUnknown: false };
    if (message === "ERR XYZ HOMING FAILED; CHECK SWITCHES AND RETRY HOME" || message === "ERR CYCLE NOT STARTED; XYZ HOMING FAILED") {
      return { type: "controller-error", message: line, ended: true };
    }
    if (message === "ERR BUSY") return { type: "controller-warning", message: line };
    if (message === "STOPPED" || /^STOPPED DURING DOSA [123]$/.test(message)) {
      return { type: "stop-confirmed", positionUnknown: true };
    }
    if (message.startsWith("STOPPED/ERROR; POSITION UNKNOWN;")) {
      return { type: "controller-error", message: line, positionUnknown: true };
    }
    if (message === "STOPPED; X/Y POSITION NOT REFERENCED; DOSA DISABLED"
      || message === "STARTUP X/Y HOMING FAILED; DOSA NOT STARTED") {
      return { type: "controller-error", message: line };
    }

    const flash = message.match(/^FLASH=(VALID|NOT FOUND|INVALID \([^)]+\))\s+X_OFFSET=(\d+)\s+Y_OFFSET=(\d+)\s+Z_OFFSET=(\d+)/);
    if (flash) {
      return {
        type: "controller-calibration",
        available: flash[1] === "VALID",
        status: flash[1],
        offsets: { X: Number(flash[2]), Y: Number(flash[3]), Z: Number(flash[4]) },
      };
    }
    const position = message.match(/^XYZ POSITION=(VALID \(OPEN LOOP\)|UNKNOWN) AT_CENTER=(YES|NO) NEXT_CYCLE_HOME=(ALWAYS|NEVER)/);
    if (position) {
      return {
        type: "position-status",
        valid: position[1] === "VALID (OPEN LOOP)",
        atCenter: position[2] === "YES",
        nextCycleHome: position[3] === "ALWAYS",
      };
    }
    if (message.startsWith("HOME CFG ")) {
      const profile = /\bLATCH_US=/.test(message) ? "dashboard"
        : /\bTIMEOUT_MS=/.test(message) ? "xyz" : null;
      const offsetAvailable = /OFFSET_OK=YES/.test(message);
      return { type: "home-configuration", offsetAvailable, profile };
    }

    if (message === "HOMING X, Y AND Z TOGETHER BEFORE CYCLE"
      || message === "CENTER TEACH: XYZ HOMING IN 3 S; SEND STOP TO CANCEL"
      || message === "MANDATORY XYZ HOMING BEFORE CYCLE; RESTORING SAVED CENTER"
      || message === "XYZ SIMULTANEOUS HOMING STARTED" || message === "XYZ HOMING STARTED") {
      return { type: "operation-stage", stage: "XYZ homing" };
    }
    if (message === "XYZ SIMULTANEOUS CALIBRATION STARTED" || message === "XYZ CALIBRATION STARTED") {
      return { type: "calibration-start" };
    }
    if (message.startsWith("DOSA/SPIRAL START IN 3 S; XYZ HOME ALWAYS")
      || message.startsWith("ASSUME SPREADER AT ") && message.endsWith("; START IN 3 S")) {
      return { type: "operation-stage", stage: "Safety countdown" };
    }
    if (message.startsWith("XYZ SINGLE-TOUCH SIMULTANEOUS SEEK STARTED")
      || message.startsWith("X/Y/Z: SEEK ")) {
      return { type: "homing-start", axes: allAxes };
    }
    if (message === "ALL THREE LIMIT SWITCHES DETECTED; X/Y/Z SEEK COMPLETE") {
      return { type: "axis-state", axes: allAxes, status: "Limit Detected" };
    }
    if (message === "ALL THREE REFERENCES CONFIRMED") {
      return { type: "references-confirmed", axes: allAxes };
    }
    if (/^X\/Y\/Z: RETURNING TO (?:ORIGINAL )?CENTER TOGETHER$/.test(message)) {
      return { type: "center-return-start" };
    }
    if (message === "XYZ HOMING SUCCESS"
      || message === "HOME OK; XYZ AT SAVED CENTER"
      || message === "HOME OK; X, Y AND Z AT ORIGINAL START"
      || message === "X/Y/Z HOME SUCCESS; ALL THREE AXES RETURNED TO CENTER"
      || message === "ALL THREE AXES AT DOSA START POSITION") {
      return { type: "home-complete" };
    }
    if (message.startsWith("MANUAL XYZ CENTER CONFIRMED;")) return { type: "center-armed" };
    if (message === "CENTER SET; XYZ OFFSETS SAVED TO FLASH") {
      return { type: "center-saved" };
    }
    if (message === "XYZ CALIBRATION COMPLETE; ALL AXES AT INITIAL CENTER"
      || message === "XYZ CALIBRATION SUCCESS; ALL THREE OFFSETS PERSISTED") {
      return { type: "calibration-complete" };
    }
    if (message === "XYZ CALIBRATION FAILED; DOSA DISABLED; CHECK POSITION BEFORE RETRY"
      || message.startsWith("ERR CENTER NOT SAVED") || message.startsWith("ERR NEW CENTER NOT SAVED")
      || message.startsWith("ERR FLASH SAVE/VERIFY FAILED")) {
      return { type: "calibration-failed" };
    }

    const axisMove = message.match(/^([XYZ]): STILL MOVING$/);
    if (axisMove) return { type: "axis-state", axis: axisMove[1], status: "Moving" };
    const axisLimit = message.match(/^([XYZ]): LIMIT DETECTED;/);
    if (axisLimit) return { type: "axis-state", axis: axisLimit[1], status: "Limit Detected" };
    const axisReturn = message.match(/^([XYZ]): RETURN COMPLETE;/);
    if (axisReturn) return { type: "axis-state", axis: axisReturn[1], status: "At Centre" };
    const axisError = message.match(/^([XYZ]): ERR/);
    if (axisError) return { type: "controller-error", message: line };

    const timing = message.match(/^TIMING ([A-Z_]+)=(\d+) MS$/);
    if (timing) return { type: "timing-report", name: timing[1], milliseconds: Number(timing[2]) };

    const batchMode = message.match(/^DOSA MODE: SIZE=(SMALL|MEDIUM|LARGE) COUNT=([123]) /);
    const batchMix = message.match(/^DOSA MODE: SIZE=MIX COUNT=([123]) /);
    if (batchMode) return { type: "recipe-confirmed", count: Number(batchMode[2]), sizes: Array(Number(batchMode[2])).fill(batchMode[1]) };
    if (batchMix) return { type: "recipe-confirmed", count: Number(batchMix[1]), mixed: true };
    const doseCenter = message.match(/^DOSA ([123]) CENTER X=\s*(-?\d+(?:\.\d+)?) Y=\s*(-?\d+(?:\.\d+)?) MM$/);
    if (doseCenter) {
      return {
        type: "dose-center",
        index: Number(doseCenter[1]),
        xMm: Number(doseCenter[2]),
        yMm: Number(doseCenter[3]),
      };
    }
    const doseDetails = message.match(/^DOSA ([123]) SIZE=(SMALL|MEDIUM|LARGE) DIAMETER=([\d.]+) PUMP_MS=(\d+) PITCH_FROM_PREV=([\d.]+) MM$/);
    if (doseDetails) {
      return {
        type: "dose-details",
        index: Number(doseDetails[1]),
        size: doseDetails[2],
        diameterMm: Number(doseDetails[3]),
        dispenseMs: Number(doseDetails[4]),
        pitchMm: Number(doseDetails[5]),
      };
    }

    if (message === "MOVING NOZZLE TO CENTER") return { type: "operation-stage", stage: "Nozzle Positioning" };
    const dispensing = message.match(/^NOZZLE CENTERED; DISPENSING FOR (\d+) (MS|S)$/);
    if (dispensing) return { type: "operation-stage", stage: "Batter Dispensing", dispenseMs: Number(dispensing[1]) * (dispensing[2] === "S" ? 1000 : 1) };
    if (message === "MOVING SPREADER TO CENTER") return { type: "operation-stage", stage: "Spreader Positioning" };
    if (message === "MOVING Y CW") return { type: "operation-stage", stage: "Lowering spreader" };
    if (message === "SPIRAL SPREADING") return { type: "operation-stage", stage: "Spiral Spreading" };
    if (message === "MOVING Y CCW") return { type: "operation-stage", stage: "Raising spreader" };
    if (message === "RETURNING TO START") return { type: "operation-stage", stage: "Returning to Start Position" };

    const doseStart = message.match(/^DOSA ([123])\/([123])(?:: STARTING)?$/);
    if (doseStart) {
      const currentDosa = Number(doseStart[1]);
      const totalDosas = Number(doseStart[2]);
      if (currentDosa > totalDosas) return null;
      return { type: "operation-dose-start", currentDosa, totalDosas, stage: "Nozzle Positioning" };
    }
    const doseComplete = message.match(/^DOSA ([123])\/([123]) COMPLETE$/);
    if (doseComplete) {
      const completedDosa = Number(doseComplete[1]);
      const totalDosas = Number(doseComplete[2]);
      if (completedDosa > totalDosas) return null;
      return { type: "operation-dose-complete", completedDosa, totalDosas };
    }
    if (message === "DOSA DONE; AT START") return { type: "operation-complete" };
    if (/^MOVING TO DOSA [23]$/.test(message)) {
      return { type: "operation-stage", stage: "Moving to Dosa " + message.at(-1) };
    }
    const batchComplete = message.match(/^DOSA CYCLE COMPLETE; ([123]) DOSA\(S\); AT INITIAL POSITION$/);
    if (batchComplete) return { type: "operation-complete", totalDosas: Number(batchComplete[1]) };
    if (/^SPIRAL DONE; AT (INITIAL POSITION|START)$/.test(message)) return { type: "spiral-complete" };

    if (message.startsWith("ERR ") || message.startsWith("Z CAL ERROR:")
      || message.includes(" CALIBRATION FAILED") || message.startsWith("STOPPED/ERROR")
      || message.includes(": ERR ")) {
      const noMotion = /NO MOTION|^ERR USE |^ERR COMMAND$/.test(message);
      return { type: noMotion ? "command-rejected" : "controller-error", message: line, safeToRetry: noMotion };
    }
    if (message.startsWith("WARN ")) return { type: "controller-warning", message: line };

    const stage = exactStages.get(message);
    if (stage) return { type: "operation-stage", stage };
    return null;
  },
};
