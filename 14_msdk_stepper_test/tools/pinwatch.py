#!/usr/bin/env python3
"""Show which MAX32690 GPIO pin changes when you operate the limit switch.

Reads the running chip through the debugger: no flash, reset, halt or motion.
Weak pull-ups are added only to unused (input, unpulled, GPIO-mode) pins and
removed again on exit. Usage: tools/pinwatch.py [seconds]   (Ctrl+C to stop)
"""
import os, socket, subprocess, sys, time

OCD = os.path.expanduser("~/analog/cfs/2.4.0/Tools/openocd")
PORTS = {0: 0x40008000, 1: 0x40009000, 2: 0x4000A000, 3: 0x40080400}
EN0, OUTEN, IN, PAD0, PAD1 = 0x00, 0x0C, 0x24, 0x60, 0x64

def main():
    seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 180
    ocd = subprocess.Popen(
        [OCD + "/bin/openocd", "-s", OCD + "/share/openocd/scripts",
         "-f", "interface/cmsis-dap.cfg", "-f", "target/max32690.cfg",
         "-c", "gdb_port disabled; telnet_port disabled; tcl_port 6666; init"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    sock, saved = None, {}
    try:
        for _ in range(50):
            time.sleep(0.2)
            try:
                sock = socket.create_connection(("localhost", 6666), 2)
                break
            except OSError:
                if ocd.poll() is not None:
                    break
        if sock is None:
            sys.exit("Cannot reach the board. Close any debug/flash session and retry.")

        def tcl(cmd):
            sock.sendall(cmd.encode() + b"\x1a")
            data = b""
            while not data.endswith(b"\x1a"):
                data += sock.recv(4096)
            return data[:-1].decode()

        def read(addr):
            return int(tcl(f"read_memory {addr:#x} 32 1"), 0)

        def write(addr, value):
            tcl(f"mww {addr:#x} {value:#x}")

        watch = {}
        for port, base in PORTS.items():
            gpio, outen = read(base + EN0), read(base + OUTEN)
            pad0, pad1 = read(base + PAD0), read(base + PAD1)
            inputs = gpio & ~outen & (0x3FF if port == 3 else 0xFFFFFFFF)
            add = inputs & ~pad0 & ~pad1
            saved[base + PAD0] = pad0
            write(base + PAD0, pad0 | add)
            watch[port] = inputs
        time.sleep(0.3)

        last = {p: read(b + IN) & watch[p] for p, b in PORTS.items()}
        level = (read(PORTS[0] + IN) >> 10) & 1
        print(f"P0.10 (firmware's limit pin) now reads {level} "
              f"({'open / not reaching GND' if level else 'connected to GND'})")
        print("Do not touch the switch or wires for 3 seconds...", flush=True)
        quiet_end = time.time() + 3
        while time.time() < quiet_end:
            for port, base in PORTS.items():
                now = read(base + IN) & watch[port]
                noisy = now ^ last[port]
                if noisy:
                    for bit in range(32):
                        if noisy >> bit & 1:
                            print(f"  ignoring P{port}.{bit}: it changes on its own")
                    watch[port] &= ~noisy
                    last[port] &= ~noisy
                    last[port] &= watch[port]
            time.sleep(0.01)
        print("Now press and HOLD the switch for 1 s, release for 1 s; repeat.", flush=True)
        end, changes, count = time.time() + seconds, 0, {}
        while time.time() < end:
            for port, base in PORTS.items():
                diff = (read(base + IN) & watch[port]) ^ last[port]
                for bit in range(32):
                    if not watch[port] >> bit & 1:
                        continue
                    # A new level must hold for 5 samples (about 0.2 s).
                    n = count[port, bit] = count.get((port, bit), 0) + 1 if diff >> bit & 1 else 0
                    if n >= 5:
                        count[port, bit] = 0
                        last[port] ^= 1 << bit
                        value = last[port] >> bit & 1
                        changes += 1
                        print(f"  P{port}.{bit} -> {value} "
                              f"({'HIGH, open' if value else 'LOW, to GND'})", flush=True)
            time.sleep(0.02)
        print(f"Done: {changes} changes seen.")
    except KeyboardInterrupt:
        print("\nStopping.")
    finally:
        if sock:
            try:
                for addr, value in saved.items():
                    sock.sendall(f"mww {addr:#x} {value:#x}".encode() + b"\x1a")
                    sock.recv(4096)
                sock.sendall(b"shutdown\x1a")
                time.sleep(0.3)
            except OSError:
                print("WARNING: could not restore pull-ups; press the board reset.")
        ocd.terminate()

if __name__ == "__main__":
    main()
