import { lazy, Suspense, useEffect, useState } from "react";
import {
  Activity, ArrowLeft, ArrowRight, Check, CheckCircle2, CircleHelp, CookingPot,
  Cpu, Flame, House, PlugZap, Radio, RotateCcw, ShieldCheck, Sparkles,
  Timer, Wifi, Zap,
} from "lucide-react";
import LiveMonitoringPage from "./LiveMonitoringPage.jsx";
import SerialMonitorPage from "./SerialMonitorPage.jsx";
import SettingsPage from "./SettingsPage.jsx";
import TawaPreview from "./TawaPreview.jsx";
import { sizesForFirmware, recipeDispenseMs } from "../services/recipeConfig.js";

import { buildDosaCommand } from "../services/firmwareCommands.js";

const DosaDigitalTwinPage = lazy(() => import("./DosaDigitalTwinPage.jsx"));

const pageCopy = {
  Welcome: ["A warmer welcome", "Your perfect dosa starts here."],
  Readiness: ["Machine preparation", "A confident start begins with a verified centre."],
  Customize: ["Made your way", "Craft your perfect dosa."],
  Review: ["Order review", "Everything is ready for the tawa."],
  "Live Cooking": ["Live cooking", "Freshly made, with every step confirmed by your machine."],
  "Digital Twin": ["CAD digital twin", "Explore the prototype assembly and its controller-reported process stage."],
  Completion: ["Batch complete", "Freshly made. Perfectly yours."],
  Diagnostics: ["Machine diagnostics", "Controller, motion, and performance details."],
};

function DosaSizeTile({ size, selected, onClick, sizeConfig }) {
  return (
    <button className={`dosa-size-tile ${selected ? "selected" : ""}`} type="button" aria-pressed={selected} onClick={onClick}>
      <span className="dosa-size-disc" style={{ "--dosa-scale": sizeConfig[size].diameterMm / 100 }} />
      <strong>{size}</strong>
      <span>{sizeConfig[size].diameterMm} mm</span>
      <small>{sizeConfig[size].nominalDispenseMs} ms nominal batter</small>
      {selected && <CheckCircle2 size={18} aria-label="Selected" />}
    </button>
  );
}

function PageIntro({ page, children, eyebrowOverride, titleOverride }) {
  const [defaultEyebrow, defaultTitle] = pageCopy[page] ?? ["DOSA ONE", page];
  const eyebrow = eyebrowOverride ?? defaultEyebrow;
  const title = titleOverride ?? defaultTitle;
  return (
    <div className="dosa-one-page-intro">
      <span className="dosa-one-eyebrow">{eyebrow}</span>
      <h2>{title}</h2>
      {children}
    </div>
  );
}

function WelcomePage({ mode, connected, controllerVerified, onConnect, onContinue, errorMessage }) {
  return (
    <div className="dosa-one-page welcome-page">
      <section className="dosa-one-hero">
        <div className="dosa-one-hero-copy">
          <span className="dosa-one-eyebrow"><Sparkles size={15} /> DOSA ONE · SMART KITCHEN</span>
          <h2>Your perfect dosa<br /><em>starts here.</em></h2>
          <p>Freshly spread. Precisely crafted. Made just for you.</p>
          <p className="dosa-one-tagline">Tradition, perfected by technology.</p>
          <div className="dosa-one-hero-actions">
            <button type="button" className={`dosa-one-button ${connected ? "secondary" : "primary"}`} onClick={onConnect} disabled={connected}>
              <PlugZap size={19} /> {mode === "mock"
                ? connected ? "Preview active · no hardware" : "Start preview"
                : connected ? controllerVerified ? "Controller verified" : "Checking controller…"
                  : "Connect controller"}
            </button>
            <button type="button" className="dosa-one-button secondary" onClick={onContinue} disabled={!connected || (mode === "serial" && !controllerVerified)}>
              Get started <ArrowRight size={18} />
            </button>
          </div>
          <div className={`dosa-one-link-status ${controllerVerified ? "is-good" : connected ? "is-waiting" : ""}`}>
            {controllerVerified ? <CheckCircle2 size={18} /> : connected ? <Activity size={18} /> : <Wifi size={18} />}
            <span>{mode === "mock"
              ? "Preview mode · not connected to physical hardware"
              : controllerVerified ? "MAX32690 responded to PING" : connected ? "USB open · waiting for PONG" : "MAX32690 EVKIT · USB UART · 115200 baud"}</span>
          </div>
          {errorMessage && <p className="dosa-one-inline-error" role="alert">{errorMessage}</p>}
        </div>
        <div className="dosa-one-hero-art" aria-hidden="true">
          <div className="hero-plate"><span /><i /><b /></div>
          <div className="hero-steam steam-one" /><div className="hero-steam steam-two" /><div className="hero-steam steam-three" />
          <span className="hero-note">SCARA dosa machine</span>
        </div>
      </section>
      <div className="dosa-one-feature-row">
        <span><Cpu size={18} /> MAX32690 EVKIT</span>
        <span><ShieldCheck size={18} /> Controller-confirmed motion</span>
        <span><Flame size={18} /> Three fresh dosa sizes</span>
      </div>
    </div>
  );
}

