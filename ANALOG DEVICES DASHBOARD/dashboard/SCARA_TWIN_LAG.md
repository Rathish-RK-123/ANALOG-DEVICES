# SCARA digital twin lag during dosa runs

The dashboard now estimates motion from the MAX32690 stage start and the programmed motion profile. The controller sends stage messages and planned centres, without continuous joint feedback. The physical tracking error remains unmeasured.

## What caused the mismatch

| Finding | Dashboard change |
|---|---|
| The pose guard rejected nozzle, spreader and transfer targets because vertical was undefined. | Give planar poses a neutral carriage coordinate and validate all three coordinates. |
| Each frame filtered joint targets with rate 2.8 per second. A step took about 822 ms to reach 90%, longer than the nominal 350 ms nozzle move. | Directly sample timed X/Z trajectories. Keep independent easing for the vertical carriage and untimed states. |
| A linear two-turn path used 7 s or the last completed dosa's timing. Firmware also slows toward the edge and makes a full closing circle. | Precompute 629 outward segments and 315 rim segments per current dosa, then interpolate by elapsed time. Keep the spreader at the edge during lift. |
| Opening the lazy-loaded twin restarted the local stage clock. Cached model transforms could carry over. | Timestamp events in App.jsx with performance.now(), share that clock with the surface, and isolate model transforms per mount. |
| The 3D scene rendered multiple shadow passes. | Disable dynamic shadows and cap pixel ratio at 1.25. This reduces rendering work at the cost of shadow detail. No GPU benchmark was run. |

## Timing model

The reference is the adjacent main.c, especially walk_spiral, spiral_segment and move_between. The estimator accounts for nominal angular slowdown, 120 mm/s chord limit, approximate step counts, direction setup, minimum pulse period and quintic transfers. The closing circle starts when the spread reaches full radius. The mock preview still lasts 4 seconds.

| First dosa | Estimated spread including rim |
|---|---:|
| Small, 75 mm | 7.94 s |
| Medium, 90 mm | 8.26 s |
| Large, 100 mm | 8.52 s |

These are calculated durations. UART arrival delay, controller overhead, different flashed firmware, missed steps and mechanical slip can still produce drift. Homing and vertical motion are approximate. The controller remains authoritative for stage changes and completion. No firmware, motor commands or serial transport were changed.

## Files and verification

- src/App.jsx captures stage timestamps and dry-run state.
- src/components/DosaDigitalTwinPage.jsx applies the estimated joints and reduces rendering work.
- src/services/digitalTwinConfig.js supplies complete poses and the closing angle.
- src/services/twinMotion.js builds, samples and interpolates the motion.
- src/services/twinMotion.test.js covers pose validity, transfers, all nine uniform size/position cases, rim closure, late sampling, mock timing and unreachable centres.
- dist contains the updated production build.

All 13 service tests passed with Node 26 using `node --test --test-isolation=none src/services/*.test.js`. The Vite production build passed using the lockfile in a separate Linux directory. The Three.js chunk still triggers a size warning. No physical controller, browser frame-rate measurement or table-side test was available for verification.

## Table-side comparison

1. Reload the updated dashboard before connecting. Use the top view. Record the screen and arm in one video during an already approved cycle.
2. Compare nozzle arrival, first outward motion, entry into the outer circle, lift and return. Check whether reopening the twin mid-spiral resumes at the current phase.
3. Compare the serial SPIRAL duration with the estimate for each size. A consistent start offset suggests event delivery delay. Drift that grows during a stage suggests a mismatch in the timing profile.
4. If precise synchronization is needed, stream timestamped commanded step counts using nonblocking telemetry. Actual measured shaft positions would require position feedback.
