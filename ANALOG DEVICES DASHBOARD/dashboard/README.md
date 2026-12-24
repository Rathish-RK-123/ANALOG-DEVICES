# MAX32690 Dosa Machine Dashboard

React + Vite control dashboard for the semi-automated dosa machine. The frontend is isolated in this `dashboard` folder and does not modify the firmware source.

## Run locally

```powershell
cd dashboard
npm install
npm run dev
```

Open the local URL printed by Vite in desktop Chrome or Edge. Close any serial monitor holding the board port before connecting. Production assets can be built with `npm run build`.

## Operating modes

- **Simulation** is the default and is visibly labeled. Its progress and completion events are simulated; none are hardware telemetry.
- **Hardware · USB Serial** uses Web Serial in desktop Chrome or Edge on `localhost` or HTTPS. Choose this mode, click **Connect controller**, and select the MAX32690 USB serial port. The service opens it at 115200 baud, 8 data bits, no parity, 1 stop bit, and no flow control; received text is decoded as UTF-8.
- On connection the dashboard sends `PING`, waits for `PONG`, then reads `HSTAT`. Readiness uses the reported flash and runtime calibration. Cooking controls require an identified firmware profile.
- With `14_msdk_stepper_test/main.c`, select 1–3 of one size (100 or 125 mm). Two small dosas send `2 SMALL`. The dry test sends `SPIRAL`. Teaching a new centre sends `CENTER` and waits for the manual-centre acknowledgement before sending `PY`.
- With the dashboard project's sibling `main.c`, select 75, 90 or 100 mm dosas, including mixed batches. Two medium dosas send `DOSA 2 MEDIUM`. This firmware teaches the centre with `CENTER` alone.
- Use **Readiness → Restore saved centre** for `HOME`. Use **Teach new centre** only when establishing or replacing calibration.
- `src/services/controllerProtocol.js` maps confirmed firmware output strings for calibration, axes, process stages, errors, stop, and completion. Every complete incoming UART line is logged, including unrecognized messages. A serial write alone is never shown as controller acceptance or successful operation.
- STOP remains available while connected. The dashboard reports it as stopped only after a firmware stop response (`STOPPED`, `STOPPED DURING DOSA n`, or `IDLE`); disconnecting does not stop motors.
- Hardware state is unknown until reported by the controller. The controller must report valid calibration or successful teaching before a batch can start.

## Serial implementation

All port lifecycle, command writes, UTF-8 decoding, chunk buffering, and reader cleanup are in `src/services/serialService.js`. Firmware message parsing is kept separately in `src/services/controllerProtocol.js`. The parser only maps messages observed in the existing firmware; it returns `null` for unknown lines.

Run the transport/protocol unit checks with `npm test`. These tests use an isolated fake Web Serial port and do not connect to or move real hardware.

## CAD digital twin

Select **Digital Twin** in the sidebar to load the component-preserving GLB converted from `Assem2.STEP`. The CAD assembly is kept as separate meshes under J1, J2, carriage, and end-effector groups.

The twin uses the uploaded print-control example’s transform order with the existing dosa CAD. Shoulder rotation carries the column, carriage translation carries the first link, and the elbow carries the second link and tool. The GLB has 80 mesh occurrences. Its pivot spacing is 280 and 173.5 mm. Firmware commands continue to use the board’s 228 and 144 mm kinematics.

The controller reports stages and planned centres. The twin estimates motion between reports, including the outward spiral, using CAD inverse kinematics. The nozzle assignment and the illustrated 35 mm lift require physical confirmation. STOP or disconnection freezes joint motion. Homing holds the last pose until the controller reports the return. The twin provides no encoder or collision verification.

When changing firmware UART commands or response text, update the matching command builder, parser, UI preview and serial fixture together. Run `npm test` and `npm run build` from this directory.
