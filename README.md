<h1 align="center">Analog Devices Hackathon: Embedded Systems &amp; SCARA Robotics</h1>

<p align="center">A hands-on engineering portfolio built around the MAX32690: embedded firmware, hardware interfacing, motor control, and SCARA-based dosa automation.</p>

<p align="center"><img src="docs/assets/tech-strip.svg" alt="Technologies: MAX32690, Cortex-M4F, MSDK, Zephyr, CodeFusion Studio, TMC2209, BLE Cordio, SCARA" width="100%"></p>

<p align="center">
  <picture>
    <source media="(prefers-reduced-motion: reduce)" srcset="docs/assets/max32690-learning-lab-still.svg">
    <img src="docs/assets/max32690-learning-lab.svg" alt="Animated MAX32690 evaluation kit connecting to GPIO, UART, PWM, ADC, BLE, TFT, TMC2209 and a relay" width="100%">
  </picture>
</p>

<p align="center">
  <a href="https://rathish-rk-123.github.io/ANALOG-DEVICES/#scara">
    <img src="docs/assets/scara-dosa-cycle.gif" alt="SolidWorks SCARA arm lowering to dispense batter, spreading a dosa in a spiral and returning home" width="100%">
  </a>
  <br>
  <strong>SolidWorks SCARA Robot — Automated Dosa-Making Cycle</strong>
</p>

<p align="center"><a href="https://rathish-rk-123.github.io/ANALOG-DEVICES/#scara">Inspect the SolidWorks SCARA assembly in 3D</a> · <a href="docs/scara-cad.md">CAD conversion and joint measurements</a> · <a href="docs/assets/scara-firmware-sequence.svg">Firmware cycle illustration</a></p>

<div align="center">

