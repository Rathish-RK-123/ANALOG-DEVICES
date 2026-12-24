import { Activity, CheckCircle2, Radio, ShieldCheck } from "lucide-react";

function indicator(status) {
  if (status === "Ready" || status === "valid" || status === "At Centre") return "good";
  if (status === "Error" || status === "Limit Detected") return "bad";
  if (status === "Making Dosa" || status === "Calibrating" || status === "Moving") return "working";
  return "unknown";
}

export default function MachineStatus({ machineStatus, calibration, mode, connected, activeStage, compact = false }) {
  const connectionLabel = mode === "mock"
    ? connected ? "Simulation active" : "Simulation stopped"
    : connected ? "USB serial connected" : "Disconnected";

  const rows = [
    { label: "Controller connection", value: connectionLabel, type: mode === "mock" ? "working" : connected ? "good" : "bad", icon: Radio },
    { label: "Calibration", value: calibration === "valid" ? "Valid" : calibration === "calibrating" ? "Calibrating" : "Not calibrated", type: indicator(calibration), icon: ShieldCheck },
  ];
  if (!compact) {
    rows.push({
      label: "Current process stage",
      value: activeStage || "Awaiting operation",
      type: activeStage ? "working" : "unknown",
      icon: Activity,
    });
  }

  return (
    <article className={`card machine-status-panel ${compact ? "machine-status-compact" : ""}`}>
      <div className="card-heading">
        <div>
          <span className="card-kicker">{compact ? "MACHINE OVERVIEW" : "LIVE TELEMETRY"}</span>
          <h2>Overall machine status</h2>
        </div>
        <span className={`large-status-chip status-${indicator(machineStatus)}`}>
          <i />{connected ? machineStatus : "Disconnected"}
        </span>
      </div>
      <div className="machine-summary-rows">
        {rows.map(({ label, value, type, icon: Icon }) => (
          <div className="machine-summary-row" key={label}>
            <span className="machine-summary-label"><Icon size={19} />{label}</span>
            <span className={`machine-summary-value status-${type}`}><i />{value}</span>
          </div>
        ))}
      </div>
      {calibration === "valid" && (
        <div className="status-confirmation"><CheckCircle2 size={17} /> Calibration {mode === "mock" ? "verified in simulation" : "confirmed by the controller"}</div>
      )}
    </article>
  );
}