function ReadinessPage({ canRestore, mode, firmwareProfile, connected, controllerVerified, calibration, calibrationInfo, axisStatus, machineStatus, operationPending, onHstat, onHome, onCenter, onContinue }) {
  const axes = ["X", "Y", "Z"];
  return (
    <div className="dosa-one-page">
      <PageIntro page="Readiness"><p>Saved calibration is preserved in controller flash. Cooking performs a fresh XYZ home before every batch.</p></PageIntro>
      <div className="dosa-one-readiness-grid">
        {axes.map((axis) => (
          <article className="dosa-one-axis-card" key={axis}>
            <span className="dosa-one-axis-letter">{axis}</span>
            <div><small>{axis} AXIS</small><strong>{axisStatus[axis] || "Waiting"}</strong></div>
            <span className={`dosa-one-axis-dot ${axisStatus[axis] === "Limit Detected" ? "fault" : axisStatus[axis] === "At Centre" ? "good" : ""}`} />
          </article>
        ))}
      </div>
      <section className="dosa-one-panel readiness-panel">
        <div className="dosa-one-panel-title"><ShieldCheck size={21} /><div><span className="dosa-one-eyebrow">PERMANENT XYZ REFERENCE</span><h3>{calibration === "valid" ? "Saved centre available" : calibration === "checking" ? "Checking saved centre…" : "Centre setup required"}</h3></div></div>
        <p>{calibrationInfo || (calibration === "valid"
          ? "A valid stored centre is available. You may restore it now or let mandatory batch homing restore it before cooking."
          : "Use a secure, known starting pose and teach the centre once. CENTER overwrites the saved XYZ starting offsets.")}</p>
        <div className="dosa-one-action-row">
          <button type="button" className="dosa-one-button primary" onClick={onHome} disabled={!connected || !controllerVerified || !canRestore || operationPending}><RotateCcw size={17} /> Restore saved centre · HOME</button>
          <button type="button" className="dosa-one-button secondary" onClick={onCenter} disabled={!connected || !controllerVerified || operationPending || (mode === "serial" && !firmwareProfile)}><ShieldCheck size={17} /> Teach new centre · {firmwareProfile === "xyz" ? "CENTER + PY" : "CENTER"}</button>
          <button type="button" className="dosa-one-button subtle" onClick={onHstat} disabled={!connected || !controllerVerified || operationPending}><Radio size={17} /> Refresh HSTAT</button>
        </div>
        <small className="dosa-one-safety-note"><CircleHelp size={15} /> Teaching a centre updates the saved calibration and requires confirmation. Never use software STOP as a substitute for the physical emergency stop.</small>
      </section>
      <div className="dosa-one-continue-row">
        <span>{mode === "mock" ? "Preview only; no hardware status is asserted." : connected ? "Controller link active." : "Connect and verify the controller first."}</span>
        <button type="button" className="dosa-one-button primary" onClick={onContinue} disabled={!connected || !controllerVerified || calibration !== "valid"}>Choose your dosa <ArrowRight size={17} /></button>
      </div>
    </div>
  );
}

