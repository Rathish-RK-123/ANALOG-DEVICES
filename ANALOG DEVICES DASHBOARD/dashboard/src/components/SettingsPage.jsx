import { Cable, CheckCircle2, CircleHelp, Cpu, Info, PlugZap } from "lucide-react";

const serialSettings = [
  ["Baud rate", "115200"],
  ["Data bits", "8"],
  ["Parity", "None"],
  ["Stop bits", "1"],
  ["Flow control", "None"],
  ["Encoding", "UTF-8"],
];

export default function SettingsPage({ mode, connected, controllerVerified, serialSupported, onConnect, onModeChange }) {
  const action = mode === "serial"
    ? connected ? onConnect : onConnect
    : () => onModeChange("serial");
  const actionLabel = mode === "serial"
    ? connected ? "Disconnect controller" : "Connect controller"
    : "Switch to hardware mode";

  return (
    <section className="page-content settings-page" aria-label="Settings">
      <article className="card settings-card">
        <div className="card-heading settings-heading">
          <div>
            <span className="card-kicker">COMMUNICATION CONFIGURATION</span>
            <h2>USB serial settings</h2>
            <p>These are the fixed serial parameters used by the MAX32690 Web Serial connection.</p>
          </div>
          <span className="settings-baud-badge">115200 <small>BAUD</small></span>
        </div>
        <div className="serial-settings-grid">
          {serialSettings.map(([label, value]) => (
            <div className="serial-setting-item" key={label}>
              <span>{label}</span><strong>{value}</strong>
            </div>
          ))}
        </div>
      </article>
      <article className="card settings-connection-card">
        <div className="settings-connection-copy">
          <span className="settings-connection-icon"><Cable size={25} /></span>
          <div>
            <span className="card-kicker">BOARD CONNECTION</span>
            <h2>{mode === "mock" ? "Simulation mode active" : !connected ? "MAX32690 disconnected" : controllerVerified ? "MAX32690 verified" : "Waiting for PONG"}</h2>
            <p>
              {mode === "mock"
                ? "Switch to hardware mode before connecting to the EVKIT."
                : connected
                  ? controllerVerified ? "Controller responded to PING. Disconnecting does not stop motor activity." : "USB serial is open; controller response is not yet verified."
                  : "Connect the board over USB, then select its port when prompted."}
            </p>
          </div>
        </div>
        <button
          className={`settings-connect-button ${mode === "serial" && connected ? "settings-disconnect" : ""}`}
          disabled={mode === "serial" && !serialSupported}
          type="button"
          onClick={action}
        >
          <Cable size={19} />{actionLabel}
        </button>
        {!serialSupported && (
          <div className="settings-browser-warning"><CircleHelp size={17} /> Web Serial requires desktop Chrome or Edge on localhost or HTTPS.</div>
        )}
        {connected && mode === "serial" && (
          <div className="settings-connected-note"><CheckCircle2 size={16} /> Port open · UART reader active</div>
        )}
      </article>
      <article className="card settings-info-card">
        <div className="settings-info-heading">
          <span className="settings-connection-icon"><Cpu size={23} /></span>
          <div><span className="card-kicker">HARDWARE</span><h2>Controller information</h2></div>
        </div>
        <div className="settings-info-rows">
          <div><span>Controller</span><strong>MAX32690 EVKIT</strong></div>
          <div><span>Communication</span><strong>USB UART</strong></div>
          <div><span>Connection</span><strong>{mode === "mock" ? "Simulation only" : !connected ? "Disconnected" : controllerVerified ? "Controller verified" : "Awaiting PONG"}</strong></div>
          <div><span>Firmware commands</span><strong>PING · CENTER · HOME/PY · HSTAT · DOSA · SPIRAL · STOP</strong></div>
        </div>
      </article>
      <article className="card settings-info-card settings-application-card">
        <div className="settings-info-heading">
          <span className="settings-connection-icon"><Info size={23} /></span>
          <div><span className="card-kicker">APPLICATION</span><h2>Dashboard information</h2></div>
        </div>
        <div className="settings-info-rows">
          <div><span>Product</span><strong>Dosa Automation Dashboard</strong></div>
          <div><span>Version</span><strong>1.0</strong></div>
          <div><span>Transport</span><strong>Web Serial API</strong></div>
          <div><span>Protocol</span><strong>Existing firmware commands only</strong></div>
        </div>
        <p className="settings-app-note"><PlugZap size={15} /> Hardware status is shown only when confirmed by controller messages.</p>
      </article>
    </section>
  );
}
