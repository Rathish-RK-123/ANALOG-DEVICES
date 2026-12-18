#!/usr/bin/env python3
"""Generate every SVG used by README.md and the website (standard library only).

    python3 docs/generate_assets.py

Writes docs/assets/*.svg and docs/scenes.js. Arm geometry and spiral constants
are copied from 14_msdk_stepper_test/main.c; everything else is illustrative.
"""
import json
import math
from pathlib import Path

DOCS = Path(__file__).resolve().parent
ASSETS = DOCS / "assets"

BG, GREEN_L, GREEN, PINK_L, PINK = "#FFFFFF", "#DDF3E5", "#91CDA8", "#F9E4EB", "#E9AFC2"
TEXT, TEXT2, BORDER, GREY, GREY_D = "#20262D", "#727C83", "#E8ECE9", "#C9D1CD", "#98A29D"
BATTER, BATTER_D = "#F6DFA8", "#D9A94E"
FONT = "font-family=\"-apple-system,'Segoe UI',Roboto,Helvetica,Arial,sans-serif\""

# From main.c
L1, L2, NOZZLE_LATERAL = 228.0, 144.0, -50.4
CENTER = (161.22, 161.22)
R_OUT, TURNS, PITCH = 48.0, 2.0, 0.5


def text(x, y, s, size=16, fill=TEXT, weight=400, anchor="start", extra=""):
    return (f'<text x="{x}" y="{y}" font-size="{size}" fill="{fill}" font-weight="{weight}" '
            f'text-anchor="{anchor}" {extra}>{s}</text>')


def rect(x, y, w, h, fill, r=8, stroke="none", sw=1, extra=""):
    return (f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" fill="{fill}" '
            f'stroke="{stroke}" stroke-width="{sw}" {extra}/>')


def svg(w, h, title, desc, body):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" '
            f'role="img" {FONT}>\n<title>{title}</title>\n<desc>{desc}</desc>\n'
            f'{rect(0, 0, w, h, BG, 18, BORDER, 2)}\n{body}\n</svg>\n')


# ---------------------------------------------------------------- MAX32690 ----
MAX_T = 14.0


def appear(t0, t1=0.6, still=False):
    """Fade an element in at t0 and out just before the loop restarts."""
    if still:
        return ""
    k = [0, t0, t0 + t1, MAX_T - 0.6, MAX_T]
    return (f'<animate attributeName="opacity" dur="{MAX_T}s" repeatCount="indefinite" '
            f'values="0;0;1;1;0" keyTimes="{";".join(f"{v / MAX_T:.4f}" for v in k)}"/>')