function CustomizePage({ firmwareProfile, recipeMode, onRecipeMode, quantity, onQuantity, uniformSize, onUniformSize, mixedSizes, onMixedSize, sizes, onReview }) {
  const sizeConfig = sizesForFirmware(firmwareProfile);
  return (
    <div className="dosa-one-page">
      <PageIntro page="Customize"><p>{firmwareProfile === "xyz" ? "Choose a uniform batch of small or large dosas." : "Choose a uniform batch or give each dosa its own size."}</p></PageIntro>
      <div className="dosa-one-choice-toggle" role="group" aria-label="Batch recipe mode">
        <button type="button" aria-pressed={recipeMode === "uniform"} className={recipeMode === "uniform" ? "active" : ""} onClick={() => onRecipeMode("uniform")}>Uniform batch</button>
        <button type="button" disabled={firmwareProfile === "xyz"} aria-pressed={recipeMode === "mixed"} className={recipeMode === "mixed" ? "active" : ""} onClick={() => onRecipeMode("mixed")}>Mixed-size batch</button>
      </div>
      {recipeMode === "uniform" ? (
        <section className="dosa-one-panel">
          <div className="dosa-one-section-heading"><h3>How many?</h3><span>Up to 3 dosas per batch</span></div>
          <div className="dosa-one-quantity-options">
            {[1, 2, 3].map((value) => <button key={value} type="button" className={quantity === value ? "selected" : ""} aria-pressed={quantity === value} onClick={() => onQuantity(value)}><strong>{value}</strong><span>{value === 1 ? "Dosa" : "Dosas"}</span></button>)}
          </div>
          <div className="dosa-one-section-heading"><h3>Choose a size</h3><span>Actual recipe diameter</span></div>
          <div className="dosa-one-size-options">
            {Object.keys(sizeConfig).map((size) => <DosaSizeTile sizeConfig={sizeConfig} key={size} size={size} selected={uniformSize === size} onClick={() => onUniformSize(size)} />)}
          </div>
        </section>
      ) : (
        <section className="dosa-one-panel">
          <div className="dosa-one-section-heading"><h3>Choose each dosa size</h3><span>Change any item without resetting the rest</span></div>
          <div className="dosa-one-mixed-list">
            {Array.from({ length: quantity }, (_, index) => (
              <div className="dosa-one-mixed-row" key={index}><strong>Dosa {index + 1}</strong>
                <div>{Object.keys(sizeConfig).map((size) => <button key={size} type="button" aria-pressed={mixedSizes[index] === size} className={mixedSizes[index] === size ? "selected" : ""} onClick={() => onMixedSize(index, size)}>{size}<small>{sizeConfig[size].diameterMm} mm</small></button>)}</div>
              </div>
            ))}
          </div>
        </section>
      )}
      <TawaPreview firmwareProfile={firmwareProfile} sizes={sizes} />
      <div className="dosa-one-continue-row"><span>{sizes.length} dosa{sizes.length === 1 ? "" : "s"} · {sizes.join(" / ")}</span><button type="button" className="dosa-one-button primary" onClick={onReview}>Review order <ArrowRight size={17} /></button></div>
    </div>
  );
}

function ReviewPage({ firmwareProfile, sizes, recipeMode, mode, connected, controllerVerified, calibration, machineStatus, operationPending, recoveryRequired, timingEstimate, onBack, onStart }) {
  const sizeConfig = sizesForFirmware(firmwareProfile);
  return (
    <div className="dosa-one-page">
      <PageIntro page="Review"><p>Recipe values and dimensions are taken from the verified firmware configuration.</p></PageIntro>
      <div className="dosa-one-review-grid">
        <section className="dosa-one-panel">
          <span className="dosa-one-eyebrow">YOUR ORDER</span>
          {sizes.map((size, index) => <div className="dosa-one-order-line" key={`${size}-${index}`}><span>Dosa {index + 1}</span><strong>{size} · Ø{sizeConfig[size].diameterMm} mm</strong><small>{sizeConfig[size].nominalDispenseMs} ms batter</small></div>)}
          <div className="dosa-one-order-total"><span>Total nominal batter time</span><strong>{(recipeDispenseMs(sizes, firmwareProfile) / 1000).toFixed(2)} s</strong></div>
          <p className="dosa-one-disclaimer">Dispensing time only; motion and homing duration vary. {timingEstimate
            ? `Estimated preparation time from successful matching batches: ${(timingEstimate / 1000 / 60).toFixed(1)} min.`
            : "Estimating preparation time · no matching successful timing history yet."}</p>
        </section>
        <TawaPreview firmwareProfile={firmwareProfile} sizes={sizes} />
      </div>
      <div className="dosa-one-interlock-list">
        <span className={connected && (mode === "mock" || controllerVerified) ? "ok" : ""}><Check size={16} /> {mode === "mock" ? "Preview transport active" : controllerVerified ? "Controller verified by PING" : "Controller not verified"}</span>
        <span className={calibration === "valid" ? "ok" : ""}><Check size={16} /> {mode === "mock"
          ? calibration === "valid" ? "Preview centre simulated" : "Preview centre not set"
          : calibration === "valid" ? "Saved calibration valid" : "Saved calibration unavailable"}</span>
        <span className={!operationPending && machineStatus === "Ready" ? "ok" : ""}><Check size={16} /> {operationPending ? "Machine operation locked" : machineStatus}</span>
      </div>
      <div className="dosa-one-continue-row"><button type="button" className="dosa-one-button subtle" onClick={onBack}><ArrowLeft size={17} /> Edit recipe</button><button type="button" className="dosa-one-button primary" onClick={onStart} disabled={!connected || (mode === "serial" && !controllerVerified) || calibration !== "valid" || operationPending || recoveryRequired || machineStatus !== "Ready"}><CookingPot size={18} /> Start cooking</button></div>
      <small className="dosa-one-command-note">Command preview: <code>{mode === "serial" && !firmwareProfile ? "Awaiting HSTAT" : buildDosaCommand(sizes, recipeMode, firmwareProfile ?? "dashboard")}</code></small>
    </div>
  );
}

