import { CheckCircle2, Circle, CookingPot } from "lucide-react";
import DosaLayout from "./DosaLayout.jsx";
import ProcessCard from "./ProcessCard.jsx";

function DosaRunSummary({
  currentDosa,
  totalDosas,
  completedDosas,
  progress,
  machineStatus,
  operationStarted,
  mode,
}) {
  const remainingDosas = Math.max(totalDosas - completedDosas, 0);

  return (
    <article className="card dosa-run-summary">
      <div className="card-heading">
        <div>
          <span className="card-kicker">CYCLE TRACKING</span>
          <h2>{currentDosa > 0 ? `Dosa ${currentDosa} of ${totalDosas}` : `${totalDosas} dosa${totalDosas === 1 ? "" : "s"} selected`}</h2>
        </div>
        <span className="dosa-run-source">{mode === "mock" ? "SIMULATION" : "CONTROLLER STATUS"}</span>
      </div>
      <div className="dosa-run-counts">
        <div><small>COMPLETED</small><strong>{completedDosas}</strong></div>
        <div><small>REMAINING</small><strong>{remainingDosas}</strong></div>
        <div><small>OVERALL PROGRESS</small><strong>{progress === null ? "—" : `${progress}%`}</strong></div>
      </div>
      <div className="dosa-run-list">
        {Array.from({ length: totalDosas }, (_, index) => {
          const dosaNumber = index + 1;
          const complete = dosaNumber <= completedDosas;
          const inProgress = !complete
            && dosaNumber === currentDosa
            && operationStarted
            && machineStatus === "Making Dosa";
          const stopped = !complete
            && dosaNumber === currentDosa
            && machineStatus === "Stopped";
          const failed = !complete
            && dosaNumber === currentDosa
            && machineStatus === "Error";
          const status = complete ? "Completed" : inProgress ? "In Progress" : stopped ? "Stopped" : failed ? "Error" : "Pending";
          const StatusIcon = complete ? CheckCircle2 : inProgress ? CookingPot : Circle;
          return (
            <div className={`dosa-run-item ${complete ? "dose-complete" : inProgress ? "dose-active" : stopped ? "dose-stopped" : failed ? "dose-error" : ""}`} key={dosaNumber}>
              <span className="dosa-run-icon"><StatusIcon size={19} /></span>
              <strong>Dosa {dosaNumber}</strong>
              <span className="dosa-run-status">{status}</span>
            </div>
          );
        })}
      </div>
    </article>
  );
}

export default function DosaProcessPage({
  activeStage,
  calibration,
  operationStarted,
  currentDosa,
  totalDosas,
  completedDosas,
  progress,
  machineStatus,
  mode,
}) {
  return (
    <section className="page-content dosa-process-page" aria-label="Dosa process">
      <ProcessCard
        activeStage={activeStage}
        calibration={calibration}
        operationStarted={operationStarted}
        mode={mode}
      />
      <DosaRunSummary
        currentDosa={currentDosa}
        totalDosas={totalDosas}
        completedDosas={completedDosas}
        progress={progress}
        machineStatus={machineStatus}
        operationStarted={operationStarted}
        mode={mode}
      />
      <DosaLayout
        quantity={totalDosas}
        completedDosas={completedDosas}
        currentDosa={currentDosa}
      />
    </section>
  );
}
