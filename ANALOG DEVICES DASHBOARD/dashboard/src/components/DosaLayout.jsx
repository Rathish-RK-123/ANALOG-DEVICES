function Dosa({ index, cx, status }) {
  const spots = [
    [0, -22, 7], [18, -12, 4], [-17, -8, 5], [25, 8, 6], [-28, 12, 4],
    [8, 22, 5], [-8, 4, 3], [1, -3, 5], [30, -22, 3], [-31, -24, 3],
  ];
  return (
    <g className={`dosa-portion ${status}`}>
      <circle cx={cx} cy="50" r="46" fill={`url(#dosaFill${index})`} stroke="#e9b46b" strokeWidth="2" />
      <circle cx={cx} cy="50" r="39" fill="none" stroke="#f4d395" strokeOpacity=".36" strokeWidth="1.5" />
      <circle cx={cx} cy="50" r="30" fill="none" stroke="#a96029" strokeOpacity=".25" strokeWidth="1.2" />
      {spots.map(([dx, dy, radius], spotIndex) => (
        <circle key={spotIndex} cx={cx + dx} cy={50 + dy} r={radius} fill={spotIndex % 2 ? "#70411f" : "#f2cb83"} opacity={spotIndex % 2 ? ".38" : ".58"} />
      ))}
      <circle cx={cx} cy="50" r="45" fill="url(#dosaShine)" />
    </g>
  );
}

export default function DosaLayout({ quantity, completedDosas = 0, currentDosa = 0 }) {
  const width = 408;
  const centers = quantity === 1
    ? [204]
    : quantity === 2 ? [126, 282] : [48, 204, 360];
  return (
    <article className="card layout-card">
      <div className="card-heading compact-heading">
        <div><span className="card-kicker">TOP VIEW</span><h2>Dosa layout</h2></div>
        <span className="dimension-pill">Ø 96 <small>MM</small></span>
      </div>
      <div className="cooking-surface">
        <div className="surface-label"><span>COOKING SURFACE</span><span>{quantity} / 3 POSITIONS</span></div>
        <svg
          className="dosa-diagram"
          role="img"
          aria-label={`${quantity} dosa${quantity > 1 ? "s" : ""}, each 96 millimetres diameter`}
          viewBox={`0 0 ${width} 146`}
        >
          <defs>
            {centers.map((_, index) => (
              <radialGradient id={`dosaFill${index}`} key={index} cx="43%" cy="35%" r="70%">
                <stop offset="0%" stopColor="#f6d69a" />
                <stop offset="42%" stopColor="#d99a4e" />
                <stop offset="78%" stopColor="#c97b36" />
                <stop offset="100%" stopColor="#9b5229" />
              </radialGradient>
            ))}
            <radialGradient id="dosaShine">
              <stop offset="50%" stopColor="#fff" stopOpacity="0" />
              <stop offset="100%" stopColor="#633419" stopOpacity=".2" />
            </radialGradient>
          </defs>
          {centers.map((cx, index) => {
            const dosaNumber = index + 1;
            const status = dosaNumber <= completedDosas
              ? "is-complete"
              : dosaNumber === currentDosa ? "is-active" : "is-pending";
            return <Dosa cx={cx} index={index} key={cx} status={status} />;
          })}
          {centers.map((cx, index) => (
            <text className="dosa-position-label" key={`label-${cx}`} x={cx} y="140" textAnchor="middle">
              DOSA {index + 1}
            </text>
          ))}
          {quantity > 1 && (
            <g className="dimension-lines">
              <path d={`M ${centers[0]} 104 V 112 M ${centers[1]} 104 V 112 M ${centers[0]} 109 H ${centers[1]}`} />
              <path d={`M ${centers[0] + 48} 50 H ${centers[1] - 48}`} className="gap-dimension" />
              <text x={(centers[0] + centers[1]) / 2} y="121" textAnchor="middle">156 mm centre spacing</text>
              <text x={(centers[0] + centers[1]) / 2} y="45" textAnchor="middle">60 mm gap</text>
            </g>
          )}
        </svg>
        <div className="surface-footer"><span>96 mm DIA.</span><span>156 mm CENTRE-TO-CENTRE</span><span>60 mm CLEAR GAP</span></div>
      </div>
    </article>
  );
}
