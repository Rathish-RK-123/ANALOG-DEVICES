/* MAX32690 EvKit_V1: three TMC2209 step/dir axes over UART2.
 * DOSA: align the nozzle, run the pump relay for five seconds, spread, and return.
 * SPIRAL: spread and return without dispensing.
 * CENTER: acknowledge that the spreader is at the starting pose.
 * MOVE X|Y|Z|ALL CW|CCW <pulses> <low_us>, STOP, PING, STATUS.
 * Single-word commands work without a line ending.
 *
 * X-axis limit-switch homing (X_HOMING_ENABLED):
 * PY       calibrate from the hand-set start pose: find the switch, count the
 *          pulses, return the same count. The count becomes the return offset
 *          (RAM only) that DOSA/SPIRAL use. Never touches Y, Z or the relay.
 * HOME     home X to the switch, then return CCW by the calibrated offset.
 * HSTAT    homing status, switch level and settings.
 * HCAL     calibration: home to the switch and stay there.
 * HJOG CW|CCW <pulses>   calibration jog (switch monitored), then HACCEPT.
 * HACCEPT  take the jogged distance as the return offset (RAM only).
 * HSET SPEED|LATCH|EMERG|OFFSET <value>   run-time settings (RAM only).
 * DOSA and SPIRAL home X first and refuse to move if homing fails.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>

#include "mxc_device.h"
#include "gpio.h"
#include "mxc_delay.h"
#include "mxc_errors.h"
#include "uart.h"
#include "tmr.h"
#include "flc.h"
#include "icc.h"
#include <stddef.h>

/* Retained from your verified working firmware. */
#define X_STEP MXC_GPIO_PIN_8   /* P0.8  GPIO Port 0 / JH1, shield X.STEP (D2) */
#define X_DIR  MXC_GPIO_PIN_9   /* P0.9  GPIO Port 0 / JH1, shield X.DIR  (D5) */
#define Y_STEP MXC_GPIO_PIN_28  /* P2.28 GPIO Port 2 / JH5, shield Y.STEP (D3) */
#define Y_DIR  MXC_GPIO_PIN_29  /* P2.29 GPIO Port 2 / JH5, shield Y.DIR  (D6) */
#define Z_STEP MXC_GPIO_PIN_26  /* P2.26 GPIO Port 2 / JH5, shield Z.STEP (D4) */
#define Z_DIR  MXC_GPIO_PIN_27  /* P2.27 GPIO Port 2 / JH5, shield Z.DIR  (D7) */

#define P0_MASK (X_STEP | X_DIR)
#define P2_MASK (Y_STEP | Y_DIR | Z_STEP | Z_DIR)
#define Y_AXIS_MASK (1 << 1)

/* P2.24, JH4 pin 8. This firmware leaves the TFT interface idle.
 * Use a 3.3 V-compatible control input for the separately powered relay module.
 */
#define RELAY_PORT MXC_GPIO2
#define RELAY_PIN  MXC_GPIO_PIN_24
#ifndef RELAY_ACTIVE_LOW
#define RELAY_ACTIVE_LOW 0
#endif
#if RELAY_ACTIVE_LOW != 0 && RELAY_ACTIVE_LOW != 1
#error "RELAY_ACTIVE_LOW must be 0 or 1"
#endif

#define UART_BAUD       115200
#define MIN_PULSES      1UL
#define MAX_PULSES      100000UL
#define MIN_LOW_US      100UL
#define MAX_LOW_US      10000UL
#define HIGH_US         10UL
#define RAMP_STEPS      200UL
#define START_LOW_US    1500UL
#define DIR_SETUP_US    20UL

/* Values from the v33 HTML screenshot and measured output-shaft rotations. */
#define PI                    3.1415927f
#define L1_MM                 228.0f
#define L2_MM                 144.0f
#define NOZZLE_LATERAL_MM    (-50.40f) /* 90 degrees clockwise in the second-link frame. */
#define CENTER_X_MM           161.22f
#define CENTER_Y_MM           161.22f

#define OUTER_RADIUS_MM      48.0f
#define SPIRAL_TURNS          2.0f
#define SPIRAL_PITCH          0.5f
#define BASE_SPEED_RAD_FRAME  0.15f

#define DECEL_EXPONENT        1.0f
#define EDGE_SPEED_RATIO      0.15f
#define SIM_FPS               60.0f
#define PATH_STEP_RAD         0.02f
#define X_PULSES_PER_REV      27480.0f
#define Z_PULSES_PER_REV      31000.0f
#define X_DIR_INVERT          0
#define Z_DIR_INVERT          0
#define MAX_SEGMENT_PULSES    200L

#define DISPENSE_MS           5000U
#define SPREADER_Y_PULSES     7000U
#define Y_CRUISE_LOW_US       600UL
#define PRE_SPREAD_WAIT_MS    1200U
#define START_WAIT_MS         3000U
#define WAIT_SLICE_MS         10U
#define TRANSFER_MS           600U
#define RETURN_MS             2000U
#define TRANSITION_SLICE_MS   10U

/* ---- X-axis limit-switch homing: configuration --------------------------
 * X_HOMING_ENABLED 0 builds the previous behaviour (no limit input, no homing).
 * Items tagged [CALIBRATE] are placeholders until measured on the machine.
 */
#ifndef X_HOMING_ENABLED
#define X_HOMING_ENABLED 1
#endif
#if X_HOMING_ENABLED != 0 && X_HOMING_ENABLED != 1
#error "X_HOMING_ENABLED must be 0 or 1"
#endif

/* Direction toward the switch.
 * Verified on the machine: CCW (X_DIR LOW) moves X toward the limit switch.
 * Therefore homing seeks CCW, backs off CW, and returns CW to the start pose.
 */
#define X_HOME_CW 0

/* Limit switch input: P2.7 (GPIO port 2, pin 7), JH4 pin 2.
 * Physically verified with the standalone limit-switch test firmware. */
#define X_LIMIT_PORT      MXC_GPIO2
#define X_LIMIT_PIN       MXC_GPIO_PIN_7
#define X_LIMIT_PIN_NAME  "P2.7"

#ifndef X_LIMIT_PIN_VERIFIED
#define X_LIMIT_PIN_VERIFIED 1
#endif

/* Level that means "switch active". NC contact wired pin-to-GND with the
 * internal pull-up: pressed (contact open) = HIGH = 1. For an NO contact to
 * GND use 0. */
#ifndef X_LIMIT_ACTIVE_LEVEL
#define X_LIMIT_ACTIVE_LEVEL 1
#endif
#if X_LIMIT_ACTIVE_LEVEL != 0 && X_LIMIT_ACTIVE_LEVEL != 1
#error "X_LIMIT_ACTIVE_LEVEL must be 0 or 1"
#endif
#if X_HOMING_ENABLED && !X_LIMIT_PIN_VERIFIED
#warning "X limit pin P2.7 is not marked verified; check wiring and board mapping"
#endif

#define X_PULSES_FRAC(d)  ((uint32_t)(X_PULSES_PER_REV / (d)))

/* X homing speeds, as the STEP low time. One pulse takes HIGH_US + low time, so
 * speed = 1000000 / (HIGH_US + low) pulses/s. Moves still ramp from
 * START_LOW_US. TMC2209 needs only about 100 ns for STEP high and low. */
#define HOME_SEEK_LOW_US        1248UL  /* seek and back-off, 795 pulses/s; HSET SPEED */
#define HOME_LATCH_LOW_US       2498UL  /* slow approach, 399 pulses/s; >= START_LOW_US; HSET LATCH */
#define HOME_RETURN_LOW_US       832UL  /* return and HJOG cruise, 1188 pulses/s */
#define HOME_SEEK_MIN_LOW_US     400UL  /* fastest value HSET SPEED accepts */
#define HOME_DEBOUNCE_US        3000UL  /* switch must stay in a state this long (min 2 samples) */
#define HOME_REST_SAMPLES        20U    /* 1 ms apart, taken before any motion */
#define HOME_CONFIRM_SAMPLES     10U    /* 1 ms apart, taken after each stop */
#define HOME_SETTLE_MS           30U
#define HOME_MAX_GLITCHES         8U    /* broken partial detections tolerated per homing */
#define HOME_GUARD_SAMPLES        4U    /* consecutive samples to trip the motion guard */

/* Seek is switch-triggered: X runs toward the switch until it trips.
 * EMERGENCY protection only, for a failed switch or wiring: homing faults if no
 * switch is seen after this many pulses (270 deg of the X output shaft; the
 * measured CENTER-to-switch distance is 8112 pulses, 106 deg), or after about
 * twice the time those pulses take. It is not a mechanical safe limit: a hard
 * stop may be reached first. Change at run time with HSET EMERG <n>. */
#ifndef HOME_EMERGENCY_PULSES
#define HOME_EMERGENCY_PULSES   20610UL
#endif
/* Cap (one output revolution) for the emergency setting and any offset. */
#define HOME_TRAVEL_ABS_MAX     X_PULSES_FRAC(1.0f)
_Static_assert(HOME_EMERGENCY_PULSES <= 27480UL, "emergency limit above one revolution");
/* Back-off / release search limit: 5 deg of output shaft. Small on purpose so
 * a stuck or open switch fails after a short move. */