def max32690(still=False):
    a = lambda t0, t1=0.6: appear(t0, t1, still)
    b = []
    b.append(text(48, 56, "MAX32690 Learning Lab", 32, weight=700))
    b.append(text(48, 84, "One evaluation kit, a growing set of embedded experiments leading to a SCARA robot", 16, TEXT2))

    # peripheral cards: (side, row, title, note, built_in_audit)
    cards = [
        ("L", 0, "GPIO", "LEDs, button, limit switch", True),
        ("L", 1, "UART", "115200 baud command link", True),
        ("L", 2, "PWM (software)", "Timer-driven LED fade", False),
        ("L", 3, "ADC", "Joystick module, paused", False),
        ("R", 0, "BLE / Cordio", "Phone to board commands", True),
        ("R", 1, "TFT", "ST7735 on-board display", False),
        ("R", 2, "TMC2209", "Step/dir stepper control", True),
        ("R", 3, "Relay output", "Batter pump switching", True),
    ]
    paths, pulses = [], []
    for i, (side, row, name, note, built) in enumerate(cards):
        y = 128 + row * 100
        x = 48 if side == "L" else 912
        t = 2.6 + i * 0.35
        edge = x + 240 if side == "L" else x
        bx = 362 if side == "L" else 838
        by = 188 + row * 76
        mid = (edge + bx) / 2
        d = f"M{bx},{by} C{mid},{by} {mid},{y + 36} {edge},{y + 36}"
        color = GREEN if i % 2 == 0 else PINK
        draw = "" if still else (
            f'<animate attributeName="stroke-dashoffset" dur="{MAX_T}s" repeatCount="indefinite" '
            f'values="1.02;1.02;0;0" keyTimes="0;{(t - 0.4) / MAX_T:.4f};{(t + 0.4) / MAX_T:.4f};1"/>')
        paths.append(f'<path d="{d}" fill="none" stroke="{color}" stroke-width="3" pathLength="1" '
                     f'stroke-dasharray="1 2" stroke-dashoffset="{0 if still else 1.02}">{draw}</path>')
        if not still:
            rev = ' keyPoints="1;0" keyTimes="0;1" calcMode="linear"' if i % 3 == 0 else ""
            pulses.append(f'<g opacity="0">{a(t + 0.8, 0.2)}<circle r="5" fill="{color}" stroke="{TEXT}" stroke-width="1">'
                          f'<animateMotion dur="{1.6 + (i % 3) * 0.3}s" repeatCount="indefinite" path="{d}"{rev}/></circle></g>')
        dot = (f'<circle cx="{x + 218}" cy="{y + 20}" r="6" fill="{GREEN if built else BG}" '
               f'stroke="{GREEN if built else PINK}" stroke-width="2.5"/>')
        b.append(f'<g>{a(t)}{rect(x, y, 240, 72, GREEN_L if i % 2 == 0 else PINK_L, 14)}'
                 f'{text(x + 16, y + 31, name, 18, weight=700)}{text(x + 16, y + 55, note, 13, TEXT2)}{dot}</g>')
    b += paths

    # board
    g = [rect(362, 130, 476, 372, "#F4FAF6", 18, GREEN, 3)]
    for cx, cy in ((382, 150), (818, 150), (382, 482), (818, 482)):
        g.append(f'<circle cx="{cx}" cy="{cy}" r="9" fill="{BG}" stroke="{GREY}" stroke-width="3"/>')
    for x0 in (368, 816):  # side headers
        g.append(rect(x0, 172, 16, 282, TEXT, 3))
        g += [f'<circle cx="{x0 + 8}" cy="{184 + 20 * k}" r="3.5" fill="#E7C66B"/>' for k in range(14)]
    g.append(rect(562, 118, 76, 34, GREY, 5, GREY_D, 2) + text(600, 141, "USB", 11, TEXT, 700, "middle"))
    g.append(rect(406, 176, 112, 112, TEXT, 8) + rect(414, 184, 96, 88, "#EEF4F1", 3))
    g.append(text(462, 233, "TFT", 16, TEXT2, 700, "middle"))
    g.append(rect(700, 178, 92, 58, PINK_L, 6, PINK, 2) + text(746, 212, "Radio", 13, TEXT, 700, "middle"))
    g.append(f'<path d="M714,246 h64 v10 h-52 v10 h52" fill="none" stroke="{PINK}" stroke-width="3"/>')
    for k, (col, lab) in enumerate((("#E5707F", "D1"), ("#4FBF7F", "D2"))):
        blink = "" if still else (f'<animate attributeName="opacity" values="{"1;.2;1" if k == 0 else ".2;1;.2"}" '
                                  f'dur="1s" repeatCount="indefinite"/>')
        g.append(f'<circle cx="{420 + 34 * k}" cy="440" r="9" fill="{col}">{blink}</circle>' + text(420 + 34 * k, 468, lab, 11, TEXT2, 700, "middle"))
    for k, lab in enumerate(("SW2", "RESET")):
        x0 = 706 + 56 * k
        g.append(rect(x0, 418, 38, 38, GREY, 6) + f'<circle cx="{x0 + 19}" cy="437" r="11" fill="{TEXT}"/>' + text(x0 + 19, 472, lab, 11, TEXT2, 700, "middle"))
    for k in range(9):  # decoupling parts
        g.append(rect(505 + 22 * k, 462, 12, 7, GREY_D, 1) + rect(505 + 22 * k, 164, 12, 7, GREY_D, 1))
    for d in ("M518,232 H552 V270", "M700,207 H648 V270", "M454,431 V360 H530", "M725,418 V360 H670", "M384,300 H530", "M816,330 H670"):
        g.append(f'<path d="{d}" fill="none" stroke="{GREEN}" stroke-width="2.5" opacity=".8"/>')
    g.append(text(600, 494, "MAX32690 EVKIT (illustration)", 12, TEXT2, 600, "middle"))
    slide = "" if still else (
        f'<animateTransform attributeName="transform" type="translate" dur="{MAX_T}s" repeatCount="indefinite" '
        f'values="0 46;0 46;0 0;0 0" keyTimes="0;{0.3 / MAX_T:.4f};{1.4 / MAX_T:.4f};1" calcMode="spline" '
        f'keySplines="0 0 1 1;.2 .8 .2 1;0 0 1 1"/>')
    b.append(f'<g>{a(0.3, 1.0)}{slide}{"".join(g)}</g>')

    # MCU
    glow = "" if still else ('<animate attributeName="stroke-width" values="4;16;4" dur="2.4s" repeatCount="indefinite"/>'
                             '<animate attributeName="stroke-opacity" values=".8;.15;.8" dur="2.4s" repeatCount="indefinite"/>')
    pins = "".join(rect(534 + 15 * k, 252, 7, 14, GREY_D, 1) + rect(534 + 15 * k, 384, 7, 14, GREY_D, 1) +
                   rect(520, 266 + 15 * k, 14, 7, GREY_D, 1) + rect(666, 266 + 15 * k, 14, 7, GREY_D, 1) for k in range(8))
    b.append(f'<g>{a(1.5)}<rect x="530" y="262" width="140" height="126" rx="12" fill="none" stroke="{GREEN}" stroke-width="5">{glow}</rect>'
             f'{pins}{rect(532, 264, 136, 122, TEXT, 10)}'
             f'{text(600, 312, "MAX32690", 22, BG, 800, "middle")}{text(600, 337, "Arm Cortex-M4F", 13, GREEN_L, 600, "middle")}'
             f'{text(600, 360, "120 MHz", 12, PINK, 600, "middle")}</g>')
    b += pulses

    for i, (lab, w) in enumerate((("Analog Devices MSDK", 210), ("Zephyr RTOS", 150), ("CodeFusion Studio", 190))):
        x = [300, 528, 696][i]
        b.append(f'<g>{a(5.8 + i * 0.3)}{rect(x, 528, w, 36, BG, 18, GREEN if i != 1 else PINK, 2)}'
                 f'{text(x + w / 2, 551, lab, 14, TEXT, 700, "middle")}</g>')
    b.append(f'<circle cx="340" cy="594" r="6" fill="{GREEN}"/>' + text(354, 599, "firmware compiled in this audit", 13, TEXT2))
    b.append(f'<circle cx="610" cy="594" r="6" fill="{BG}" stroke="{PINK}" stroke-width="2.5"/>' + text(624, 599, "source present, not rebuilt", 13, TEXT2))
    return svg(1200, 620, "MAX32690 Learning Lab",
               "Illustration of the MAX32690 evaluation kit connecting to GPIO, UART, PWM, ADC, BLE, TFT, stepper drivers and a relay.",
               "\n".join(b))


