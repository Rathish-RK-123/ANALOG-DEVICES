# SCARA CAD viewer

The [interactive cycle](https://rathish-rk-123.github.io/ANALOG-DEVICES/#scara) animates the exported assembly in the browser. **Tool view** frames the tawa. Drag the timeline to pause at any pose. **Reset to home** clears the batter and restores the exported transforms. **Replay** starts another cycle. Reduced motion starts paused. **Reset view** affects only the camera.

This is a visual motion study. The website has no device connection. The tawa, batter, lighting, ground and display finishes are illustrative. The GLB download contains the CAD geometry in its original pose.

## Assembly and conversion

The source was `Assem2.STEP`, a SolidWorks 2026 AP214 export of `Assem2`. STEP retains the assembly placement and geometry in millimetres. Its tree has two direct subassemblies, `full_取り出しロボット` with 77 component occurrences and `final test` with three. The first contains base plates, links, four vertical guide rods, linear and rotary bearings, belt drives, pulleys, motors, switches and hardware. The second contains `J3 Coupler`, `BIG CUP` and `FINALE ED`.

Open Cascade 8.0.1 imported the STEP into an XCAF document and tessellated it at 0.12 mm linear deflection and 0.35 rad angular deflection. The XCAF GLB exporter retained the instance hierarchy, occurrence names and component transforms, coalescing faces within each part by material. The browser model uses metres with +Y up, matching the STEP assembly orientation. glTF Transform 4.5.1 reordered vertices and applied lossless meshopt compression to the tessellated geometry. The model has 80 part occurrences and 421,518 triangle instances.

The viewer uses locally bundled Three.js 0.188.0 and meshoptimizer 1.2.0. The bundle exports the Three.js scene classes, GLTFLoader, OrbitControls and MeshoptDecoder used by `scara-viewer.js`. License notices are in `vendor/LICENSE`.

## CAD axes and the firmware configuration

The table uses the original STEP assembly coordinate frame. All three measured rotary axes are parallel to +Y. Their X and Z coordinates come from the cylindrical faces of the named pulleys and matching joint or coupler surfaces.

| Axis | STEP X (mm) | STEP Z (mm) | Evidence |
|---|---:|---:|---|
| J1 shoulder | 955.680 | 1482.219 | J1 110-tooth pulley and `khớp j1` |
| J2 elbow | 675.680 | 1482.219 | J2 92-tooth pulley and `khớp j2` |
| J3 head rotation | 502.180 | 1482.219 | J3 90-tooth pulley and `J3 Coupler` |

The four 10 mm guide rods and their matching linear bearings share X coordinates 922.093 or 989.268 mm and Z coordinates 1448.632 or 1515.807 mm. They establish a vertical slide parallel to Y. All parts use the STEP frame until the viewer translates the complete scene for camera framing.

### Which dimensions apply?

- The measured **CAD** axis spacings are 280 mm and 173.5 mm. These drive the browser's forward and inverse kinematics.
- [Earlier circle setup notes](../14_msdk_stepper_test/spiral_circle_stage/CIRCLE_SETUP.md) report measured links of 228 mm and 144 mm. The active [MSDK firmware](../14_msdk_stepper_test/main.c) uses those lengths for IK and treats the nozzle as a −50.4 mm lateral offset. Its X and Z motors drive the shoulder and elbow. Motor Y drives vertical travel.
- The files do not establish which configuration is currently built. The visual model preserves the exported scale. Its angles and travel are unsuitable as motor commands.

### Motion groups

[Joint configuration](scara-joints.js) lists every moving group by STEP occurrence number (NAUO). The [runtime rig](scara-rig.js) attaches them to nested pivots while preserving the original world transforms. Membership is inferred from part placement, mounting faces, guide alignment and coaxial bearings. The ranges below are approximate **excursions of this demo**, sampled through the cycle. Physical stops and switch positions remain unknown.

| Group | Members and motion | Demo range from exported pose |
|---|---|---|
| Base | Base plates, electronics, lower motor, belt train and bearing housings stay fixed | Fixed |
| J1 | Shoulder hub and driven pulley, column, guide rods, screw and column motor rotate around the measured J1 line | −9.20° to +22.62° |
| Slide | The carriage, linear bearings, nut, first link and all downstream parts translate together along −Y | 0 to 159.189 mm down |
| J2 | Driven pulley, elbow hub, second link and its motor rotate relative to link 1 | 0° to +146.60° |
| J3 | Wrist pulley, coupler, cup and head follow link 2. The three-axis firmware provides no separate wrist command | 0° relative to link 2 |

The current rig models rigid motion. Belt circulation, bearing internals, motor shaft spin and lead screw rotation are outside the study. The STEP tree has no kinematic constraints. The native assembly contains a mates stream, but the available tools could not resolve the native mate definitions or external filenames. The local search found no separate SolidWorks parts or subassemblies, including in the project ZIP files.

### Tool references and work surface

The following XYZ positions in mm are measured in the exported pose. Their **functional assignments are provisional**.

| Reference | XYZ (mm) | Basis |
|---|---|---|
| Dispense | (551.9058, 1028.7893, 1473.9824) | Lower mouth of the 6 mm vertical opening in FINALE ED |
| Spread | (502.1801, 1010.7893, 1482.2193) | Center of the lowest face of BIG CUP on the J3 axis |

The measured horizontal displacement from cup to bore is (+49.7257, −8.2369) mm in STEP (X, Z). Its magnitude of 50.403 mm agrees with the firmware offset magnitude. Its direction differs from the purely lateral firmware vector. The bore could be a hose mount. The stream therefore originates at the measured opening without adding a nozzle mesh.

The CAD contains no tawa. The demo maps the firmware center (161.22, 161.22) mm onto a plane with coordinates u = J1.X − X and v = Z − J1.Z. Positive rotation about +Y takes −X toward +Z. The illustrative plate has radius 112 mm at STEP Y = 850 mm. The outlet is 48 mm above the plate while pouring. The cup bottom remains 1.6 mm above it while spreading, at the nominal batter surface. These choices give 130.789 mm and 159.189 mm of carriage descent. The exported gap between the carriage bottom and lower collar is about 230.39 mm. This is a geometric check only. Firmware specifies 7,000 pulses for the spreader and supplies no verified conversion to millimetres.

### Cycle and checks

[Path calculations](scara-kinematics.js) use a two-link cosine-law solution on the positive elbow branch. The second vector runs from J2 to the selected tool. Its measured angle is subtracted from the effective bend. The inverse solver checks every target. Before playback the complete spiral disk must fit inside the annulus from 111.5 to 448.5 mm, including the firmware's 5 mm margin. The straight exported pose is reached by joint interpolation.

[The timeline](scara-animation.js) uses eased joint transfers for approach, descent, tool exchange and return. It runs for 29.9 seconds at normal speed. The five-second pour, 1.2-second settling interval and LARGE path follow the local firmware. Other durations and the approach from the extended pose are for presentation. The spreader starts at the center and follows r = R × (θ / θmax)^p with R = 62.5 mm, two turns and p = 0.5, then traces a full perimeter circle. The arm retracts before returning. [Batter effects](scara-batter.js) and [playback controls](scara-controls.js) share this timeline.

To verify the physical motion, provide these measurements for the assembled machine.

1. A dimensioned top view showing J1–J2, J2–J3, the tawa center relative to J1 and the orientation of the firmware coordinate frame. This identifies the installed link lengths and base alignment.
2. A section through the wrist identifying the actual hose exit and contact face, their XYZ offsets from J3, and the wrist angle relative to link 2. This fixes the tool positions and verifies the head assignment.
3. The calibrated home and working poses, shoulder and elbow stop angles, plate height, pour clearance, slide limits and measured travel for 7,000 pulses. These establish safe pose and travel bounds for the visual model.
4. A SolidWorks Pack and Go of the installed configuration with mates, or a component motion table confirming which parts move with each joint. Include any independent wrist motion.

For local review run `python3 -m http.server 8000 --directory docs` from the repository root and open [the SCARA section](http://localhost:8000/#scara).