#define HOME_RELEASE_MAX_PULSES X_PULSES_FRAC(72.0f)
#define HOME_RELEASE_MARGIN_PULSES 40UL /* about 0.5 deg of run-up after release */
#define HOME_CAL_JOG_MAX_PULSES X_PULSES_FRAC(36.0f)

/* [CALIBRATE] Pulses CW (away from the switch) from the triggered switch position to the dosa
 * start position. NOT measured: 0 until the calibration procedure is done.
 * DOSA/SPIRAL stay disabled until HOME_RETURN_OFFSET_CONFIRMED is 1 or
 * HACCEPT / HSET OFFSET is used. */
#define HOME_RETURN_OFFSET_PULSES    0UL
#ifndef HOME_RETURN_OFFSET_CONFIRMED
#define HOME_RETURN_OFFSET_CONFIRMED 0
#endif

#ifndef HOME_BEFORE_SPIRAL
#define HOME_BEFORE_SPIRAL 1
#endif
#define CYCLE_NEEDS_HOMING(wb) (X_HOMING_ENABLED && ((wb) || HOME_BEFORE_SPIRAL))
#ifndef X_LIMIT_GUARD_ENABLE
#define X_LIMIT_GUARD_ENABLE 1 /* abort normal X motion toward the switch if it trips */
#endif

typedef struct {
    mxc_gpio_regs_t *port;
    uint32_t step;
    uint32_t dir;
} axis_t;

typedef struct {
    int32_t x;
    int32_t z;
} joint_steps_t;

static const axis_t axes[3] = {
    { MXC_GPIO0, X_STEP, X_DIR },
    { MXC_GPIO2, Y_STEP, Y_DIR },
    { MXC_GPIO2, Z_STEP, Z_DIR }
};

static char rxbuf[96];
static unsigned rxlen;
static int rx_overflow;
static volatile int stop_requested;
static int at_center = 1; /* Start with the manually established spreader pose. */

#if X_HOMING_ENABLED
static volatile int guard_tripped;
static int x_ref_valid;   /* 1 = X referenced by homing; open-loop counting since */
static int32_t x_pos;     /* pulses, CW positive, 0 = switch trigger point */
static int limit_gpio_ok;
#endif

static void send_text(const char *s)
{
    while (*s) {
        MXC_UART_WriteCharacter(MXC_UART2, (uint8_t)*s++);
    }
}

#if X_HOMING_ENABLED
static void send_fmt(const char *fmt, ...)
{
    char buf[200]; /* longest HSTAT line must keep its CR LF */
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    send_text(buf);
}
#endif

/* Every STOP source goes through here. An abrupt stop can lose steps, so the
 * X reference is dropped and the next cycle must home again. */
static void request_stop(void)
{
    stop_requested = 1;
#if X_HOMING_ENABLED
    x_ref_valid = 0;
#endif
}

/* Override the weak startup vector with the SDK asynchronous delay handler. */
void SysTick_Handler(void)
{
    MXC_DelayHandler();
}

static void relay_set(int enabled)
{
    if (enabled != RELAY_ACTIVE_LOW) MXC_GPIO_OutSet(RELAY_PORT, RELAY_PIN);
    else MXC_GPIO_OutClr(RELAY_PORT, RELAY_PIN);
}

static int relay_init(void)
{
    const mxc_gpio_cfg_t relay = {
        .port = RELAY_PORT, .mask = RELAY_PIN,
        .func = MXC_GPIO_FUNC_IN, .pad = MXC_GPIO_PAD_NONE,
        .vssel = MXC_GPIO_VSSEL_VDDIOH, .drvstr = MXC_GPIO_DRVSTR_0
    };

    if (MXC_GPIO_Config(&relay) != E_NO_ERROR) return 0;
    relay_set(0);
    RELAY_PORT->outen_set = RELAY_PIN;
    return 1;
}

/* Configure as inputs first and only enable outputs after both STEP/DIR
 * output latches are LOW. This matches your tested startup sequence. */
static int motor_init(void)
{
    mxc_gpio_cfg_t g0 = {
        .port = MXC_GPIO0, .mask = P0_MASK,
        .func = MXC_GPIO_FUNC_IN, .pad = MXC_GPIO_PAD_NONE,
        .vssel = MXC_GPIO_VSSEL_VDDIOH, .drvstr = MXC_GPIO_DRVSTR_0
    };
    mxc_gpio_cfg_t g2 = {
        .port = MXC_GPIO2, .mask = P2_MASK,
        .func = MXC_GPIO_FUNC_IN, .pad = MXC_GPIO_PAD_NONE,
        .vssel = MXC_GPIO_VSSEL_VDDIOH, .drvstr = MXC_GPIO_DRVSTR_0
    };

    int r0 = MXC_GPIO_Config(&g0);
    int r2 = MXC_GPIO_Config(&g2);
    MXC_GPIO0->outen_clr = P0_MASK;
    MXC_GPIO2->outen_clr = P2_MASK;
    MXC_GPIO0->vssel |= P0_MASK;
    MXC_GPIO2->vssel |= P2_MASK;
    if (r0 != 0 || r2 != 0 ||
        (MXC_GPIO0->vssel & P0_MASK) != P0_MASK ||
        (MXC_GPIO2->vssel & P2_MASK) != P2_MASK) {
        return -1;
    }
    MXC_GPIO_OutClr(MXC_GPIO0, P0_MASK);
    MXC_GPIO_OutClr(MXC_GPIO2, P2_MASK);
    MXC_GPIO0->outen_set = P0_MASK;
    MXC_GPIO2->outen_set = P2_MASK;
    return 0;
}

static int axis_mask(const char *name)
{
    if (!strcmp(name, "X")) return 1;
    if (!strcmp(name, "Y")) return Y_AXIS_MASK;
    if (!strcmp(name, "Z")) return 4;
    if (!strcmp(name, "ALL")) return 7;
    return 0;
}

/* Main receive loop also runs between pulses so STOP need not wait for DONE. */
static void poll_uart(int moving);

static uint32_t low_time(uint32_t i, uint32_t pulses, uint32_t cruise)
{
    uint32_t ramp = pulses / 2;
    if (ramp > RAMP_STEPS) ramp = RAMP_STEPS;
    uint32_t start = cruise > START_LOW_US ? cruise : START_LOW_US;
    if (ramp == 0) return cruise;
    if (i < ramp) return start - (start - cruise) * i / ramp;
    if (i >= pulses - ramp)
        return cruise + (start - cruise) * (i - (pulses - ramp)) / ramp;
    return cruise;
}


#if X_HOMING_ENABLED

extern uint32_t SystemCoreClock;

/* ---- limit switch input ------------------------------------------------- */
/* Input with the strong internal pull-up (about 25 kohm, datasheet RPU1) to
 * VDDIOH. The only external part is the switch to GND, so no external supply
 * can be connected by mistake. The read-back catches a locked or failed config. */
static int limit_init(void)
{
    const mxc_gpio_cfg_t limit = {
        .port = X_LIMIT_PORT, .mask = X_LIMIT_PIN,
        .func = MXC_GPIO_FUNC_IN, .pad = MXC_GPIO_PAD_PULL_UP,
        .vssel = MXC_GPIO_VSSEL_VDDIOH, .drvstr = MXC_GPIO_DRVSTR_0
    };

    if (MXC_GPIO_Config(&limit) != E_NO_ERROR) return 0;
    X_LIMIT_PORT->vssel |= X_LIMIT_PIN;
    return (X_LIMIT_PORT->vssel & X_LIMIT_PIN) == X_LIMIT_PIN &&
           (X_LIMIT_PORT->inen & X_LIMIT_PIN) == X_LIMIT_PIN &&
           (X_LIMIT_PORT->outen & X_LIMIT_PIN) == 0 &&
           (X_LIMIT_PORT->padctrl0 & X_LIMIT_PIN) == X_LIMIT_PIN &&
           (X_LIMIT_PORT->padctrl1 & X_LIMIT_PIN) == 0;
}

/* Raw, undebounced state: 1 = switch active. */
static int limit_raw_active(void)
{
    return (MXC_GPIO_InGet(X_LIMIT_PORT, X_LIMIT_PIN) != 0) == (X_LIMIT_ACTIVE_LEVEL != 0);
}

/* ---- time base for the homing timeout ------------------------------------ */
/* TMR0, free-running on PCLK. The MAX32690 has no Cortex cycle counter
 * (DWT_CTRL.NOCYCCNT reads 1). If TMR0 does not run, only the pulse limit
 * bounds the travel (reported as TIMER=NOMINAL by HSTAT). */
#define HOME_TIMER MXC_TMR0
static int timer_hw_ok;
static uint32_t timer_last;
static uint64_t timer_ticks;
static uint64_t nominal_us;

static void timer_init(void)
{
    mxc_tmr_cfg_t cfg = {
        .pres = MXC_TMR_PRES_1, .mode = MXC_TMR_MODE_CONTINUOUS,
        .bitMode = MXC_TMR_BIT_MODE_32, .clock = MXC_TMR_APB_CLK,
        .cmp_cnt = 0xFFFFFFFFUL, .pol = 0
    };
    if (MXC_TMR_Init(HOME_TIMER, &cfg, false) != E_NO_ERROR) return;
    MXC_TMR_Start(HOME_TIMER);
    uint32_t a = MXC_TMR_GetCount(HOME_TIMER);
    MXC_Delay(MXC_DELAY_USEC(100));
    timer_last = MXC_TMR_GetCount(HOME_TIMER);
    timer_hw_ok = (uint32_t)(timer_last - a) >= 1000U;
}