function LiveCookingPage({ firmwareProfile, sizes, currentDosa, completedDosas, activeStage, machineStatus, progress, operationPending, operationEndedAt, recoveryRequired, calibration, onContinue, onReadiness, onStop, elapsedSeconds }) {
  if (!operationPending && !operationEndedAt) {
    const needsReadiness = recoveryRequired || calibration !== "valid";
    return (
      <div className="dosa-one-page">
        <PageIntro page="Live Cooking" eyebrowOverride="CYCLE STATUS" titleOverride="No active cooking cycle">
          <p>{recoveryRequired
            ? "The controller state is uncertain. Restore a verified safe state before starting another batch."
            : calibration !== "valid"
              ? "Calibrate the machine and verify its saved centre before choosing a recipe."
              : "Live controller-confirmed stages and dosa progress will appear here after a batch is accepted."}</p>
        </PageIntro>
        <TawaPreview firmwareProfile={firmwareProfile} sizes={sizes} />
        <section className="dosa-one-panel dosa-one-empty-cycle">
          <Flame size={27} />
          <strong>{recoveryRequired ? "Machine recovery required" : calibration !== "valid" ? "Calibration required" : "Ready when you are"}</strong>
          <span>{recoveryRequired
            ? "Review the connection, calibration, and axis status before retrying."
            : calibration !== "valid"
              ? "Use the Readiness page to check the controller and establish a saved centre."
              : "Choose a recipe and start from Order Review. The selected page will stay open while the machine runs."}</span>
          {needsReadiness
            ? <button type="button" className="dosa-one-button secondary" onClick={onReadiness}><ShieldCheck size={17} /> {recoveryRequired ? "Open readiness" : "Prepare machine"}</button>
            : <button type="button" className="dosa-one-button primary" onClick={onContinue}><CookingPot size={17} /> Choose a recipe</button>}
        </section>
      </div>
    );
  }
  const stageCopy = {
    "Awaiting controller confirmation": "Waiting for the controller to acknowledge the batch.",
    "Safety countdown": "Preparing your machine…",
    "XYZ homing": "Finding the perfect starting position.",
    "Returning to saved centre": "Restoring your saved centre.",
    "Nozzle Positioning": "Moving the nozzle to the dosa centre.",
    "Batter Dispensing": "Pouring fresh batter.",
    "Spreader Positioning": "Moving the spreader into position.",
    "Lowering spreader": "Preparing the spreading mechanism.",
    "Spiral Spreading": "Spreading your dosa with precision.",
    "Raising spreader": "Lifting the spreading mechanism.",
    "Returning to Start Position": "Returning to the starting position.",
    "Moving to next dosa": "Preparing your next dosa.",
    Completed: "Your batch is complete and the machine has returned to its start position.",
  };
  const mins = String(Math.floor(elapsedSeconds / 60)).padStart(2, "0");
  const secs = String(elapsedSeconds % 60).padStart(2, "0");
  return (
    <div className="dosa-one-page">
      <PageIntro page="Live Cooking"><p>{stageCopy[activeStage] || (machineStatus === "Awaiting controller" ? "Awaiting controller confirmation." : "Only controller-confirmed stages are shown here.")}</p></PageIntro>
      <div className="dosa-one-cooking-layout">
        <div><TawaPreview firmwareProfile={firmwareProfile} sizes={sizes} currentDosa={currentDosa} completedDosas={completedDosas} /></div>
        <aside className="dosa-one-cooking-panel">
          <span className="dosa-one-eyebrow">BATCH PROGRESS</span>
          <strong className="dosa-one-cooking-count">{currentDosa || "—"}<small> / {sizes.length}</small></strong>
          <div className="dosa-one-progress"><span style={{ width: `${progress ?? 0}%` }} /></div>
          <div className="dosa-one-live-stage"><Flame size={20} /><span><small>CURRENT ACTIVITY</small><strong>{activeStage || machineStatus}</strong></span></div>
          <div className="dosa-one-live-stage"><Timer size={20} /><span><small>ELAPSED</small><strong>{mins}:{secs}</strong></span></div>
          {sizes.map((size, index) => <div className="dosa-one-dose-state" key={`${size}-${index}`}><span>Dosa {index + 1} · {size}</span><strong>{index + 1 <= completedDosas ? "Completed" : index + 1 === currentDosa ? "In progress" : "Pending"}</strong></div>)}
          <button type="button" className="dosa-one-button danger" onClick={onStop}><Zap size={18} /> STOP</button>
          <small className="dosa-one-safety-note">Software STOP is not a replacement for the machine's physical emergency stop.</small>
        </aside>
      </div>
    </div>
  );
}

