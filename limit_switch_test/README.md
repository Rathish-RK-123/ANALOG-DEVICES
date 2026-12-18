# Limit switch test (MAX32690 EVKit_V1, MSDK, CodeFusion Studio 2.4.0)

Reads one SPDT limit switch and prints debounced state changes. No motors,
drivers or relays are configured.

## Wiring (board unpowered)

Header **JH4** (PORT 2):

| Switch | JH4 pin | Header label | Signal |
|---|---|---|---|
| NC  | 2  | 7   | P2.7 |
| COM | 10 | GND | ground |
| NO  | -  | -   | not connected |

Do not touch pin 1 (V_AUX, a supply). JH1 and JH2 also have a "7" label: those
are P0.7 and P1.7, not this pin. Leave JP3 open (factory default).

Source: MAX32690 EV Kit data sheet (ADI), schematic "GPIO HEADERS", PDF page 18.

## Open in CodeFusion Studio

Preferred (the CFS layout): File > Open Workspace from File >
`limit_switch_test.code-workspace`. Opening this folder also works.
If the window was already open while files changed, run
Command Palette > Developer: Reload Window.

## Build

CFS Actions panel > Build > `build`. From a terminal:

    make -C /home/rk/Documents/Analog_Deviced_Hackathon/limit_switch_test/m4 -j8

Output: `m4/build/m4.elf`. Needs `arm-none-eabi-gcc` on PATH (your `~/.bashrc`
already adds it). Clean: same command with `distclean`.

## Flash (on-board debugger / CMSIS-DAP)

CFS Actions panel > Flash > `flash & run (OpenOCD)`. Or from `m4/`:

    openocd -s $HOME/analog/cfs/2.4.0/Tools/openocd/share/openocd/scripts \
      -f interface/cmsis-dap.cfg -f target/max32690.cfg \
      -c "program build/m4.elf verify reset exit"

## Serial monitor: 115200 8N1

Task `serial monitor (115200)`, or:

    python3 -m serial.tools.miniterm /dev/serial/by-id/usb-FTDI_FT231X_USB_UART_D30GQG60-if00-port0 115200

Exit with Ctrl+]. Press SW1 (reset) to see the banner again.

## Files

- `m4/src/main.c`: application
- `.cfs/limit_switch_test.cfsconfig`: pin and clock config (CFS Config Tool). It
  generates `m4/soc_init.c`, `soc_init.h`, `config.mk`, `memory.ld`
- `m4/project.mk`: build settings (CFS template plus a marked addition)

`SystemInit` runs the generated `PinInit()`, which locks GPIO configuration, so
the board support code's LED setup (P0.7, P0.8, P0.9, P0.14, P2.12) has no
effect. Those pins are never made outputs.

## Pins that look usable but are not

- **P0.10:** JH1 **pin 5**, not pin 10 (pin 10 is GND). Its link to the header,
  R39, is not fitted (schematic page 20), so the header pin is not connected.
- **P0.23:** JH1 pin 7, driven by the 12.288 MHz audio oscillator (page 22).