/* Must be sampled more often than the 32-bit wrap (over 30 s); x_move does so
 * on every pulse. */
static uint64_t time_now_us(void)
{
    if (!timer_hw_ok) return nominal_us;
    uint32_t c = MXC_TMR_GetCount(HOME_TIMER);
    timer_ticks += (uint32_t)(c - timer_last);
    timer_last = c;
    return timer_ticks / (PeripheralClock / 1000000UL);
}

/* ---- X position bookkeeping and motion guard --------------------------- */
static void x_track(int cw)
{
    x_pos += cw ? 1 : -1;
}

#if X_LIMIT_GUARD_ENABLE
static uint32_t guard_run;

static void limit_guard_reset(void)
{
    guard_run = 0;
}

/* Call once per step while X moves toward the switch. */
static int limit_guard_hit(void)
{
    if (!limit_gpio_ok) return 0;
    if (limit_raw_active()) {
        if (++guard_run >= HOME_GUARD_SAMPLES) {
            guard_tripped = 1;
            request_stop();
            return 1;
        }
    } else {
        guard_run = 0;
    }
    return 0;
}
#else
#define limit_guard_reset() ((void)0)
#define limit_guard_hit()   0
#endif

static void guard_report(void)
{
    if (guard_tripped) {
        guard_tripped = 0;
        send_text("ERR LIMIT SWITCH ACTIVE DURING MOTION\r\n");
    }
}

/* ---- X-only stepping ------------------------------------------------------ */
/* These touch only X_STEP/X_DIR on GPIO0; Y and Z (GPIO2) are never written. */
static void x_set_dir(int cw)
{
    if (cw) MXC_GPIO_OutSet(MXC_GPIO0, X_DIR);
    else MXC_GPIO_OutClr(MXC_GPIO0, X_DIR);
    MXC_Delay(MXC_DELAY_USEC(DIR_SETUP_US));
}

static void x_pulse(int cw, uint32_t low_us)
{
    MXC_GPIO_OutSet(MXC_GPIO0, X_STEP);
    MXC_Delay(MXC_DELAY_USEC(HIGH_US));
    MXC_GPIO_OutClr(MXC_GPIO0, X_STEP);
    MXC_Delay(MXC_DELAY_USEC(low_us));
    x_track(cw);
    at_center = 0;
    nominal_us += HIGH_US + low_us;
}

typedef enum { XM_UNTIL_ACTIVE, XM_UNTIL_RELEASED, XM_FIXED_WATCH } xmode_t;
typedef enum { MV_DONE = 0, MV_EVENT, MV_LIMIT, MV_TIMEOUT, MV_STOPPED, MV_NOISE } mv_t;

static uint32_t home_glitches;

static uint32_t accel_low_time(uint32_t i, uint32_t cruise)
{
    uint32_t start = cruise > START_LOW_US ? cruise : START_LOW_US;
    if (i >= RAMP_STEPS) return cruise;
    return start - (start - cruise) * i / RAMP_STEPS;
}

static uint32_t debounce_need(uint32_t cruise)
{
    uint32_t period = HIGH_US + cruise;
    uint32_t need = (HOME_DEBOUNCE_US + period - 1) / period;
    return need < 2 ? 2 : need;
}

static int home_wait_ms(uint32_t ms)
{
    for (uint32_t i = 0; i < ms; i++) {
        poll_uart(1);
        if (stop_requested) return 0;
        MXC_Delay(MXC_DELAY_MSEC(1));
    }
    return 1;
}

/* 1 = all samples active, 0 = all released, -1 = mixed, -2 = STOP. */
static int limit_window(uint32_t samples)
{
    int first = limit_raw_active(), same = 1;
    for (uint32_t i = 1; i < samples; i++) {
        if (!home_wait_ms(1)) return -2;
        if (limit_raw_active() != first) same = 0;
    }
    return same ? first : -1;
}

static const char *const mv_text[] = {
    "PULSE COUNT COMPLETE", "SWITCH EVENT", "PULSE LIMIT REACHED", "TIMEOUT",
    "STOP COMMAND", "SWITCH GLITCHES"
};

/* Step X until the debounced switch event, a pulse limit, a timeout or STOP.
 * The switch is sampled before every pulse.
 *  XM_UNTIL_ACTIVE: no pulse is issued after the first active sample. With the
 *      motor stopped it settles, then must read active for the whole confirm
 *      window; otherwise it counts as a glitch and stepping resumes.
 *  XM_UNTIL_RELEASED: event = debounced release.
 *      Both: accel ramp only; MV_LIMIT if max_pulses is reached first.
 *  XM_FIXED_WATCH: exactly max_pulses with accel and decel ramps; event =
 *      switch active after it has been seen released (arming), so leaving
 *      the switch is allowed but running into it is not. */
static mv_t x_move(int cw, uint32_t max_pulses, uint32_t cruise,
                   xmode_t mode, uint32_t *emitted)
{
    const uint32_t need = debounce_need(cruise);
    const uint32_t slow = cruise > START_LOW_US ? cruise : START_LOW_US;
    const uint64_t budget = 2ULL * (max_pulses + 1ULL) * (HIGH_US + slow) + 1000000ULL;
    const uint64_t t0 = time_now_us();
    uint32_t run = 0, rel_run = 0, n = 0, ramp = 0;
    int armed = (mode == XM_FIXED_WATCH) ? !limit_raw_active() : 1;
    mv_t res;
    int deb = limit_raw_active(); /* debounced state, for the report only */
    uint32_t deb_run = 0;

    x_set_dir(cw);
    for (;;) {
        poll_uart(1);
        if (stop_requested) { res = MV_STOPPED; break; }
        if (time_now_us() - t0 > budget) { res = MV_TIMEOUT; break; }

        int act = limit_raw_active(), ev;
        if (act == deb) deb_run = 0;
        else if (++deb_run >= need) { deb = act; deb_run = 0; }
        if (mode == XM_UNTIL_ACTIVE) {
            ev = 0;
            if (act) {
                const int w = home_wait_ms(HOME_SETTLE_MS)
                              ? limit_window(HOME_CONFIRM_SAMPLES) : -2;
                if (w == -2) { res = MV_STOPPED; break; }
                if (w == 1) { deb = 1; res = MV_EVENT; break; }
                if (++home_glitches > HOME_MAX_GLITCHES) { res = MV_NOISE; break; }
                ramp = 0; /* restart the accel ramp from standstill */
            }
        } else if (mode == XM_UNTIL_RELEASED) {
            ev = !act;
        } else {
            if (!armed) {
                if (!act) { if (++rel_run >= need) armed = 1; }
                else rel_run = 0;
            }
            ev = armed && act;
        }
        if (ev) {
            if (++run >= need) { res = MV_EVENT; break; }
        } else {
            if (run && ++home_glitches > HOME_MAX_GLITCHES) { res = MV_NOISE; break; }
            run = 0;
        }
        if (n >= max_pulses) { res = (mode == XM_FIXED_WATCH) ? MV_DONE : MV_LIMIT; break; }

        x_pulse(cw, mode == XM_FIXED_WATCH ? low_time(n, max_pulses, cruise)
                                           : accel_low_time(ramp, cruise));
        n++;
        ramp++;
    }
    if (emitted) *emitted = n;
    send_fmt("HOME MOVE DIR=%s PULSES=%lu/%lu RAW=%d SWITCH=%s END=%s\r\n",
             cw ? "CW" : "CCW", (unsigned long)n, (unsigned long)max_pulses,
             MXC_GPIO_InGet(X_LIMIT_PORT, X_LIMIT_PIN) != 0,
             deb ? "ACTIVE" : "RELEASED", mv_text[res]);
    return res;
}

#else /* !X_HOMING_ENABLED */
#define x_track(cw)         ((void)(cw))
#define limit_guard_reset() ((void)0)
#define limit_guard_hit()   0
#define guard_report()      ((void)0)
#endif

#if X_HOMING_ENABLED

/* ---- homing sequence ------------------------------------------------------ */
typedef enum {
    HOME_OK = 0, HOME_E_STOPPED, HOME_E_CONFIG, HOME_E_ACTIVE_AT_START,
    HOME_E_UNSTABLE, HOME_E_TRAVEL, HOME_E_TIMEOUT, HOME_E_NOISE,
    HOME_E_RELEASE, HOME_E_LATCH, HOME_E_CONFIRM, HOME_E_RETURN_HIT, HOME_E_BUSY
} home_result_t;

static const char *const home_result_text[] = {
    "OK", "STOPPED", "BAD CONFIG OR LIMIT GPIO NOT READY",
    "SWITCH ACTIVE AT START (PRESSED, STUCK, SHORTED OR NC WIRE OPEN)",
    "SWITCH INPUT UNSTABLE AT REST (FLOATING OR NOISY)",
    "EMERGENCY LIMIT, SWITCH NOT DETECTED; CHECK SWITCH AND WIRING", "TIMEOUT", "TOO MANY SWITCH GLITCHES",
    "SWITCH DID NOT RELEASE ON BACK-OFF", "SWITCH DID NOT RE-TRIGGER ON SLOW APPROACH",
    "SWITCH CHANGED STATE AFTER STOP", "SWITCH ACTIVE AFTER OR DURING RETURN MOVE",
    "HOMING ALREADY ACTIVE"
};

