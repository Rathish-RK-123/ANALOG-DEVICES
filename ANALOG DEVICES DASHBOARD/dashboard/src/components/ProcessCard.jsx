import {
  Check, Crosshair, Droplets, LocateFixed, MoveRight, Orbit, RotateCcw, Sparkles,
} from "lucide-react";

const stages = [
  { label: "XYZ Calibration", icon: Crosshair },
  { label: "Nozzle Positioning", icon: LocateFixed },
  { label: "Batter Dispensing", icon: Droplets },
  { label: "Spreader Positioning", icon: MoveRight },
  { label: "Spiral Spreading", icon: Orbit },
  { label: "Returning to Start Position", icon: RotateCcw },
  { label: "Completed", icon: Sparkles },
];

export default function ProcessCard({ activeStage, calibration, operationStarted, mode }) {
  const currentStage = calibration === "calibrating" ? "XYZ Calibration" : activeStage;
  const stageIndex = currentStage ? stages.findIndex((stage) => stage.label === currentStage) : -1;
  const waitingForOperation = calibration === "valid" && !operationStarted;
  const completed = activeStage === "Completed";
  const stopped = activeStage === "Stopped";
  const inProgress = Boolean(currentStage) && !completed && !stopped;

  return (
    <article className="card process-sequence-card">
      <div className="card-heading process-page-heading">
        <div>
          <span className="card-kicker">AUTOMATED CYCLE</span>
          <h2>Dosa process sequence</h2>
          <p>{mode === "mock"
            ? "Stage changes are simulated; hardware progress uses controller messages."
            : "Progress uses controller messages; unknown stages are never inferred."}</p>
        </div>
        <span className={`process-live-badge ${completed ? "is-complete" : stopped ? "is-stopped" : inProgress ? "is-active" : ""}`}><i />{completed ? "COMPLETED" : stopped ? "STOPPED" : inProgress ? "IN PROGRESS" : "STANDING BY"}</span>
      </div>
      <div className="process-stage-grid">
        {stages.map(({ label, icon: Icon }, index) => {
          const complete = label === "XYZ Calibration" && calibration === "valid"
            || stageIndex >= 0 && index < stageIndex
            || label === "Completed" && activeStage === "Completed";
          const current = index === stageIndex && !complete;
          return (
            <div className={`process-stage-card ${complete ? "stage-is-complete" : ""} ${current ? "stage-is-current" : ""}`} key={label}>
              <span className="process-stage-icon">
                {complete ? <Check size={23} /> : <Icon size={23} strokeWidth={1.8} />}
              </span>
              <span className="process-stage-number">STAGE {String(index + 1).padStart(2, "0")}</span>
              <b>{label}</b>
              <small>{complete ? "Complete" : current ? "Current stage" : "Pending"}</small>
            </div>
          );
        })}
      </div>
      <div className={`process-current-state ${inProgress ? "is-active" : ""} ${completed ? "is-complete" : ""} ${stopped ? "is-stopped" : ""}`}>
        <span className="process-current-dot" />
        <span><small>CURRENT STAGE</small><strong>{currentStage || (waitingForOperation ? "Calibrated · Ready for DOSA" : "Waiting for controller confirmation")}</strong></span>
      </div>
    </article>
  );
}
