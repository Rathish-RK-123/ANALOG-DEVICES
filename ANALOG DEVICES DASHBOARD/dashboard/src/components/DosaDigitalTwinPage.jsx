import { useEffect, useMemo, useRef, useState } from "react";
import { Canvas, useFrame, useThree } from "@react-three/fiber";
import { OrbitControls, useGLTF } from "@react-three/drei";
import * as THREE from "three";
import {
  Activity, Box, Camera, CheckCircle2, CircleHelp, Expand, RotateCcw,
  ShieldAlert, Sparkles, Target, Wifi,
} from "lucide-react";
import { prepareTwinRig } from "../services/twinRig.js";
import robotAsset from "../assets/dosa-robot-assembly.glb?url";
import { clearGapForFirmware, sizesForFirmware } from "../services/recipeConfig.js";
import {
  FIRMWARE_AXIS_MAPPING,
  FIRMWARE_COOKING_CENTER,
  VISUAL_DROP_M,
  getEstimatedDosePose,
  getFirmwareDosaCenters,
} from "../services/digitalTwinConfig.js";

import { makePath, samplePath, transfer } from "../services/twinMotion.js";

const VIEW_PRESETS = {
  Isometric: { direction: [1, 0.78, 1] },
  Top: { direction: [0, 1, 0.001] },
  Front: { direction: [0, 0.16, 1] },
  Side: { direction: [1, 0.16, 0] },
};

const MOVING_STAGES = new Set([
  "XYZ homing",
  "Returning to saved centre",
  "Nozzle Positioning",
  "Batter Dispensing",
  "Spreader Positioning",
  "Lowering spreader",
  "Spiral Spreading",
  "Raising spreader",
  "Returning to Start Position",
]);

function isMotionStage(stage) {
  return MOVING_STAGES.has(stage) || /^Moving to Dosa \d+$/.test(stage || "");
}

function isHalted(machineStatus, activeStage, motionFrozen, connected) {
  return motionFrozen
    || !connected
    || ["Stopped", "Error", "Unknown", "Recovery required"].includes(machineStatus)
    || /stop|connection lost|controller reset|fault/i.test(activeStage || "");
}

function CameraPreset({ view, resetCamera, controlsRef, fitBounds }) {
  const { camera, size } = useThree();

  useEffect(() => {
    const preset = VIEW_PRESETS[view] ?? VIEW_PRESETS.Isometric;
    const hasFitBounds = fitBounds
      && fitBounds.center?.every(Number.isFinite)
      && Number.isFinite(fitBounds.radius)
      && fitBounds.radius > 0;
    const center = hasFitBounds
      ? new THREE.Vector3(...fitBounds.center)
      : new THREE.Vector3(0, -0.04, 0);
    const direction = new THREE.Vector3(...preset.direction).normalize();
    const radius = hasFitBounds ? fitBounds.radius : 0.7;
    const verticalFov = THREE.MathUtils.degToRad(camera.fov) / 2;
    const horizontalFov = Math.atan(
      Math.tan(verticalFov) * size.width / Math.max(size.height, 1),
    );
    const limitingFov = Math.max(0.1, Math.min(verticalFov, horizontalFov));
    const distance = radius / Math.sin(limitingFov) * 1.18;

    camera.up.set(0, 1, 0);
    if (view === "Top") camera.up.set(0, 0, -1);
    camera.position.copy(center).addScaledVector(direction, distance);
    camera.lookAt(center);
    camera.updateProjectionMatrix();
    if (controlsRef.current) {
      controlsRef.current.target.copy(center);
      controlsRef.current.update();
    }
  }, [camera, controlsRef, fitBounds, resetCamera, size.height, size.width, view]);

  const radius = fitBounds?.radius ?? 0.7;
  return (
    <OrbitControls
      ref={controlsRef}
      makeDefault
      enableDamping
      dampingFactor={0.075}
      minDistance={radius * 0.6}
      maxDistance={radius * 5}
      maxPolarAngle={Math.PI * 0.49}
      target={fitBounds?.center ?? [0, -0.04, 0]}
    />
  );
}