typedef enum {
    HS_IDLE, HS_PRECHECK, HS_SEEK, HS_BACKOFF, HS_LATCH, HS_CONFIRM,
    HS_RETURN, HS_DONE, HS_FAULT
} home_state_t;

static const char *const home_state_text[] = {
    "IDLE", "PRECHECK", "SEEK", "BACKOFF", "LATCH", "CONFIRM", "RETURN", "DONE", "FAULT"
};

/* Run-time settings (RAM only; the #defines are the power-up values). */
static uint32_t home_seek_us = HOME_SEEK_LOW_US;
static uint32_t home_latch_us = HOME_LATCH_LOW_US;
static uint32_t home_return_us = HOME_RETURN_LOW_US;
static uint32_t home_emergency = HOME_EMERGENCY_PULSES;
static uint32_t home_offset = HOME_RETURN_OFFSET_PULSES;
static int home_offset_ok = HOME_RETURN_OFFSET_CONFIRMED;

static home_state_t home_state = HS_IDLE;
static home_result_t home_last = HOME_OK;
static int home_busy;
/* One-shot: successful startup homing can be reused by the next DOSA/SPIRAL. */
static int startup_home_ready;
static uint32_t home_n_return;
static uint32_t home_n_seek, home_n_back, home_n_latch;
static int32_t home_delta;
static int cal_active;
static uint32_t cal_offset;

/* ---- saved calibration ---------------------------------------------------- */
/* Last 16 KB page of flash bank 0, excluded from the program by
 * max32690_cal.ld. The record is 16 bytes (one 128-bit flash write). The page is
 * erased before writing, so power loss during a save leaves no record (and
 * therefore no automatic motion), never a wrong one. */
#define CAL_FLASH_ADDR 0x102FC000UL
#define CAL_MAGIC      0x4C414358UL /* "XCAL" */
#define CAL_VERSION    1UL
/* 1 = with a valid record, home X after every reset, then wait for a command. */
#ifndef AUTO_HOME_ON_BOOT
#define AUTO_HOME_ON_BOOT 1
#endif

typedef struct { uint32_t magic, version, offset, crc; } cal_record_t;
typedef enum { CAL_VALID, CAL_NOT_FOUND, CAL_BAD_VERSION, CAL_BAD_CRC, CAL_BAD_VALUE } cal_state_t;

static const char *const cal_state_text[] = {
    "VALID", "NOT FOUND", "INVALID (VERSION)", "INVALID (CRC)", "INVALID (OFFSET RANGE)"
};

static uint32_t crc32(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t c = 0xFFFFFFFFUL;
    while (len--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (c >> 1) ^ (0xEDB88320UL & (0UL - (c & 1UL)));
    }
    return ~c;
}

static cal_state_t cal_load(uint32_t *offset)
{
    cal_record_t r;
    MXC_FLC_Read(CAL_FLASH_ADDR, &r, sizeof(r));
    if (r.magic != CAL_MAGIC) return CAL_NOT_FOUND;
    if (r.version != CAL_VERSION) return CAL_BAD_VERSION;
    if (r.crc != crc32(&r, offsetof(cal_record_t, crc))) return CAL_BAD_CRC;
    if (r.offset == 0 || r.offset > HOME_TRAVEL_ABS_MAX) return CAL_BAD_VALUE;
    *offset = r.offset;
    return CAL_VALID;
}

/* Erase the page and, unless rec is NULL, write it. Interrupt handlers and the
 * instruction cache must not run from flash meanwhile. Motors are idle here. */
static int cal_flash(cal_record_t *rec)
{
    __disable_irq();
    MXC_ICC_Disable(MXC_ICC0);
    int err = MXC_FLC_PageErase(CAL_FLASH_ADDR);
    if (err == E_NO_ERROR && rec)
        err = MXC_FLC_Write(CAL_FLASH_ADDR, sizeof(*rec), (uint32_t *)rec);
    MXC_ICC_Enable(MXC_ICC0);
    __enable_irq();
    return err == E_NO_ERROR;
}

static void cal_save(uint32_t offset)
{
    uint32_t stored = 0;
    if (cal_load(&stored) == CAL_VALID && stored == offset) {
        send_text("CALIBRATION ALREADY SAVED; NO FLASH WRITE\r\n");
        return;
    }
    cal_record_t r = { CAL_MAGIC, CAL_VERSION, offset, 0 };
    r.crc = crc32(&r, offsetof(cal_record_t, crc));
    stored = 0;
    if (cal_flash(&r) && cal_load(&stored) == CAL_VALID && stored == offset)
        send_text("CALIBRATION SAVED TO FLASH AND VERIFIED\r\n");
    else
        send_text("ERR CALIBRATION SAVE FAILED; VALUE IS IN RAM ONLY\r\n");
}

static void cmd_calclear(void)
{
    uint32_t stored = 0;
    home_offset_ok = 0;
    if (cal_flash(NULL) && cal_load(&stored) == CAL_NOT_FOUND)
        send_text("SAVED CALIBRATION CLEARED; NO AUTOMATIC START\r\n");
    else
        send_text("ERR CALIBRATION CLEAR FAILED\r\n");
}

static home_result_t home_map(mv_t m, home_result_t dflt)
{
    switch (m) {
    case MV_STOPPED: return HOME_E_STOPPED;
    case MV_TIMEOUT: return HOME_E_TIMEOUT;
    case MV_NOISE:   return HOME_E_NOISE;
    default:         return dflt;
    }
}

/* Leave the switch and travel exactly `dist` pulses in total. The switch must
 * release within HOME_RELEASE_MAX_PULSES, otherwise the move is aborted. */
static home_result_t home_return(uint32_t dist)
{
    const uint32_t rel_max = dist < HOME_RELEASE_MAX_PULSES ? dist : HOME_RELEASE_MAX_PULSES;
        uint32_t n = 0, n2 = 0;

    home_n_return = 0;
    mv_t m = x_move(!X_HOME_CW, rel_max, home_seek_us, XM_UNTIL_RELEASED, &n);
    home_n_return = n;
    if (m != MV_EVENT) return home_map(m, HOME_E_RELEASE);
    if (dist > n) {
        m = x_move(!X_HOME_CW, dist - n, home_return_us, XM_FIXED_WATCH, &n2);
        home_n_return += n2;
        if (m != MV_DONE) return home_map(m, HOME_E_RETURN_HIT);
    }
    if (!home_wait_ms(HOME_SETTLE_MS)) return HOME_E_STOPPED;
    int w = limit_window(HOME_CONFIRM_SAMPLES);
    if (w == -2) return HOME_E_STOPPED;
    return w == 0 ? HOME_OK : HOME_E_RETURN_HIT;
}

static home_result_t home_sequence(int do_return)
{
    uint32_t n = 0, n2 = 0;
    mv_t m;
    int w;

    home_state = HS_PRECHECK;
    if (!limit_gpio_ok || home_seek_us < HOME_SEEK_MIN_LOW_US || home_seek_us > MAX_LOW_US ||
        home_latch_us < START_LOW_US || home_latch_us > MAX_LOW_US ||
        home_return_us < MIN_LOW_US || home_return_us > MAX_LOW_US ||
        home_emergency == 0 || home_emergency > HOME_TRAVEL_ABS_MAX ||
        home_offset > HOME_TRAVEL_ABS_MAX)
        return HOME_E_CONFIG;

    w = limit_window(HOME_REST_SAMPLES);
    if (w == -2) return HOME_E_STOPPED;
    if (w == -1) return HOME_E_UNSTABLE;
    if (w == 1) return HOME_E_ACTIVE_AT_START;

    home_state = HS_SEEK;
    send_text(X_HOME_CW ? "HOMING X: SEEK CW\r\n" : "HOMING X: SEEK CCW\r\n");
    m = x_move(X_HOME_CW, home_emergency, home_seek_us, XM_UNTIL_ACTIVE, &n);
    home_n_seek = n;
    if (m != MV_EVENT) return home_map(m, HOME_E_TRAVEL);

    home_state = HS_CONFIRM;
    if (!home_wait_ms(HOME_SETTLE_MS)) return HOME_E_STOPPED;
    w = limit_window(HOME_CONFIRM_SAMPLES);
    if (w == -2) return HOME_E_STOPPED;
    if (w != 1) return HOME_E_CONFIRM;

    send_text(X_HOME_CW ? "LIMIT SWITCH ACTIVATED\r\nBACKING OFF CCW\r\n"
                        : "LIMIT SWITCH ACTIVATED\r\nBACKING OFF CW\r\n");
    home_state = HS_BACKOFF;
    m = x_move(!X_HOME_CW, HOME_RELEASE_MAX_PULSES, home_seek_us, XM_UNTIL_RELEASED, &n);
    if (m != MV_EVENT) return home_map(m, HOME_E_RELEASE);
    m = x_move(!X_HOME_CW, HOME_RELEASE_MARGIN_PULSES, home_latch_us, XM_FIXED_WATCH, &n2);
    if (m != MV_DONE) return home_map(m, HOME_E_RELEASE);
    home_n_back = n + n2;

    send_text("BACKOFF COMPLETED\r\n");
    send_text(X_HOME_CW ? "SLOW LATCH CW\r\n" : "SLOW LATCH CCW\r\n");
    home_state = HS_LATCH;
    m = x_move(X_HOME_CW, home_n_back + 2 * HOME_RELEASE_MARGIN_PULSES + 16,
               home_latch_us, XM_UNTIL_ACTIVE, &n);
    home_n_latch = n;
    if (m != MV_EVENT) return home_map(m, HOME_E_LATCH);
    home_delta = (int32_t)home_n_latch - (int32_t)home_n_back;

    home_state = HS_CONFIRM;
    if (!home_wait_ms(HOME_SETTLE_MS)) return HOME_E_STOPPED;
    w = limit_window(HOME_CONFIRM_SAMPLES);
    if (w == -2) return HOME_E_STOPPED;
    if (w != 1) return HOME_E_CONFIRM;

    send_text("SLOW LATCH COMPLETED\r\n");
    x_pos = 0;
    x_ref_valid = 1;

    if (do_return && home_offset > 0) {
        /* A large difference from the calibration means lost steps or a moved arm. */
        send_fmt("HOME DISTANCE %lu CALIBRATED %lu\r\n",
                 (unsigned long)(home_n_seek - home_n_back + home_n_latch),
                 (unsigned long)home_offset);
        send_text("RETURNING TO CALIBRATED POSITION\r\n");
        home_state = HS_RETURN;
        send_fmt("HOMING X: REFERENCE SET; RETURN %lu\r\n", (unsigned long)home_offset);
        return home_return(home_offset);
    }
    return HOME_OK;
}