function CompletionPage({ firmwareProfile, mode, sizes, elapsedSeconds, operationEndedAt, onAnother, onHome }) {
  const sizeConfig = sizesForFirmware(firmwareProfile);
  if (!operationEndedAt) {
    return (
      <div className="dosa-one-page dosa-one-completion">
        <PageIntro page="Completion" eyebrowOverride="BATCH STATUS" titleOverride="No completed batch">
          <p>No completed batch to show. Completion appears only after a confirmed cycle result.</p>
        </PageIntro>
        <section className="dosa-one-panel dosa-one-empty-completion">
          <CircleHelp size={28} />
          <strong>Awaiting a completed batch</strong>
          <span>Start a batch from Order Review. If the machine is disconnected or stopped, this page will not report success.</span>
          <button type="button" className="dosa-one-button secondary" onClick={onHome}><House size={17} /> Back to welcome</button>
        </section>
      </div>
    );
  }
  return (
    <div className="dosa-one-page dosa-one-completion">
      <div className="completion-mark"><CheckCircle2 size={44} /></div>
      <PageIntro
        page="Completion"
        eyebrowOverride={mode === "mock" ? "PREVIEW COMPLETE" : undefined}
        titleOverride={mode === "mock" ? "Simulation cycle finished." : undefined}
      >
        <p>{mode === "mock"
          ? "The preview cycle completed in simulation. No physical machine was operated."
          : "The controller confirmed batch completion and return to the initial position."}</p>
      </PageIntro>
      <div className="dosa-one-completion-cards">
        <strong>{sizes.length}<small>{mode === "mock" ? " DOSAS IN PREVIEW" : " DOSAS MADE"}</small></strong>
        <strong>{(elapsedSeconds / 60).toFixed(1)}<small> MINUTES</small></strong>
        <strong>{mode === "mock" ? "PREVIEW" : "CENTRE"}<small>{mode === "mock" ? " SIMULATED" : " RESTORED"}</small></strong>
      </div>
      <div className="dosa-one-completion-sizes">{sizes.map((size, index) => <span key={`${size}-${index}`}><CheckCircle2 size={18} /> Dosa {index + 1} · {size} · Ø{sizeConfig[size].diameterMm} mm</span>)}</div>
      <div className="dosa-one-continue-row"><button type="button" className="dosa-one-button secondary" onClick={onHome}><House size={17} /> Home</button><button type="button" className="dosa-one-button primary" onClick={onAnother}><RotateCcw size={17} /> Prepare another order</button></div>
    </div>
  );
}

