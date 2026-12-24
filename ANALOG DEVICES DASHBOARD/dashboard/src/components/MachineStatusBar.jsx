import { Activity, Gauge, OctagonAlert, Radio } from "lucide-react";

function machineTone(status) {
  if (status === "Error" || status === "Disconnected" || status === "Unknown") return "error";
  if (status === "Making Dosa" || status === "Calibrating" || status === "Homing") return "active";
  if (status === "Stopped" || status === "Awaiting controller" || status === "Checking controller"
    || status === "Checking calibration" || status === "Recovery required" || status === "Calibration required") return "warning";
  return "ready";
}

function operationLabel({ connected, machineStatus, activeStage, currentDosa, totalDosas }) {
  if (!connected) return "No controller connected";
  if (machineStatus === "Calibrating" || machineStatus === "Homing") return activeStage || "XYZ homing";
  if (machineStatus === "Making Dosa") {
    return currentDosa > 0
      ? `Making Dosa ${currentDosa} of ${totalDosas}`
      : "Cooking batch · awaiting first dosa";
  }
  if (machineStatus === "Awaiting controller") {
    return activeStage === "Awaiting stop confirmation"
      ? "Awaiting STOP confirmation"
      : "Awaiting controller confirmation";
  }
  if (machineStatus === "Recovery required") return "Restore saved centre before cooking";
  if (machineStatus === "Calibration required") return "Teach or restore a saved centre";
  if (machineStatus === "Checking controller") return "Verifying MAX32690 communication";
  if (machineStatus === "Checking calibration") return "Waiting for HSTAT";
  if (machineStatus === "Unknown") return "Controller state uncertain · verify before retry";
  if (machineStatus === "Stopped") return "Stopped";
  if (machineStatus === "Error") return "Error";
  if (activeStage === "Completed") return "Dosa cycle completed";
  return "Idle";
}

export default function MachineStatusBar({
  mode,
  connected,
  controllerVerified = false,
  machineStatus,
  activeStage,
  currentDosa,
  totalDosas,
  completedDosas,
  progress,
  errorMessage,
  onStop,
}) {
  const tone = errorMessage ? "error" : machineTone(machineStatus);
  const connectionLabel = mode === "mock"
    ? connected ? "SIMULATION" : "SIMULATION OFFLINE"
    : !connected ? "DISCONNECTED" : controllerVerified ? "VERIFIED" : "VERIFYING";
  const stageLabel = activeStage || "No active stage";
  const completionLabel = `${completedDosas} of ${totalDosas} completed`;
  const percentLabel = progress === null ? "—" : `${progress}%`;
  const operation = operationLabel({
    connected,
    machineStatus,
    activeStage,
    currentDosa,
    totalDosas,
  });

  return (
    <section
      className={`machine-status-strip tone-${tone} ${errorMessage ? "has-error" : ""}`}
      aria-label="Live machine status"
      aria-live="polite"
    >
      <div className="machine-status-strip-head">
        <div className={`status-connection ${connected && controllerVerified && mode === "serial" ? "is-connected" : mode === "mock" && connected ? "is-simulation" : "is-disconnected"}`}>
          <Radio size={17} />
          <span><small>CONNECTION</small><strong>{connectionLabel}</strong></span>
        </div>
        <div className={`status-machine-state tone-${tone}`}>
          <i />
          <span><small>MACHINE STATUS</small><strong>{connected ? machineStatus : "Disconnected"}</strong></span>
        </div>
        <div className="status-operation">
          <Activity size={18} />
          <span><small>CURRENT OPERATION</small><strong>{operation}</strong></span>
        </div>
        <button className="status-emergency-stop" type="button" onClick={onStop}>
          <OctagonAlert size={20} /> <span>STOP</span>
        </button>
      </div>
      <div className="machine-status-strip-details">
        <div className="status-detail">
          <span className="status-detail-icon"><Activity size={16} /></span>
          <span><small>CURRENT STAGE</small><strong>{stageLabel}</strong></span>
        </div>
        <div className="status-detail status-dose-count">
          <span className="status-detail-icon"><i /></span>
          <span><small>DOSA COUNT</small><strong>{currentDosa || "—"} of {totalDosas}</strong><em>{completionLabel}</em></span>
        </div>
        <div className={`status-progress ${progress === null ? "progress-unreported" : ""}`}>
          <div className="status-progress-heading">
            <span><Gauge size={16} /> OVERALL PROGRESS</span>
            <strong>{percentLabel}</strong>
          </div>
          <div
            className="status-progress-track"
            role="progressbar"
            aria-label="Overall dosa operation progress"
            aria-valuemin={0}
            aria-valuemax={100}
            aria-valuenow={progress === null ? undefined : progress}
            aria-valuetext={progress === null ? "Progress not reported" : `${progress}%`}
          >
            {progress !== null && <span style={{ width: `${progress}%` }} />}
          </div>
          <small>{mode === "mock" ? "Simulation estimate" : "App estimate from confirmed stages"}</small>
        </div>
      </div>
      {errorMessage && (
        <div className="status-error-message" role="alert">
          <OctagonAlert size={16} /> {errorMessage}
        </div>
      )}
    </section>
  );
}