static home_result_t home_x_axis(int do_return)
{
    if (home_busy) return HOME_E_BUSY;
    home_busy = 1;
    home_glitches = 0;
    home_n_seek = home_n_back = home_n_latch = 0;
    home_delta = 0;
    x_ref_valid = 0;
    home_result_t r = home_sequence(do_return);
    home_state = (r == HOME_OK) ? HS_DONE : HS_FAULT;
    home_last = r;
    if (r != HOME_OK) {
        x_ref_valid = 0;
        home_offset_ok = 0; /* DOSA/SPIRAL stay blocked until recalibrated */
    }
    home_busy = 0;
    return r;
}

static void home_report(home_result_t r)
{
    if (r == HOME_E_STOPPED) {
        send_text("STOPPED\r\n");
    } else if (r != HOME_OK) {
        send_fmt("ERR HOME %s\r\n", home_result_text[r]);
        if (r == HOME_E_ACTIVE_AT_START)
            send_text(X_HOME_CW ? "HINT CHECK WIRING; IF ON THE SWITCH USE MOVE X CCW TO LEAVE IT\r\n"
                                : "HINT CHECK WIRING; IF ON THE SWITCH USE MOVE X CW TO LEAVE IT\r\n");
        if (!at_center)
            send_text("X POSITION UNKNOWN; POSITION BY HAND AND SEND CENTER\r\n");
    }
}

/* ---- cycle integration -------------------------------------------------- */
static int home_cycle_precheck(int with_batter)
{
    if (!CYCLE_NEEDS_HOMING(with_batter)) return 1;
    if (!limit_gpio_ok) {
        send_text("ERR HOME LIMIT GPIO NOT READY; NO MOTION\r\n");
        return 0;
    }
    if (!home_offset_ok) {
        send_text("ERR HOME RETURN OFFSET NOT CALIBRATED; SEND PY; NO MOTION\r\n");
        return 0;
    }
    return 1;
}

static int home_before_cycle(int with_batter)
{
    if (!CYCLE_NEEDS_HOMING(with_batter)) return 1;
    send_text("HOMING X BEFORE CYCLE\r\n");
    home_result_t r = home_x_axis(1);
    if (r == HOME_OK) {
        send_text("HOME OK; X AT START\r\n");
        return 1;
    }
    home_report(r);
    if (r != HOME_E_STOPPED) send_text("ERR CYCLE NOT STARTED; HOMING FAILED\r\n");
    return 0;
}

/* The full cycle returns X to where it began; any difference is a firmware
 * bookkeeping error (it cannot reveal lost steps). */
static void home_after_cycle(void)
{
    const int32_t start = X_HOME_CW ? -(int32_t)home_offset : (int32_t)home_offset;
    if (x_ref_valid && x_pos != start) {
        send_fmt("WARN X COUNT MISMATCH %ld\r\n", (long)x_pos);
        x_ref_valid = 0;
    }
}

/* ---- commands ------------------------------------------------------------ */
static void cmd_home(void)
{
    stop_requested = 0;
    send_text("HOME START\r\n");
    home_result_t r = home_x_axis(1);
    if (r == HOME_OK) {
        send_fmt("HOME OK; X REFERENCED; POS %ld\r\n", (long)x_pos);
        if (!home_offset_ok) send_text("NOTE RETURN OFFSET NOT CALIBRATED; DOSA/SPIRAL DISABLED\r\n");
    } else {
        home_report(r);
    }
}

/* PY: any earlier calibration is discarded first, so DOSA/SPIRAL stay blocked
 * unless this run succeeds completely. */
static void cmd_py(void)
{
    home_result_t r = HOME_E_CONFIG;

    stop_requested = 0;
    startup_home_ready = 0;
    cal_active = 0;
    home_offset_ok = 0;
    x_ref_valid = 0;
    home_glitches = 0;
    home_n_seek = home_n_back = home_n_latch = home_n_return = 0;
    home_delta = 0;
    send_text("PY CALIBRATION START\r\n");

    if (!at_center) {
        send_text("ERR PY ARM NOT AT START; POSITION BY HAND AND SEND CENTER\r\n");
        send_text("PY CALIBRATION FAILED\r\n");
        return;
    }
    if (!limit_gpio_ok) {
        send_text("ERR PY LIMIT GPIO NOT READY\r\nPY CALIBRATION FAILED\r\n");
        return;
    }
    int w = limit_window(HOME_REST_SAMPLES);
    if (w == -2) {
        send_text("STOPPED\r\nPY CALIBRATION FAILED\r\n");
        return;
    }
    send_fmt("INITIAL SWITCH STATE: %s\r\n",
             w == 0 ? "RELEASED" : w == 1 ? "ACTIVE" : "UNSTABLE");

    home_busy = 1;
    if (w == 0) {
        send_text("X MOVING TOWARDS LIMIT SWITCH\r\n");
        r = home_sequence(0); /* seek, back off, slow latch */
    } else {
        r = w == 1 ? HOME_E_ACTIVE_AT_START : HOME_E_UNSTABLE;
    }

    if (r == HOME_OK) {
        /* Start -> latch point, the same zero that DOSA/SPIRAL home to. */
        const uint32_t dist = home_n_seek - home_n_back + home_n_latch;
        send_fmt("CALIBRATED PULSES: %lu\r\n", (unsigned long)dist);
        send_text("RETURNING TO ORIGINAL POSITION\r\n");
        home_state = HS_RETURN;
        r = home_return(dist);
        send_fmt("RETURN PULSES: %lu\r\n", (unsigned long)home_n_return);
        if (r == HOME_OK) {
            home_offset = dist;
            home_offset_ok = 1;
            at_center = 1; /* back at the start by pulse count (open loop) */
        }
    }

    home_state = (r == HOME_OK) ? HS_DONE : HS_FAULT;
    home_last = r;
    home_busy = 0;
    if (r == HOME_OK) {
        send_text("RETURN COMPLETED\r\n");
        cal_save(home_offset);
        send_text("PY CALIBRATION SUCCESS\r\n");
    } else {
        x_ref_valid = 0;
        home_report(r);
        send_text("PY CALIBRATION FAILED\r\n");
    }
}

static void cmd_hstat(void)
{
    send_fmt("HOME STATE=%s LAST=%s REF=%s POS=%ld\r\n", home_state_text[home_state],
             home_result_text[home_last], x_ref_valid ? "REFERENCED(OPEN-LOOP)" : "UNREFERENCED",
             (long)x_pos);
    send_fmt("HOME SWITCH=%s PIN=%s PIN_VERIFIED=%s ACTIVE_LEVEL=%d GPIO=%s\r\n",
             limit_raw_active() ? "ACTIVE" : "RELEASED", X_LIMIT_PIN_NAME,
             X_LIMIT_PIN_VERIFIED ? "YES" : "NO", X_LIMIT_ACTIVE_LEVEL,
             limit_gpio_ok ? "OK" : "FAILED");
    const int raw = MXC_GPIO_InGet(X_LIMIT_PORT, X_LIMIT_PIN) != 0; /* pin level */
    send_fmt("HOME RAW GPIO=%d SWITCH=%s\r\n", raw,
             raw == X_LIMIT_ACTIVE_LEVEL ? "ACTIVE" : "RELEASED");
    send_fmt("HOME CFG SEEK_US=%lu LATCH_US=%lu EMERG=%lu OFFSET=%lu OFFSET_OK=%s\r\n",
             (unsigned long)home_seek_us, (unsigned long)home_latch_us,
             (unsigned long)home_emergency, (unsigned long)home_offset,
             home_offset_ok ? "YES" : "NO");
    send_fmt("HOME LAST SEEK=%lu BACK=%lu LATCH=%lu DELTA=%ld GLITCH=%lu TIMER=%s\r\n",
             (unsigned long)home_n_seek, (unsigned long)home_n_back,
             (unsigned long)home_n_latch, (long)home_delta, (unsigned long)home_glitches,
             timer_hw_ok ? "TMR0" : "NOMINAL");
    uint32_t saved = 0;
    const cal_state_t c = cal_load(&saved);
    send_fmt("HOME STORE=%s SAVED_OFFSET=%lu ADDR=0x%08lX AUTO_HOME=%s\r\n", cal_state_text[c],
             (unsigned long)saved, (unsigned long)CAL_FLASH_ADDR, AUTO_HOME_ON_BOOT ? "ON" : "OFF");
}

