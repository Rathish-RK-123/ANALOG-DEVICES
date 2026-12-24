import { ShieldCheck } from "lucide-react";
import CalibrationControl from "./CalibrationControl.jsx";
import DosaControl from "./DosaControl.jsx";
import EmergencyControls from "./EmergencyControls.jsx";

export default function OperationPanel({
  calibration,
  axisStatus,
  quantity,
  onQuantityChange,
  disabled,
  machineStatus,
  mode,
  onCalibrate,
  onStart,
  onStop,
  onReturnToCentre,
  returnDisabled,
  returnTitle,
  quantityDisabled,
  showAxisProgress = true,
}) {
  return (
    <article className="card operation-card" id="control">
      <div className="card-heading">
        <div>
          <span className="card-kicker">CONTROL CENTRE <span>·</span> 01</span>
          <h2>Machine operation</h2>
        </div>
        <div className="safety-note"><ShieldCheck size={16} /><span>Safety interlocks active</span></div>
      </div>
      <div className="operation-modules">
        <CalibrationControl
          calibration={calibration}
          axisStatus={axisStatus}
          disabled={disabled}
          onCalibrate={onCalibrate}
          showAxisProgress={showAxisProgress}
        />
        <div className="module-divider"><span>THEN</span></div>
        <DosaControl
          quantity={quantity}
          onQuantityChange={onQuantityChange}
          selectionDisabled={quantityDisabled}
          disabled={disabled || calibration !== "valid" || machineStatus !== "Ready"}
          mode={mode}
          onStart={onStart}
        />
      </div>
      <EmergencyControls
        onStop={onStop}
        onReturnToCentre={onReturnToCentre}
        returnDisabled={returnDisabled}
        returnTitle={returnTitle}
      />
    </article>
  );
}