# ------------------------------------------------------------------- SCARA ----
FPS, T = 20, 20.0
S, OX, OY, TILT = 1.75, 150, 470, 0.55
ARM_Z, HIGH_Z, LOW_Z, POUR_Z = 150.0, 95.0, 14.0, 34.0
ROT = math.radians(45)


def ik(x, y, l2):
    c = (x * x + y * y - L1 * L1 - l2 * l2) / (2 * L1 * l2)
    e = math.acos(c)
    s = math.atan2(y, x) - math.atan2(l2 * math.sin(e), L1 + l2 * math.cos(e))
    return s, e


def joints_for(point, lateral):
    """Joint angles that put the tool (L2, lateral) in the link-2 frame on point."""
    s, e = ik(*point, math.hypot(L2, lateral))
    return s, e - math.atan2(lateral, L2)


def fk(s, e, lateral=0.0):
    el = (L1 * math.cos(s), L1 * math.sin(s))
    a = s + e
    tip = (el[0] + L2 * math.cos(a) - lateral * math.sin(a), el[1] + L2 * math.sin(a) + lateral * math.cos(a))
    return el, tip


def view(p):
    """World mm -> view-plane mm: rotate so the tawa sits to the right of the base."""
    return (p[0] * math.cos(ROT) + p[1] * math.sin(ROT), -p[0] * math.sin(ROT) + p[1] * math.cos(ROT))


def scr(p, z=0.0):
    u, v = view(p)
    return (OX + S * u, OY - S * TILT * v - S * z)


