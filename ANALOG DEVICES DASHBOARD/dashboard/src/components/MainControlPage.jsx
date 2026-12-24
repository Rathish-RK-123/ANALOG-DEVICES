import MachineStatus from "./MachineStatus.jsx";
import OperationPanel from "./OperationPanel.jsx";

export default function MainControlPage({
  mode,
  connected,
  machineStatus,
  calibration,
  axisStatus,
  quantity,
  onQuantityChange,
  operationLocked,
  onCalibrate,
  onStart,
  onStop,
  onReturnToCentre,
  returnDisabled,
  quantityDisabled,
}) {
  return (
    <section className="page-content main-control-page" aria-label="Main control">
      <MachineStatus
        compact
        machineStatus={machineStatus}
        calibration={calibration}
        mode={mode}
        connected={connected}
      />
      <OperationPanel
        calibration={calibration}
        axisStatus={axisStatus}
        quantity={quantity}
        onQuantityChange={onQuantityChange}
        disabled={operationLocked}
        machineStatus={machineStatus}
        mode={mode}
        onCalibrate={onCalibrate}
        onStart={onStart}
        onStop={onStop}
        onReturnToCentre={onReturnToCentre}
        returnDisabled={returnDisabled}
        quantityDisabled={quantityDisabled}
        returnTitle={mode === "serial" ? "This firmware has no return-to-centre motion command." : ""}
        showAxisProgress
      />
    </section>
  );
}