static void cmd_hcal(void)
{
    stop_requested = 0;
    cal_active = 0;
    send_text("HCAL START\r\n");
    home_result_t r = home_x_axis(0);
    if (r == HOME_OK) {
        cal_active = 1;
        cal_offset = 0;
        send_text(X_HOME_CW ? "HCAL READY AT SWITCH; HJOG CCW <N>, THEN HACCEPT\r\n"
                            : "HCAL READY AT SWITCH; HJOG CW <N>, THEN HACCEPT\r\n");
    } else {
        home_report(r);
    }
}

static void cmd_haccept(void)
{
    if (!cal_active || !x_ref_valid || cal_offset == 0) {
        send_text("ERR HACCEPT NOTHING TO ACCEPT; RUN HCAL AND HJOG\r\n");
        return;
    }
    home_offset = cal_offset;
    home_offset_ok = 1;
    cal_active = 0;
    send_fmt("HOME OFFSET %lu ACCEPTED (RAM ONLY); SET HOME_RETURN_OFFSET_PULSES TO KEEP\r\n",
             (unsigned long)home_offset);
}

/* HJOG CW|CCW <pulses> and HSET SPEED|LATCH|EMERG|OFFSET <value>. */
static void cmd_hargs(const char *cmd)
{
    char word[10], extra;
    unsigned long v;

    if (sscanf(cmd, "HJOG %9s %lu %c", word, &v, &extra) == 2) {
        int cw = !strcmp(word, "CW");
        if (!cw && strcmp(word, "CCW")) { send_text("ERR RANGE OR AXIS\r\n"); return; }
        if (!cal_active || !x_ref_valid) { send_text("ERR HJOG RUN HCAL FIRST\r\n"); return; }
        int toward = (cw == X_HOME_CW);
        if (v < 1 || v > HOME_CAL_JOG_MAX_PULSES || (toward && v > cal_offset) ||
            (!toward && cal_offset + v > HOME_TRAVEL_ABS_MAX)) {
            send_text("ERR RANGE OR AXIS\r\n");
            return;
        }
        stop_requested = 0;
        uint32_t done = 0;
        mv_t m = x_move(cw, (uint32_t)v, home_return_us, XM_FIXED_WATCH, &done);
        if (toward) cal_offset -= done < cal_offset ? done : cal_offset;
        else cal_offset += done;
        if (m == MV_DONE) {
            send_fmt("HJOG OK OFFSET %lu\r\n", (unsigned long)cal_offset);
        } else {
            cal_active = 0;
            x_ref_valid = 0;
            if (m == MV_STOPPED) send_text("STOPPED; RUN HCAL AGAIN\r\n");
            else send_text("ERR HJOG SWITCH EVENT OR TIMEOUT; RUN HCAL AGAIN\r\n");
        }
        return;
    }
    if (sscanf(cmd, "HSET %9s %lu %c", word, &v, &extra) == 2) {
        if (!strcmp(word, "SPEED") && v >= HOME_SEEK_MIN_LOW_US && v <= MAX_LOW_US) {
            home_seek_us = v;
        } else if (!strcmp(word, "LATCH") && v >= START_LOW_US && v <= MAX_LOW_US) {
            home_latch_us = v;
        } else if (!strcmp(word, "EMERG") && v >= 1 && v <= HOME_TRAVEL_ABS_MAX) {
            home_emergency = v;
        } else if (!strcmp(word, "OFFSET") && v <= HOME_TRAVEL_ABS_MAX) {
            startup_home_ready = 0;
            home_offset = v;
            home_offset_ok = 1;
            cal_active = 0;
            send_text("NOTE OFFSET TAKEN AS GIVEN; VERIFY WITH HOME AND A VISUAL CHECK\r\n");
        } else {
            send_text("ERR RANGE OR AXIS\r\n");
            return;
        }
        send_text("OK\r\n");
        return;
    }
    send_text("ERR COMMAND\r\n");
}

#else
#define home_cycle_precheck(wb) 1
#define home_before_cycle(wb)   1
#define home_after_cycle()      ((void)0)
#endif

static int move_axes(int mask, int cw, uint32_t pulses, uint32_t cruise)
{
    uint32_t step0 = 0, step2 = 0, dir0 = 0, dir2 = 0;
    for (int a = 0; a < 3; a++) {
        if (mask & (1 << a)) {
            if (axes[a].port == MXC_GPIO0) {
                step0 |= axes[a].step; dir0 |= axes[a].dir;
            } else {
                step2 |= axes[a].step; dir2 |= axes[a].dir;
            }
        }
    }

    if (mask & (1 | 4)) at_center = 0;
    MXC_GPIO_OutClr(MXC_GPIO0, step0);
    MXC_GPIO_OutClr(MXC_GPIO2, step2);
    if (cw) {
        MXC_GPIO_OutSet(MXC_GPIO0, dir0);
        MXC_GPIO_OutSet(MXC_GPIO2, dir2);
    } else {
        MXC_GPIO_OutClr(MXC_GPIO0, dir0);
        MXC_GPIO_OutClr(MXC_GPIO2, dir2);
    }
    MXC_Delay(MXC_DELAY_USEC(DIR_SETUP_US));

    const int x_toward_switch = (mask & 1) && (cw == X_HOME_CW);
    limit_guard_reset();
    for (uint32_t i = 0; i < pulses; i++) {
        poll_uart(1);
        if (stop_requested) break;
        if (x_toward_switch && limit_guard_hit()) break;
        MXC_GPIO_OutSet(MXC_GPIO0, step0);
        MXC_GPIO_OutSet(MXC_GPIO2, step2);
        MXC_Delay(MXC_DELAY_USEC(HIGH_US));
        MXC_GPIO_OutClr(MXC_GPIO0, step0);
        MXC_GPIO_OutClr(MXC_GPIO2, step2);
        MXC_Delay(MXC_DELAY_USEC(low_time(i, pulses, cruise)));
        if (mask & 1) x_track(cw);
    }
    MXC_GPIO_OutClr(MXC_GPIO0, step0);
    MXC_GPIO_OutClr(MXC_GPIO2, step2);
    return !stop_requested;
}

/* Positive-elbow inverse kinematics for a tool at effective link length l2. */
static int solve_ik(float x, float y, float l2, float *shoulder, float *elbow)
{
    float c = (x*x + y*y - L1_MM*L1_MM - l2*l2) / (2.0f*L1_MM*l2);
    if (!isfinite(c) || c < -1.0f || c > 1.0f) return 0;
    *elbow = acosf(c);
    *shoulder = atan2f(y, x) - atan2f(l2*sinf(*elbow), L1_MM + l2*cosf(*elbow));
    return isfinite(*shoulder) && isfinite(*elbow);
}

static int32_t to_steps(float angle, float pulses_per_rev)
{
    return (int32_t)lroundf(angle*pulses_per_rev/(2.0f*PI));
}

static float unwrap(float angle, float previous)
{
    while (angle - previous > PI) angle -= 2.0f*PI;
    while (angle - previous < -PI) angle += 2.0f*PI;
    return angle;
}

/* Distribute X and Z pulses within the same time slots. */
static int spiral_segment(int32_t dx, int32_t dz, int32_t ticks, uint32_t low_us)
{
    int32_t nx = labs(dx), nz = labs(dz), ex = 0, ez = 0;
    if ((dx > 0) != X_DIR_INVERT) MXC_GPIO_OutSet(MXC_GPIO0, X_DIR);
    else MXC_GPIO_OutClr(MXC_GPIO0, X_DIR);
    if ((dz > 0) != Z_DIR_INVERT) MXC_GPIO_OutSet(MXC_GPIO2, Z_DIR);
    else MXC_GPIO_OutClr(MXC_GPIO2, Z_DIR);
    MXC_Delay(MXC_DELAY_USEC(DIR_SETUP_US));
    const int x_cw = ((dx > 0) != X_DIR_INVERT);
    for (int32_t i = 0; i < ticks; ++i) {
        poll_uart(1);
        if (stop_requested) return 0;
        if (nx && x_cw) {
            if (limit_guard_hit()) return 0;
        } else {
            limit_guard_reset();
        }
        uint32_t px = 0, pz = 0;
        ex += nx; ez += nz;
        if (ex >= ticks) { ex -= ticks; px = X_STEP; }
        if (ez >= ticks) { ez -= ticks; pz = Z_STEP; }
        if (px) MXC_GPIO_OutSet(MXC_GPIO0, px);
        if (pz) MXC_GPIO_OutSet(MXC_GPIO2, pz);
        MXC_Delay(MXC_DELAY_USEC(HIGH_US));
        if (px) MXC_GPIO_OutClr(MXC_GPIO0, px);
        if (pz) MXC_GPIO_OutClr(MXC_GPIO2, pz);
        MXC_Delay(MXC_DELAY_USEC(low_us));
        if (px) x_track(x_cw);
    }
    return 1;
}