function DiagnosticsPage({ canRestore, mode, firmwareProfile, connected, controllerVerified, serialSupported, onConnect, onModeChange, axisStatus, machineStatus, calibration, operationPending, activeStage, logs, onClearLogs, onCommand, timings, onCenter }) {
  return (
    <div className="dosa-one-page dosa-one-diagnostics">
      <PageIntro page="Diagnostics"><p>Engineering tools are separated from customer order flow. Motion commands remain interlocked.</p></PageIntro>
      <section className="dosa-one-panel">
        <div className="dosa-one-section-heading"><h3>Verified firmware commands</h3><span>All commands are sent as one newline-terminated line.</span></div>
        <div className="dosa-one-command-grid">
          <button type="button" onClick={() => onCommand("PING")} disabled={!connected || operationPending}>PING · Verify controller</button>
          <button type="button" onClick={() => onCommand("HSTAT")} disabled={!connected || !controllerVerified || operationPending}>HSTAT · Calibration status</button>
          <button type="button" onClick={() => onCommand("HOME")} disabled={!connected || !controllerVerified || !canRestore || operationPending}>HOME · Restore centre</button>
          <button type="button" onClick={onCenter} disabled={!connected || !controllerVerified || operationPending || (mode === "serial" && !firmwareProfile)}>{firmwareProfile === "xyz" ? "CENTER + PY" : "CENTER"} · Teach centre</button>
          <button type="button" onClick={() => onCommand(firmwareProfile === "xyz" ? "SPIRAL" : "SPIRAL SMALL")} disabled={!connected || !controllerVerified || calibration !== "valid" || machineStatus !== "Ready" || operationPending}>{firmwareProfile === "xyz" ? "SPIRAL" : "SPIRAL SMALL"} · Dry test</button>
          <button type="button" onClick={() => onCommand("SPIRAL MIX SMALL MEDIUM LARGE")} hidden={firmwareProfile === "xyz"} disabled={!connected || !controllerVerified || calibration !== "valid" || machineStatus !== "Ready" || operationPending}>SPIRAL MIX · Dry test</button>
        </div>
        <button type="button" className="dosa-one-button danger diagnostic-stop" onClick={() => onCommand("STOP")} disabled={!connected}>STOP · software control</button>
      </section>
      <section className="dosa-one-panel">
        <div className="dosa-one-section-heading"><h3>Controller timing reports</h3><span>Firmware-reported values · milliseconds</span></div>
        {Object.keys(timings).length
          ? <div className="dosa-one-timing-grid">{Object.entries(timings).map(([name, value]) => <div key={name}><span>{name.replaceAll("_", " ")}</span><strong>{value} ms</strong></div>)}</div>
          : <p>No timing report received yet.</p>}
      </section>
      <LiveMonitoringPage machineStatus={machineStatus} axisStatus={axisStatus} calibration={calibration} mode={mode} connected={connected} activeStage={activeStage} />
      <SerialMonitorPage entries={logs} onClear={onClearLogs} mode={mode} connected={connected} />
      <SettingsPage mode={mode} connected={connected} controllerVerified={controllerVerified} serialSupported={serialSupported} onConnect={onConnect} onModeChange={onModeChange} />
    </div>
  );
}

export default function DosaOnePage(props) {
  const {
    page, sizes, recipeMode, quantity, uniformSize, mixedSizes,
    onRecipeMode, onQuantity, onUniformSize, onMixedSize,
  } = props;
  const [elapsedSeconds, setElapsedSeconds] = useState(0);
  useEffect(() => {
    if (!props.operationStartedAt) return undefined;
    const update = () => setElapsedSeconds(Math.max(0, Math.floor(((props.operationEndedAt || Date.now()) - props.operationStartedAt) / 1000)));
    update();
    if (props.operationEndedAt) return undefined;
    const interval = window.setInterval(update, 1000);
    return () => window.clearInterval(interval);
  }, [props.operationStartedAt, props.operationEndedAt]);

  if (page === "Welcome") return <WelcomePage {...props} />;
  if (page === "Readiness") return <ReadinessPage {...props} />;
  if (page === "Customize") return <CustomizePage
    {...props}
    sizes={sizes}
    recipeMode={recipeMode}
    quantity={quantity}
    uniformSize={uniformSize}
    mixedSizes={mixedSizes}
    onRecipeMode={onRecipeMode}
    onQuantity={onQuantity}
    onUniformSize={onUniformSize}
    onMixedSize={onMixedSize}
  />;
  if (page === "Review") return <ReviewPage {...props} sizes={sizes} recipeMode={recipeMode} />;
  if (page === "Live Cooking") return <LiveCookingPage {...props} sizes={sizes} elapsedSeconds={elapsedSeconds} />;
  if (page === "Digital Twin") {
    return (
      <Suspense fallback={<div className="digital-twin-loading">Loading CAD digital twin…</div>}>
        <DosaDigitalTwinPage {...props} sizes={sizes} />
      </Suspense>
    );
  }
  if (page === "Completion") return <CompletionPage {...props} sizes={sizes} elapsedSeconds={elapsedSeconds} />;
  return <DiagnosticsPage {...props} />;
}
