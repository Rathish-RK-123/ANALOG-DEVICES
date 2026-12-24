import { LocateFixed, OctagonAlert } from "lucide-react";

export default function EmergencyControls({ onStop, onReturnToCentre, returnDisabled, returnTitle }) {
  return (
    <div className="emergency-controls">
      <div className="stop-context"><OctagonAlert size={18} /><span><b>Emergency controls</b><small>STOP is always available</small></span></div>
      <button className="stop-button" type="button" onClick={onStop}>
        <OctagonAlert size={18} /> STOP
      </button>
      <button
        className="return-button"
        disabled={returnDisabled}
        title={returnTitle}
        type="button"
        onClick={onReturnToCentre}
      >
        <LocateFixed size={17} /> Return to Centre
      </button>
    </div>
  );
}