function RobotModel({
  mode,
  firmwareProfile,
  connected,
  operationPending,
  operationStarted,
  activeStage,
  calibration,
  machineStatus,
  motionFrozen,
  currentDosa,
  sizes,
  doseCenters = [],
  motionStart, path, completedDosas, dryRun,
  onAnchor,
  onFitBounds,
}) {
  const { scene: template, parser } = useGLTF(robotAsset);
  // Keep joint transforms local when leaving and reopening the twin mid-cycle.
  const scene = useMemo(() => template.clone(true), [template]);
  const motion = useRef({});
  const anchorReady = useRef(false);

  useEffect(() => {
    const materials = new Set();
    scene.traverse((object) => {
      if (!object.isMesh) return;

      const brighten = (material) => {
        const clone = material.clone();
        materials.add(clone);
        clone.side = THREE.DoubleSide;
        if (clone.color) clone.color.multiplyScalar(1.12);
        if (typeof clone.roughness === "number") clone.roughness = Math.max(clone.roughness, 0.48);
        return clone;
      };
      object.material = Array.isArray(object.material)
        ? object.material.map(brighten)
        : brighten(object.material);
    });

    motion.current = prepareTwinRig(scene, parser.associations);
    const { jointX } = motion.current;

    const cleanup = () => materials.forEach((material) => material.dispose());
    if (anchorReady.current) return cleanup;
    scene.updateMatrixWorld(true);
    const cup = scene.getObjectByName("BIG_CUP");
    const toolBounds = cup ? new THREE.Box3().setFromObject(cup) : null;
    const base = jointX?.getWorldPosition(new THREE.Vector3()) ?? new THREE.Vector3();
    const bounds = new THREE.Box3().setFromObject(scene);
    const anchor = {
      baseX: base.x,
      baseZ: base.z,
      x: base.x - FIRMWARE_COOKING_CENTER.x / 1000,
      z: base.z + FIRMWARE_COOKING_CENTER.y / 1000,
      y: (toolBounds?.min.y ?? scene.getObjectByName("EndEffector")?.getWorldPosition(new THREE.Vector3()).y ?? bounds.min.y) - VISUAL_DROP_M,
    };
    // The measured outlet bore is 18 mm above the cup bottom in the exported pose.
    anchor.outletHeight = VISUAL_DROP_M + 0.018;
    onAnchor(anchor);
    for (const x of [anchor.x - 0.32, anchor.x + 0.32]) {
      for (const z of [anchor.z - 0.32, anchor.z + 0.32]) {
        bounds.expandByPoint(new THREE.Vector3(x, anchor.y - 0.12, z));
        bounds.expandByPoint(new THREE.Vector3(x, anchor.y + 0.38, z));
      }
    }
    const sphere = bounds.getBoundingSphere(new THREE.Sphere());
    onFitBounds({ center: sphere.center.toArray(), radius: sphere.radius });
    anchorReady.current = true;
    return cleanup;
  }, [onAnchor, onFitBounds, scene, parser]);

  useFrame((_, delta) => {
    const { jointX, jointZ, carriage, homeY, metresPerUnit } = motion.current;
    if (!jointX || !jointZ || !carriage) return;
    if (isHalted(machineStatus, activeStage, motionFrozen, connected)) return;

    const active = operationPending && (operationStarted || calibration === "calibrating");
    const center = (index, tool = "spreader") => getEstimatedDosePose(sizes, index, tool, doseCenters, firmwareProfile);
    let pose = calibration === "valid" ? center(1) : { jointX: 0, jointZ: 0, vertical: 0 };
    const stage = activeStage || "";
    const stageElapsed = Math.max(0, performance.now() - motionStart);
    const doseMatch = stage.match(/Dosa\s+(\d+)/i);
    const doseIndex = doseMatch
      ? Number(doseMatch[1])
      : Math.min(Math.max(currentDosa || 1, 1), sizes.length);

    // Homing messages carry limit states, not angles. Hold the last rendered
    // pose until the firmware confirms return to the centre.
    if (active && ["XYZ homing", "Returning to saved centre"].includes(stage)) return;
    if (active && isMotionStage(stage)) {
      const base = stage === "Spiral Spreading" ? path?.[0] : center(doseIndex);
      if (!base) return;
      const rim = path?.at(-1) ?? base;
      pose = { ...base };
      if (["Nozzle Positioning", "Batter Dispensing", "Spreader Positioning"].includes(stage) && !dryRun) {
        const nozzle = center(doseIndex, "nozzle");
        if (!nozzle) return;
        pose = stage === "Batter Dispensing" ? nozzle
          : stage === "Nozzle Positioning" ? transfer(base, nozzle, stageElapsed, 350)
          : transfer(nozzle, base, stageElapsed, 350);
      } else if (stage === "Lowering spreader") {
        pose = { ...base, vertical: -VISUAL_DROP_M * Math.min(stageElapsed / 650, 1) };
      } else if (stage === "Spiral Spreading") {
        pose = samplePath(path, stageElapsed, mode === "mock");
        if (!pose) return;
        pose.vertical = dryRun ? 0 : -VISUAL_DROP_M;
      } else if (stage === "Raising spreader") {
        pose = { ...rim, vertical: -VISUAL_DROP_M * Math.max(1 - stageElapsed / 650, 0) };
      } else if (stage === "Returning to Start Position") {
        if (completedDosas >= sizes.length) {
          let remaining = stageElapsed;
          for (let i = doseIndex; i > 1; i--) {
            pose = transfer(center(i), center(i - 1), remaining, i === 2 ? 2000 : 600);
            if (!pose || remaining <= pose.duration) break;
            remaining -= pose.duration;
          }
        } else {
          pose = transfer(rim, base, stageElapsed, 2000);
        }
      } else if (doseMatch && doseIndex > 1) {
        pose = transfer(center(doseIndex - 1), base, stageElapsed, 600);
      }
    }

    // Timed trajectories already interpolate. Filtering them again introduces phase lag.
    const blend = active && isMotionStage(stage) && stage !== "XYZ homing"
      && stage !== "Returning to saved centre" ? 1 : 1 - Math.exp(-delta * 12);
    if (!pose) return;
    if (![pose.jointX, pose.jointZ, pose.vertical].every(Number.isFinite)) return;
    jointX.rotation.y += (pose.jointX - jointX.rotation.y) * blend;
    jointZ.rotation.y += (pose.jointZ - jointZ.rotation.y) * blend;
    carriage.position.y += (homeY + pose.vertical / metresPerUnit - carriage.position.y) * (1 - Math.exp(-delta * 12));
  });

  return <primitive object={scene} />;
}

