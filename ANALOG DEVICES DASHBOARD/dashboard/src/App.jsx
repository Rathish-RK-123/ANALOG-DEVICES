import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import DosaOnePage from "./components/DosaOnePage.jsx";
import Header from "./components/Header.jsx";
import MachineStatusBar from "./components/MachineStatusBar.jsx";
import Notice from "./components/Notice.jsx";
import Sidebar from "./components/Sidebar.jsx";
import { MockService } from "./services/mockService.js";
import { getSerialService } from "./services/serialService.js";
import { buildDosaCommand } from "./services/firmwareCommands.js";
import { recipeDispenseMs } from "./services/recipeConfig.js";

const initialAxes = { X: "Unknown", Y: "Unknown", Z: "Unknown" };
const operationStages = [
  "Nozzle Positioning",
  "Batter Dispensing",
  "Spreader Positioning",
  "Lowering spreader",
  "Spiral Spreading",
  "Raising spreader",
  "Returning to Start Position",
];

function progressForStage(currentDosa, totalDosas, stage) {
  const stageIndex = operationStages.indexOf(stage);
  if (currentDosa < 1 || totalDosas < 1 || stageIndex < 0) return null;
  const confirmedStages = (currentDosa - 1) * operationStages.length + stageIndex + 1;
  return Math.min(99, Math.round((confirmedStages / (totalDosas * operationStages.length + 1)) * 100));
}

function progressForCompletedDosas(completedDosas, totalDosas) {
  if (totalDosas < 1) return 0;
  return Math.min(99, Math.round((completedDosas * operationStages.length / (totalDosas * operationStages.length + 1)) * 100));
}

function timeNow() {
  return new Intl.DateTimeFormat("en-GB", {
    hour: "2-digit",
    minute: "2-digit",
    second: "2-digit",
    hour12: false,
  }).format(new Date());
}

