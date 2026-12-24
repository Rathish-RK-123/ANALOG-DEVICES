import assert from "node:assert/strict";
import { afterEach, test } from "node:test";
import { controllerProtocol } from "./controllerProtocol.js";
import { SerialService } from "./serialService.js";

const originalNavigator = Object.getOwnPropertyDescriptor(globalThis, "navigator");
const originalWindow = Object.getOwnPropertyDescriptor(globalThis, "window");

class FakeReader {
  constructor() {
    this.pendingRead = null;
    this.released = false;
  }

  read() {
    return new Promise((resolve) => {
      this.pendingRead = resolve;
    });
  }

  cancel() {
    this.pendingRead?.({ done: true });
    this.pendingRead = null;
    return Promise.resolve();
  }

  releaseLock() {
    this.released = true;
  }

  push(text) {
    const resolve = this.pendingRead;
    assert.ok(resolve, "reader should be waiting for incoming serial data");
    this.pendingRead = null;
    resolve({ value: new TextEncoder().encode(text), done: false });
  }
}

function installFakeSerial(port) {
  let requests = 0;
  const serial = new EventTarget();
  serial.requestPort = async () => {
    requests += 1;
    return port;
  };
  Object.defineProperty(globalThis, "navigator", {
    configurable: true,
    value: {
      serial,
    },
  });
  Object.defineProperty(globalThis, "window", {
    configurable: true,
    value: { isSecureContext: true },
  });
  return { requestCount: () => requests, serial };
}

function createPort() {
  const reader = new FakeReader();
  const writes = [];
  let readerRequests = 0;
  let openOptions;
  let closed = false;
  const port = new EventTarget();
  port.readable = {
    getReader: () => {
      readerRequests += 1;
      return reader;
    },
  };
  port.writable = {
    getWriter: () => ({
      write: async (bytes) => writes.push(new TextDecoder().decode(bytes)),
      releaseLock() {},
    }),
  };
  port.open = async (options) => { openOptions = options; };
  port.close = async () => { closed = true; };
  return {
    port,
    reader,
    writes,
    get readerRequests() { return readerRequests; },
    get openOptions() { return openOptions; },
    get closed() { return closed; },
  };
}

afterEach(() => {
  if (originalNavigator) Object.defineProperty(globalThis, "navigator", originalNavigator);
  else delete globalThis.navigator;
  if (originalWindow) Object.defineProperty(globalThis, "window", originalWindow);
  else delete globalThis.window;
});

test("connects with the requested 115200 8-N-1 Web Serial settings and writes exact commands", async () => {
  const disconnectedService = new SerialService(() => {});
  await assert.rejects(disconnectedService.sendDosa(["SMALL"]), /Not connected to a serial controller/);

  const fake = createPort();
  const fakeSerial = installFakeSerial(fake.port);
  const events = [];
  const service = new SerialService((event) => events.push(event));

  await service.connectSerial();
  await Promise.all([service.connectSerial(), service.connectSerial()]);
  assert.deepEqual(fake.openOptions, {
    baudRate: 115200,
    dataBits: 8,
    stopBits: 1,
    parity: "none",
    flowControl: "none",
  });
  assert.equal(fakeSerial.requestCount(), 1);
  assert.equal(fake.readerRequests, 1, "repeated connects must not create another serial reader");
  assert.deepEqual(fake.writes, [], "connecting must not send a motor command");

  await service.sendPing();
  await service.sendHstat();
  service.consumeText("HOME CFG SEEK_US=100 LATCH_US=150 EMERG=200 OFFSET=8112 OFFSET_OK=YES\n");
  await service.sendHome();
  await service.sendCenter();
  await service.sendDosa(["SMALL"]);
  await service.sendDosa(["MEDIUM", "MEDIUM"]);
  await service.sendDosa(["SMALL", "MEDIUM", "LARGE"], "mixed");
  await service.sendSpiral(["LARGE"]);
  await service.sendSpiral(["SMALL", "MEDIUM"], "mixed");
  await service.stop();
  await assert.rejects(service.sendDosa([]), /between one and three/);
  await assert.rejects(service.sendDosa(["XL"]), /must be SMALL/);
  assert.deepEqual(fake.writes, [
    "PING\n",
    "HSTAT\n",
    "HOME\n",
    "CENTER\n",
    "DOSA 1 SMALL\n",
    "DOSA 2 MEDIUM\n",
    "DOSA MIX SMALL MEDIUM LARGE\n",
    "SPIRAL LARGE\n",
    "SPIRAL MIX SMALL MEDIUM\n",
    "STOP\n",
  ]);
  assert.ok(fake.writes.every((command) => command.endsWith("\n") && !command.endsWith("\n\n")));
  assert.deepEqual(
    events.filter((event) => event.type === "operation-requested").map((event) => event.quantity),
    [1, 2, 3],
  );

  await service.disconnectSerial();
  assert.equal(fake.reader.released, true);
  assert.equal(fake.closed, true);
  assert.ok(events.some((event) => event.type === "connected"));
  assert.ok(events.some((event) => event.type === "disconnected"));
});