function DosaDisc({ center, radius, state, spreadProgress, dispenseProgress }) {
  if (state === "pending") {
    return (
      <mesh position={[center.x, center.y + 0.001, center.z]} rotation={[-Math.PI / 2, 0, 0]}>
        <ringGeometry args={[radius * 0.95, radius, 72]} />
        <meshBasicMaterial color="#a6b0bd" transparent opacity={0.45} />
      </mesh>
    );
  }
  const active = state === "dispensing" || state === "spreading";
  const scale = state === "dispensing"
    ? 0.18 + dispenseProgress * 0.16
    : state === "spreading" ? 0.35 + spreadProgress * 0.65 : 1;
  const color = state === "completed" ? "#bd793b" : "#c78949";

  return (
    <group position={[center.x, center.y + 0.001, center.z]} scale={scale}>
      <mesh rotation={[-Math.PI / 2, 0, 0]} receiveShadow>
        <circleGeometry args={[radius, 72]} />
        <meshStandardMaterial color={color} roughness={0.82} metalness={0.02} />
      </mesh>
      <mesh position={[0, 0.001, 0]} rotation={[-Math.PI / 2, 0, 0]}>
        <ringGeometry args={[radius * 0.94, radius, 72]} />
        <meshStandardMaterial color={active ? "#f0bc72" : "#e0a45f"} roughness={0.76} />
      </mesh>
      {state === "completed" && (
        <mesh position={[0, 0.002, 0]} rotation={[-Math.PI / 2, 0, 0]}>
          <ringGeometry args={[radius * 1.01, radius * 1.045, 72]} />
          <meshBasicMaterial color="#10b981" transparent opacity={0.9} />
        </mesh>
      )}
    </group>
  );
}

