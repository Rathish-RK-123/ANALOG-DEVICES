import { controllerProtocol } from "./controllerProtocol.js";
import { FIRMWARE_COMMANDS, buildDosaCommand, buildSpiralCommand } from "./firmwareCommands.js";
import { normalizeRecipeSizes } from "./recipeConfig.js";

const textEncoder = new TextEncoder();
const textDecoder = new TextDecoder("utf-8");

export class SerialService {
  constructor(onEvent) {
    this.onEvent = onEvent;
    this.port = null;
    this.serialApi = null;
    this.reader = null;
    this.reading = false;
    this.readTask = null;
    this.connectTask = null;
    this.disconnectTask = null;
    this.finalizeTask = null;
    this.writeQueue = [];
    this.writeActive = false;
    this.writeDrainWaiters = [];
    this.lineBuffer = "";
    this.profile = null;
    this.centerPending = false;
    this.handleDisconnect = this.handleDisconnect.bind(this);
  }

  get connected() {
    return Boolean(this.port?.readable && this.port?.writable);
  }

  connectSerial() {
    if (this.connected) return Promise.resolve();
    if (this.connectTask) return this.connectTask;
    this.connectTask = this.openSerialPort();
    return this.connectTask.finally(() => {
      this.connectTask = null;
    });
  }

  async openSerialPort() {
    if (!("serial" in navigator) || !window.isSecureContext) {
      throw new Error("Web Serial requires Chrome or Edge on localhost or a secure HTTPS page.");
    }

    const port = await navigator.serial.requestPort();
    this.port = port;
    this.serialApi = navigator.serial;
    try {
      await port.open({
        baudRate: 115200,
        dataBits: 8,
        stopBits: 1,
        parity: "none",
        flowControl: "none",
      });
    } catch (error) {
      if (this.port === port) this.port = null;
      throw error;
    }

    this.serialApi.addEventListener("disconnect", this.handleDisconnect);
    this.lineBuffer = "";
    this.profile = null;
    this.centerPending = false;
    this.onEvent({ type: "connected", message: "Connected to MAX32690 at 115200 baud (8-N-1)." });
    void this.readSerialData();
  }

  disconnectSerial() {
    if (this.disconnectTask) return this.disconnectTask;
    if (!this.port) return Promise.resolve();
    this.disconnectTask = this.closeSerialPort(this.port, "Serial connection closed.", true)
      .finally(() => {
        this.disconnectTask = null;
      });
    return this.disconnectTask;
  }

  async closeSerialPort(port, message, waitForReader) {
    if (this.port !== port) return;
    this.reading = false;
    this.serialApi?.removeEventListener("disconnect", this.handleDisconnect);

    const reader = this.reader;
    if (reader) {
      try {
        await reader.cancel();
      } catch (error) {
        this.onEvent({ type: "error", message: `Serial reader shutdown failed: ${error.message}` });
      }
    }

    if (waitForReader && this.readTask) await this.readTask;
    await this.waitForWrites();
    if (this.port !== port) return;

    this.port = null;
    this.serialApi = null;
    this.reader = null;
    this.lineBuffer = "";
    this.profile = null;
    this.centerPending = false;
    try {
      await port.close();
    } catch (error) {
      this.onEvent({ type: "error", message: `Serial port close failed: ${error.message}` });
      throw error;
    } finally {
      this.onEvent({ type: "disconnected", message });
    }
  }

  handleDisconnect(event) {
    const port = this.port;
    const source = event?.port ?? event?.target;
    if (source && source !== port && source !== this.serialApi) return;
    if (!port || this.finalizeTask || this.disconnectTask) return;
    this.finalizeTask = this.closeSerialPort(port, "The MAX32690 USB serial device disconnected.", true)
      .catch((error) => {
        this.onEvent({ type: "error", message: `Disconnect cleanup failed: ${error.message}` });
      })
      .finally(() => {
        this.finalizeTask = null;
      });
  }

  async sendCalibration() {
    return this.sendCenter();
  }

  async sendPing() {
    await this.sendCommand(FIRMWARE_COMMANDS.ping);
  }

  async sendCenter() {
    if (!this.profile) throw new Error("Refresh HSTAT to identify the firmware before teaching a centre.");
    this.centerPending = this.profile === "xyz";
    this.onEvent({ type: "center-requested" });
    try {
      await this.sendCommand(FIRMWARE_COMMANDS.teachCenter);
    } catch (error) {
      this.centerPending = false;
      throw error;
    }
  }

  async sendHome() {
    this.onEvent({ type: "home-requested" });
    await this.sendCommand(FIRMWARE_COMMANDS.home);
  }

  async sendHstat() {
    await this.sendCommand(FIRMWARE_COMMANDS.status);
  }

  async sendDosa(sizes, mode = "uniform") {
    if (!this.connected) throw new Error("Not connected to a serial controller.");
    const normalized = normalizeRecipeSizes(Array.isArray(sizes) ? sizes : [sizes]);
    const command = buildDosaCommand(normalized, mode, this.profile);
    this.onEvent({
      type: "operation-requested",
      quantity: normalized.length,
      sizes: normalized,
      command,
    });
    await this.sendCommand(command);
  }

  async sendSpiral(sizes, mode = "uniform") {
    const command = buildSpiralCommand(Array.isArray(sizes) ? sizes : [sizes], mode, this.profile);
    await this.sendCommand(command);
  }

