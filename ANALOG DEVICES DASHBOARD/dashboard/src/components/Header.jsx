import { Cable, ChevronDown, Clock3, Cpu } from "lucide-react";
import { useEffect, useState } from "react";

export default function Header({ mode, connected, controllerVerified, page, onConnect, onModeChange, error }) {
  const [clock, setClock] = useState(() => new Date());
  const title = page === "Welcome" ? "DOSA ONE" : page;

  useEffect(() => {
    const timer = window.setInterval(() => setClock(new Date()), 1000);
    return () => window.clearInterval(timer);
  }, []);

  const connectionLabel = mode === "mock"
    ? connected ? "SIMULATION" : "SIMULATION OFFLINE"
    : !connected ? "USB DISCONNECTED" : controllerVerified ? "CONTROLLER VERIFIED" : "VERIFYING UART";
  const connectionAction = mode === "mock"
    ? connected ? "Disconnect simulation" : "Start simulation"
    : connected ? controllerVerified ? "Disconnect controller" : "Checking controller…"
      : "Connect controller";
  const compactConnectionAction = connected ? "Disconnect" : mode === "mock" ? "Preview" : "Connect";

  return (
    <header className="top-header">
      <div className="page-heading">
        <div className="breadcrumb">DOSA ONE <span>/</span> {page.toUpperCase()}</div>
        <h1>{title}</h1>
        <p>{page === "Welcome"
          ? <>Tradition, perfected by technology <i /> MAX32690 EVKIT</>
          : <>Smart kitchen appliance <i /> MAX32690 EVKIT</>}</p>
        <div className="header-meta-row">
          <span className="header-device-tag"><Cpu size={15} /> MAX32690 EVKIT</span>
          <span className={`header-connection-state ${connected && controllerVerified && mode === "serial" ? "is-connected" : mode === "mock" && connected ? "is-simulation" : "is-disconnected"}`}>
            <i />{connectionLabel}
          </span>
          <span className="header-clock"><Clock3 size={14} /><time>{clock.toLocaleTimeString([], { hour12: false })}</time></span>
        </div>
      </div>
      <div className="header-actions">
        <label className="mode-select">
          <span className="sr-only">Communication mode</span>
          <select disabled={mode === "serial" && connected} value={mode} onChange={(event) => onModeChange(event.target.value)}>
            <option value="mock">Simulation</option>
            <option value="serial">Hardware · USB Serial</option>
          </select>
          <ChevronDown size={14} aria-hidden="true" />
        </label>
        <button
          className={`connection-button ${mode === "mock" ? "simulation-active" : connected ? "connected" : "disconnected"}`}
          type="button"
          onClick={onConnect}
          aria-label={connectionAction}
          title={connectionAction}
        >
          <Cable size={16} />
          <span className="connection-dot" />
          <span className="connection-button-label">{connectionAction}</span>
          <span className="connection-button-compact">{compactConnectionAction}</span>
        </button>
      </div>
      {error && <div className="connection-error" role="alert">{error}</div>}
    </header>
  );
}
