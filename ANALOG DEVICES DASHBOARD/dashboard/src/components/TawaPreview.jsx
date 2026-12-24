import { clearGapForFirmware, sizesForFirmware } from "../services/recipeConfig.js";
import { getFirmwareDosaCenters } from "../services/digitalTwinConfig.js";

export default function TawaPreview({ firmwareProfile, sizes, currentDosa = 0, completedDosas = 0 }) {
  const config = sizesForFirmware(firmwareProfile);
  const gap = clearGapForFirmware(firmwareProfile);
  const positions = getFirmwareDosaCenters(sizes, firmwareProfile).map(center => ({
    x: center.workspaceXmm, y: center.workspaceYmm, distance: center.distanceMm,
    diameter: config[center.size].diameterMm, size: center.size, index: center.index - 1,
  }));

  const bounds = positions.reduce((result, item) => ({
    minX: Math.min(result.minX, item.x - item.diameter / 2),
    maxX: Math.max(result.maxX, item.x + item.diameter / 2),
    minY: Math.min(result.minY, item.y - item.diameter / 2),
    maxY: Math.max(result.maxY, item.y + item.diameter / 2),
  }), { minX: Infinity, maxX: -Infinity, minY: Infinity, maxY: -Infinity });
  const spanX = bounds.maxX - bounds.minX;
  const spanY = bounds.maxY - bounds.minY;
  const scale = Math.min(500 / spanX, 245 / spanY);
  const centerX = 320 - ((bounds.minX + bounds.maxX) / 2) * scale;
  const centerY = 184 - ((bounds.minY + bounds.maxY) / 2) * scale;
  const totalSpan = (positions[positions.length - 1].distance
    + positions[0].diameter / 2
    + positions[positions.length - 1].diameter / 2).toFixed(1);

  return (
    <article className="card dosa-one-preview-card">
      <header className="dosa-one-card-heading">
        <div><span className="dosa-one-eyebrow">TOP VIEW · PREVIEW</span><h2>Your tawa arrangement</h2></div>
        <span className="dosa-one-metric">{totalSpan} mm span</span>
      </header>
      <svg className="dosa-one-tawa" viewBox="0 0 640 368" role="img"
        aria-label={`${sizes.map((size, index) => `dosa ${index + 1} ${size.toLowerCase()} ${config[size].diameterMm} mm`).join(", ")} arrangement`}>
        <defs>
          <radialGradient id="tawaSurface">
            <stop offset="0" stopColor="#5c4a36" />
            <stop offset=".76" stopColor="#3b3025" />
            <stop offset="1" stopColor="#211d18" />
          </radialGradient>
          {sizes.map((_, index) => (
            <radialGradient id={`dosaOneFill${index}`} key={index} cx="35%" cy="28%" r="75%">
              <stop offset="0" stopColor="#f8dfa8" />
              <stop offset=".56" stopColor="#d99b50" />
              <stop offset="1" stopColor="#98552b" />
            </radialGradient>
          ))}
        </defs>
        <rect x="22" y="16" width="596" height="336" rx="28" fill="#26211b" stroke="#584938" strokeWidth="2" />
        <rect x="38" y="32" width="564" height="304" rx="24" fill="url(#tawaSurface)" stroke="#806d53" strokeOpacity=".6" />
        {positions.map((item) => {
          const cx = centerX + item.x * scale;
          const cy = centerY + item.y * scale;
          const radius = item.diameter / 2 * scale;
          const complete = item.index + 1 <= completedDosas;
          const active = !complete && item.index + 1 === currentDosa;
          return (
            <g key={`${item.size}-${item.index}`} className={`tawa-dosa ${complete ? "is-complete" : active ? "is-active" : ""}`}>
              <circle cx={cx} cy={cy} r={radius} fill={`url(#dosaOneFill${item.index})`}
                stroke={complete ? "#5d9c70" : active ? "#e9a23b" : "#f1c57f"} strokeWidth={active ? 4 : 2} />
              <circle cx={cx} cy={cy} r={radius * .82} fill="none" stroke="#fff1ce" strokeOpacity=".36" strokeWidth="2" />
              <circle cx={cx} cy={cy} r={radius * .62} fill="none" stroke="#6b3f24" strokeOpacity=".3" strokeWidth="2" />
              <text x={cx} y={cy - 2} textAnchor="middle" className="tawa-dosa-label">{item.size}</text>
              <text x={cx} y={cy + 17} textAnchor="middle" className="tawa-dosa-diameter">DOSA {item.index + 1} · Ø{item.diameter}</text>
              <text x={cx} y={cy + 30} textAnchor="middle" className="tawa-dosa-coordinate">X{item.x.toFixed(1)} · Y{item.y.toFixed(1)} mm</text>
            </g>
          );
        })}
      </svg>
      <footer className="dosa-one-preview-footer">
        <span>{gap} mm clear gap</span>
        <span>Adjacent pitch: (D₁ + D₂) ÷ 2 + {gap} mm</span>
        <span>Firmware stagger direction · preview only</span>
      </footer>
      <p className="dosa-one-disclaimer">Illustrative only. The firmware remains authoritative for workspace and inverse-kinematics safety.</p>
      <span className="sr-only">Configured clear gap: {gap} millimetres.</span>
    </article>
  );
}