test("STOP jumps ahead of queued commands and every write keeps one newline", async () => {
  const fake = createPort();
  installFakeSerial(fake.port);
  const service = new SerialService(() => {});
  await service.connectSerial();
  let releaseFirst;
  let firstStarted;
  const firstWrite = new Promise((resolve) => { firstStarted = resolve; });
  const writes = [];
  fake.port.writable.getWriter = () => ({
    write: async (bytes) => {
      const command = new TextDecoder().decode(bytes);
      if (command === "STATUS\n") {
        firstStarted();
        await new Promise((resolve) => { releaseFirst = resolve; });
      }
      writes.push(command);
    },
    releaseLock() {},
  });
  const status = service.sendCommand("STATUS");
  await firstWrite;
  const ping = service.sendPing();
  const stop = service.stop();
  releaseFirst();
  await Promise.all([status, stop]);
  await assert.rejects(ping, /STOP was prioritized/);
  assert.deepEqual(writes, ["STATUS\n", "STOP\n"]);
  assert.ok(writes.every((command) => command.endsWith("\n") && !command.endsWith("\n\n")));
  await service.disconnectSerial();
});

test("buffers fragmented UTF-8 lines and parses only controller-confirmed firmware states", async () => {
  const fake = createPort();
  installFakeSerial(fake.port);
  const events = [];
  const service = new SerialService((event) => events.push(event));

  await service.connectSerial();
  fake.reader.push("XYZ CALIBRATION COMPLETE; ALL AXES AT INITIAL ");
  await new Promise((resolve) => setImmediate(resolve));
  assert.equal(events.some((event) => event.type === "calibration-complete"), false);

  fake.reader.push("CENTER\rNOZZLE CENTERED; DISPENSING FOR 3052 MS\r");
  await new Promise((resolve) => setImmediate(resolve));
  assert.deepEqual(
    events.filter((event) => event.type === "message").map((event) => event.message),
    [
      "XYZ CALIBRATION COMPLETE; ALL AXES AT INITIAL CENTER",
      "NOZZLE CENTERED; DISPENSING FOR 3052 MS",
    ],
  );
  assert.ok(events.some((event) => event.type === "calibration-complete"));
  assert.ok(events.some((event) => event.type === "operation-stage" && event.stage === "Batter Dispensing"));
  fake.reader.push(
    "DOSA 2/3: STARTING\r\n"
    + "DOSA 2/3 COMPLETE\r\n",
  );
  await new Promise((resolve) => setImmediate(resolve));
  assert.ok(events.some((event) => event.type === "operation-dose-start" && event.currentDosa === 2));
  assert.ok(events.some((event) => event.type === "operation-dose-complete" && event.completedDosa === 2));
  assert.deepEqual(
    controllerProtocol.parseMessage("X/Y/Z HOME SUCCESS; ALL THREE AXES RETURNED TO CENTER"),
    { type: "home-complete" },
  );
  assert.equal(controllerProtocol.parseMessage("ERR BUSY").type, "controller-warning");
  assert.equal(controllerProtocol.parseMessage("DOSA CYCLE COMPLETE; 3 DOSA(S); AT INITIAL POSITION").type, "operation-complete");
  assert.deepEqual(
    controllerProtocol.parseMessage("DOSA 2/3: STARTING"),
    { type: "operation-dose-start", currentDosa: 2, totalDosas: 3, stage: "Nozzle Positioning" },
  );
  assert.deepEqual(
    controllerProtocol.parseMessage("DOSA 2/3 COMPLETE"),
    { type: "operation-dose-complete", completedDosa: 2, totalDosas: 3 },
  );
  assert.deepEqual(
    controllerProtocol.parseMessage("DOSA 1/2: STARTING"),
    { type: "operation-dose-start", currentDosa: 1, totalDosas: 2, stage: "Nozzle Positioning" },
  );
  assert.deepEqual(
    controllerProtocol.parseMessage("DOSA 2 CENTER X=214.6 Y=14.7 MM"),
    { type: "dose-center", index: 2, xMm: 214.6, yMm: 14.7 },
  );
  assert.deepEqual(
    controllerProtocol.parseMessage("XYZ SIMULTANEOUS CALIBRATION STARTED"),
    { type: "calibration-start" },
  );
  assert.deepEqual(
    controllerProtocol.parseMessage("FLASH=VALID X_OFFSET=8112 Y_OFFSET=12000 Z_OFFSET=45000 ADDR=0x102FC000 AUTO_HOME=OFF"),
    { type: "controller-calibration", available: true, status: "VALID", offsets: { X: 8112, Y: 12000, Z: 45000 } },
  );
  assert.deepEqual(
    controllerProtocol.parseMessage("TIMING BATCH_INCLUDING_HOME=57321 MS"),
    { type: "timing-report", name: "BATCH_INCLUDING_HOME", milliseconds: 57321 },
  );
  assert.deepEqual(
    controllerProtocol.parseMessage("DOSA CYCLE COMPLETE; 2 DOSA(S); AT INITIAL POSITION"),
    { type: "operation-complete", totalDosas: 2 },
  );
  assert.deepEqual(
    controllerProtocol.parseMessage("STOPPED/ERROR; POSITION UNKNOWN; VERIFY START POSE BEFORE RETRY"),
    { type: "controller-error", message: "STOPPED/ERROR; POSITION UNKNOWN; VERIFY START POSE BEFORE RETRY", positionUnknown: true },
  );
  assert.deepEqual(
    controllerProtocol.parseMessage("HOME CFG SEEK_US=100 LATCH_US=150 EMERG=200 OFFSET=8112 OFFSET_OK=NO"),
    { type: "home-configuration", offsetAvailable: false, profile: "dashboard" },
  );
  assert.deepEqual(
    controllerProtocol.parseMessage("MAX32690 READY; SEND PING"),
    { type: "controller-reset" },
  );
  assert.equal(controllerProtocol.parseMessage("UNKNOWN RESPONSE"), null);

  await service.disconnectSerial();
});