  async stop() {
    this.centerPending = false;
    this.onEvent({
      type: "stop-requested",
      message: "STOP queued with priority; waiting for a controller stop response.",
    });
    await this.sendCommand(FIRMWARE_COMMANDS.stop, { priority: true });
  }

  async sendCommand(command, { priority = false } = {}) {
    if (!this.port?.writable) throw new Error("Not connected to a serial controller.");
    if (typeof command !== "string" || !command.trim() || /[\r\n]/.test(command)) {
      throw new Error("Serial commands must be a non-empty single line.");
    }

    const write = new Promise((resolve, reject) => {
      const request = { command, resolve, reject };
      if (priority) {
        const canceled = this.writeQueue.splice(0);
        for (const queued of canceled) {
          queued.reject(new Error("Command canceled because STOP was prioritized."));
        }
        this.writeQueue.unshift(request);
      } else {
        this.writeQueue.push(request);
      }
    });
    void this.processWriteQueue();
    return write;
  }

  async processWriteQueue() {
    if (this.writeActive) return;
    this.writeActive = true;
    try {
      while (this.writeQueue.length) {
        const { command, resolve, reject } = this.writeQueue.shift();
        if (!this.port?.writable) {
          reject(new Error("Serial connection closed before the command could be sent."));
          continue;
        }
        let writer;
        try {
          writer = this.port.writable.getWriter();
          await writer.write(textEncoder.encode(`${command}\n`));
          this.onEvent({ type: "sent", message: `Sent: ${command}` });
          resolve();
        } catch (error) {
          this.onEvent({ type: "error", message: `Serial write failed: ${error.message}` });
          reject(error);
        } finally {
          writer?.releaseLock();
        }
      }
    } finally {
      this.writeActive = false;
      if (this.writeQueue.length) void this.processWriteQueue();
      else this.writeDrainWaiters.splice(0).forEach((resolve) => resolve());
    }
  }

  waitForWrites() {
    if (!this.writeActive && !this.writeQueue.length) return Promise.resolve();
    return new Promise((resolve) => this.writeDrainWaiters.push(resolve));
  }

  readSerialData() {
    if (this.readTask) return this.readTask;
    const port = this.port;
    if (!port?.readable) return Promise.reject(new Error("Serial port is not readable."));

    this.reading = true;
    const task = (async () => {
      let unexpectedEnd = false;
      try {
        const reader = port.readable.getReader();
        this.reader = reader;
        try {
          while (this.reading) {
            const { value, done } = await reader.read();
            if (done) {
              unexpectedEnd = this.reading;
              break;
            }
            if (value) this.consumeText(textDecoder.decode(value, { stream: true }));
          }
        } catch (error) {
          if (this.reading) {
            this.onEvent({ type: "error", message: `Serial read failed: ${error.message}` });
            unexpectedEnd = true;
          }
        } finally {
          this.reader = null;
          reader.releaseLock();
        }
      } catch (error) {
        if (this.reading) {
          this.onEvent({ type: "error", message: `Unable to read serial data: ${error.message}` });
          unexpectedEnd = true;
        }
      }

      if (unexpectedEnd && this.port === port) {
        this.finalizeTask = this.closeSerialPort(port, "The MAX32690 serial connection ended unexpectedly.", false)
          .finally(() => { this.finalizeTask = null; });
        try {
          await this.finalizeTask;
        } catch (error) {
          this.onEvent({ type: "error", message: `Disconnect cleanup failed: ${error.message}` });
        }
      }
    })();

    this.readTask = task;
    void task.then(() => {
      if (this.readTask === task) this.readTask = null;
    });
    return task;
  }

  consumeText(text) {
    this.lineBuffer += text;
    const lines = this.lineBuffer.split(/[\r\n]/);
    this.lineBuffer = lines.pop() ?? "";

    for (const rawLine of lines) {
      const message = rawLine.trim();
      if (!message) continue;
      const parsed = controllerProtocol.parseMessage(message);
      this.onEvent({
        type: "message",
        message,
        severity: parsed?.type === "controller-error"
          ? "error"
          : /^WARN\b/i.test(message) ? "warning" : "incoming",
      });
      if (!parsed) continue;
      if (parsed.type === "home-configuration") this.profile = parsed.profile;
      if (parsed.type === "controller-reset") this.profile = null;
      if (["controller-reset", "controller-warning", "controller-error", "command-rejected",
        "calibration-failed", "stop-confirmed"].includes(parsed.type)) this.centerPending = false;
      if (parsed.type === "center-armed" && this.centerPending && this.profile === "xyz") {
        this.centerPending = false;
        void this.sendCommand(FIRMWARE_COMMANDS.calibrate).catch(() => {
          // The write queue emits a transport error for the app to handle.
        });
      }
      this.onEvent(parsed);
    }
  }
}

let sharedSerialService;

export function getSerialService(onEvent) {
  if (!sharedSerialService) sharedSerialService = new SerialService(onEvent);
  else if (onEvent) sharedSerialService.onEvent = onEvent;
  return sharedSerialService;
}

export function connectSerial(onEvent) {
  return getSerialService(onEvent).connectSerial();
}

export function disconnectSerial() {
  return sharedSerialService?.disconnectSerial() ?? Promise.resolve();
}

export function sendCommand(command) {
  if (!sharedSerialService) throw new Error("Serial service has not been initialized.");
  return sharedSerialService.sendCommand(command);
}

export function readSerialData() {
  if (!sharedSerialService) throw new Error("Serial service has not been initialized.");
  return sharedSerialService.readSerialData();
}