function BatterFlow({ center, anchorY, height }) {
  const dropOne = useRef(null);
  const dropTwo = useRef(null);

  useFrame(({ clock }) => {
    const cycle = 1 - (clock.elapsedTime * 2) % 1;
    if (dropOne.current) dropOne.current.position.y = anchorY + cycle * height;
    if (dropTwo.current) dropTwo.current.position.y = anchorY + ((cycle + 0.5) % 1) * height;
  });

  return (
    <group>
      <mesh position={[center.x, anchorY + height / 2, center.z]}>
        <cylinderGeometry args={[0.0035, 0.008, height, 12]} />
        <meshStandardMaterial color="#e5c181" transparent opacity={0.72} roughness={0.4} />
      </mesh>
      <mesh ref={dropOne} position={[center.x, anchorY + 0.03, center.z]}>
        <sphereGeometry args={[0.006, 10, 8]} />
        <meshStandardMaterial color="#edcf98" transparent opacity={0.9} roughness={0.38} />
      </mesh>
      <mesh ref={dropTwo} position={[center.x, anchorY + height, center.z]}>
        <sphereGeometry args={[0.0045, 10, 8]} />
        <meshStandardMaterial color="#edcf98" transparent opacity={0.82} roughness={0.38} />
      </mesh>
    </group>
  );
}

function CookingSurface({
  anchor,
  sizes,
  currentDosa,
  completedDosas,
  activeStage,
  operationPending,
  motionFrozen,
  connected,
  spreadProgress,
  dispenseProgress,
  doseCenters = [],
  firmwareProfile,
  dryRun,
}) {
  const centers = useMemo(() => {
    const configured = getFirmwareDosaCenters(sizes, firmwareProfile);
    const resolved = configured.map((center) => {
      const reported = doseCenters.find((entry) => entry.index === center.index);
      return {
        ...center,
        workspaceXmm: Number.isFinite(reported?.xMm) ? reported.xMm : center.workspaceXmm,
        workspaceYmm: Number.isFinite(reported?.yMm) ? reported.yMm : center.workspaceYmm,
      };
    });
    return resolved;
  }, [doseCenters, sizes, firmwareProfile]);

  if (!anchor) return null;
  const halted = isHalted("Making Dosa", activeStage, motionFrozen, connected);
  const currentStage = !halted && operationPending
    ? activeStage === "Batter Dispensing"
      ? "dispensing"
      : ["Spiral Spreading", "Raising spreader", "Returning to Start Position"].includes(activeStage)
        ? "spreading"
        : null
    : null;
  const first = centers[0];
  const last = centers.at(-1);
  const plateX = anchor.baseX - (first.workspaceXmm + last.workspaceXmm) / 2000;
  const plateZ = anchor.baseZ + (first.workspaceYmm + last.workspaceYmm) / 2000;
  const batterCenter = centers.find((center) => center.index === currentDosa);

  return (
    <group>
      <mesh position={[plateX, anchor.y - 0.02, plateZ]} receiveShadow castShadow>
        <cylinderGeometry args={[0.29, 0.3, 0.025, 96]} />
        <meshStandardMaterial color="#252b32" roughness={0.44} metalness={0.72} />
      </mesh>
      <mesh position={[plateX, anchor.y - 0.005, plateZ]} rotation={[-Math.PI / 2, 0, 0]} receiveShadow>
        <circleGeometry args={[0.285, 96]} />
        <meshStandardMaterial color="#11171d" roughness={0.62} metalness={0.42} />
      </mesh>
      {centers.map((center) => {
        const isCompleted = center.index <= completedDosas;
        const isCurrent = center.index === currentDosa;
        const state = dryRun ? "pending" : isCompleted
          ? "completed"
          : isCurrent && currentStage
            ? currentStage
            : "pending";
        const diameter = (firmwareProfile === "xyz" && dryRun ? 96 : sizesForFirmware(firmwareProfile)[center.size].diameterMm) / 1000;
        return (
          <DosaDisc
            key={center.index}
            center={{
              x: anchor.baseX - center.workspaceXmm / 1000,
              y: anchor.y,
              z: anchor.baseZ + center.workspaceYmm / 1000,
            }}
            radius={diameter / 2}
            state={state}
            spreadProgress={state === "spreading" && activeStage !== "Spiral Spreading" ? 1 : spreadProgress}
            dispenseProgress={dispenseProgress}
          />
        );
      })}
      {!dryRun && currentStage === "dispensing" && batterCenter && (
        <BatterFlow
          center={{
            x: anchor.baseX - batterCenter.workspaceXmm / 1000,
            z: anchor.baseZ + batterCenter.workspaceYmm / 1000,
          }}
          anchorY={anchor.y}
          height={anchor.outletHeight}
        />
      )}
      <mesh position={[plateX, anchor.y - 0.039, plateZ]} receiveShadow>
        <cylinderGeometry args={[0.31, 0.32, 0.012, 96]} />
        <meshStandardMaterial color="#12171d" roughness={0.86} metalness={0.28} />
      </mesh>
    </group>
  );
}