export default function App() {
  const [mode, setMode] = useState("mock");
  const [connected, setConnected] = useState(false);
  const [firmwareProfile, setFirmwareProfile] = useState(null);
  const [controllerVerified, setControllerVerified] = useState(false);
  const [calibration, setCalibration] = useState("not-calibrated");
  const [calibrationInfo, setCalibrationInfo] = useState("");
  const [axisStatus, setAxisStatus] = useState(initialAxes);
  const [machineStatus, setMachineStatus] = useState("Disconnected");
  const [quantity, setQuantity] = useState(1);
  const [recipeMode, setRecipeMode] = useState("uniform");
  const [uniformSize, setUniformSize] = useState("MEDIUM");
  const [mixedSizes, setMixedSizes] = useState(["SMALL", "MEDIUM", "LARGE"]);
  const [activeRecipe, setActiveRecipe] = useState(["MEDIUM"]);
  const [totalDosas, setTotalDosas] = useState(1);
  const [currentDosa, setCurrentDosa] = useState(0);
  const [completedDosas, setCompletedDosas] = useState(0);
  const [progress, setProgress] = useState(0);
  const [activeStage, setActiveStage] = useState("");
  // Capture receipt time even while the lazy CAD page is unmounted.
  const [motionStart, setMotionStart] = useState(0);
  const [operationPending, setOperationPending] = useState(false);
  const [operationStarted, setOperationStarted] = useState(false);
  const [motionFrozen, setMotionFrozen] = useState(false);
  const [doseCenters, setDoseCenters] = useState([]);
  const [logEntries, setLogEntries] = useState([]);
  const [connectionError, setConnectionError] = useState("");
  const [errorMessage, setErrorMessage] = useState("");
  const [notice, setNotice] = useState("");
  const [activeNav, setActiveNav] = useState("Welcome");
  const [timings, setTimings] = useState({});
  const [operationStartedAt, setOperationStartedAt] = useState(null);
  const [operationEndedAt, setOperationEndedAt] = useState(null);
  const [recoveryRequired, setRecoveryRequired] = useState(false);
  const [positionAtCenter, setPositionAtCenter] = useState(false);
  const [savedCenterAvailable, setSavedCenterAvailable] = useState(false);
  const [runtimeOffsetsAvailable, setRuntimeOffsetsAvailable] = useState(false);
  const [timingEstimate, setTimingEstimate] = useState(null);
  const serviceRef = useRef(null);
  const commandInFlightRef = useRef(false);
  const lastControllerMessageRef = useRef("");
  const lastBatchTimingRef = useRef(null);
  const operationKindRef = useRef(null);
  const controllerPingTimerRef = useRef(null);
  const stateRef = useRef({});

  const recipeSizes = firmwareProfile === "xyz"
    ? Array.from({ length: quantity }, () => uniformSize === "MEDIUM" ? "SMALL" : uniformSize)
    : recipeMode === "uniform"
    ? Array.from({ length: quantity }, () => uniformSize)
    : mixedSizes.slice(0, quantity);

  stateRef.current = {
    connected,
    controllerVerified,
    firmwareProfile,
    mode,
    calibration,
    machineStatus,
    activeStage,
    operationPending,
    quantity,
    currentDosa,
    totalDosas,
    completedDosas,
    recipeSizes,
    recipeMode,
    recoveryRequired,
    operationStartedAt,
    operationStarted,
    motionFrozen,
    doseCenters,
    activeNav,
    runtimeOffsetsAvailable,
    savedCenterAvailable,
  };

  const addLog = useCallback((message, kind = "info") => {
    setLogEntries((previous) => [
      ...previous.slice(-99),
      { id: `${Date.now()}-${Math.random()}`, time: timeNow(), message, kind },
    ]);
  }, []);

  const onServiceEvent = useCallback((event) => {
    if (event.message) {
      if (event.type === "message") lastControllerMessageRef.current = event.message;
      addLog(
        event.message,
        event.severity
          ?? (event.type === "error" ? "error" : event.type === "message" ? "incoming" : event.type === "sent" ? "outgoing" : "info"),
      );
      if (event.type === "error") setErrorMessage(event.message);
      if (event.type === "message" && event.severity === "error") setErrorMessage(event.message);
    }
    switch (event.type) {
      case "connected":
        if (!stateRef.current.operationPending && !stateRef.current.recoveryRequired) {
          setMotionFrozen(false);
        }
        stateRef.current = { ...stateRef.current, connected: true, controllerVerified: stateRef.current.mode === "mock" };
        setConnected(true);
        setConnectionError("");
        if (stateRef.current.mode === "mock") {
          setControllerVerified(true);
          setMachineStatus("Ready");
          addLog("Preview mode ready; no physical controller is connected.");
        } else {
          setControllerVerified(false);
          setMachineStatus("Checking controller");
          addLog("USB serial open; sending PING and waiting for PONG.");
          void serviceRef.current?.sendPing?.().catch((error) => {
            setConnectionError(error.message);
            setMachineStatus("Unknown");
            setErrorMessage(error.message);
          });
          window.clearTimeout(controllerPingTimerRef.current);
          controllerPingTimerRef.current = window.setTimeout(() => {
            if (stateRef.current.connected && !stateRef.current.controllerVerified) {
              setMachineStatus("Unknown");
              setErrorMessage("No PONG received from the MAX32690. The port is open, but controller communication is unverified.");
            }
          }, 3000);
        }
        break;
      case "disconnected":
        {
        setFirmwareProfile(null);
        setSavedCenterAvailable(false);
        setMotionFrozen(true);
        const interrupted = stateRef.current.operationPending
          || ["Making Dosa", "Calibrating", "Homing", "Awaiting controller"].includes(stateRef.current.machineStatus);
        stateRef.current = {
          ...stateRef.current,
          connected: false,
          controllerVerified: false,
          runtimeOffsetsAvailable: false,
          machineStatus: interrupted ? "Unknown" : "Disconnected",
          operationPending: interrupted,
          recoveryRequired: stateRef.current.recoveryRequired || interrupted,
        };
        setConnected(false);
        setControllerVerified(false);
        setRuntimeOffsetsAvailable(false);
        window.clearTimeout(controllerPingTimerRef.current);
        setMachineStatus(interrupted ? "Unknown" : "Disconnected");
        setAxisStatus(initialAxes);
        setOperationPending(interrupted);
        setRecoveryRequired(stateRef.current.recoveryRequired || interrupted);
        setPositionAtCenter(false);
        if (interrupted) {
          setActiveStage("Connection lost during operation · verify controller before retry");
          setErrorMessage("Serial disconnected during an uncertain machine state. Reconnect, query HSTAT/STATUS, and restore HOME before another batch.");
        } else {
          setErrorMessage("");
        }
        break;
        }
      case "pong":
        window.clearTimeout(controllerPingTimerRef.current);
        {
        const checkingStatus = stateRef.current.mode === "serial" && !stateRef.current.recoveryRequired;
        const nextStatus = stateRef.current.recoveryRequired
          ? "Recovery required"
          : checkingStatus ? "Checking calibration" : stateRef.current.calibration === "valid" ? "Ready" : "Calibration required";
        stateRef.current = {
          ...stateRef.current,
          controllerVerified: true,
          machineStatus: nextStatus,
          calibration: checkingStatus ? "checking" : stateRef.current.calibration,
          runtimeOffsetsAvailable: false,
        };
        setControllerVerified(true);
        setMachineStatus(nextStatus);
        if (checkingStatus) {
          setCalibration("checking");
          setRuntimeOffsetsAvailable(false);
        }
        if (stateRef.current.recoveryRequired) {
          setMachineStatus("Recovery required");
          void (async () => {
            await serviceRef.current.sendHstat();
            if (stateRef.current.mode === "mock") await serviceRef.current.sendCommand("STATUS");
          })().catch((error) => {
            setErrorMessage(`Controller recovery check failed: ${error.message}`);
          });
        } else if (stateRef.current.mode === "serial") {
          setMachineStatus("Checking calibration");
          void serviceRef.current?.sendHstat?.().catch((error) => setErrorMessage(error.message));
        }
        break;
        }
      case "controller-reset":
        {
        setFirmwareProfile(null);
        setSavedCenterAvailable(false);
        const interrupted = stateRef.current.operationPending;
        if (interrupted) setMotionFrozen(true);
        const shouldReping = stateRef.current.controllerVerified || interrupted;
        stateRef.current = {
          ...stateRef.current,
          controllerVerified: false,
          machineStatus: interrupted ? "Unknown" : "Checking controller",
          recoveryRequired: stateRef.current.recoveryRequired || interrupted,
          calibration: "checking",
          runtimeOffsetsAvailable: false,
        };
        setControllerVerified(false);
        setCalibration("checking");
        setRuntimeOffsetsAvailable(false);
        setMachineStatus(interrupted ? "Unknown" : "Checking controller");
        setRecoveryRequired(stateRef.current.recoveryRequired);
        setAxisStatus(initialAxes);
        if (interrupted) {
          setOperationPending(true);
          setMotionFrozen(true);
          setActiveStage("Controller reset during operation · verify before retry");
          setErrorMessage("Controller reset during an operation. Verify HSTAT/STATUS and restore HOME before another batch.");
        }
        if (shouldReping) {
          void serviceRef.current?.sendPing?.().catch((error) => setErrorMessage(error.message));
          window.clearTimeout(controllerPingTimerRef.current);
          controllerPingTimerRef.current = window.setTimeout(() => {
            if (!stateRef.current.controllerVerified) {
              setMachineStatus("Unknown");
              setErrorMessage("Controller reset detected; no PONG received.");
            }
          }, 3000);
        }
        break;
        }
      case "controller-calibration":
        {
        const supported = stateRef.current.mode === "mock" || Boolean(stateRef.current.firmwareProfile);
        setSavedCenterAvailable(supported && event.available);
        const flashAndRuntimeValid = supported && event.available && stateRef.current.runtimeOffsetsAvailable;
        stateRef.current = {
          ...stateRef.current,
          calibration: flashAndRuntimeValid ? "valid" : "not-calibrated",
        };
        setCalibration(flashAndRuntimeValid ? "valid" : "not-calibrated");
        setCalibrationInfo(!supported ? "Firmware command format could not be identified. Refresh HSTAT."
          : stateRef.current.mode === "mock"
          ? flashAndRuntimeValid
            ? "Preview calibration is simulated; no physical controller or flash offsets are verified."
            : "No preview calibration yet. Teach a simulated centre to explore the workflow."
          : event.available
            ? flashAndRuntimeValid
              ? `Verified flash calibration · X ${event.offsets.X}, Y ${event.offsets.Y}, Z ${event.offsets.Z} pulses. Each cooking batch homes XYZ before production.`
              : "Saved offsets are available. Restore the saved centre with HOME."
            : `Stored centre unavailable (${event.status}). Use CENTER only after safely positioning the machine.`);
        if (stateRef.current.controllerVerified && !stateRef.current.operationPending) {
          const nextStatus = stateRef.current.recoveryRequired
            ? "Recovery required"
            : flashAndRuntimeValid ? "Ready" : "Calibration required";
          stateRef.current = { ...stateRef.current, machineStatus: nextStatus };
          setMachineStatus(nextStatus);
        }
        break;
        }
      case "position-status":
        setPositionAtCenter(event.atCenter);
        break;
      case "home-configuration":
        if (stateRef.current.mode === "serial") {
          if (event.profile !== stateRef.current.firmwareProfile) {
            setFirmwareProfile(event.profile);
            if (event.profile === "xyz") {
              setRecipeMode("uniform");
              setActiveRecipe(["SMALL"]);
              setUniformSize(size => size === "MEDIUM" ? "SMALL" : size);
            }
          }
          stateRef.current = { ...stateRef.current, firmwareProfile: event.profile };
        }
        stateRef.current = { ...stateRef.current, runtimeOffsetsAvailable: event.offsetAvailable };
        setRuntimeOffsetsAvailable(event.offsetAvailable);
        if (!event.offsetAvailable) {
          stateRef.current = { ...stateRef.current, calibration: "not-calibrated" };
          setCalibration("not-calibrated");
          setCalibrationInfo("Runtime offsets are unavailable. Checking the saved centre in flash.");
        } else if (stateRef.current.calibration === "checking") {
          setCalibrationInfo("Runtime offsets are available; waiting for flash calibration verification.");
        }
        break;
      case "error":
        stateRef.current = { ...stateRef.current, machineStatus: "Unknown", recoveryRequired: true };
        setConnectionError(event.message);
        setMachineStatus("Unknown");
        setRecoveryRequired(true);
        setErrorMessage(event.message);
        break;
      case "center-requested":
        operationKindRef.current = "center";
        stateRef.current = { ...stateRef.current, machineStatus: "Awaiting controller", operationPending: true, runtimeOffsetsAvailable: false };
        setOperationPending(true);
        setRuntimeOffsetsAvailable(false);
        setMachineStatus("Awaiting controller");
        setActiveStage("Awaiting controller confirmation");
        break;
      case "home-requested":
        setMotionFrozen(false);
        operationKindRef.current = "home";
        stateRef.current = { ...stateRef.current, machineStatus: "Homing", operationPending: true };
        setOperationPending(true);
        setMachineStatus("Homing");
        setActiveStage("Awaiting home confirmation");
        break;
      case "calibration-start":
        if (!stateRef.current.connected) break;
        setMotionFrozen(false);
        operationKindRef.current = "center";
        stateRef.current = {
          ...stateRef.current,
          machineStatus: "Calibrating",
          calibration: "calibrating",
          operationPending: true,
          runtimeOffsetsAvailable: false,
        };
        setOperationPending(true);
        setRuntimeOffsetsAvailable(false);
        setOperationStarted(false);
        setCalibration("calibrating");
        setMachineStatus("Calibrating");
        setAxisStatus({ X: "Moving", Y: "Moving", Z: "Moving" });
        setActiveStage("XYZ homing");
        setCurrentDosa(0);
        setCompletedDosas(0);
        setProgress(null);
        setErrorMessage("");
        break;
      case "calibration-requested":
        stateRef.current = {
          ...stateRef.current,
          machineStatus: "Awaiting controller",
          calibration: "not-calibrated",
          operationPending: true,
        };
        setOperationPending(true);
        setOperationStarted(false);
        setCalibration("not-calibrated");
        setMachineStatus("Awaiting controller");
        setActiveStage("Awaiting controller confirmation");
        setProgress(null);
        setErrorMessage("");
        break;
      case "calibration-progress":
        addLog(`${event.axis} axis calibration in progress`);
        break;
      case "homing-start":
        setAxisStatus({ X: "Moving", Y: "Moving", Z: "Moving" });
        setActiveStage("XYZ homing");
        break;
      case "axis-state":
        if (Array.isArray(event.axes)) {
          setAxisStatus((previous) => {
            const next = { ...previous };
            for (const axis of event.axes) {
              if (["X", "Y", "Z"].includes(axis)) next[axis] = event.status;
            }
            return next;
          });
        } else if (["X", "Y", "Z"].includes(event.axis)) {
          setAxisStatus((previous) => ({ ...previous, [event.axis]: event.status }));
        }
        break;
      case "references-confirmed":
        setAxisStatus({ X: "Reference Confirmed", Y: "Reference Confirmed", Z: "Reference Confirmed" });
        setActiveStage("Returning to saved centre");
        break;
      case "center-return-start":
        setAxisStatus({ X: "Moving", Y: "Moving", Z: "Moving" });
        setActiveStage("Returning to saved centre");
        break;
      case "center-saved":
        setCalibrationInfo("Controller confirmed that XYZ centre offsets were saved to flash.");
        break;
      case "home-complete":
        setAxisStatus({ X: "At Centre", Y: "At Centre", Z: "At Centre" });
        setPositionAtCenter(true);
        stateRef.current = { ...stateRef.current, runtimeOffsetsAvailable: true };
        setRuntimeOffsetsAvailable(true);
        if (operationKindRef.current === "home") {
          operationKindRef.current = null;
          stateRef.current = {
            ...stateRef.current,
            machineStatus: "Ready",
            operationPending: false,
            recoveryRequired: false,
          };
          setOperationPending(false);
          setRecoveryRequired(false);
          setMachineStatus("Ready");
          setCalibration("valid");
          setCalibrationInfo("Controller confirmed HOME at the saved centre.");
          setActiveStage("Saved centre restored");
        } else if (operationKindRef.current === "cook" || operationKindRef.current === "spiral") {
          setActiveStage("Returning to saved centre");
        }
        break;
      case "calibration-complete":
        setSavedCenterAvailable(true);
        stateRef.current = {
          ...stateRef.current,
          machineStatus: "Ready",
          calibration: "valid",
          operationPending: false,
          recoveryRequired: false,
          runtimeOffsetsAvailable: true,
        };
        operationKindRef.current = null;
        setOperationPending(false);
        setCalibration("valid");
        setRuntimeOffsetsAvailable(true);
        setMachineStatus("Ready");
        setCalibrationInfo(stateRef.current.mode === "mock"
          ? "Preview centre simulated in memory only; no physical controller or flash write occurred."
          : "XYZ centre taught and permanently saved to controller flash.");
        setAxisStatus({ X: "At Centre", Y: "At Centre", Z: "At Centre" });
        setActiveStage("");
        setMotionFrozen(true);
        setDoseCenters([]);
        setRecoveryRequired(false);
        setCurrentDosa(0);
        setCompletedDosas(0);
        setProgress(0);
        setErrorMessage("");
        break;
      case "machine-status":
        if (["Ready", "Calibrating", "Making Dosa", "Stopped", "Error", "Awaiting controller"].includes(event.status)) {
          if (event.status === "Ready" && stateRef.current.recoveryRequired) {
            stateRef.current = { ...stateRef.current, machineStatus: "Recovery required", operationPending: false };
            setOperationPending(false);
            setMachineStatus("Recovery required");
            setActiveStage("Restore saved centre with HOME before cooking");
          } else {
            stateRef.current = { ...stateRef.current, machineStatus: event.status };
            setMachineStatus(event.status);
            if (event.status === "Ready") setErrorMessage("");
          }
        }
        break;
      case "calibration-failed":
        stateRef.current = {
          ...stateRef.current,
          machineStatus: "Error",
          calibration: "not-calibrated",
          operationPending: false,
          recoveryRequired: true,
          runtimeOffsetsAvailable: false,
        };
        operationKindRef.current = null;
        setCalibration("not-calibrated");
        setRuntimeOffsetsAvailable(false);
        setRecoveryRequired(true);
        setMachineStatus("Error");
        setAxisStatus(initialAxes);
        setActiveStage("Calibration failed · verify machine position before retry");
        setOperationPending(false);
        setOperationStarted(false);
        setErrorMessage(lastControllerMessageRef.current || "Controller reported a calibration failure.");
        break;
      case "controller-error":
        {
        setMotionFrozen(true);
        const interrupted = stateRef.current.operationPending;
        if (event.ended) {
          operationKindRef.current = null;
          setOperationPending(false);
          setOperationStarted(false);
          setPositionAtCenter(false);
        }
        stateRef.current = {
          ...stateRef.current,
          machineStatus: "Error",
          operationPending: interrupted && !event.ended,
          recoveryRequired: interrupted || stateRef.current.recoveryRequired,
          calibration: operationKindRef.current === "center" ? "not-calibrated" : stateRef.current.calibration,
          runtimeOffsetsAvailable: operationKindRef.current === "center" ? false : stateRef.current.runtimeOffsetsAvailable,
        };
        if (operationKindRef.current === "center") {
          setCalibration("not-calibrated");
          setRuntimeOffsetsAvailable(false);
        }
        setMachineStatus("Error");
        if (interrupted) {
          setRecoveryRequired(true);
          setActiveStage("Fault · verify machine state before retry");
        }
        setErrorMessage(lastControllerMessageRef.current || "Controller reported an error.");
        break;
        }
      case "command-rejected":
        if (event.safeToRetry && !stateRef.current.operationStarted) {
          const calibrationMissing = /OFFSETS NOT CALIBRATED|OFFSETS REQUIRED/i.test(event.message || "");
          operationKindRef.current = null;
          stateRef.current = {
            ...stateRef.current,
            calibration: calibrationMissing ? "not-calibrated" : stateRef.current.calibration,
            machineStatus: calibrationMissing ? "Calibration required" : stateRef.current.calibration === "valid" ? "Ready" : "Calibration required",
            operationPending: false,
          };
          setOperationPending(false);
          if (calibrationMissing) setCalibration("not-calibrated");
          setMachineStatus(stateRef.current.machineStatus);
          setActiveStage("Command rejected · no motion");
        }
        setErrorMessage(event.message || "Controller rejected the command.");
        break;
      case "operation-stage": {
        if (stateRef.current.firmwareProfile === "xyz" && event.stage === "Returning to Start Position"
          && stateRef.current.activeStage === event.stage && stateRef.current.currentDosa === stateRef.current.totalDosas) {
          setCompletedDosas(stateRef.current.totalDosas);
        }
        stateRef.current = { ...stateRef.current, activeStage: event.stage };
        setMotionStart(performance.now());
        if (stateRef.current.operationStartedAt == null) {
          const startedAt = Date.now();
          stateRef.current = { ...stateRef.current, operationStartedAt: startedAt };
          setOperationStartedAt(startedAt);
          setOperationEndedAt(null);
        }
        setOperationStarted(true);
        setActiveStage(event.stage);
        if (operationKindRef.current === "center") {
          setMachineStatus("Calibrating");
        } else if (operationKindRef.current === "cook" || operationKindRef.current === "spiral") {
          setMachineStatus(event.stage === "XYZ homing" ? "Homing" : "Making Dosa");
        }
        if (event.dispenseMs) setTimings((previous) => ({ ...previous, DISPENSE_CURRENT: event.dispenseMs }));
        {
          const nextProgress = progressForStage(
            stateRef.current.currentDosa,
            stateRef.current.totalDosas,
            event.stage,
          );
          if (nextProgress !== null) setProgress(nextProgress);
        }
        break;
      }
      case "operation-queued":
        setActiveStage("Safety countdown");
        break;
      case "operation-start": {
        setMotionFrozen(false);
        const totalDosas = event.quantity ?? stateRef.current.totalDosas ?? recipeSizes.length;
        operationKindRef.current = "cook";
        stateRef.current = {
          ...stateRef.current,
          machineStatus: "Making Dosa",
          operationPending: true,
          currentDosa: 0,
          totalDosas,
          completedDosas: 0,
        };
        setOperationPending(true);
        setOperationStarted(true);
        setMachineStatus("Making Dosa");
        setTotalDosas(totalDosas);
        setCurrentDosa(0);
        setCompletedDosas(0);
        setProgress(0);
        setActiveStage("Preparing cycle");
        setErrorMessage("");
        break;
      }
      case "operation-requested": {
        setMotionFrozen(false);
        setDoseCenters([]);
        const totalDosas = event.quantity ?? stateRef.current.quantity;
        const orderSizes = event.sizes ?? recipeSizes;
        operationKindRef.current = "cook";
        stateRef.current = {
          ...stateRef.current,
          machineStatus: "Awaiting controller",
          operationPending: true,
          currentDosa: 0,
          totalDosas,
          completedDosas: 0,
          recipeSizes: orderSizes,
        };
        setOperationPending(true);
        setOperationStarted(false);
        setMachineStatus("Awaiting controller");
        setActiveStage("Awaiting controller confirmation");
        setActiveRecipe(orderSizes);
        setTotalDosas(totalDosas);
        setCurrentDosa(0);
        setCompletedDosas(0);
        setProgress(null);
        setOperationStartedAt(null);
        setOperationEndedAt(null);
        setErrorMessage("");
        lastBatchTimingRef.current = null;
        break;
      }
      case "recipe-confirmed":
        if (event.sizes) setActiveRecipe(event.sizes);
        break;
      case "dose-center":
        setDoseCenters((previous) => {
          const next = previous.filter((center) => center.index !== event.index);
          next.push({ index: event.index, xMm: event.xMm, yMm: event.yMm });
          return next.sort((left, right) => left.index - right.index);
        });
        break;
      case "operation-dose-start": {
        setMotionStart(performance.now());
        const totalDosas = event.totalDosas ?? stateRef.current.totalDosas ?? stateRef.current.quantity;
        stateRef.current = {
          ...stateRef.current,
          machineStatus: "Making Dosa",
          operationPending: true,
          currentDosa: event.currentDosa,
          totalDosas,
        };
        setOperationPending(true);
        setOperationStarted(true);
        setMachineStatus("Making Dosa");
        setCurrentDosa(event.currentDosa);
        if (stateRef.current.firmwareProfile === "xyz") setCompletedDosas(event.currentDosa - 1);
        setTotalDosas(totalDosas);
        setActiveStage(event.stage);
        setProgress(progressForStage(event.currentDosa, totalDosas, event.stage));
        if (stateRef.current.operationStartedAt == null) {
          const startedAt = Date.now();
          stateRef.current = { ...stateRef.current, operationStartedAt: startedAt };
          setOperationStartedAt(startedAt);
        }
        setErrorMessage("");
        break;
      }
      case "operation-dose-complete": {
        setMotionStart(performance.now());
        const totalDosas = event.totalDosas ?? stateRef.current.totalDosas ?? stateRef.current.quantity;
        const stage = event.stage
          ?? (event.completedDosa < totalDosas
            ? `Moving to Dosa ${event.completedDosa + 1}`
            : "Returning to Start Position");
        stateRef.current = {
          ...stateRef.current,
          currentDosa: event.completedDosa,
          totalDosas,
          completedDosas: Math.max(stateRef.current.completedDosas, event.completedDosa),
        };
        setCompletedDosas((previous) => Math.max(previous, event.completedDosa));
        setCurrentDosa(event.completedDosa);
        setTotalDosas(totalDosas);
        setActiveStage(stage);
        setProgress(progressForCompletedDosas(event.completedDosa, totalDosas));
        break;
      }
      case "dose-details":
        setActiveRecipe((previous) => {
          const next = [...previous];
          next[event.index - 1] = event.size;
          return next;
        });
        break;
      case "timing-report":
        setTimings((previous) => ({ ...previous, [event.name]: event.milliseconds }));
        if (event.name === "BATCH_INCLUDING_HOME") {
          lastBatchTimingRef.current = event.milliseconds;
        }
        break;
      case "operation-complete": {
        setMotionFrozen(false);
        const total = event.totalDosas ?? stateRef.current.totalDosas;
        const endedAt = Date.now();
        stateRef.current = {
          ...stateRef.current,
          machineStatus: "Ready",
          operationPending: false,
          currentDosa: total,
          totalDosas: total,
          completedDosas: total,
          recoveryRequired: false,
          runtimeOffsetsAvailable: true,
        };
        operationKindRef.current = null;
        setOperationPending(false);
        setOperationStarted(true);
        setMachineStatus("Ready");
        setActiveStage("Completed");
        setCurrentDosa(total);
        setTotalDosas(total);
        setCompletedDosas(total);
        setProgress(100);
        setOperationEndedAt(endedAt);
        setRecoveryRequired(false);
        if (lastBatchTimingRef.current && stateRef.current.mode === "serial") {
          const recipeKey = stateRef.current.recipeSizes.join("-");
          try {
            const existing = JSON.parse(localStorage.getItem("dosa-one-cycle-history") || "{}");
            const next = { ...existing, [recipeKey]: [...(existing[recipeKey] || []).slice(-9), lastBatchTimingRef.current] };
            localStorage.setItem("dosa-one-cycle-history", JSON.stringify(next));
            const values = next[recipeKey];
            setTimingEstimate(Math.round(values.reduce((sum, value) => sum + value, 0) / values.length));
          } catch (error) {
            addLog(`Unable to save timing history: ${error.message}`, "warning");
          }
        }
        break;
      }
      case "spiral-complete":
        operationKindRef.current = null;
        stateRef.current = { ...stateRef.current, machineStatus: "Ready", operationPending: false };
        setOperationPending(false);
        setMachineStatus("Ready");
        setActiveStage("Dry spiral test completed");
        break;
      case "stop-requested":
        setMotionFrozen(true);
        operationKindRef.current = "stop";
        stateRef.current = {
          ...stateRef.current,
          operationPending: true,
          machineStatus: "Awaiting controller",
        };
        setOperationPending(true);
        if (stateRef.current.mode === "mock") {
          stateRef.current = {
            ...stateRef.current,
            operationPending: false,
            machineStatus: "Stopped",
          };
          setOperationPending(false);
          setOperationStarted(false);
          setMachineStatus("Stopped");
          setActiveStage("Stopped");
          setAxisStatus(initialAxes);
          setRecoveryRequired(true);
          setNotice("STOP shown in simulation only. No emergency stop was sent to hardware.");
        } else {
          stateRef.current = {
            ...stateRef.current,
            machineStatus: "Awaiting controller",
          };
          setMachineStatus("Awaiting controller");
          setActiveStage("Awaiting stop confirmation");
          setNotice("STOP transmitted. The machine is not confirmed stopped until firmware responds.");
        }
        break;
      case "stop-confirmed":
        {
        const stoppedDuringCalibration = operationKindRef.current === "center" || stateRef.current.calibration === "calibrating";
        stateRef.current = {
          ...stateRef.current,
          operationPending: false,
          machineStatus: "Stopped",
          recoveryRequired: event.positionUnknown,
          calibration: stoppedDuringCalibration ? "not-calibrated" : stateRef.current.calibration,
          runtimeOffsetsAvailable: stoppedDuringCalibration ? false : stateRef.current.runtimeOffsetsAvailable,
        };
        operationKindRef.current = null;
        setOperationPending(false);
        setOperationStarted(false);
        if (stoppedDuringCalibration) {
          setCalibration("not-calibrated");
          setRuntimeOffsetsAvailable(false);
        }
        setMachineStatus("Stopped");
        setActiveStage("Stopped");
        setErrorMessage("");
        setRecoveryRequired(event.positionUnknown);
        if (event.positionUnknown) {
          setAxisStatus(initialAxes);
          setPositionAtCenter(false);
          setNotice("Controller confirmed STOP. Position is unknown; restore the saved centre with HOME before cooking.");
        } else {
          setNotice("Controller confirmed the machine is idle.");
        }
        break;
        }
      case "controller-warning":
        setNotice(event.message);
        break;
      case "sent":
      case "message":
        break;
      default:
        break;
    }
  }, [addLog]);

  const replaceService = useCallback(async (nextMode) => {
    if (nextMode === mode || stateRef.current.operationPending || stateRef.current.recoveryRequired) return;
    const previous = serviceRef.current;
    if (previous) {
      previous.onEvent = () => {};
      if (typeof previous.disconnectSerial === "function") await previous.disconnectSerial();
      else await previous.disconnect();
    }
    serviceRef.current = nextMode === "mock"
      ? new MockService(onServiceEvent)
      : getSerialService(onServiceEvent);
    setConnected(false);
    setControllerVerified(false);
    setCalibration("not-calibrated");
    setCalibrationInfo("");
    setRuntimeOffsetsAvailable(false);
    setAxisStatus(initialAxes);
    setMachineStatus("Disconnected");
    setOperationPending(false);
    setOperationStarted(false);
    setActiveStage("");
    setTotalDosas(quantity);
    setCurrentDosa(0);
    setCompletedDosas(0);
    setProgress(0);
    setRecoveryRequired(false);
    setPositionAtCenter(false);
    setOperationStartedAt(null);
    setOperationEndedAt(null);
    setConnectionError("");
    setErrorMessage("");
    setLogEntries([]);
    stateRef.current = {
      ...stateRef.current,
      mode: nextMode,
      connected: false,
      controllerVerified: false,
      calibration: "not-calibrated",
      runtimeOffsetsAvailable: false,
      machineStatus: "Disconnected",
      operationPending: false,
      currentDosa: 0,
      totalDosas: quantity,
      completedDosas: 0,
    };
    setFirmwareProfile(null);
    setSavedCenterAvailable(false);
    setMode(nextMode);
    setNotice("");
    if (nextMode === "mock") {
      void serviceRef.current.connect().catch((error) => {
        setConnectionError(error.message);
        addLog(`Simulation connection error: ${error.message}`, "error");
      });
    } else {
      addLog("Hardware mode selected. Connect the MAX32690 over USB serial.");
    }
  }, [addLog, mode, onServiceEvent, quantity]);

  useEffect(() => {
    const service = new MockService(onServiceEvent);
    serviceRef.current = service;
    service.connect().catch((error) => {
      setConnectionError(error.message);
      addLog(`Simulation connection error: ${error.message}`, "error");
    });
    return () => {
      const activeService = serviceRef.current;
      if (!activeService) return;
      activeService.onEvent = () => {};
      if (typeof activeService.disconnectSerial === "function") void activeService.disconnectSerial();
      else void activeService.disconnect();
    };
  }, [addLog, onServiceEvent]);

  useEffect(() => () => window.clearTimeout(controllerPingTimerRef.current), []);

  const handleConnection = async () => {
    setConnectionError("");
    try {
      if (connected && operationPending && mode === "serial") {
        const proceed = window.confirm(
          "Disconnecting will not stop motors. Send STOP first or use the physical emergency stop. Disconnect anyway?",
        );
        if (!proceed) return;
      }
      if (connected) {
        await serviceRef.current?.disconnectSerial?.();
        if (mode === "mock") await serviceRef.current?.disconnect();
      }
      else if (mode === "mock") await serviceRef.current?.connect();
      else await serviceRef.current?.connectSerial();
    } catch (error) {
      setConnectionError(error.message);
      addLog(`Connection failed: ${error.message}`, "error");
    }
  };

  const runCommand = async (command) => {
    try {
      await command();
      return true;
    } catch (error) {
      setNotice(error.message);
      addLog(`Command failed: ${error.message}`, "error");
      return false;
    }
  };

  const startDosa = () => {
    if (commandInFlightRef.current
      || !stateRef.current.connected
      || (mode === "serial" && !stateRef.current.controllerVerified)
      || stateRef.current.calibration !== "valid"
      || stateRef.current.operationPending
      || stateRef.current.machineStatus !== "Ready"
      || stateRef.current.recoveryRequired
      || !recipeSizes.length) return;
    const sizesLabel = recipeSizes.map((size) => size.toLowerCase()).join(", ");
    let command;
    try {
      command = buildDosaCommand(recipeSizes, recipeMode, mode === "mock" ? "dashboard" : firmwareProfile);
    } catch (error) {
      setErrorMessage(error.message);
      return;
    }
    const confirmed = window.confirm(mode === "serial"
      ? `Start ${recipeSizes.length} ${recipeSizes.length === 1 ? "dosa" : "dosas"} (${sizesLabel})? The controller will receive ${command}.`
      : `Start ${recipeSizes.length} ${recipeSizes.length === 1 ? "dosa" : "dosas"} (${sizesLabel}) in preview mode? No physical hardware is connected.`);
    if (!confirmed) return;
    commandInFlightRef.current = true;
    setMotionFrozen(false);
    operationKindRef.current = "cook";
    stateRef.current = { ...stateRef.current, operationPending: true, machineStatus: "Awaiting controller" };
    setOperationPending(true);
    setMachineStatus("Awaiting controller");
    setActiveStage("Sending cooking request");
    setActiveRecipe(recipeSizes);
    setTotalDosas(recipeSizes.length);
    setCompletedDosas(0);
    setCurrentDosa(0);
    setProgress(null);
    setOperationStartedAt(null);
    setOperationEndedAt(null);
    void (async () => {
      const sent = await runCommand(() => serviceRef.current.sendDosa(recipeSizes, recipeMode));
      if (!sent) {
        if (operationKindRef.current !== "stop") {
          stateRef.current = { ...stateRef.current, operationPending: true, machineStatus: "Unknown", recoveryRequired: true };
          setOperationPending(true);
          setMachineStatus("Unknown");
          setRecoveryRequired(true);
          setActiveStage("Command write failed · controller state uncertain");
          setErrorMessage("The DOSA command could not be confirmed as written. Check controller status and restore the saved centre before retrying.");
        }
      }
      commandInFlightRef.current = false;
    })();
  };

  const teachCenter = () => {
    if (commandInFlightRef.current || !stateRef.current.connected
      || (mode === "serial" && (!stateRef.current.controllerVerified || !stateRef.current.firmwareProfile))
      || stateRef.current.operationPending) return;
    const confirmed = window.confirm(
      `Teach a new centre from the robot’s current position? The controller will receive ${firmwareProfile === "xyz" ? "CENTER followed by PY" : "CENTER"} and move all three axes to measure the offsets.`,
    );
    if (!confirmed) return;
    commandInFlightRef.current = true;
    operationKindRef.current = "center";
    void runCommand(() => serviceRef.current.sendCenter())
      .then((sent) => {
        if (!sent && operationKindRef.current !== "stop") {
          stateRef.current = { ...stateRef.current, operationPending: true, machineStatus: "Unknown", recoveryRequired: true };
          setOperationPending(true);
          setMachineStatus("Unknown");
          setRecoveryRequired(true);
          setActiveStage("CENTER write failed · controller state uncertain");
          setErrorMessage("CENTER could not be confirmed as written. Verify the controller and machine position before retrying.");
        }
      })
      .finally(() => { commandInFlightRef.current = false; });
  };

  const restoreCenter = () => {
    if (commandInFlightRef.current || !stateRef.current.connected
      || (mode === "serial" && !stateRef.current.controllerVerified)
      || !(stateRef.current.calibration === "valid" || (stateRef.current.firmwareProfile === "xyz" && stateRef.current.savedCenterAvailable))
      || stateRef.current.operationPending) return;
    commandInFlightRef.current = true;
    operationKindRef.current = "home";
    stateRef.current = { ...stateRef.current, operationPending: true, machineStatus: "Homing" };
    setOperationPending(true);
    setMachineStatus("Homing");
    setActiveStage("Requesting saved-centre restore");
    void runCommand(() => serviceRef.current.sendHome())
      .then((sent) => {
        if (!sent && operationKindRef.current !== "stop") {
          stateRef.current = { ...stateRef.current, operationPending: true, machineStatus: "Unknown", recoveryRequired: true };
          setOperationPending(true);
          setMachineStatus("Unknown");
          setRecoveryRequired(true);
          setActiveStage("HOME write failed · controller state uncertain");
          setErrorMessage("HOME could not be confirmed as written. Query controller status before retrying motion.");
        }
      })
      .finally(() => { commandInFlightRef.current = false; });
  };

  const stopMachine = () => {
    if (!connected) {
      setNotice(mode === "mock"
        ? "Simulation is disconnected; no STOP action occurred."
        : "Controller is disconnected. STOP was not sent; use the machine's physical emergency stop.");
      return;
    }
    setMotionFrozen(true);
    operationKindRef.current = "stop";
    stateRef.current = { ...stateRef.current, operationPending: true, machineStatus: "Awaiting controller" };
    setOperationPending(true);
    setMachineStatus("Awaiting controller");
    setActiveStage("Stop requested · awaiting controller confirmation");
    setNotice("Stop requested. The machine is not confirmed stopped until firmware responds.");
    void runCommand(() => serviceRef.current.stop());
  };

  const sendDiagnosticsCommand = (command) => {
    if (command === "STOP") {
      stopMachine();
      return;
    }
    if (command === "CENTER") {
      teachCenter();
      return;
    }
    if (command === "HOME") {
      restoreCenter();
      return;
    }
    if (command === "PING" || command === "HSTAT") {
      if (!stateRef.current.connected || commandInFlightRef.current || stateRef.current.operationPending) return;
      void runCommand(() => command === "PING"
        ? serviceRef.current.sendPing()
        : serviceRef.current.sendHstat());
      return;
    }
    if (command === "SPIRAL" || command.startsWith("SPIRAL ")) {
      if (commandInFlightRef.current || !stateRef.current.connected
        || stateRef.current.calibration !== "valid" || stateRef.current.machineStatus !== "Ready"
        || stateRef.current.operationPending || stateRef.current.recoveryRequired) return;
      commandInFlightRef.current = true;
      operationKindRef.current = "spiral";
      const sizes = command === "SPIRAL" ? ["SMALL"] : command.split(" ").slice(command.startsWith("SPIRAL MIX ") ? 2 : 1);
      stateRef.current = { ...stateRef.current, operationPending: true, operationStarted: false,
        currentDosa: 1, completedDosas: 0, totalDosas: sizes.length, machineStatus: "Awaiting controller" };
      setMotionFrozen(false);
      setOperationStarted(false);
      setCurrentDosa(1);
      setCompletedDosas(0);
      setActiveRecipe(sizes);
      setTotalDosas(sizes.length);
      setDoseCenters([]);
      setProgress(null);
      setOperationStartedAt(null);
      setOperationEndedAt(null);
      setOperationPending(true);
      setMachineStatus("Awaiting controller");
      setActiveStage("Awaiting dry-test confirmation");
      void runCommand(() => serviceRef.current.sendCommand(command)).then((sent) => {
        if (!sent && operationKindRef.current !== "stop") {
          stateRef.current = { ...stateRef.current, operationPending: true, machineStatus: "Unknown", recoveryRequired: true };
          setOperationPending(true);
          setMachineStatus("Unknown");
          setRecoveryRequired(true);
          setActiveStage("SPIRAL write failed · controller state uncertain");
          setErrorMessage("The SPIRAL command could not be confirmed as written. Verify controller status before retrying.");
        }
      }).finally(() => { commandInFlightRef.current = false; });
    }
  };

  const serialSupported = typeof navigator !== "undefined"
    && "serial" in navigator
    && window.isSecureContext;
  const operationLocked = useMemo(() => (
    !connected || (mode === "serial" && !controllerVerified) || calibration !== "valid"
    || operationPending || recoveryRequired || machineStatus !== "Ready"
  ), [connected, controllerVerified, mode, calibration, operationPending, recoveryRequired, machineStatus]);

  const changeQuantity = (nextQuantity) => {
    if (![1, 2, 3].includes(nextQuantity) || stateRef.current.operationPending) return;
    setDoseCenters([]);
    setQuantity(nextQuantity);
    setTotalDosas(nextQuantity);
    stateRef.current = {
      ...stateRef.current,
      quantity: nextQuantity,
      totalDosas: nextQuantity,
    };
    if (!stateRef.current.operationPending) {
      stateRef.current = {
        ...stateRef.current,
        currentDosa: 0,
        completedDosas: 0,
      };
      setCurrentDosa(0);
      setCompletedDosas(0);
      setProgress(0);
      setActiveStage("");
      setOperationStarted(false);
    }
  };

  const navigate = (label) => {
    stateRef.current = { ...stateRef.current, activeNav: label };
    setActiveNav(label);
    window.scrollTo({ top: 0, behavior: "smooth" });
    if (label === "Readiness" && stateRef.current.connected && stateRef.current.controllerVerified) {
      void runCommand(() => serviceRef.current.sendHstat());
    }
  };

  const continueFromWelcome = () => {
    if (!stateRef.current.connected || (mode === "serial" && !stateRef.current.controllerVerified)) return;
    navigate("Readiness");
  };

  const toCustomization = () => {
    if (stateRef.current.calibration !== "valid" || stateRef.current.recoveryRequired) return;
    navigate("Customize");
  };

  const toReview = () => {
    try {
      if (recipeDispenseMs(recipeSizes, firmwareProfile) <= 0) throw new Error("Recipe duration is invalid.");
      navigate("Review");
    } catch (error) {
      setNotice(error.message);
    }
  };

  const goHome = () => {
    if (stateRef.current.operationPending) return;
    setDoseCenters([]);
    setOperationStarted(false);
    setOperationStartedAt(null);
    setOperationEndedAt(null);
    setActiveStage("");
    navigate("Welcome");
  };

  const prepareAnotherOrder = () => {
    if (stateRef.current.operationPending) return;
    setDoseCenters([]);
    setOperationStarted(false);
    setOperationStartedAt(null);
    setOperationEndedAt(null);
    setActiveStage("");
    navigate(calibration === "valid" && !recoveryRequired ? "Customize" : "Readiness");
  };

  const onPageModeChange = (nextMode) => {
    if (operationPending || recoveryRequired) {
      setNotice("Communication mode cannot change while the machine state is active or uncertain.");
      return;
    }
    void replaceService(nextMode);
  };

  const currentPageProps = {
    page: activeNav,
    mode,
    connected,
    controllerVerified,
    firmwareProfile,
    calibration,
    calibrationInfo,
    canRestore: calibration === "valid" || (firmwareProfile === "xyz" && savedCenterAvailable),
    axisStatus,
    machineStatus,
    operationPending,
    operationStarted,
    motionFrozen,
    doseCenters,
    operationStartedAt,
    operationEndedAt,
    currentDosa,
    totalDosas,
    completedDosas,
    progress,
    activeStage,
    motionStart,
    dryRun: operationKindRef.current === "spiral",
    sizes: activeNav === "Live Cooking" || activeNav === "Completion"
      || (activeNav === "Digital Twin" && (operationPending || operationEndedAt))
      ? activeRecipe
      : recipeSizes,
    recipeMode,
    quantity,
    uniformSize,
    mixedSizes,
    timings,
    timingEstimate,
    recoveryRequired,
    positionAtCenter,
    serialSupported,
    errorMessage: errorMessage || connectionError,
    logs: logEntries,
    onConnect: handleConnection,
    onModeChange: onPageModeChange,
    onContinue: activeNav === "Welcome" ? continueFromWelcome : toCustomization,
    onReadiness: () => navigate("Readiness"),
    onHstat: () => sendDiagnosticsCommand("HSTAT"),
    onHome: restoreCenter,
    onCenter: teachCenter,
    onRecipeMode: (nextMode) => {
      if (firmwareProfile === "xyz" && nextMode === "mixed") return;
      if (!stateRef.current.operationPending && ["uniform", "mixed"].includes(nextMode)) {
        setDoseCenters([]);
        setRecipeMode(nextMode);
      }
    },
    onQuantity: changeQuantity,
    onUniformSize: (size) => {
      if (!stateRef.current.operationPending) {
        setDoseCenters([]);
        setUniformSize(size);
      }
    },
    onMixedSize: (index, size) => {
      if (!stateRef.current.operationPending && index >= 0 && index < 3) {
        setDoseCenters([]);
        setMixedSizes((previous) => previous.map((entry, itemIndex) => itemIndex === index ? size : entry));
      }
    },
    onReview: toReview,
    onBack: () => navigate("Customize"),
    onStart: startDosa,
    onStop: stopMachine,
    onAnother: prepareAnotherOrder,
    onHomePage: goHome,
    onCommand: sendDiagnosticsCommand,
    onClearLogs: () => setLogEntries([]),
  };

  return (
    <div className="app-shell" data-active-page={activeNav}>
      <Sidebar active={activeNav} onNavigate={navigate} mode={mode} connected={connected} />
      <main className="main-content">
        <Header
          mode={mode}
          connected={connected}
          controllerVerified={controllerVerified}
          page={activeNav}
          onConnect={handleConnection}
          onModeChange={onPageModeChange}
          error={connectionError || (mode === "serial" && !serialSupported
            ? "Web Serial requires Chrome or Edge on localhost or HTTPS."
            : "")}
        />
        <MachineStatusBar
          mode={mode}
          connected={connected}
          controllerVerified={controllerVerified}
          machineStatus={machineStatus}
          activeStage={activeStage}
          currentDosa={currentDosa}
          totalDosas={totalDosas}
          completedDosas={completedDosas}
          progress={progress}
          errorMessage={errorMessage || connectionError || (mode === "serial" && !serialSupported
            ? "Web Serial requires Chrome or Edge on localhost or HTTPS."
            : "")}
          onStop={stopMachine}
        />
        {mode === "mock" && (
          <div className="simulation-banner">
            <span className="simulation-icon">SIM</span>
            <span><strong>Simulation environment</strong> — actions and status are simulated; no controller is connected.</span>
          </div>
        )}
        <Notice message={notice} onDismiss={() => setNotice("")} />
        <DosaOnePage {...currentPageProps} operationLocked={operationLocked} />
        <footer className="page-footer" id="about">
          <span>DOSA ONE <i /> TRADITION, PERFECTED BY TECHNOLOGY</span>
          <span>MAX32690 EVKIT <b>USB UART · 115200</b></span>
        </footer>
      </main>
    </div>
  );
}