def spiral_points(n=240):
    """Outward spiral then one closing circle, exactly as walk_spiral() in main.c."""
    end = TURNS * 2 * math.pi
    pts = []
    for phase, span, count in ((0, end, n), (1, 2 * math.pi, n // 2)):
        for i in range(0 if phase == 0 else 1, count + 1):
            th = span * i / count
            r = R_OUT if phase else R_OUT * (th / end) ** PITCH
            ang = end + th if phase else th
            pts.append((CENTER[0] + r * math.cos(ang), CENTER[1] + r * math.sin(ang)))
    return pts


def smooth(x):
    x = min(1.0, max(0.0, x))
    return x * x * (3 - 2 * x)


def lerp(a, b, k):
    return a + (b - a) * k


def timeline(tool):
    """Per-frame joint angles, tool height, pour and trail state.

    tool="nozzle": the nozzle pours and then traces the spiral.
    tool="spreader": firmware order; nozzle pours at the centre, then the
    spreading tool traces the spiral.
    """
    spiral = spiral_points()
    cum = [0.0]
    for p, q in zip(spiral, spiral[1:]):
        cum.append(cum[-1] + math.dist(p, q))
    nozzle_lat = 0.0 if tool == "nozzle" else NOZZLE_LATERAL
    home = (math.radians(55), math.radians(30))
    pour_pose = joints_for(CENTER, nozzle_lat)
    start_pose = joints_for(CENTER, 0.0)
    end_pose = joints_for(spiral[-1], 0.0)
    frames = []
    for i in range(int(T * FPS) + 1):
        t = i / FPS
        s, e = home
        z, pour, pool, drawn, phase = HIGH_Z, False, 0.0, 0.0, 0
        if t >= 1.2:  # base first, elbow follows
            s = lerp(home[0], pour_pose[0], smooth((t - 1.2) / 1.6))
            e = lerp(home[1], pour_pose[1], smooth((t - 2.4) / 1.6))
            phase = 1 if t < 2.6 else 2
        if t >= 4.2:
            z, phase = lerp(HIGH_Z, POUR_Z, smooth((t - 4.2) / 1.0)), 3
        if t >= 5.3:
            pour, pool, phase = t < 6.6, smooth((t - 5.3) / 1.3), 4
        if t >= 6.6:
            if tool == "spreader":  # lift, bring the spreader to the centre, lower
                up = smooth((t - 6.6) / 0.4)
                move = smooth((t - 7.0) / 0.6)
                down = smooth((t - 7.6) / 0.4)
                s = lerp(pour_pose[0], start_pose[0], move)
                e = lerp(pour_pose[1], start_pose[1], move)
                z = lerp(lerp(POUR_Z, HIGH_Z * 0.6, up), LOW_Z, down)
            else:
                pour = True
                z = POUR_Z
            phase = 5
        if t >= 8.0:  # firmware slows toward the edge; ease the parameter the same way
            k = min(1.0, (t - 8.0) / 7.0)
            k = k + 0.35 * k * (1 - k)
            f = k * (len(spiral) - 1)
            j = min(int(f), len(spiral) - 2)
            p = (lerp(spiral[j][0], spiral[j + 1][0], f - j), lerp(spiral[j][1], spiral[j + 1][1], f - j))
            s, e = joints_for(p, 0.0)
            drawn = lerp(cum[j], cum[j + 1], f - j)
            z = LOW_Z if tool == "spreader" else POUR_Z
            phase = 5
            pour = tool == "nozzle" and t < 15.0
        if t >= 15.0:
            z, phase = lerp(LOW_Z if tool == "spreader" else POUR_Z, HIGH_Z, smooth((t - 15.0) / 1.0)), 6
        if t >= 16.1:
            k = smooth((t - 16.1) / 1.8)
            s, e = lerp(end_pose[0], home[0], k), lerp(end_pose[1], home[1], k)
            phase = 7
        if t >= 18.0:
            phase = 8
        frames.append(dict(s=s, e=e, z=z, pour=pour, pool=pool, drawn=drawn, phase=phase))
    return frames, spiral, cum[-1], nozzle_lat


STEPS = ["Home position", "Base axis rotates", "Elbow joint follows", "Dispensing head lowers",
         "Batter dispensed at the centre", "Spiral spreading, centre outward",
         "Head retracts", "Arm returns to home"]


def anim(attr, values, still):
    if still is not None:
        return ""
    return f'<animate attributeName="{attr}" dur="{T}s" repeatCount="indefinite" values="{";".join(values)}"/>'


def move(points, still):
    if still is not None:
        return ""
    return (f'<animateTransform attributeName="transform" type="translate" dur="{T}s" repeatCount="indefinite" '
            f'values="{";".join(f"{x:.1f} {y:.1f}" for x, y in points)}"/>')


def scara(tool="nozzle", still=None):
    """still=None animates; still=<seconds> freezes that frame (reduced motion)."""
    fr, spiral, length, nozzle_lat = timeline(tool)
    i0 = 0 if still is None else int(still * FPS)
    n = lambda v: f"{v:.1f}"
    base = scr((0, 0), ARM_Z)
    elbows, tips, grounds, nozzles, ntops = [], [], [], [], []
    rails, nrails = [], []  # lower ends of the lift rails, hidden inside each tool
    for f in fr:
        el, tip = fk(f["s"], f["e"])
        _, noz = fk(f["s"], f["e"], nozzle_lat)
        elbows.append(scr(el, ARM_Z))
        tips.append(scr(tip, ARM_Z))
        grounds.append(scr(tip, f["z"]))
        nozzles.append(scr(noz, f["z"]))
        ntops.append(scr(noz, ARM_Z))
        rails.append(scr(tip, f["z"] + 24))
        nrails.append(scr(noz, f["z"] + 24))

    def link(a_pts, b_pts, color, width):
        ax, ay = a_pts[i0]
        bx, by = b_pts[i0]
        out = []
        for w, c in ((width + 6, GREY_D), (width, color)):
            out.append(f'<line x1="{n(ax)}" y1="{n(ay)}" x2="{n(bx)}" y2="{n(by)}" stroke="{c}" stroke-width="{w}" stroke-linecap="round">'
                       + anim("x1", [n(p[0]) for p in a_pts], still) + anim("y1", [n(p[1]) for p in a_pts], still)
                       + anim("x2", [n(p[0]) for p in b_pts], still) + anim("y2", [n(p[1]) for p in b_pts], still) + "</line>")
        return "".join(out)

    def joint(pts, r, label=""):
        x, y = pts[i0]
        lab = text(0, 4, label, 10, TEXT, 700, "middle", 'class="axis"') if label else f'<circle r="4" fill="{TEXT}"/>'
        return (f'<g transform="translate({n(x)} {n(y)})">{move(pts, still)}'
                f'<ellipse rx="{r}" ry="{r * .8}" fill="{BG}" stroke="{TEXT}" stroke-width="3"/>{lab}</g>')

    b = [text(40, 48, "SCARA dosa robot", 30, weight=700),
         text(40, 74, "Illustrative 2.5D view. Arm lengths and spiral path follow the firmware; other dimensions are not measured.", 14, TEXT2)]

    # tawa + batter, drawn in world millimetres so strokes are foreshortened correctly
    cx, cy = scr(CENTER)
    cu, cv = view(CENTER)
    b.append(f'<ellipse cx="{n(cx)}" cy="{n(cy + 16)}" rx="{100 * S}" ry="{100 * S * TILT}" fill="{GREY}"/>')
    b.append(f'<ellipse cx="{n(cx)}" cy="{n(cy)}" rx="{100 * S}" ry="{100 * S * TILT}" fill="#4A5258" stroke="{TEXT}" stroke-width="3"/>')
    b.append(f'<ellipse cx="{n(cx)}" cy="{n(cy)}" rx="{84 * S}" ry="{84 * S * TILT}" fill="none" stroke="#626B71" stroke-width="2"/>')

    def local(p):
        u, v = view(p)
        return (u - cu, -(v - cv))
    d = "M" + " L".join(f"{x:.2f},{y:.2f}" for x, y in map(local, spiral))
    offs = [f"{length + 1 - f['drawn']:.1f}" for f in fr]
    vis = ["1" if f["drawn"] > 0 else "0" for f in fr]
    trail = lambda color, width: (
        f'<path d="{d}" fill="none" stroke="{color}" stroke-width="{width}" stroke-linecap="round" stroke-linejoin="round" '
        f'stroke-dasharray="{length:.1f} {length + 40:.1f}" stroke-dashoffset="{offs[i0]}" opacity="{vis[i0]}">'
        + anim("stroke-dashoffset", offs, still) + anim("opacity", vis, still) + "</path>")
    pool_r = [f"{26 * f['pool']:.1f}" for f in fr]
    fade = "" if still is not None else (
        f'<animate attributeName="opacity" dur="{T}s" repeatCount="indefinite" values="1;1;0" keyTimes="0;{19.3 / T};1"/>')
    b.append(f'<g transform="translate({n(cx)} {n(cy)}) scale({S} {S * TILT})">{fade}'
             f'<circle r="{pool_r[i0]}" fill="{BATTER}">{anim("r", pool_r, still)}</circle>'
             f'{trail(BATTER, 23)}{trail(BATTER_D, 2.4)}</g>')
    b.append(text(n(cx), n(cy + 100 * S * TILT + 42), "Tawa", 14, TEXT2, 600, "middle"))

    # column
    foot = scr((0, 0), 0)
    b.append(f'<ellipse cx="{n(foot[0])}" cy="{n(foot[1])}" rx="68" ry="30" fill="{GREY}" stroke="{GREY_D}" stroke-width="3"/>')
    b.append(rect(n(foot[0] - 24), n(base[1]), 48, n(foot[1] - base[1]), GREEN_L, 6, GREEN, 3))
    b.append(rect(n(foot[0] - 34), n(foot[1] - 56), 68, 50, TEXT, 8) + text(n(foot[0]), n(foot[1] - 26), "BASE", 12, BG, 700, "middle"))

    # arm
    b.append(link([base] * len(fr), elbows, GREEN_L, 30))
    b.append(link(elbows, tips, PINK_L, 24))
    b.append(joint([base] * len(fr), 24, "X"))
    b.append(joint(elbows, 19, "Z"))
    if tool == "spreader":
        b.append(link(tips, ntops, PINK_L, 10))

    # vertical lift at the wrist (firmware axis "Y")
    b.append(link(tips, rails, GREY, 10))
    b.append(joint(tips, 14, "Y"))

    # feed tube from a reservoir on the column to the nozzle
    heads = [(x, y - 62) for x, y in nozzles]
    tube = [f"M{n(base[0] - 8)},{n(base[1] - 40)} C{n(base[0] + 60)},{n(base[1] - 90)} {n(x)},{n(y - 45)} {n(x)},{n(y)}" for x, y in heads]
    b.append(rect(n(base[0] - 34), n(base[1] - 78), 42, 52, BG, 8, TEXT, 2.5) + rect(n(base[0] - 30), n(base[1] - 56), 34, 26, BATTER, 4))
    b.append(f'<path d="{tube[i0]}" fill="none" stroke="{PINK}" stroke-width="6" stroke-linecap="round">{anim("d", tube, still)}</path>')

    if tool == "spreader":
        x, y = grounds[i0]
        b.append(f'<g transform="translate({n(x)} {n(y)})">{move(grounds, still)}'
                 f'<path d="M-17,-34 H17 V-16 C17,4 -17,4 -17,-16 Z" fill="#DCE3E0" stroke="{TEXT}" stroke-width="2.5"/>'
                 f'{rect(-9, -50, 18, 18, GREY_D, 3)}</g>')
        b.append(link(ntops, nrails, GREY, 8))

    # batter stream and dispensing head
    x, y = nozzles[i0]
    op = ["1" if f["pour"] else "0" for f in fr]
    stream_y2 = [n(S * f["z"] - 2) for f in fr]
    b.append(f'<g transform="translate({n(x)} {n(y)})">{move(nozzles, still)}'
             f'<line x1="0" y1="0" x2="0" y2="{stream_y2[i0]}" stroke="{BATTER_D}" stroke-width="5" stroke-linecap="round" stroke-dasharray="9 5" opacity="{op[i0]}">'
             + anim("y2", stream_y2, still) + anim("opacity", op, still)
             + ('<animate attributeName="stroke-dashoffset" values="14;0" dur="0.35s" repeatCount="indefinite"/>' if still is None else "")
             + '</line>'
             f'{rect(-15, -62, 30, 40, BG, 6, TEXT, 2.5)}{rect(-15, -52, 30, 9, PINK, 0)}'
             f'<path d="M-15,-22 H15 L5,-6 V0 H-5 V-6 Z" fill="{GREY}" stroke="{TEXT}" stroke-width="2.5" stroke-linejoin="round"/></g>')

    # step list
    px = 800
    b.append(rect(px - 20, 100, 372, 8 * 46 + 24, BG, 16, BORDER, 2))
    for k, label in enumerate(STEPS):
        if k == 5 and tool == "nozzle":
            label = "Nozzle traces the spiral outward"
        y = 124 + k * 46
        on = [("1" if min(f["phase"], 7) == k else "0") for f in fr]
        b.append(f'<g opacity="{on[i0]}">{anim("opacity", on, still)}{rect(px - 8, y - 8, 348, 38, GREEN_L, 10)}</g>')
        b.append(f'<circle cx="{px + 14}" cy="{y + 11}" r="13" fill="{PINK_L}" stroke="{PINK}" stroke-width="2"/>')
        b.append(text(px + 14, y + 16, k + 1, 13, TEXT, 700, "middle") + text(px + 38, y + 16, label, 15, TEXT, 600))

    done = [("1" if f["phase"] == 8 else "0") for f in fr]
    b.append(f'<g opacity="{done[i0]}">{anim("opacity", done, still)}{rect(px - 20, 524, 372, 56, TEXT, 14)}'
             f'{text(px + 166, 548, "SCARA motion controlled by", 14, GREEN_L, 600, "middle")}'
             f'{text(px + 166, 569, "the MAX32690 platform", 16, BG, 800, "middle")}</g>')
    b.append(text(40, 624, "X = base rotation   ·   Z = elbow rotation   ·   Y = vertical lift   (axis names as wired on the CNC shield)", 13, TEXT2))

    desc = ("Animation of a two-link SCARA arm with a batter dispensing nozzle spreading a dosa in a spiral on a round tawa."
            if tool == "nozzle" else
            "Animation of the firmware order: the nozzle pours at the centre, then a spreading tool traces a spiral on the tawa.")
    return svg(1200, 646, "SCARA dosa robot", desc, "\n".join(b))


# ---------------------------------------------------------- static diagrams ----
def box(x, y, w, h, title, lines, fill, stroke="none", dash=False):
    extra = 'stroke-dasharray="7 5"' if dash else ""
    out = [rect(x, y, w, h, fill, 14, stroke, 2, extra), text(x + w / 2, y + 30, title, 17, TEXT, 700, "middle")]
    out += [text(x + w / 2, y + 54 + 20 * i, s, 13, TEXT2, 400, "middle") for i, s in enumerate(lines)]
    return "".join(out)


def arrow(d, dash=False):
    extra = ' stroke-dasharray="7 5"' if dash else ""
    return f'<path d="{d}" fill="none" stroke="{GREY_D}" stroke-width="2.5" marker-end="url(#a)"{extra}/>'


def marker():
    return (f'<defs><marker id="a" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">'
            f'<path d="M0,0 L10,5 L0,10 z" fill="{GREY_D}"/></marker></defs>')


def architecture():
    b = [marker(), text(40, 46, "System architecture", 26, weight=700),
         box(40, 80, 250, 100, "Host PC", ["Serial commands", "DOSA · SPIRAL · PY · STOP"], PINK_L),
         box(40, 220, 250, 100, "X limit switch", ["NC contact to GND", "P2.7, internal pull-up"], PINK_L),
         box(40, 360, 250, 100, "Build tools", ["CodeFusion Studio", "MSDK · Zephyr"], BG, BORDER),
         box(420, 140, 300, 250, "MAX32690 EVKIT", ["UART2 command parser", "Inverse kinematics", "Spiral path generator",
                                                   "Step/dir pulse output", "X homing + saved calibration", "Relay control"], GREEN_L, GREEN),
         box(850, 80, 310, 120, "3 × TMC2209 on CNC Shield V3", ["X: base rotation", "Z: elbow rotation", "Y: vertical lift"], BG, GREEN),
         box(850, 240, 310, 90, "Stepper motors", ["Drive the SCARA joints and lift"], BG, BORDER),
         box(850, 370, 310, 90, "Relay module → pump", ["Separately powered; timed 5 s pour"], BG, PINK),
         box(420, 440, 300, 80, "Not yet fitted", ["Emergency stop · Y/Z homing"], BG, GREY_D, True),
         arrow("M290,130 C360,130 350,210 418,210"), arrow("M290,270 H418"), arrow("M290,410 C350,410 360,340 418,340"),
         arrow("M720,200 C790,200 780,140 848,140"), arrow("M1005,200 V238"), arrow("M720,340 C790,340 780,415 848,415"),
         arrow("M570,440 V392", True)]
    return svg(1200, 550, "System architecture",
               "Host PC and limit switch connect to the MAX32690, which drives three TMC2209 stepper drivers and a relay.", "".join(b))


PINS = [("P0.8", "X STEP", "Base", "JH1 → shield D2"), ("P0.9", "X DIR", "Base", "JH1 → shield D5"),
        ("P2.28", "Y STEP", "Lift", "JH5 → shield D3"), ("P2.29", "Y DIR", "Lift", "JH5 → shield D6"),
        ("P2.26", "Z STEP", "Elbow", "JH5 → shield D4"), ("P2.27", "Z DIR", "Elbow", "JH5 → shield D7"),
        ("P2.24", "RELAY", "Pump", "JH4 pin 8, active high"), ("P2.7", "X LIMIT", "Homing", "JH4 pin 2, NC to GND"),
        ("P1.9", "UART2 RX", "Console", "115200 8N1"), ("P1.10", "UART2 TX", "Console", "115200 8N1")]


def pin_map():
    b = [text(40, 46, "SCARA firmware pin map", 26, weight=700),
         text(40, 72, "Source: 14_msdk_stepper_test/main.c. Check header contacts against the EV kit schematic before wiring.", 14, TEXT2)]
    for i, (pin, sig, use, note) in enumerate(PINS):
        x, y = 40 + 570 * (i % 2), 96 + 70 * (i // 2)
        b.append(rect(x, y, 550, 56, GREEN_L if (i // 2) % 2 == 0 else PINK_L, 12) + rect(x + 10, y + 10, 82, 36, TEXT, 8)
                 + text(x + 51, y + 34, pin, 16, BG, 700, "middle") + text(x + 110, y + 35, sig, 16, TEXT, 700)
                 + text(x + 232, y + 35, use, 14, TEXT2) + text(x + 535, y + 35, note, 14, TEXT, 400, "end"))
    return svg(1200, 470, "SCARA pin map", "Signal assignments for motors, relay, limit switch and UART.", "".join(b))


def trajectory():
    pts = spiral_points()
    k, cx, cy = 4.4, 300, 320
    d = "M" + " L".join(f"{cx + k * (x - CENTER[0]):.1f},{cy - k * (y - CENTER[1]):.1f}" for x, y in pts)
    b = [text(40, 46, "Spreading trajectory", 26, weight=700),
         f'<circle cx="{cx}" cy="{cy}" r="{k * R_OUT}" fill="{GREEN_L}" stroke="{GREEN}" stroke-width="2" stroke-dasharray="6 5"/>',
         f'<path d="{d}" fill="none" stroke="{TEXT}" stroke-width="2.5"/>',
         f'<circle cx="{cx}" cy="{cy}" r="6" fill="{PINK}"/>', text(cx, cy + k * R_OUT + 28, "outer radius 48 mm", 14, TEXT2, 400, "middle")]
    for i, s in enumerate(("r(θ) = 48 mm × (θ / 4π)^0.5", "2 outward turns, then 1 closing circle", "Centre (161.22, 161.22) mm from base",
                           "Link lengths 228 mm and 144 mm", "Slows toward the edge (speed ratio 1 → 0.15)")):
        b.append(rect(580, 130 + 66 * i, 420, 50, PINK_L if i % 2 else GREEN_L, 12) + text(600, 161 + 66 * i, s, 16, TEXT, 600))
    return svg(1040, 580, "Spiral trajectory", "Outward spiral followed by a closing circle, plotted from the firmware constants.", "".join(b))


def tech_strip():
    b, x = [], 8
    for i, label in enumerate(("MAX32690", "Cortex-M4F", "Analog Devices MSDK", "Zephyr RTOS", "CodeFusion Studio",
                               "TMC2209", "BLE / Cordio", "SCARA")):
        w = int(len(label) * 8.2) + 30
        b.append(rect(x, 8, w, 34, GREEN_L if i % 2 == 0 else PINK_L, 17) + text(x + w / 2, 30, label, 14, TEXT, 700, "middle"))
        x += w + 10
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {x - 2} 50" width="{x - 2}" height="50" role="img" {FONT}>'
            f'<title>Technology stack</title>{"".join(b)}</svg>\n')


def main():
    ASSETS.mkdir(parents=True, exist_ok=True)
    scenes = {"max": max32690(), "nozzle": scara("nozzle"), "spreader": scara("spreader")}
    files = {
        "max32690-learning-lab.svg": scenes["max"],
        "max32690-learning-lab-still.svg": max32690(still=True),
        "scara-dosa-robot.svg": scenes["nozzle"],
        "scara-dosa-robot-still.svg": scara("nozzle", still=14.95),
        "scara-firmware-sequence.svg": scenes["spreader"],
        "system-architecture.svg": architecture(),
        "hardware-pin-map.svg": pin_map(),
        "scara-trajectory.svg": trajectory(),
        "tech-strip.svg": tech_strip(),
    }
    for name, data in files.items():
        (ASSETS / name).write_text(data)
        print(f"{name:36s}{len(data) / 1024:8.1f} KB")
    (DOCS / "scenes.js").write_text("/* generated by generate_assets.py */\nwindow.SCENES = " + json.dumps(scenes) + ";\n")


if __name__ == "__main__":
    main()
