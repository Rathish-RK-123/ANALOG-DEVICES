import { Activity, Check, Crosshair, RotateCcw } from "lucide-react";

const axes = ["X", "Y", "Z"];

export default function CalibrationControl({
  calibration,
  axisStatus,
  disabled,
  onCalibrate,
  showAxisProgress = true,
}) {
  const active = calibration === "calibrating";
  const calibrated = calibration === "valid";
  return (
    <section className="control-module calibration-module">
      <div className="module-heading">
        <span className="module-icon calibration-icon"><Crosshair size={19} /></span>
        <div>
          <h3>XYZ Calibration</h3>
          <p>Move X, Y and Z to reference and return to centre</p>
        </div>
        <span className={`module-state ${calibrated ? "state-success" : active ? "state-working" : ""}`}>
          <i /> {calibrated ? "VALID" : active ? "IN PROGRESS" : "REQUIRED"}
        </span>
      </div>
      <button className="calibrate-button" type="button" disabled={disabled || active} onClick={onCalibrate}>
        {active ? <RotateCcw className="spin-icon" size={18} /> : <Crosshair size={18} />}
        {active ? "Calibration in progress" : "PY  ·  Calibrate XYZ"}
      </button>
      {showAxisProgress && (
        <div className="axis-progress" aria-label="Calibration axis progress">
          {axes.map((axis) => {
            const status = axisStatus[axis] ?? "Unknown";
            const done = calibrated && status === "At Centre";
            const moving = active && status === "Moving";
            return (
              <div className={`axis-step ${done ? "axis-done" : ""} ${moving ? "axis-moving" : ""}`} key={axis}>
                <span className="axis-check">{done ? <Check size={12} /> : moving ? <Activity size={12} /> : axis}</span>
                <span><b>{axis} Axis</b><small>{status}</small></span>
              </div>
            );
          })}
        </div>
      )}
    </section>
  );
}