function TwinScene({ props, anchor, setAnchor, fitBounds, setFitBounds, view, resetCamera, controlsRef, spreadProgress, dispenseProgress }) {
  return (
    <>
      <color attach="background" args={["#111923"]} />
      <ambientLight intensity={1.35} />
      <hemisphereLight args={["#edf6ff", "#384659", 1.65]} />
      <directionalLight position={[1.3, 2.2, 1.1]} intensity={3.5} />
      <pointLight position={[-1.2, 0.75, -0.7]} color="#a9d8ff" intensity={1.75} />
      <pointLight position={[0.9, 0.4, -0.9]} color="#ffd18c" intensity={1.1} />
      <RobotModel {...props} onAnchor={setAnchor} onFitBounds={setFitBounds} />
      <CookingSurface
        anchor={anchor}
        sizes={props.sizes}
        currentDosa={props.currentDosa}
        completedDosas={props.completedDosas}
        activeStage={props.activeStage}
        operationPending={props.operationPending}
        motionFrozen={props.motionFrozen}
        connected={props.connected}
        spreadProgress={spreadProgress}
        dispenseProgress={dispenseProgress}
        doseCenters={props.doseCenters}
        firmwareProfile={props.firmwareProfile}
        dryRun={props.dryRun}
      />
      <CameraPreset view={view} resetCamera={resetCamera} controlsRef={controlsRef} fitBounds={fitBounds} />
    </>
  );
}