/* The outward spiral and full closing circle use the original path and timing. */
static int walk_spiral(int execute, joint_steps_t *end_pose)
{
    float previous, elbow;
    if (!solve_ik(CENTER_X_MM, CENTER_Y_MM, L2_MM, &previous, &elbow)) return -1;
    int32_t x_steps = to_steps(previous, X_PULSES_PER_REV);
    int32_t z_steps = to_steps(elbow, Z_PULSES_PER_REV);
    const float spiral_end = SPIRAL_TURNS*2.0f*PI;

    for (int phase = 0; phase < 2; ++phase) {
        float end = phase ? 2.0f*PI : spiral_end;
        int segments = (int)ceilf(end/PATH_STEP_RAD);
        float old_theta = 0.0f;
        for (int i = 1; i <= segments; ++i) {
            float theta = fminf(i*PATH_STEP_RAD, end);
            float progress = phase ? 1.0f : theta/spiral_end;
            float radius = phase ? OUTER_RADIUS_MM :
                           OUTER_RADIUS_MM*powf(progress, SPIRAL_PITCH);
            float angle = phase ? spiral_end + theta : theta;
            float x = CENTER_X_MM + radius*cosf(angle);
            float y = CENTER_Y_MM + radius*sinf(angle);
            float shoulder;
            if (!solve_ik(x, y, L2_MM, &shoulder, &elbow)) return -1;
            shoulder = unwrap(shoulder, previous);

            int32_t next_x = to_steps(shoulder, X_PULSES_PER_REV);
            int32_t next_z = to_steps(elbow, Z_PULSES_PER_REV);
            int32_t dx = next_x - x_steps, dz = next_z - z_steps;
            int32_t nx = labs(dx), nz = labs(dz);
            int32_t ticks = nx > nz ? nx : nz;
            if (ticks > MAX_SEGMENT_PULSES) return -1;

            if (execute) {
                float ratio = EDGE_SPEED_RATIO +
                              (1.0f - EDGE_SPEED_RATIO)*
                              powf(1.0f - progress, DECEL_EXPONENT);
                float desired_us = (theta - old_theta)*1000000.0f /
                                   (BASE_SPEED_RAD_FRAME*SIM_FPS*ratio);
                if (ticks == 0) {
                    poll_uart(1);
                    if (stop_requested) return 0;
                    MXC_Delay(MXC_DELAY_USEC((uint32_t)lroundf(desired_us)));
                } else {
                    float target_low = desired_us/ticks - HIGH_US;
                    uint32_t low_us = target_low > MIN_LOW_US ?
                                      (uint32_t)lroundf(target_low) : MIN_LOW_US;
                    if (!spiral_segment(dx, dz, ticks, low_us)) return 0;
                }
            }
            x_steps = next_x;
            z_steps = next_z;
            previous = shoulder;
            old_theta = theta;
        }
    }
    if (end_pose) *end_pose = (joint_steps_t){ x_steps, z_steps };
    return 1;
}

/* Smoothstep in joint space, as in does_with_maavu.html. Each slice ends
 * at an absolute pulse target so rounding cannot accumulate across moves.
 */
static int move_between(joint_steps_t from, joint_steps_t to, uint32_t duration_ms)
{
    const uint32_t slice_us = MXC_DELAY_MSEC(TRANSITION_SLICE_MS);
    joint_steps_t current = from;
    for (uint32_t elapsed = TRANSITION_SLICE_MS; elapsed <= duration_ms;
         elapsed += TRANSITION_SLICE_MS) {
        float t = (float)elapsed / duration_ms;
        float progress = t*t*(3.0f - 2.0f*t);
        joint_steps_t next = {
            from.x + lroundf((to.x - from.x)*progress),
            from.z + lroundf((to.z - from.z)*progress)
        };
        int32_t dx = next.x - current.x, dz = next.z - current.z;
        int32_t nx = labs(dx), nz = labs(dz);
        int32_t ticks = nx > nz ? nx : nz;
        if (ticks == 0) {
            poll_uart(1);
            if (stop_requested) return 0;
            MXC_Delay(slice_us);
        } else {
            uint32_t period = (slice_us - DIR_SETUP_US) / (uint32_t)ticks;
            uint32_t low_us = period > HIGH_US + MIN_LOW_US ? period - HIGH_US : MIN_LOW_US;
            if (!spiral_segment(dx, dz, ticks, low_us)) return 0;
        }
        current = next;
    }
    return 1;
}

static int wait_or_stop(uint32_t duration_ms)
{
    poll_uart(1);
    for (uint32_t elapsed = 0; elapsed < duration_ms && !stop_requested;
         elapsed += WAIT_SLICE_MS) {
        MXC_Delay(MXC_DELAY_MSEC(WAIT_SLICE_MS));
        poll_uart(1);
    }
    return !stop_requested;
}

static int dispense_batter(void)
{
    send_text("NOZZLE CENTERED; DISPENSING FOR 5 S\r\n");
    poll_uart(1);
    if (stop_requested) return 0;
    if (MXC_DelayAsync(MXC_DELAY_MSEC(DISPENSE_MS), NULL) != E_NO_ERROR) return -1;

    relay_set(1);
    while (!stop_requested && MXC_DelayCheck() == E_BUSY) poll_uart(1);
    relay_set(0);
    if (stop_requested) MXC_DelayAbort();
    return !stop_requested;
}

static int run_motion(int with_batter, joint_steps_t center, joint_steps_t nozzle)
{
    if (with_batter) {
        send_text("MOVING NOZZLE TO CENTER\r\n");
        if (!move_between(center, nozzle, TRANSFER_MS)) return 0;
        int result = dispense_batter();
        if (result != 1) return result;
        send_text("MOVING SPREADER TO CENTER\r\n");
        if (!move_between(nozzle, center, TRANSFER_MS)) return 0;
        send_text("MOVING Y CW\r\n");
        if (!move_axes(Y_AXIS_MASK, 1, SPREADER_Y_PULSES, Y_CRUISE_LOW_US)) return 0;
        if (!wait_or_stop(PRE_SPREAD_WAIT_MS)) return 0;
    }

    send_text("SPIRAL SPREADING\r\n");
    joint_steps_t end_pose;
    int result = walk_spiral(1, &end_pose);
    if (result != 1) return result;
    if (with_batter) {
        send_text("MOVING Y CCW\r\n");
        if (!move_axes(Y_AXIS_MASK, 0, SPREADER_Y_PULSES, Y_CRUISE_LOW_US)) return 0;
    }
    send_text("RETURNING TO START\r\n");
    return move_between(end_pose, center, RETURN_MS);
}

static void run_cycle(int with_batter, int homed)
{
    if (!at_center) {
        send_text("ERR POSITION SPREADER AT CENTER AND SEND CENTER\r\n");
        return;
    }

    float shoulder, elbow;
    joint_steps_t nozzle = { 0, 0 };
    if (!solve_ik(CENTER_X_MM, CENTER_Y_MM, L2_MM, &shoulder, &elbow) ||
        walk_spiral(0, NULL) != 1) {
        send_text("ERR SPIRAL PATH; NO MOTION\r\n");
        return;
    }
    joint_steps_t center = { to_steps(shoulder, X_PULSES_PER_REV),
                             to_steps(elbow, Z_PULSES_PER_REV) };
    if (with_batter) {
        float nozzle_l2 = hypotf(L2_MM, NOZZLE_LATERAL_MM);
        float nozzle_angle = atan2f(NOZZLE_LATERAL_MM, L2_MM);
        if (!solve_ik(CENTER_X_MM, CENTER_Y_MM, nozzle_l2, &shoulder, &elbow)) {
            send_text("ERR NOZZLE POSE; NO MOTION\r\n");
            return;
        }
        /* IK gives the angle to the nozzle. Recover the physical elbow angle. */
        elbow -= nozzle_angle;
        nozzle = (joint_steps_t){ to_steps(shoulder, X_PULSES_PER_REV),
                                  to_steps(elbow, Z_PULSES_PER_REV) };
    }

    if (!home_cycle_precheck(with_batter)) return;

    stop_requested = 0;
    send_text("ASSUME SPREADER AT (161.22,161.22) MM; START IN 3 S\r\n");
    if (!wait_or_stop(START_WAIT_MS)) {
        send_text("STOPPED\r\n");
        return;
    }
    if (!homed && !home_before_cycle(with_batter)) return;
    limit_guard_reset();
    at_center = 0;
    int result = run_motion(with_batter, center, nozzle);
    if (result == 1) {
        at_center = 1;
        home_after_cycle();
        send_text(with_batter ? "DOSA DONE; AT START\r\n" : "SPIRAL DONE; AT START\r\n");
    }
    else if (result == 0) { guard_report(); send_text("STOPPED\r\n"); }
    else send_text("ERR CYCLE STOPPED\r\n");
}

