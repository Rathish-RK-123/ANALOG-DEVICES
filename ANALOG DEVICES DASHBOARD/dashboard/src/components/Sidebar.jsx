import { Activity, BookOpenCheck, Box, CookingPot, Flame, House, ReceiptText, Settings2, ShieldCheck } from "lucide-react";

const navigation = [
  { label: "Welcome", icon: House },
  { label: "Readiness", icon: ShieldCheck },
  { label: "Customize", icon: CookingPot },
  { label: "Review", icon: ReceiptText },
  { label: "Live Cooking", icon: Flame },
  { label: "Digital Twin", icon: Box },
  { label: "Completion", icon: BookOpenCheck },
  { label: "Diagnostics", icon: Activity },
];

export default function Sidebar({ active, onNavigate, mode, connected }) {
  return (
    <aside className="sidebar">
      <a className="brand" href="#control" aria-label="Dosa Making Machine home">
        <span className="brand-mark" aria-hidden="true">
          <span className="brand-dosa" />
          <span className="brand-plate" />
        </span>
        <span className="brand-name">DOSA ONE<span>TRADITION, PERFECTED BY TECHNOLOGY</span></span>
      </a>
      <div className="sidebar-machine">
        <span className="sidebar-eyebrow">MACHINE CONTROLLER</span>
        <strong>MAX32690 EVKIT<br />Dosa Machine</strong>
        <span className={`mode-tag ${mode === "mock" ? "mode-tag-mock" : ""}`}>
          <i /> {mode === "mock" ? "SIMULATION MODE" : "HARDWARE MODE"}
        </span>
      </div>
      <span className="nav-caption">WORKSPACE</span>
      <nav className="sidebar-nav" aria-label="Dashboard sections">
        {navigation.map(({ label, icon: Icon }) => (
          <button
            className={`nav-item ${active === label ? "is-active" : ""}`}
            key={label}
            aria-label={label}
            title={label}
            aria-current={active === label ? "page" : undefined}
            type="button"
            onClick={() => onNavigate(label)}
          >
            <Icon size={18} strokeWidth={1.8} />
            <span>{label}</span>
            {active === label && <span className="nav-active-mark" />}
          </button>
        ))}
      </nav>
      <div className={`sidebar-connection-card ${mode === "serial" && connected ? "is-connected" : mode === "mock" && connected ? "is-simulation" : "is-disconnected"}`}>
        <span className="sidebar-connection-dot" />
        <span><small>CONTROLLER LINK</small><strong>{mode === "mock" ? connected ? "Simulation active" : "Simulation offline" : connected ? "USB serial online" : "USB serial offline"}</strong></span>
      </div>
      <div className="sidebar-footer">
        <span className="sidebar-footer-icon"><Activity size={17} /></span>
        <span>POWERED BY<strong>MAX32690 · MAXIM INTEGRATED</strong></span>
      </div>
    </aside>
  );
}