export default function DosaDigitalTwinPage(props) {
  const [view, setView] = useState("Isometric");
  const [resetCamera, setResetCamera] = useState(0);
  const [anchor, setAnchor] = useState(null);
  const [fitBounds, setFitBounds] = useState(null);
  const [fullscreenError, setFullscreenError] = useState("");
  const stageStartedAt = props.motionStart;
  const [stageElapsed, setStageElapsed] = useState(0);
  const viewportRef = useRef(null);
  const controlsRef = useRef(null);
  const sizes = props.sizes?.length ? props.sizes : ["MEDIUM"];
  const activeMotion = props.operationPending
    && (props.operationStarted || props.calibration === "calibrating")
    && isMotionStage(props.activeStage)
    && !isHalted(props.machineStatus, props.activeStage, props.motionFrozen, props.connected);
  const path = useMemo(() => makePath(sizes, props.currentDosa || 1, props.doseCenters, props.firmwareProfile, props.dryRun),
    [sizes, props.currentDosa, props.doseCenters, props.firmwareProfile, props.dryRun]);
  const dispenseDuration = Number(props.timings?.DISPENSE_CURRENT) > 0
    ? Number(props.timings.DISPENSE_CURRENT)
    : 3000;
  const sourceLabel = props.motionFrozen
    ? "ANIMATION PAUSED · STOP OR DISCONNECT"
    : props.mode === "mock"
      ? "SIMULATION ONLY · STAGE-BASED ESTIMATE"
      : props.connected
        ? "LIVE STAGES · JOINT POSES ESTIMATED"
        : "HARDWARE DISCONNECTED · STATIC CAD";

  useEffect(() => {
    if (!activeMotion || !["Spiral Spreading", "Batter Dispensing"].includes(props.activeStage)) return;
    const update = () => setStageElapsed(Math.max(0, performance.now() - stageStartedAt));
    update();
    const timer = window.setInterval(update, 50);
    return () => window.clearInterval(timer);
  }, [activeMotion, props.activeStage, stageStartedAt]);

  const estimatedSpread = activeMotion && props.activeStage === "Spiral Spreading"
    ? (samplePath(path, stageElapsed, props.mode === "mock")?.spread ?? 0)
    : ["Raising spreader", "Returning to Start Position"].includes(props.activeStage)
      && !props.motionFrozen ? 1 : 0;
  const estimatedDispense = activeMotion && props.activeStage === "Batter Dispensing" && stageStartedAt
    ? Math.min(1, stageElapsed / dispenseDuration)
    : 0;

  const toggleFullscreen = async () => {
    setFullscreenError("");
    try {
      if (document.fullscreenElement) await document.exitFullscreen();
      else await viewportRef.current?.requestFullscreen();
    } catch (error) {
      setFullscreenError(`Fullscreen unavailable: ${error.message}`);
    }
  };

  const statusClass = props.machineStatus === "Error" || props.machineStatus === "Recovery required"
    ? "is-error"
    : props.operationPending
      ? "is-active"
      : props.connected
        ? "is-ready"
        : "is-offline";

  return (
    <div className="dosa-one-page digital-twin-page">
      <div className="dosa-one-page-intro">
        <span className="dosa-one-eyebrow"><Box size={15} /> CAD DIGITAL TWIN</span>
        <h2>Prototype digital twin</h2>
        <p>Assem2 mechanical assembly · MAX32690 EVKIT stage synchronization</p>
      </div>

      <section className="digital-twin-status" aria-label="Digital twin status">
        <div className={`digital-twin-state ${statusClass}`}>
          <span className="digital-twin-pulse" />
          <span><small>MACHINE STATE</small><strong>{props.machineStatus}</strong></span>
        </div>
        <div className="digital-twin-state">
          <Activity size={19} />
          <span><small>CONTROLLER STAGE</small><strong>{props.activeStage || "No active stage"}</strong></span>
        </div>
        <div className="digital-twin-state">
          <Target size={19} />
          <span><small>DOSA PROGRESS</small><strong>{props.completedDosas} complete · {props.currentDosa || "—"} / {props.totalDosas || sizes.length}</strong></span>
        </div>
        <div className="digital-twin-state">
          <Activity size={19} />
          <span><small>OVERALL PROGRESS</small><strong>{props.progress == null ? "—" : `${Math.round(props.progress)}%`}</strong></span>
        </div>
        <div className="digital-twin-source"><span>{sourceLabel}</span></div>
      </section>

      <section className="digital-twin-viewport-card">
        <header className="digital-twin-viewport-header">
          <div>
            <span className="dosa-one-eyebrow"><Sparkles size={14} /> ASSEMBLY VIEW</span>
            <h3>Mechanical assembly &amp; cooking surface</h3>
          </div>
          <div className="digital-twin-view-controls" role="group" aria-label="Camera view">
            {Object.keys(VIEW_PRESETS).map((preset) => (
              <button
                type="button"
                key={preset}
                className={view === preset ? "active" : ""}
                aria-pressed={view === preset}
                onClick={() => setView(preset)}
              >
                {preset}
              </button>
            ))}
            <button type="button" className="digital-twin-icon-button" onClick={() => setResetCamera((value) => value + 1)} aria-label="Reset camera" title="Reset camera">
              <RotateCcw size={17} />
            </button>
            <button type="button" className="digital-twin-icon-button" onClick={toggleFullscreen} aria-label="Toggle fullscreen" title="Toggle fullscreen">
              <Expand size={17} />
            </button>
          </div>
        </header>

        <div className="digital-twin-viewport" ref={viewportRef}>
          <Canvas
            camera={{ position: [1.4, 1.1, 1.4], fov: 40, near: 0.01, far: 30 }}
            dpr={[1, 1.25]}
            gl={{ antialias: true, alpha: false }}
          >
            <TwinScene
              props={{ ...props, sizes, path }}
              anchor={anchor}
              setAnchor={setAnchor}
              fitBounds={fitBounds}
              setFitBounds={setFitBounds}
              view={view}
              resetCamera={resetCamera}
              controlsRef={controlsRef}
              spreadProgress={estimatedSpread}
              dispenseProgress={estimatedDispense}
            />
          </Canvas>
          <div className="digital-twin-legend">
            <span><i className="legend-cad" /> CAD geometry</span>
            <span><i className="legend-estimate" /> Estimated movement</span>
            <span><i className="legend-dosa" /> Controller center targets</span>
          </div>
          {fullscreenError && <p className="digital-twin-inline-error" role="alert">{fullscreenError}</p>}
        </div>
      </section>

      <div className="digital-twin-detail-grid">
        <section className="dosa-one-panel digital-twin-detail-card">
          <div className="digital-twin-card-title"><Activity size={19} /><div><span className="dosa-one-eyebrow">MOTION MAP</span><h3>Firmware-to-model axes</h3></div></div>
          <div className="digital-twin-axis-list">
            {Object.entries(FIRMWARE_AXIS_MAPPING).map(([axis, mapping]) => (
              <div key={axis}><strong>{axis}</strong><span>{mapping}</span><small>{props.axisStatus?.[axis] || "Unreported"}</small></div>
            ))}
          </div>
          <p className="digital-twin-note"><CircleHelp size={15} /> Checked-in firmware maps X and Z to rotary joints and Y to vertical movement. It reports stages and limit states, not continuous encoder positions.</p>
        </section>

        <section className="dosa-one-panel digital-twin-detail-card">
          <div className="digital-twin-card-title"><Wifi size={19} /><div><span className="dosa-one-eyebrow">POSITION SOURCE</span><h3>{activeMotion ? "Estimated pose" : "Pose not reported"}</h3></div></div>
          <p>{props.motionFrozen
            ? "Pose animation is frozen immediately after STOP or disconnect. The controller does not report continuous joint positions, so the current physical pose is unknown."
            : props.connected
              ? activeMotion
                ? `The joints follow the controller-reported “${props.activeStage}” stage and dosa center targets using the CAD geometry. The displayed motion is estimated from those stages.`
                : "No active movement stage is reported. The model remains at its CAD reference pose."
              : props.mode === "mock"
                ? "Start the clearly labelled preview to explore stage-linked motion. No hardware status or physical operation is implied."
                : "Connect the controller to receive stage updates. The CAD model remains static while disconnected."}</p>
          <div className="digital-twin-progress-track" aria-label="Estimated spiral visualization progress">
            <span style={{ width: `${estimatedSpread * 100}%` }} />
          </div>
          <small className="digital-twin-subnote">
            {props.activeStage === "Spiral Spreading"
              ? "Spiral radius is estimated from elapsed stage time; the controller sends no spiral progress telemetry."
              : props.activeStage === "Batter Dispensing"
                ? "Batter flow is a stage-linked visual estimate, not a sensor measurement."
                : "Dosa positions use controller-reported workspace centers when available; the preview uses the same coordinates for the tool and the dosa surfaces."}
          </small>
        </section>
      </div>

      <section className="dosa-one-panel digital-twin-warning">
        <ShieldAlert size={20} />
        <p><strong>Validation limitation:</strong> The imported CAD pivot spacing and the firmware’s open-loop link values do not match closely enough to claim exact inverse kinematics or collision validation. Stage poses and batter/spread visuals are estimates only. Do not use this twin as a motion-safety or workspace-clearance check.</p>
      </section>

      <div className="digital-twin-recipe-line">
        <span><Camera size={16} /> {sizes.length} selected · {sizes.map((size) => `${size} Ø${sizesForFirmware(props.firmwareProfile)[size].diameterMm} mm`).join(" · ")}</span>
        <span><CheckCircle2 size={16} /> Firmware pitch: size-dependent, {clearGapForFirmware(props.firmwareProfile)} mm edge gap · center {FIRMWARE_COOKING_CENTER.x.toFixed(2)}, {FIRMWARE_COOKING_CENTER.y.toFixed(2)} mm</span>
      </div>
      <button type="button" className="dosa-one-button danger digital-twin-stop" onClick={props.onStop} disabled={!props.connected}>
        <ShieldAlert size={18} /> STOP · controller command
      </button>
      <small className="dosa-one-safety-note"><ShieldAlert size={15} /> Software STOP is not a replacement for the machine’s physical emergency stop. {props.mode === "mock" ? "Preview STOP does not reach hardware." : "Use the physical emergency stop if required."}</small>
      {props.errorMessage && <p className="dosa-one-inline-error" role="alert">{props.errorMessage}</p>}
    </div>
  );
}

useGLTF.preload(robotAsset);