| [⚡ Quick Start](#quick-start) | [🧠 Learning Lab](#learning-lab) | [🤖 SCARA Robotics](#scara) | [🧩 Modules](#modules) |
|:---:|:---:|:---:|:---:|
| [🔌 **Hardware & Wiring**](#wiring) | [🎞️ **Demo Gallery**](#gallery) | [📚 **Documentation**](#documentation) | [🛡️ **Safety**](#safety) |

</div>

---

## Overview

The story of this repository is **MAX32690 → embedded firmware → motor control → SCARA robotics → dosa automation**. Small single-peripheral modules build the skills; the SCARA firmware puts them together.

**Authorship.** The repository starts from [TharunBabu-05/Analog_Deviced_Hackathon](https://github.com/TharunBabu-05/Analog_Deviced_Hackathon) at commit [`94a7c9c`](https://github.com/TharunBabu-05/Analog_Deviced_Hackathon/tree/94a7c9ce1bca1fa6e38dfe7872cca30619caa5f2), which supplied the learning modules, the first motor experiments and the original README that inspired this layout. Work added on top of it:

- X-axis limit-switch homing with calibration saved in flash (`14_msdk_stepper_test/main.c`, `max32690_cal.ld`)
- A standalone limit-switch test (`limit_switch_test/`)
- Host-side firmware tests and a pin-watching tool (`14_msdk_stepper_test/host_test/`, `tools/`)
- Linux / CodeFusion Studio 2.4.0 build support
- This documentation, the animations and the website (`docs/`)

<a id="quick-start"></a>

## ⚡ Quick Start

```bash
git clone https://github.com/Rathish-RK-123/ANALOG-DEVICES.git
cd ANALOG-DEVICES/14_msdk_stepper_test
make -j8            # needs the MSDK and arm-none-eabi-gcc, see below
```

Read [Safety](#safety) before flashing: with a saved calibration this firmware **moves the X axis by itself about 3 seconds after reset**.

### Development environment

| Tool | Recorded in the projects | Used for the last build check (December 2026, Linux) |
|---|---|---|
| CodeFusion Studio | 2.3.0 (Windows) | 2.4.0 |
| MSDK | bundled with CFS | 2.4.0 package |
| Zephyr | 4.3.0 | 4.4.2 (incompatible, see [Testing](#testing)) |
| GNU Arm toolchain | bundled with CFS | 14.3.1 |

### Build

**MSDK projects** (folders with `project.mk`):

```bash
export MAXIM_PATH=/path/to/msdk
make -C 14_msdk_stepper_test -j8
make -C limit_switch_test/m4 -j8
make -C 09_ble_led -j8
```

`14_msdk_stepper_test` finds the MSDK itself on Linux with CFS 2.4.0 installed in `~/analog/cfs/2.4.0`.

**Zephyr projects** (folders with `m4/prj.conf`), using Zephyr **4.3.0**:

```bash
west build -p always -b max32690evkit/max32690/m4 -s blink_led/m4
```

### Flash and debug

In CodeFusion Studio use **Actions → Flash → flash & run (OpenOCD)**. From a terminal, with the on-board CMSIS-DAP debugger:

```bash
openocd -s <openocd>/share/openocd/scripts -f interface/cmsis-dap.cfg -f target/max32690.cfg \
  -c "program 14_msdk_stepper_test/build/14_msdk_stepper_test.elf verify reset exit"
```

Console: UART2, **115200 8N1**. For source debugging use the CFS GDB/OpenOCD launch actions.

<a id="learning-lab"></a>

## 🧠 MAX32690 Learning Lab

| Module | What it does | Framework |
|---|---|---|
| [`blink_led`](blink_led/) | Alternates the D1 and D2 LEDs | Zephyr |
| [`02_button_input`](02_button_input/) | Button interrupt with release debounce | Zephyr |
| [`03_uart_shell`](03_uart_shell/) | Shell commands for LEDs, button and board info | Zephyr |
| [`04_pwm_fade`](04_pwm_fade/) | Timer-interrupt software PWM (50 levels, 200 Hz) | Zephyr |
| [`05_adc_joystick`](05_adc_joystick/) | Two-axis joystick on the 1.25 V ADC, via dividers | Zephyr |
| [`09_ble_led`](09_ble_led/) | LED control from a phone over BLE | MSDK + Cordio |
| [`11_tft_dino_game`](11_tft_dino_game/) | Dino game on the on-board ST7735 TFT | Zephyr |
| [`12_ble_dino_game`](12_ble_dino_game/) | The same game, controlled over BLE | MSDK + Cordio |
| [`13_single_axis_stepper`](13_single_axis_stepper/) | One TMC2209 axis with shell and ramp profile | Zephyr |

<a id="modules"></a>

## 🧩 Project Modules

**Status words.** *Build Successful*: compiled in the December 2026 check. *Verified on Hardware*: a record of a board test exists, with its source named. A successful build says nothing about behaviour on the board.

All projects target the MAX32690 EVKIT.

| Folder | Build check | Hardware evidence | Maturity |
|---|---|---|---|
| `14_msdk_stepper_test` | Build Successful | Comments in `main.c` record the switch input, X direction and pulses per turn as verified; full cycle pending | Active; Calibration Required |
| `limit_switch_test` | Build Successful | Recorded in `main.c` comments | Test utility |
| `15_msdk_dosa_spiral` | Build Successful | None | Experimental, motion locked by default |
| `09_ble_led` | Build Successful | Verified on Hardware (original author, nRF Connect) | Complete |
| `12_ble_dino_game` | Build Successful | Hardware Verification Pending | Experimental |
| `relay` | Build Successful | None recorded | Experimental |
| `spiral_motor` | Build Successful | None recorded | Experimental |
| `loopback_SPI` | Build Successful | None recorded | Experimental |
| `blink_led`, `02_button_input`, `03_uart_shell`, `04_pwm_fade`, `11_tft_dino_game` | Not rebuilt (Zephyr version) | Verified on Hardware (original author) | Complete |
| `05_adc_joystick` | Not rebuilt (Zephyr version) | Hardware Verification Pending | Paused |
| `13_single_axis_stepper` | Not rebuilt (Zephyr version) | Hardware Verification Pending | Experimental |
| `3motors_with_tft`, `blink-2`, `blink_led_nov` | Not rebuilt | None recorded | Experimental |
| `circle` | **Does not compile** (stray character, `m4/src/main.c` line 128) | None | Experimental |
| `14_msdk_stepper_test_` | Not rebuilt | None | Earlier copy of the stepper workspace |

<a id="scara"></a>

## 🤖 SCARA Robotics

### Mechanical arrangement

A two-link horizontal arm turns about a vertical column. The distal link carries a batter nozzle and a spreading tool, raised and lowered by a third axis, above a round tawa.

| Axis (as wired) | Function | Firmware constant |
|---|---|---|
| X | Base (shoulder) rotation | 27 480 step pulses per output turn |
| Z | Elbow rotation | 31 000 step pulses per output turn |
| Y | Vertical lift of the tool | 7 000 pulses for the spreading stroke |

The firmware uses link lengths of 228 mm and 144 mm and a nozzle offset of −50.4 mm in the second-link frame.

The [3D dosa cycle](https://rathish-rk-123.github.io/ANALOG-DEVICES/#scara) uses the SolidWorks assembly's 280 mm and 173.5 mm pivot spacings. Select **Tool view** to inspect the pour and outward spiral, or drag the timeline to examine a pose. The exported pose serves as demo home. The tawa, batter, tool assignments and travel are illustrative pending physical measurements. See the [CAD and motion notes](docs/scara-cad.md).

### Control

The MAX32690 bit-bangs STEP/DIR to three TMC2209 drivers on a CNC Shield V3, switches a relay for the pump, reads one limit switch and takes commands over UART2.

| Command | Effect |
|---|---|
| `DOSA` | Home X, pour at centre for 5 s, lower spreader, spiral, return |
| `SPIRAL` | The same path without pouring |
| `PY` | Calibrate X from a hand-set start pose and save it |
| `HOME`, `HSTAT`, `CALCLEAR` | Home X, report status, erase saved calibration |
| `CENTER` | Confirm the arm has been placed at the start pose |
| `MOVE X\|Y\|Z\|ALL CW\|CCW <pulses> <low_us>` | Manual jog |
| `STOP`, `PING`, `STATUS` | Stop motion, check the link |

### Homing and calibration

Only X is homed. `PY` seeks the switch, backs off, approaches slowly, counts the way back to the start pose and stores that offset (with a CRC) in the last 16 KB page of flash bank 0, which the linker script reserves. Later resets home X automatically and then wait for a command. Z and Y have no sensors: **set them by hand** before a cycle.

### Spiral trajectory

<p align="center"><img src="docs/assets/scara-trajectory.svg" alt="Outward spiral of two turns followed by a closing circle of 48 mm radius" width="80%"></p>

The path is r = 48 mm × (θ / 4π)^0.5 for two turns, followed by one full circle. Each 0.02 rad segment is converted by inverse kinematics to shoulder and elbow pulses, which are interleaved so both joints move together, and the speed falls toward the edge.

### Development stages

1. Single-motor STEP/DIR test
2. Three-axis manual jog
3. Inverse-kinematics study in the browser (`14_msdk_stepper_test/*.html`)
4. Spiral and batter cycle with a relay-driven pump
5. Limit-switch test, then X homing with saved calibration

### Current limitations

- Open loop: no encoders, so lost steps are not detected
- No homing on Z or Y, no emergency stop, no joint-limit or collision checks
- Tool and tawa dimensions are not measured in this repository
- Dosa quality has not been evaluated

<a id="wiring"></a>

## 🔌 Hardware & Wiring

**Parts:** MAX32690 EVKIT (Arm Cortex-M4F, 120 MHz), CNC Shield V3, three TMC2209 drivers, stepper motors, relay module with separately powered pump, SPDT limit switch, tawa.

<p align="center"><img src="docs/assets/system-architecture.svg" alt="System architecture from host PC and limit switch through the MAX32690 to motor drivers and relay" width="100%"></p>

<p align="center"><img src="docs/assets/hardware-pin-map.svg" alt="Pin map of the SCARA firmware" width="100%"></p>

- The shield's **EN pin must be tied to GND**; the firmware does not drive it, so the motors stay energised.
- MAX32690 GPIO is not 5 V tolerant. Feed the shield's logic supply with **3.3 V**.
- Limit switch: NC to JH4 pin 2 (P2.7), COM to JH4 pin 10 (GND). See [`limit_switch_test/README.md`](limit_switch_test/README.md).

### On-board pins used by the learning modules

| Signal | Pin | Signal | Pin |
|---|---|---|---|
| D1 red LED (active low) | P0.14 | TFT CLK | P2.25 |
| D2 green LED (active low) | P2.12 | TFT MOSI | P2.24 |
| SW2 button | P4.0 | TFT CS | P2.11 |
| Joystick VRX / VRY | P3.0 / P3.1 | Joystick switch | P2.0 |

P2.24 drives the relay in the SCARA firmware and TFT MOSI in the display modules. Do not connect both uses at once.

<a id="gallery"></a>

## 🎞️ Demo Gallery

| Item | What it is |
|---|---|
| [Portfolio website](https://rathish-rk-123.github.io/ANALOG-DEVICES/) | MAX32690 Learning Lab and interactive SCARA cycle with playback speed, scrubbing and camera controls |
| [SCARA model](docs/assets/scara-assembly.glb) | SolidWorks assembly in the exported pose. The website applies the [joint transforms](docs/scara-cad.md) at runtime. |
| [Firmware sequence](docs/assets/scara-firmware-sequence.svg) | Illustration of pour, then spread |
| [IK visualiser recording](14_msdk_stepper_test/video_working_sample.mp4) | Screen recording of software, **not** of the robot |
| [UART shell screenshot](uart_verification.png) | Board console evidence from the original author |

No photograph or video of the physical robot is in the repository yet.

<a id="testing"></a>

## ✅ Test and Verification

Checked in December 2026 on a clean copy of the sources, with no hardware attached:

- **MSDK builds:** `14_msdk_stepper_test`, `15_msdk_dosa_spiral`, `limit_switch_test`, `09_ble_led`, `12_ble_dino_game`, `relay`, `spiral_motor` and `loopback_SPI` build. `circle` does not.
- **Zephyr builds:** the projects tried with Zephyr 4.4.2 stop at devicetree (`m4_sram` label defined twice). Their generated overlays target 4.3.0, which was not installed.
- **Host tests:** `host_test/run.sh` does not compile as committed, because it calls `boot_autostart()` while the firmware has `boot_autohome()`. With that one name changed in a temporary copy, **55 of 60 checks pass**. The 5 failures expect the older behaviour of starting a dosa automatically after boot.

<a id="documentation"></a>

## 📚 Documentation

- [`limit_switch_test/README.md`](limit_switch_test/README.md): switch wiring and test
- [`14_msdk_stepper_test/VIDEO_CIRCLE_README.md`](14_msdk_stepper_test/VIDEO_CIRCLE_README.md): notes on an earlier, larger spiral (its constants differ from the current firmware)
- [`15_msdk_dosa_spiral/README.md`](15_msdk_dosa_spiral/README.md): locked prototype and its preconditions
- [`CLAUDE.md`](CLAUDE.md): original author's module notes
- [MAX32690 product page](https://www.analog.com/en/products/max32690.html) · [EV kit](https://www.analog.com/en/resources/evaluation-hardware-and-software/evaluation-boards-kits/max32690evkit.html) · [MSDK user guide](https://analogdevicesinc.github.io/msdk/USERGUIDE/) · [Zephyr documentation](https://docs.zephyrproject.org/) · [TMC2209](https://www.analog.com/en/products/tmc2209.html)

### Repository map

```text
├── docs/                    website, animations, asset generator
├── 14_msdk_stepper_test/    SCARA firmware, tests, tools, datasheets
├── limit_switch_test/       limit switch bring-up
├── 15_msdk_dosa_spiral/     motion-locked spiral prototype
├── 02_ … 13_, blink*/       learning modules
└── circle/ relay/ spiral_motor/ loopback_SPI/ 3motors_with_tft/   experiments
```

To regenerate the graphics: `python3 docs/generate_assets.py`. To publish the website: repository **Settings → Pages → Deploy from a branch → `main` / `docs`**.

<a id="safety"></a>

## 🛡️ Safety

- **The arm moves on its own after reset** when a calibration is saved. Keep clear at power-up; send `STOP` during the 3 s countdown to cancel.
- `STOP` is a software command, **not an emergency stop**. Keep a physical way to cut motor power within reach.
- Only X has a limit switch, and its pulse limit is not a mechanical safe limit. Z and Y can drive into a hard stop.
- A stop can lose steps; home X again and reset Z and Y by hand.
- Test new motion with the tawa cold, no batter and the tool clear of obstacles.
- Set each driver's current limit for its motor and watch driver and motor temperature.
- Keep the pump supply separate from the board and batter away from electronics.

## Technical Lessons

- Select VDDIOH for header GPIO, then read the configuration back before moving.
- Wire a limit switch normally closed, so a broken wire reads as "stop".
- Erase before writing calibration, so a power cut leaves no record instead of a wrong one.
- A tool offset from the link end needs its own effective length and angle in the inverse kinematics.
- From the original author's notes: Zephyr 4.3 in CFS 2.3.0 has no BLE HCI driver for this chip (use MSDK + Cordio), and `display_write()` was too slow for the TFT game.

## Roadmap

**Done:** learning modules (original author) · three-axis step/dir control · spiral and pour cycle firmware · X homing with saved calibration

**Planned:** validate the full cycle on the machine · update the host tests · home Z and Y · hardware emergency stop · joint limits · photograph and film the prototype · tune batter volume and spread

---

<p align="center"><a href="#quick-start">Quick Start</a> · <a href="#scara">SCARA</a> · <a href="#safety">Safety</a><br><sub>Maintained by <a href="https://github.com/Rathish-RK-123">Rathish-RK-123</a>. Third-party code, datasheets and upstream material remain under their owners' terms.</sub></p>