static void process_command(char *cmd, int moving)
{
    char name[8], direction[8], extra;
    unsigned long pulses, low_us;
    for (char *p = cmd; *p; p++) *p = (char)toupper((unsigned char)*p);
    while (*cmd == ' ' || *cmd == '\t') cmd++;
    size_t n = strlen(cmd);
    while (n && (cmd[n - 1] == ' ' || cmd[n - 1] == '\t')) cmd[--n] = '\0';

    if (!strcmp(cmd, "STOP")) {
        if (moving) request_stop();
        else send_text("IDLE\r\n");
        return;
    }
    if (moving) {
        send_text("ERR BUSY\r\n");
        return;
    }
    if (!strcmp(cmd, "PING")) { send_text("PONG\r\n"); return; }
    if (!strcmp(cmd, "STATUS")) { send_text("READY\r\n"); return; }
    if (!strcmp(cmd, "DOSA")) {
        const int already_homed = startup_home_ready;
        startup_home_ready = 0;
        run_cycle(1, already_homed);
        return;
    }
    if (!strcmp(cmd, "SPIRAL")) {
        const int already_homed = startup_home_ready;
        startup_home_ready = 0;
        run_cycle(0, already_homed);
        return;
    }
    if (!strcmp(cmd, "CENTER")) {
        startup_home_ready = 0;
        at_center = 1;
        send_text("CENTER SET\r\n");
        return;
    }

#if X_HOMING_ENABLED
    if (!strcmp(cmd, "PY")) { cmd_py(); return; }
    if (!strcmp(cmd, "CALCLEAR")) { cmd_calclear(); return; }
    if (!strcmp(cmd, "HOME")) { cmd_home(); return; }
    if (!strcmp(cmd, "HSTAT")) { cmd_hstat(); return; }
    if (!strcmp(cmd, "HCAL")) { cmd_hcal(); return; }
    if (!strcmp(cmd, "HACCEPT")) { cmd_haccept(); return; }
    if (!strncmp(cmd, "HJOG", 4) || !strncmp(cmd, "HSET", 4)) { cmd_hargs(cmd); return; }
#endif

    /* The trailing %c rejects accidental extra arguments. */
    if (sscanf(cmd, "MOVE %7s %7s %lu %lu %c",
               name, direction, &pulses, &low_us, &extra) == 4) {
        int mask = axis_mask(name);
        if (!mask || (strcmp(direction, "CW") && strcmp(direction, "CCW")) ||
            pulses < MIN_PULSES || pulses > MAX_PULSES ||
            low_us < MIN_LOW_US || low_us > MAX_LOW_US) {
            send_text("ERR RANGE OR AXIS\r\n");
            return;
        }
        stop_requested = 0;
#if X_HOMING_ENABLED
        if (mask & 1) startup_home_ready = 0;
#endif
        send_text("START\r\n");
        int done = move_axes(mask, !strcmp(direction, "CW"), (uint32_t)pulses,
                             (uint32_t)low_us);
        guard_report();
        send_text(done ? "DONE\r\n" : "STOPPED\r\n");
        return;
    }
    send_text("ERR COMMAND\r\n");
}

/* Single-word commands run without a line ending. None may be a prefix of
 * another command name, or typing the longer command would fire the shorter. */
static int is_immediate_command(const char *s)
{
    if (!strcmp(s, "PING") || !strcmp(s, "STATUS") || !strcmp(s, "SPIRAL") ||
        !strcmp(s, "STOP") || !strcmp(s, "DOSA") || !strcmp(s, "CENTER"))
        return 1;
#if X_HOMING_ENABLED
    if (!strcmp(s, "PY") || !strcmp(s, "HOME") || !strcmp(s, "HSTAT") ||
        !strcmp(s, "HCAL") || !strcmp(s, "HACCEPT") || !strcmp(s, "CALCLEAR"))
        return 1;
#endif
    return 0;
}

static void poll_uart(int moving)
{
    /* Bound work per poll so serial traffic cannot hold up motion. */
    unsigned available = MXC_UART_GetRXFIFOAvailable(MXC_UART2);
    for (; available > 0 && (!moving || !stop_requested); --available) {
        int c = MXC_UART_ReadCharacterRaw(MXC_UART2);
        if (c < 0) break;
        /* While moving, "STOP" counts even after stray unterminated input. */
        static char tail[4];
        if (!moving) {
            memset(tail, 0, sizeof(tail));
        } else {
            memmove(tail, tail + 1, sizeof(tail) - 1);
            tail[3] = (char)toupper((unsigned char)c);
            if (!memcmp(tail, "STOP", 4)) {
                rxlen = 0;
                rx_overflow = 0;
                request_stop();
                continue;
            }
        }
        if (c == '\r' || c == '\n') {
            if (rx_overflow) {
                rx_overflow = 0;
                rxlen = 0;
                send_text("ERR TOO LONG\r\n");
            } else if (rxlen) {
                rxbuf[rxlen] = '\0';
                rxlen = 0;
                process_command(rxbuf, moving);
            }
        } else if (c == 3) {
            rxlen = 0;
            rx_overflow = 0;
            if (moving) request_stop();
        } else if (c == 8 || c == 127) {
            if (rxlen) rxlen--;
        } else if (!rx_overflow) {
            if (rxlen < sizeof(rxbuf) - 1) {
                rxbuf[rxlen++] = (char)toupper((unsigned char)c);
                rxbuf[rxlen] = '\0';
                /* VS Code Serial Monitor may send with Line ending: None.
                 * Recognize complete single-word commands immediately.
                 * MOVE still requires Enter because it has arguments.
                 */
                if (is_immediate_command(rxbuf)) {
                    rxlen = 0;
                    process_command(rxbuf, moving);
                }
            }
            else { rx_overflow = 1; rxlen = 0; }
        }
    }
}

#if X_HOMING_ENABLED
/* After reset: with a valid saved calibration, home X and return to the saved
 * start position. Then remain idle until the user explicitly sends DOSA or
 * SPIRAL. The first cycle reuses this completed homing operation. */
static void boot_autohome(void)
{
    uint32_t saved = 0;
    const cal_state_t c = cal_load(&saved);
    send_fmt("CALIBRATION STORAGE: %s\r\n", cal_state_text[c]);
    if (c != CAL_VALID) {
        send_text("RUN PY FOR INITIAL CALIBRATION\r\n");
        return;
    }

    home_offset = saved;
    home_offset_ok = 1;
    send_fmt("SAVED X OFFSET: %lu\r\n", (unsigned long)saved);
    if (!AUTO_HOME_ON_BOOT) {
        send_text("AUTOMATIC X HOMING DISABLED\r\n");
        return;
    }
    if (!limit_gpio_ok) {
        send_text("AUTOMATIC X HOMING NOT STARTED: LIMIT GPIO NOT READY\r\n");
        return;
    }

    stop_requested = 0;
    send_text("AUTOMATIC X HOMING IN 3 S; SEND STOP TO CANCEL\r\n");
    if (!wait_or_stop(START_WAIT_MS)) {
        send_text("STOPPED\r\nX NOT REFERENCED; DOSA/SPIRAL DISABLED UNTIL HOMED\r\n");
        return;
    }

    send_text("AUTOMATIC X HOMING STARTED\r\n");
    const home_result_t r = home_x_axis(1);
    if (r != HOME_OK) {
        home_report(r);
        send_text("STARTUP HOMING FAILED; DOSA/SPIRAL NOT STARTED\r\n");
        return;
    }

    at_center = 1; /* X returned to the saved start position by calibrated pulse count. */
    startup_home_ready = 1;
    send_text("X HOME SUCCESS; X AT SAVED START POSITION\r\n");
    send_text("READY; SEND DOSA OR SPIRAL WHEN REQUIRED\r\n");
}
#endif

int main(void)
{
    int relay_ready = relay_init();
    if (motor_init() != 0) while (1) {}
#if X_HOMING_ENABLED
    limit_gpio_ok = limit_init(); /* after STEP/DIR are driven low */
    timer_init();
#endif
    if (MXC_UART_Init(MXC_UART2, UART_BAUD, MXC_UART_APB_CLK) < 0)
        while (1) {}
    MXC_UART_ClearRXFIFO(MXC_UART2);
    if (!relay_ready) {
        send_text("ERR RELAY GPIO INIT\r\n");
        while (1) {}
    }
    send_text("MAX32690 RELAY READY; STARTUP X HOME THEN WAIT FOR DOSA OR SPIRAL\r\n");
#if X_HOMING_ENABLED
    send_fmt("X HOMING ON; LIMIT %s%s; HSTAT AVAILABLE; PY REQUIRED ONLY IF NO SAVED CALIBRATION\r\n", X_LIMIT_PIN_NAME,
             X_LIMIT_PIN_VERIFIED ? "" : " (PIN NOT VERIFIED)");
    if (!limit_gpio_ok) send_text("ERR LIMIT GPIO INIT; DOSA/SPIRAL DISABLED\r\n");
#endif
#if X_HOMING_ENABLED
    boot_autohome();
#endif
    while (1) poll_uart(0);
}