test("cleans up reader and port after an unexpected USB disconnect", async () => {
  const fake = createPort();
  const fakeSerial = installFakeSerial(fake.port);
  const events = [];
  const service = new SerialService((event) => events.push(event));

  await service.connectSerial();
  fakeSerial.serial.dispatchEvent(new Event("disconnect"));
  await new Promise((resolve) => setImmediate(resolve));
  await new Promise((resolve) => setImmediate(resolve));

  assert.equal(fake.reader.released, true);
  assert.equal(fake.closed, true);
  assert.ok(events.some((event) => event.type === "disconnected" && event.message.includes("disconnected")));
});


test("XYZ firmware accepts its own recipes and only runs PY after a requested CENTER acknowledgement", async () => {
  const fake = createPort();
  installFakeSerial(fake.port);
  const events = [];
  const service = new SerialService(event => events.push(event));
  await service.connectSerial();

  await assert.rejects(service.sendDosa(["SMALL"]), /identify the firmware/);
  service.consumeText("HOME CFG SEEK_US=445 EMERG=200 OFFSET=7420 OFFSET_OK=YES TIMEOUT_MS=30000\n");
  await assert.rejects(service.sendDosa(["MEDIUM"]), /SMALL or LARGE/);
  await assert.rejects(service.sendDosa(["SMALL", "LARGE"], "mixed"), /uniform/);
  await service.sendDosa(["SMALL", "SMALL"]);
  await service.sendSpiral(["SMALL"]);
  await service.sendCenter();
  assert.deepEqual(fake.writes, ["2 SMALL\n", "SPIRAL\n", "CENTER\n"]);
  service.consumeText("MANUAL XYZ CENTER CONFIRMED; SAVED OFFSETS KEPT UNTIL PY SAVES NEW ONES\n");
  await service.waitForWrites();
  assert.equal(fake.writes.at(-1), "PY\n");

  service.consumeText("XYZ CALIBRATION SUCCESS; ALL THREE OFFSETS PERSISTED\n"
    + "DOSA 1 CENTER X= 161.2 Y=-15.0 MM\nDOSA 1/2\n"
    + "NOZZLE CENTERED; DISPENSING FOR 5 S\nDOSA DONE; AT START\n");
  assert.ok(events.some(event => event.type === "calibration-complete"));
  assert.ok(events.some(event => event.type === "dose-center" && event.yMm === -15));
  assert.ok(events.some(event => event.type === "operation-dose-start" && event.totalDosas === 2));
  assert.ok(events.some(event => event.dispenseMs === 5000));
  assert.ok(events.some(event => event.type === "operation-complete"));

  await service.sendCenter();
  await service.stop();
  service.consumeText("MANUAL XYZ CENTER CONFIRMED; SEND PY TO CALIBRATE ALL THREE AXES\n");
  await service.waitForWrites();
  assert.equal(fake.writes.at(-1), "STOP\n");
  await service.disconnectSerial();
});
