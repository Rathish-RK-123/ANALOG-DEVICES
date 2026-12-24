import { Terminal, Trash2 } from "lucide-react";

export default function LiveLog({ entries, onClear, mode }) {
  return (
    <article className="card log-card">
      <div className="card-heading compact-heading">
        <div><span className="card-kicker">SYSTEM EVENTS</span><h2>Live log</h2></div>
        <button className="clear-log-button" type="button" onClick={onClear}><Trash2 size={13} /> Clear</button>
      </div>
      <div className="terminal-window" role="log" aria-live="polite" aria-label="Controller event log">
        <div className="terminal-bar"><span><i /><i /><i /></span><span><Terminal size={12} /> {mode === "mock" ? "SIMULATION CONSOLE" : "SERIAL CONSOLE"}</span><span>UART · 115200</span></div>
        <div className="terminal-lines">
          {entries.length === 0
            ? <p className="terminal-empty">No events recorded. Connect to begin.</p>
            : entries.map((entry) => (
              <p className={`log-line log-${entry.kind}`} key={entry.id}>
                <span className="log-direction">{entry.kind === "incoming"
                  ? "RX"
                  : entry.kind === "outgoing"
                    ? "TX"
                    : entry.kind === "warning"
                      ? "WARN"
                      : entry.kind === "error" ? "ERR" : "SYS"}</span>
                <time>[{entry.time}]</time><span>{entry.message}</span>
              </p>
            ))}
        </div>
      </div>
    </article>
  );
}
