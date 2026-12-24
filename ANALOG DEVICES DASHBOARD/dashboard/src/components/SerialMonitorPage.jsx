import { Cable, CircleDot } from "lucide-react";
import LiveLog from "./LiveLog.jsx";

export default function SerialMonitorPage({ entries, onClear, mode, connected }) {
  return (
    <section className="page-content serial-monitor-page" aria-label="Serial monitor">
      <div className="serial-monitor-summary card">
        <div>
          <span className="card-kicker">UART LINK</span>
          <h2>Controller message stream</h2>
          <p>Incoming and outgoing messages are timestamped. Hardware mode displays only actual controller traffic.</p>
        </div>
        <span className={`serial-link-chip ${connected && mode === "serial" ? "link-connected" : mode === "mock" ? "link-simulation" : "link-offline"}`}>
          <i className="serial-live-indicator" />
          {connected && mode === "serial" ? <CircleDot size={18} /> : <Cable size={18} />}
          {mode === "mock" ? "Simulation mode" : connected ? "USB serial connected" : "Disconnected"}
        </span>
      </div>
      <LiveLog entries={entries} onClear={onClear} mode={mode} />
    </section>
  );
}
