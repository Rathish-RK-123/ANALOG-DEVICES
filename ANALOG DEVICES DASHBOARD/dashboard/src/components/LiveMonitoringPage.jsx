import { Activity, LocateFixed, Move, ShieldAlert, ToggleLeft } from "lucide-react";
import MachineStatus from "./MachineStatus.jsx";

function axisMotion(status) {
  if (status === "Moving") return "Moving";
  if (status === "At Centre") return "Stopped";
  return "Unknown";
}

function centreStatus(status) {
  if (status === "At Centre") return "At Centre";
  if (status === "Moving") return "Away from centre";
  return "Unknown";
}

function AxisCard({ axis, status }) {
  const tone = status === "At Centre" ? "good" : status === "Moving" ? "working" : status === "Limit Detected" ? "bad" : "unknown";
  const details = [
    { label: "Limit switch", value: status === "Limit Detected" ? "Detected" : "Not reported", icon: ToggleLeft },
    { label: "Centre position", value: centreStatus(status), icon: LocateFixed },
    { label: "Direction", value: "Not reported", icon: Move },
  ];
  return (
    <article className={`card axis-monitor-card axis-${tone} axis-${axis.toLowerCase()}`}>
      <div className="axis-card-heading">
        <span className="axis-card-icon"><Activity size={25} /></span>
        <span><small>MOTION AXIS</small><h2>{axis} Axis</h2></span>
        <span className={`axis-state-chip status-${tone}`}><i />{status}</span>
      </div>
      <div className={`axis-motion-summary ${status === "Moving" ? "is-moving" : ""}`}>
        <span className="axis-motion-pulse"><Activity size={19} /></span>
        <span><small>MOTION</small><strong>{axisMotion(status)}</strong></span>
        <span className="axis-direction-note">{status === "Moving" ? "Direction unreported" : "Live direction unavailable"}</span>
      </div>
      <div className="axis-detail-list">
        {details.map(({ label, value, icon: Icon }) => (
          <div className="axis-detail-row" key={label}>
            <span><Icon size={19} />{label}</span>
            <strong className={value === "Detected" ? "axis-alert-text" : ""}>{value}</strong>
          </div>
        ))}
      </div>
      {status === "Unknown" && (
        <p className="axis-unknown-note"><ShieldAlert size={16} /> No confirmed axis telemetry received yet.</p>
      )}
    </article>
  );
}

function MachineAxisSchematic({ axisStatus }) {
  return (
    <article className="card machine-axis-overview">
      <div className="axis-overview-heading">
        <div>
          <span className="card-kicker">MOTION SYSTEM</span>
          <h2>XYZ machine overview</h2>
        </div>
        <span className="schematic-badge">ILLUSTRATIVE SCHEMATIC</span>
      </div>
      <div className="axis-overview-content">
        <svg className="axis-schematic" viewBox="0 0 520 210" role="img" aria-label="Illustrative XYZ axis schematic, not live position data">
          <defs>
            <linearGradient id="railGradient" x1="0" x2="1">
              <stop offset="0" stopColor="#263a56" />
              <stop offset=".5" stopColor="#4a6388" />
              <stop offset="1" stopColor="#263a56" />
            </linearGradient>
            <linearGradient id="beamGradient" x1="0" x2="1">
              <stop offset="0" stopColor="#345477" />
              <stop offset="1" stopColor="#233750" />
            </linearGradient>
          </defs>
          <path className="schematic-base" d="M92 159H428L395 183H61Z" />
          <path className="schematic-rail" d="M110 147V61H411V147" />
          <path className="schematic-beam" d="M120 76H401V96H120Z" />
          <path className="schematic-support" d="M131 96H150V149H131ZM370 96H389V149H370Z" />
          <path className="schematic-head" d="M247 76H282V118H247Z" />
          <path className="schematic-nozzle" d="M257 118H272L264.5 141Z" />
          <path className="schematic-axis-line axis-line-x" d="M165 172H350" />
          <path className="schematic-axis-line axis-line-y" d="M85 148V72" />
          <path className="schematic-axis-line axis-line-z" d="M264 142V109" />
          <text className="schematic-label axis-label-x" x="355" y="176">X</text>
          <text className="schematic-label axis-label-y" x="79" y="67">Y</text>
          <text className="schematic-label axis-label-z" x="270" y="111">Z</text>
          <circle className="schematic-joint" cx="264" cy="85" r="7" />
        </svg>
        <div className="axis-overview-states">
          {["X", "Y", "Z"].map((axis) => (
            <span className={`axis-overview-state axis-${axis.toLowerCase()}`} key={axis}>
              <i />{axis} · {axisStatus[axis] ?? "Unknown"}
            </span>
          ))}
        </div>
      </div>
      <p className="schematic-disclaimer"><ShieldAlert size={15} /> Diagram is illustrative; no live coordinates or dimensions are inferred.</p>
    </article>
  );
}

export default function LiveMonitoringPage({ machineStatus, axisStatus, calibration, mode, connected, activeStage }) {
  return (
    <section className="page-content monitoring-page" aria-label="Live monitoring">
      <MachineStatus
        machineStatus={machineStatus}
        calibration={calibration}
        mode={mode}
        connected={connected}
        activeStage={activeStage}
      />
      <div className="axis-monitor-grid">
        {["X", "Y", "Z"].map((axis) => (
          <AxisCard axis={axis} key={axis} status={axisStatus[axis] ?? "Unknown"} />
        ))}
      </div>
      <MachineAxisSchematic axisStatus={axisStatus} />
    </section>
  );
}
