/* MAX32690 EvKit_V1: three TMC2209 step/dir axes over UART2.
 * DOSA: align the nozzle, run the pump relay for five seconds, spread, and return.
 * SPIRAL: spread and return without dispensing.
 * CENTER: acknowledge that the spreader is at the starting pose.
 * MOVE X|Y|Z|ALL CW|CCW <pulses> <low_us>, STOP, PING, STATUS.
 * Single-word commands work without a line ending.
 *
 * X/Y-axis limit-switch homing (X_HOMING_ENABLED):
 * PY       calibrate X/Y together, return to center, then automatically calibrate Z.
 * PZ       retry Z calibration only (X/Y must already be calibrated and centered).
 *          Z seeks CCW to NC switch, counts pulses, then returns CW by same count.
 *          calibrate X and Y at the same time from the hand-set start pose; both
 *          return to their original positions and both offsets are saved.
 * HOME     home X and Y together, then return by the calibrated offsets.
 * HSTAT    homing status, switch level and settings.
 * HCAL     calibration: home to the switch and stay there.
 * HJOG CW|CCW <pulses>   calibration jog (switch monitored), then HACCEPT.
 * HACCEPT  take the jogged distance as the return offset (RAM only).
 * HSET SPEED|YSEEK|YRETURN|LATCH|EMERG|OFFSET <value>   run-time settings (RAM only).
 * Startup and DOSA/SPIRAL home X and Y together; cycles are blocked on failure.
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

/* Y-axis limit switch: P0.7 input, NC contact to GPIO and COM to GND.
 * NC + internal pull-up: released = LOW, pressed/open = HIGH.
 * Y CCW is the homing direction (arm moves upward); verify mechanically before enabling motor power. */
#define Y_LIMIT_PORT       MXC_GPIO0
#define Y_LIMIT_PIN        MXC_GPIO_PIN_7
#define Y_LIMIT_PIN_NAME   "P0.7"
#define Y_HOME_CW          0
#define Y_LIMIT_ACTIVE_LEVEL 1
#define Y_HOME_SEEK_LOW_US   HOME_SEEK_LOW_US
#define Y_HOME_LATCH_LOW_US  HOME_LATCH_LOW_US
#define Y_HOME_RETURN_LOW_US 176UL /* 10% faster return; preserves X/Y arrival synchronization */
/* Y FAST SEEK only. Back-off, slow latch, return and DOSA spreading retain
 * their existing independent speeds. Based on the measured seek report
 * (X about 9.88 s, Y about 16.46 s at 600 us), 360 us is the next synchronized
 * test setting. Actual arrival time must be verified on the mechanism.
 * The seek accelerates at Y_SEEK_ACCEL from START_LOW_US. */
#ifndef Y_FAST_SEEK_LOW_US
#define Y_FAST_SEEK_LOW_US     340UL
#endif
#define Y_FAST_SEEK_MIN_LOW_US 340UL  /* fastest value HSET YSEEK accepts */
#define Y_SEEK_ACCEL           3000.0f /* pulses/s per second */
/* Large fail-safe ceiling, not the normal stopping point. Normal Y homing stops immediately when the limit switch is detected. Set this to the measured maximum safe mechanical travel before operation. */
#ifndef Y_HOME_EMERGENCY_PULSES
#define Y_HOME_EMERGENCY_PULSES 100000UL
#endif
#define Y_HOME_RELEASE_MAX_PULSES 1000UL

/* Z-axis limit: P2.8 / JH4 pin 8. NC contact to GPIO, COM to GND.
 * With pull-up: released = LOW, pressed (NC opens) = HIGH. */
#define Z_LIMIT_PORT MXC_GPIO2
#define Z_LIMIT_PIN MXC_GPIO_PIN_8
#define Z_LIMIT_PIN_NAME "P2.8"
#define Z_LIMIT_ACTIVE_LEVEL 1
#define Z_HOME_CW 0 /* verified by user: CCW moves Z toward its switch */
#define Z_CAL_LOW_US 600UL
#define Z_CAL_TIMEOUT_MS 120000UL /* fault protection only; no travel-distance target */
#define Y_HOME_RELEASE_MARGIN_PULSES 40UL
#define Y_HOME_TRAVEL_ABS_MAX 100000UL
#if X_HOMING_ENABLED && !X_LIMIT_PIN_VERIFIED
#warning "X limit pin P2.7 is not marked verified; check wiring and board mapping"
#endif

#define X_PULSES_FRAC(d)  ((uint32_t)(X_PULSES_PER_REV / (d)))

/* X homing speeds, as the STEP low time. One pulse takes HIGH_US + low time, so
 * speed = 1000000 / (HIGH_US + low) pulses/s. Moves still ramp from
 * START_LOW_US. TMC2209 needs only about 100 ns for STEP high and low. */
#define HOME_SEEK_LOW_US        1134UL  /* seek and back-off, about 10% faster; HSET SPEED */
#define HOME_LATCH_LOW_US       2270UL  /* slow approach, about 10% faster; >= START_LOW_US; HSET LATCH */
#define HOME_RETURN_LOW_US       628UL  /* X return: 10% faster; Y return scaled to stay synchronized */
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
static int y_limit_gpio_ok;
static int z_limit_gpio_ok;
static int y_ref_valid;
static uint32_t y_home_offset;
static int y_home_offset_ok;
static int y_startup_ready;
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
    y_ref_valid = 0;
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
static uint32_t y_seek_us = Y_FAST_SEEK_LOW_US;
static uint32_t home_return_us = HOME_RETURN_LOW_US;
static uint32_t y_return_us = Y_HOME_RETURN_LOW_US;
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
 * max32690_cal.ld. Version 2 stores both axis offsets in one 32-byte record.
 * A version-1 X-only record is intentionally rejected: run PY once to calibrate
 * and save BOTH axes before automatic startup homing is enabled. */
#define CAL_FLASH_ADDR 0x102FC000UL
#define CAL_MAGIC      0x4C414358UL /* "XCAL" */
#define CAL_VERSION    2UL
#ifndef AUTO_HOME_ON_BOOT
#define AUTO_HOME_ON_BOOT 1
#endif

typedef struct {
    uint32_t magic, version, x_offset, y_offset, crc;
    uint32_t reserved[3]; /* 32-byte aligned record; reserved words are zero. */
} cal_record_t;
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

static cal_state_t cal_load(uint32_t *x_offset, uint32_t *y_offset)
{
    cal_record_t r;
    MXC_FLC_Read(CAL_FLASH_ADDR, &r, sizeof(r));
    if (r.magic != CAL_MAGIC) return CAL_NOT_FOUND;
    if (r.version != CAL_VERSION) return CAL_BAD_VERSION;
    if (r.crc != crc32(&r, offsetof(cal_record_t, crc))) return CAL_BAD_CRC;
    if (r.x_offset == 0 || r.x_offset > HOME_TRAVEL_ABS_MAX ||
        r.y_offset == 0 || r.y_offset > Y_HOME_TRAVEL_ABS_MAX) return CAL_BAD_VALUE;
    *x_offset = r.x_offset;
    *y_offset = r.y_offset;
    return CAL_VALID;
}

/* Erase the reserved page and write the complete dual-axis record. */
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

static int cal_save(uint32_t x_offset, uint32_t y_offset)
{
    uint32_t sx = 0, sy = 0;
    if (cal_load(&sx, &sy) == CAL_VALID && sx == x_offset && sy == y_offset) {
        send_text("BOTH AXIS CALIBRATIONS ALREADY SAVED; NO FLASH WRITE\r\n");
        return 1;
    }
    cal_record_t r = { CAL_MAGIC, CAL_VERSION, x_offset, y_offset, 0, {0, 0, 0} };
    r.crc = crc32(&r, offsetof(cal_record_t, crc));
    sx = sy = 0;
    if (cal_flash(&r) && cal_load(&sx, &sy) == CAL_VALID &&
        sx == x_offset && sy == y_offset)
        send_text("X AND Y CALIBRATIONS SAVED TO FLASH AND VERIFIED\r\n");
    else {
        send_text("ERR FLASH SAVE/VERIFY FAILED; CALIBRATIONS REMAIN RAM ONLY\r\n");
        return 0;
    }
    return 1;
}

static void cmd_calclear(void)
{
    uint32_t sx = 0, sy = 0;
    home_offset_ok = 0;
    y_home_offset_ok = 0;
    startup_home_ready = 0;
    y_startup_ready = 0;
    if (cal_flash(NULL) && cal_load(&sx, &sy) == CAL_NOT_FOUND)
        send_text("SAVED X/Y CALIBRATIONS CLEARED; RUN PY\r\n");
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

static home_result_t home_sequence(void)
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

    return HOME_OK;
}

static home_result_t home_x_axis(void)
{
    if (home_busy) return HOME_E_BUSY;
    home_busy = 1;
    home_glitches = 0;
    home_n_seek = home_n_back = home_n_latch = 0;
    home_delta = 0;
    x_ref_valid = 0;
    home_result_t r = home_sequence();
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
            send_text("AXIS POSITION UNKNOWN; POSITION X AND Y BY HAND AND SEND CENTER\r\n");
    }
}

/* ---- cycle integration -------------------------------------------------- */
static int home_cycle_precheck(int with_batter)
{
    if (!CYCLE_NEEDS_HOMING(with_batter)) return 1;
    if (!limit_gpio_ok || !y_limit_gpio_ok) {
        send_text("ERR X/Y HOME LIMIT GPIO NOT READY; NO MOTION\r\n");
        return 0;
    }
    if (!home_offset_ok || !y_home_offset_ok) {
        send_text("ERR X/Y OFFSETS NOT CALIBRATED; SEND PY; NO MOTION\r\n");
        return 0;
    }
    return 1;
}

/* Forward declaration: dual-axis homing is implemented below. */
static int home_both_axes(void);

static int home_before_cycle(int with_batter)
{
    if (!CYCLE_NEEDS_HOMING(with_batter)) return 1;
    send_text("HOMING X AND Y TOGETHER BEFORE CYCLE\r\n");
    if (home_both_axes()) return 1;
    send_text("ERR CYCLE NOT STARTED; X/Y HOMING FAILED\r\n");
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
/* ---- Y-axis limit input and homing -------------------------------------- */
static int y_limit_init(void)
{
    const mxc_gpio_cfg_t cfg = {
        .port = Y_LIMIT_PORT, .mask = Y_LIMIT_PIN,
        .func = MXC_GPIO_FUNC_IN, .pad = MXC_GPIO_PAD_PULL_UP,
        .vssel = MXC_GPIO_VSSEL_VDDIOH, .drvstr = MXC_GPIO_DRVSTR_0
    };
    if (MXC_GPIO_Config(&cfg) != E_NO_ERROR) return 0;
    Y_LIMIT_PORT->vssel |= Y_LIMIT_PIN;
    return (Y_LIMIT_PORT->vssel & Y_LIMIT_PIN) == Y_LIMIT_PIN &&
           (Y_LIMIT_PORT->inen & Y_LIMIT_PIN) == Y_LIMIT_PIN &&
           (Y_LIMIT_PORT->outen & Y_LIMIT_PIN) == 0 &&
           (Y_LIMIT_PORT->padctrl0 & Y_LIMIT_PIN) == Y_LIMIT_PIN &&
           (Y_LIMIT_PORT->padctrl1 & Y_LIMIT_PIN) == 0;
}

static int y_limit_active(void)
{
    return (MXC_GPIO_InGet(Y_LIMIT_PORT, Y_LIMIT_PIN) != 0) == Y_LIMIT_ACTIVE_LEVEL;
}

static int z_limit_init(void)
{
    const mxc_gpio_cfg_t cfg = {
        .port = Z_LIMIT_PORT, .mask = Z_LIMIT_PIN,
        .func = MXC_GPIO_FUNC_IN, .pad = MXC_GPIO_PAD_PULL_UP,
        .vssel = MXC_GPIO_VSSEL_VDDIOH, .drvstr = MXC_GPIO_DRVSTR_0
    };
    if (MXC_GPIO_Config(&cfg) != E_NO_ERROR) return 0;
    Z_LIMIT_PORT->vssel |= Z_LIMIT_PIN;
    return (Z_LIMIT_PORT->vssel & Z_LIMIT_PIN) == Z_LIMIT_PIN &&
           (Z_LIMIT_PORT->inen & Z_LIMIT_PIN) == Z_LIMIT_PIN &&
           (Z_LIMIT_PORT->outen & Z_LIMIT_PIN) == 0 &&
           (Z_LIMIT_PORT->padctrl0 & Z_LIMIT_PIN) == Z_LIMIT_PIN &&
           (Z_LIMIT_PORT->padctrl1 & Z_LIMIT_PIN) == 0;
}

static int z_limit_active(void)
{
    return (MXC_GPIO_InGet(Z_LIMIT_PORT, Z_LIMIT_PIN) != 0) == Z_LIMIT_ACTIVE_LEVEL;
}

/* Z calibration starts at the manually established center position. It seeks
 * CCW until the NC switch opens, records every emitted step, then reverses by
 * exactly that count. No normal travel target is imposed; timeout is a fault
 * guard for a broken/disconnected switch. STOP is polled between pulses. */
static int z_calibrate_from_center(void)
{
    uint32_t pulses = 0;
    uint32_t elapsed_ms = 0;
    unsigned stable = 0;
    const uint32_t low_us = Z_CAL_LOW_US;

    if (!z_limit_gpio_ok) {
        send_text("Z CAL ERROR: P2.8 GPIO INIT FAILED\r\n");
        return 0;
    }
    if (z_limit_active()) {
        send_text("Z CAL ERROR: Z LIMIT ALREADY ACTIVE; MOVE ARM OFF SWITCH\r\n");
        return 0;
    }
    stop_requested = 0;
    MXC_GPIO_OutClr(MXC_GPIO2, Z_STEP);
    if (Z_HOME_CW) MXC_GPIO_OutSet(MXC_GPIO2, Z_DIR);
    else MXC_GPIO_OutClr(MXC_GPIO2, Z_DIR);
    MXC_Delay(MXC_DELAY_USEC(DIR_SETUP_US));
    send_text("Z CAL: SEEKING CCW; SEND STOP TO ABORT\r\n");

    while (!stop_requested && elapsed_ms < Z_CAL_TIMEOUT_MS) {
        poll_uart(1);
        if (stop_requested) break;
        if (z_limit_active()) {
            MXC_Delay(MXC_DELAY_MSEC(1));
            elapsed_ms++;
            if (z_limit_active()) stable++;
            else stable = 0;
            if (stable >= 3) break;
            continue; /* pause stepping while the contact settles */
        }
        stable = 0;
        MXC_GPIO_OutSet(MXC_GPIO2, Z_STEP);
        MXC_Delay(MXC_DELAY_USEC(HIGH_US));
        MXC_GPIO_OutClr(MXC_GPIO2, Z_STEP);
        MXC_Delay(MXC_DELAY_USEC(low_us));
        pulses++;
        elapsed_ms += (HIGH_US + low_us + 999UL) / 1000UL;
    }
    MXC_GPIO_OutClr(MXC_GPIO2, Z_STEP);
    if (stop_requested) {
        send_fmt("Z CAL STOPPED AFTER %lu PULSES; POSITION UNKNOWN\r\n", (unsigned long)pulses);
        return 0;
    }
    if (elapsed_ms >= Z_CAL_TIMEOUT_MS || stable < 3 || pulses == 0) {
        send_fmt("Z CAL FAILED: SWITCH NOT CONFIRMED; PULSES=%lu; POSITION UNKNOWN\r\n",
                 (unsigned long)pulses);
        return 0;
    }

    send_fmt("Z LIMIT DETECTED; MEASURED DISTANCE=%lu PULSES; RETURNING CW\r\n",
             (unsigned long)pulses);
    if (Z_HOME_CW) MXC_GPIO_OutClr(MXC_GPIO2, Z_DIR);
    else MXC_GPIO_OutSet(MXC_GPIO2, Z_DIR);
    MXC_Delay(MXC_DELAY_USEC(DIR_SETUP_US));
    for (uint32_t i = 0; i < pulses; i++) {
        poll_uart(1);
        if (stop_requested) {
            MXC_GPIO_OutClr(MXC_GPIO2, Z_STEP);
            send_text("Z RETURN STOPPED; POSITION UNKNOWN\r\n");
            return 0;
        }
        MXC_GPIO_OutSet(MXC_GPIO2, Z_STEP);
        MXC_Delay(MXC_DELAY_USEC(HIGH_US));
        MXC_GPIO_OutClr(MXC_GPIO2, Z_STEP);
        MXC_Delay(MXC_DELAY_USEC(low_us));
    }
    MXC_GPIO_OutClr(MXC_GPIO2, Z_STEP);
    if (z_limit_active()) {
        send_text("Z CAL WARNING: LIMIT STILL ACTIVE AFTER RETURN; CHECK MECHANISM\r\n");
        return 0;
    }
    send_fmt("Z CAL SUCCESS; CENTER RESTORED BY PULSE COUNT; Z OFFSET=%lu PULSES (RAM ONLY)\r\n",
             (unsigned long)pulses);
    return 1;
}

/* ---- simultaneous X/Y homing ---------------------------------------------- */
/* One polled loop times both motors from TMR0; nothing inside it delays. Each
 * axis keeps its own due time, pulse count, switch debounce and limits, so the
 * two STEP trains interleave and either can stop while the other runs. The
 * phases (seek, back-off, margin, slow latch, return) start together and the
 * next one begins when both axes have finished the current one. Serial text is
 * queued and sent only as the UART FIFO has room. Any error or STOP halts both. */
typedef enum { AX_UNTIL, AX_FIXED } ax_mode_t;
typedef enum { AP_STEP, AP_SETTLE, AP_CONFIRM, AP_DONE } ax_phase_t;

typedef struct {
    /* wiring and settings, fixed for one homing run */
    const char *name;
    mxc_gpio_regs_t *out, *sw;
    uint32_t step, dir, sw_pin;
    int sw_level, home_cw;
    uint32_t seek_us, latch_us, return_us, emergency, release_max, travel_max;
    /* current move */
    ax_mode_t mode;
    ax_phase_t phase;
    home_result_t err, limit_err;
    int target, cw, armed, high, resume;
    uint32_t max, cruise, need, n, ramp, run, samples, low, glitches;
    uint64_t t0, budget, due, edge;
    uint64_t hit_us; /* when the target switch state was first seen */
    uint64_t done_us; /* completion timestamp for per-axis timing reports */
    float accel;     /* 0 = the original 200-pulse ramp */
    /* results */
    uint32_t seek, back, latch, dist;
} ax_t;

static char logbuf[1024];
static unsigned log_head, log_tail;

static void log_put(const char *fmt, ...)
{
    char line[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    for (const char *p = line; *p; p++) {
        const unsigned next = (log_head + 1) % sizeof(logbuf);
        if (next == log_tail) break; /* full: drop text rather than stall motors */
        logbuf[log_head] = *p;
        log_head = next;
    }
}

static void log_drain(void)
{
    while (log_tail != log_head && MXC_UART_GetTXFIFOAvailable(MXC_UART2) > 0) {
        MXC_UART_WriteCharacterRaw(MXC_UART2, (uint8_t)logbuf[log_tail]);
        log_tail = (log_tail + 1) % sizeof(logbuf);
    }
}

/* Blocking; only while the motors are stopped. */
static void log_flush(void)
{
    while (log_tail != log_head) {
        MXC_UART_WriteCharacter(MXC_UART2, (uint8_t)logbuf[log_tail]);
        log_tail = (log_tail + 1) % sizeof(logbuf);
    }
}

static int ax_switch(const ax_t *a)
{
    return (MXC_GPIO_InGet(a->sw, a->sw_pin) != 0) == (a->sw_level != 0);
}

static void ax_start(ax_t *a, ax_mode_t mode, int cw, uint32_t max, uint32_t cruise)
{
    const uint32_t slow = cruise > START_LOW_US ? cruise : START_LOW_US;
    a->mode = mode;
    a->phase = AP_STEP;
    a->err = HOME_OK;
    a->cw = cw;
    a->max = max;
    a->cruise = cruise;
    a->need = debounce_need(cruise);
    a->n = a->ramp = a->run = a->samples = 0;
    a->high = a->resume = 0;
    a->budget = 2ULL * (max + 1ULL) * (HIGH_US + slow) + 1000000ULL;
    MXC_GPIO_OutClr(a->out, a->step);
    if (cw) MXC_GPIO_OutSet(a->out, a->dir);
    else MXC_GPIO_OutClr(a->out, a->dir);
    a->t0 = time_now_us();
    a->due = a->t0 + DIR_SETUP_US;
}

/* Move until the switch reads `target`, at most max pulses. */
static void ax_until(ax_t *a, int target, int cw, uint32_t max, uint32_t cruise, home_result_t err)
{
    a->target = target;
    a->limit_err = err;
    ax_start(a, AX_UNTIL, cw, max, cruise);
}

/* Move exactly `pulses` away from the switch. It must read released within
 * release_max pulses (armed = 0) or from the start (armed = 1), and must not
 * trip again afterwards. */
static void ax_fixed(ax_t *a, uint32_t pulses, uint32_t cruise, int armed, home_result_t err)
{
    a->armed = armed;
    a->limit_err = err;
    ax_start(a, AX_FIXED, !a->home_cw, pulses, cruise);
}

/* Constant acceleration: v^2 = v0^2 + 2*a*n, never faster than cruise. */
static uint32_t ramp_low_time(uint32_t n, uint32_t cruise, float accel)
{
    if (cruise >= START_LOW_US) return cruise;
    const float v0 = 1000000.0f / (float)(HIGH_US + START_LOW_US);
    const float v = sqrtf(v0 * v0 + 2.0f * accel * (float)n);
    const uint32_t low = (uint32_t)(1000000.0f / v) - HIGH_US;
    return low > cruise ? low : cruise;
}

/* Do whatever is due for one axis; never waits. */
static void ax_service(ax_t *a, uint64_t now)
{
    if (a->phase == AP_DONE || a->err != HOME_OK) return;
    if (now - a->t0 > a->budget) { a->err = HOME_E_TIMEOUT; return; }
    if (a->high) {
        if (now - a->edge >= HIGH_US) {
            MXC_GPIO_OutClr(a->out, a->step);
            a->high = 0;
            a->due = now + a->low;
        }
        return;
    }
    if (now < a->due) return;

    const int act = ax_switch(a);
    if (a->phase == AP_SETTLE) {
        a->phase = AP_CONFIRM;
        a->samples = 0;
    }
    if (a->phase == AP_CONFIRM) {
        if (act == a->target) {
            if (++a->samples >= HOME_CONFIRM_SAMPLES) a->phase = AP_DONE;
            else a->due = now + 1000U;
            return;
        }
        if (++a->glitches > HOME_MAX_GLITCHES) { a->err = HOME_E_NOISE; return; }
        a->phase = AP_STEP;
        a->ramp = 0;   /* restart the accel ramp from standstill */
        a->resume = 1; /* step once before looking for the switch again */
    }

    uint32_t low;
    if (a->mode == AX_UNTIL) {
        if (!a->resume && act == a->target) { /* no further pulse */
            a->phase = AP_SETTLE;
            a->hit_us = now;
            a->due = now + 1000UL * HOME_SETTLE_MS;
            return;
        }
        a->resume = 0;
        if (a->n >= a->max) { a->err = a->limit_err; return; }
        low = a->accel > 0.0f ? ramp_low_time(a->ramp, a->cruise, a->accel)
                              : accel_low_time(a->ramp, a->cruise);
    } else {
        if (!a->armed) {
            if (!act) {
                if (++a->run >= a->need) { a->armed = 1; a->run = 0; }
            } else {
                a->run = 0;
            }
            if (!a->armed && a->n >= a->release_max) { a->err = a->limit_err; return; }
        } else if (act) {
            if (++a->run >= a->need) { a->err = a->limit_err; return; }
        } else {
            a->run = 0;
        }
        if (a->n >= a->max) {
            if (a->armed) a->phase = AP_DONE;
            else a->err = a->limit_err;
            return;
        }
        low = low_time(a->n, a->max, a->cruise);
    }

    MXC_GPIO_OutSet(a->out, a->step);
    a->high = 1;
    a->edge = now;
    a->low = low;
    a->n++;
    a->ramp++;
    at_center = 0;
    if (a->out == MXC_GPIO0) x_track(a->cw);
}

/* Run the two started moves together until both finish or one fails. */
static home_result_t ax_run(ax_t *x, ax_t *y, const char *done_text)
{
    ax_t *const ax[2] = { x, y };
    int reported[2] = { 0, 0 };
    home_result_t res = HOME_OK;

    while (res == HOME_OK && (x->phase != AP_DONE || y->phase != AP_DONE)) {
        poll_uart(1);
        if (stop_requested) { res = HOME_E_STOPPED; break; }
        const uint64_t now = time_now_us();
        for (int i = 0; i < 2; i++) {
            ax_service(ax[i], now);
            if (ax[i]->err != HOME_OK) { res = ax[i]->err; break; }
            if (ax[i]->phase == AP_DONE && !reported[i]) {
                reported[i] = 1;
                ax[i]->done_us = now;
                log_put("%s: %s; MOTOR STOPPED AFTER %lu PULSES, SWITCH=%s\r\n", ax[i]->name,
                        done_text, (unsigned long)ax[i]->n,
                        ax_switch(ax[i]) ? "ACTIVE" : "RELEASED");
                if (ax[1 - i]->phase != AP_DONE)
                    log_put("%s: STILL MOVING\r\n", ax[1 - i]->name);
            }
        }
        log_drain();
    }
    MXC_GPIO_OutClr(x->out, x->step);
    MXC_GPIO_OutClr(y->out, y->step);
    log_flush();
    if (res != HOME_OK && res != HOME_E_STOPPED) {
        for (int i = 0; i < 2; i++)
            if (ax[i]->err != HOME_OK)
                send_fmt("%s: ERR AFTER %lu PULSES, SWITCH=%s\r\n", ax[i]->name,
                         (unsigned long)ax[i]->n, ax_switch(ax[i]) ? "ACTIVE" : "RELEASED");
    }
    return res;
}

/* Three-axis scheduler: independently services X, Y and Z STEP edges from
 * the same timer loop. A completed axis remains stopped while the others run. */
static home_result_t ax_run3(ax_t *x, ax_t *y, ax_t *z, const char *done_text)
{
    ax_t *const ax[3] = { x, y, z };
    int reported[3] = { 0, 0, 0 };
    home_result_t res = HOME_OK;
    while (res == HOME_OK && (x->phase != AP_DONE || y->phase != AP_DONE || z->phase != AP_DONE)) {
        poll_uart(1);
        if (stop_requested) { res = HOME_E_STOPPED; break; }
        const uint64_t now = time_now_us();
        for (int i = 0; i < 3; i++) {
            ax_service(ax[i], now);
            if (ax[i]->err != HOME_OK) { res = ax[i]->err; break; }
            if (ax[i]->phase == AP_DONE && !reported[i]) {
                reported[i] = 1;
                ax[i]->done_us = now;
                log_put("%s: %s; MOTOR STOPPED AFTER %lu PULSES, SWITCH=%s\r\n", ax[i]->name,
                        done_text, (unsigned long)ax[i]->n,
                        ax_switch(ax[i]) ? "ACTIVE" : "RELEASED");
                for (int j = 0; j < 3; j++)
                    if (j != i && ax[j]->phase != AP_DONE)
                        log_put("%s: STILL MOVING\r\n", ax[j]->name);
            }
        }
        log_drain();
    }
    for (int i = 0; i < 3; i++) MXC_GPIO_OutClr(ax[i]->out, ax[i]->step);
    log_flush();
    if (res != HOME_OK && res != HOME_E_STOPPED) {
        for (int i = 0; i < 3; i++) if (ax[i]->err != HOME_OK)
            send_fmt("%s: ERR AFTER %lu PULSES, SWITCH=%s\r\n", ax[i]->name,
                     (unsigned long)ax[i]->n, ax_switch(ax[i]) ? "ACTIVE" : "RELEASED");
    }
    return res;
}

/* Both switches must hold their state for `samples` readings 1 ms apart. */
static home_result_t dual_window(const ax_t *x, const ax_t *y, int expect, uint32_t samples,
                                 home_result_t wrong)
{
    int x0 = ax_switch(x), y0 = ax_switch(y), x_same = 1, y_same = 1;
    for (uint32_t i = 1; i < samples; i++) {
        if (!home_wait_ms(1)) return HOME_E_STOPPED;
        if (ax_switch(x) != x0) x_same = 0;
        if (ax_switch(y) != y0) y_same = 0;
    }
    if (x_same && x0 == expect && y_same && y0 == expect) return HOME_OK;
    if (!x_same || x0 != expect) send_text("X: SWITCH NOT RELEASED AND STABLE\r\n");
    if (!y_same || y0 != expect) send_text("Y: SWITCH NOT RELEASED AND STABLE\r\n");
    return (!x_same || !y_same) ? HOME_E_UNSTABLE : wrong;
}

/* Measured with TMR0 from the common start to each first switch detection, plus
 * the Y low time that would have matched X (same acceleration model). */
static void seek_report(const ax_t *x, const ax_t *y)
{
    const ax_t *const ax[2] = { x, y };
    uint32_t ms[2];
    for (int i = 0; i < 2; i++) {
        ms[i] = (uint32_t)((ax[i]->hit_us - x->t0) / 1000U);
        const uint32_t hz = ms[i] ? (uint32_t)((uint64_t)ax[i]->n * 1000U / ms[i]) : 0;
        send_fmt("%s SEEK: PULSES=%lu TIME_MS=%lu AVG_FREQUENCY=%lu STEPS/SEC\r\n", ax[i]->name,
                 (unsigned long)ax[i]->n, (unsigned long)ms[i], (unsigned long)hz);
    }
    send_fmt("X LIMIT ARRIVAL=%lu MS; Y LIMIT ARRIVAL=%lu MS; ARRIVAL TIME DIFFERENCE=%lu MS\r\n",
             (unsigned long)ms[0], (unsigned long)ms[1],
             (unsigned long)(ms[0] > ms[1] ? ms[0] - ms[1] : ms[1] - ms[0]));

    const float v0 = 1000000.0f / (float)(HIGH_US + START_LOW_US);
    const float b = v0 + Y_SEEK_ACCEL * (float)ms[0] / 1000.0f;
    const float d = b * b - v0 * v0 - 2.0f * Y_SEEK_ACCEL * (float)y->n;
    if (d >= 0.0f && b - sqrtf(d) > v0) {
        const uint32_t low = (uint32_t)(1000000.0f / (b - sqrtf(d))) - HIGH_US;
        send_fmt("Y SEEK_US NOW=%lu; TO ARRIVE WITH X ABOUT %lu\r\n",
                 (unsigned long)y->cruise, (unsigned long)low);
    }
}

static home_result_t dual_sequence(ax_t *x, ax_t *y, ax_t *z, int calibrating)
{
    home_result_t r;

    home_state = HS_PRECHECK;
    if (!limit_gpio_ok || !y_limit_gpio_ok || !z_limit_gpio_ok || !timer_hw_ok ||
        home_seek_us < HOME_SEEK_MIN_LOW_US || home_seek_us > MAX_LOW_US ||
        home_latch_us < START_LOW_US || home_latch_us > MAX_LOW_US ||
        home_emergency == 0 || home_emergency > HOME_TRAVEL_ABS_MAX ||
        y_return_us < MIN_LOW_US || y_return_us > MAX_LOW_US ||
        (!calibrating && (!home_offset_ok || !y_home_offset_ok || !home_offset || !y_home_offset)))
        return HOME_E_CONFIG;
    r = dual_window(x, y, 0, HOME_REST_SAMPLES, HOME_E_ACTIVE_AT_START);
    if (r != HOME_OK) return r;

    home_state = HS_SEEK;
    send_text("X: SEEK CCW\r\nY: SEEK CCW (UP)\r\n");
    ax_until(x, 1, x->home_cw, x->emergency, x->seek_us, HOME_E_TRAVEL);
    y->accel = Y_SEEK_ACCEL;
    ax_until(y, 1, y->home_cw, y->emergency, y_seek_us, HOME_E_TRAVEL);
    if (ax_switch(z)) return HOME_E_ACTIVE_AT_START;
    ax_until(z, 1, z->home_cw, z->emergency, z->seek_us, HOME_E_TRAVEL);
    send_text("Z: SEEK CCW (SIMULTANEOUS WITH X/Y)\r\n");
    r = ax_run3(x, y, z, "LIMIT DETECTED");
    y->accel = 0.0f;
    z->seek = z->n;
    z->dist = z->n; /* every later Y move keeps its original speed and ramp */
    x->seek = x->n;
    y->seek = y->n;
    if (r != HOME_OK) return r;
    send_text("BOTH LIMITS DETECTED\r\n");
    seek_report(x, y);

    home_state = HS_BACKOFF;
    send_text("X: BACKOFF CW\r\nY: BACKOFF CW\r\n");
    ax_until(x, 0, !x->home_cw, x->release_max, x->seek_us, HOME_E_RELEASE);
    ax_until(y, 0, !y->home_cw, y->release_max, y->seek_us, HOME_E_RELEASE);
    r = ax_run(x, y, "SWITCH RELEASED");
    x->back = x->n;
    y->back = y->n;
    if (r != HOME_OK) return r;
    ax_fixed(x, HOME_RELEASE_MARGIN_PULSES, x->latch_us, 1, HOME_E_RELEASE);
    ax_fixed(y, Y_HOME_RELEASE_MARGIN_PULSES, y->latch_us, 1, HOME_E_RELEASE);
    r = ax_run(x, y, "BACKOFF COMPLETE");
    x->back += x->n;
    y->back += y->n;
    if (r != HOME_OK) return r;

    home_state = HS_LATCH;
    send_text("X: SLOW LATCH CCW\r\nY: SLOW LATCH CCW\r\n");
    ax_until(x, 1, x->home_cw, x->back + 2 * HOME_RELEASE_MARGIN_PULSES + 16, x->latch_us,
             HOME_E_LATCH);
    ax_until(y, 1, y->home_cw, y->back + 2 * Y_HOME_RELEASE_MARGIN_PULSES + 16, y->latch_us,
             HOME_E_LATCH);
    r = ax_run(x, y, "REFERENCE CONFIRMED");
    x->latch = x->n;
    y->latch = y->n;
    if (r != HOME_OK) return r;
    send_text("BOTH REFERENCES CONFIRMED\r\n");
    x_pos = 0;
    x_ref_valid = 1;
    y_ref_valid = 1;

    ax_t *const ax[2] = { x, y };
    for (int i = 0; i < 2; i++) {
        ax_t *a = ax[i];
        if (a->seek + a->latch <= a->back) return HOME_E_CONFIG;
        a->dist = a->seek - a->back + a->latch;
        if (a->dist > a->travel_max) return HOME_E_CONFIG;
    }
    if (calibrating) {
        send_fmt("X CALIBRATED DISTANCE: %lu PULSES\r\n", (unsigned long)x->dist);
        send_fmt("Y CALIBRATED START-TO-SWITCH DISTANCE: %lu PULSES\r\n", (unsigned long)y->dist);
    } else {
        /* A large difference from the calibration means lost steps or a moved axis. */
        send_fmt("X DISTANCE %lu CALIBRATED %lu\r\n", (unsigned long)x->dist,
                 (unsigned long)home_offset);
        send_fmt("Y DISTANCE %lu CALIBRATED %lu\r\n", (unsigned long)y->dist,
                 (unsigned long)y_home_offset);
    }

    send_fmt("Z CALIBRATED DISTANCE: %lu PULSES\r\n", (unsigned long)z->dist);
    home_state = HS_RETURN;
    send_text("X/Y/Z: RETURNING TO ORIGINAL CENTER TOGETHER\r\n");
    ax_fixed(x, calibrating ? x->dist : home_offset, x->return_us, 0, HOME_E_RETURN_HIT);
    ax_fixed(y, calibrating ? y->dist : y_home_offset, y->return_us, 0, HOME_E_RETURN_HIT);
    ax_fixed(z, z->dist, z->return_us, 0, HOME_E_RETURN_HIT);
    r = ax_run3(x, y, z, "RETURN COMPLETE");
    home_n_return = x->n;
    if (r != HOME_OK) return r;
    send_fmt("RETURN TIME: X=%lu MS; Y=%lu MS; ARRIVAL DIFFERENCE=%lu MS\r\n",
             (unsigned long)((x->done_us - x->t0) / 1000U),
             (unsigned long)((y->done_us - y->t0) / 1000U),
             (unsigned long)(x->done_us > y->done_us ?
                 (x->done_us - y->done_us) / 1000U :
                 (y->done_us - x->done_us) / 1000U));
    if (!home_wait_ms(HOME_SETTLE_MS)) return HOME_E_STOPPED;
    return dual_window(x, y, 0, HOME_CONFIRM_SAMPLES, HOME_E_RETURN_HIT);
}

/* calibrating: measure both start-to-switch distances and take them as the new
 * offsets. Otherwise return by the saved offsets. 1 = both axes at the start. */
static int home_dual(int calibrating)
{
    ax_t x = {
        .name = "X", .out = MXC_GPIO0, .step = X_STEP, .dir = X_DIR,
        .sw = X_LIMIT_PORT, .sw_pin = X_LIMIT_PIN, .sw_level = X_LIMIT_ACTIVE_LEVEL,
        .home_cw = X_HOME_CW, .seek_us = home_seek_us, .latch_us = home_latch_us,
        .return_us = home_return_us, .emergency = home_emergency,
        .release_max = HOME_RELEASE_MAX_PULSES, .travel_max = HOME_TRAVEL_ABS_MAX
    };
    ax_t y = {
        .name = "Y", .out = MXC_GPIO2, .step = Y_STEP, .dir = Y_DIR,
        .sw = Y_LIMIT_PORT, .sw_pin = Y_LIMIT_PIN, .sw_level = Y_LIMIT_ACTIVE_LEVEL,
        .home_cw = Y_HOME_CW, .seek_us = Y_HOME_SEEK_LOW_US, .latch_us = Y_HOME_LATCH_LOW_US,
        .return_us = y_return_us, .emergency = Y_HOME_EMERGENCY_PULSES,
        .release_max = Y_HOME_RELEASE_MAX_PULSES, .travel_max = Y_HOME_TRAVEL_ABS_MAX
    };
    ax_t z = {
        .name = "Z", .out = MXC_GPIO2, .step = Z_STEP, .dir = Z_DIR,
        .sw = Z_LIMIT_PORT, .sw_pin = Z_LIMIT_PIN, .sw_level = Z_LIMIT_ACTIVE_LEVEL,
        .home_cw = Z_HOME_CW, .seek_us = Z_CAL_LOW_US, .latch_us = Z_CAL_LOW_US,
        .return_us = Z_CAL_LOW_US, .emergency = 100000UL,
        .release_max = 100000UL, .travel_max = 100000UL
    };

    if (home_busy) return 0;
    home_busy = 1;
    x_ref_valid = 0;
    y_ref_valid = 0;
    home_delta = 0;
    send_text(calibrating ? "DUAL-AXIS CALIBRATION STARTED\r\n" : "DUAL-AXIS HOMING STARTED\r\n");
    const home_result_t r = dual_sequence(&x, &y, &z, calibrating);
    home_n_seek = x.seek;
    home_n_back = x.back;
    home_n_latch = x.latch;
    home_delta = (int32_t)x.latch - (int32_t)x.back;
    home_glitches = x.glitches;
    home_last = r;
    home_state = (r == HOME_OK) ? HS_DONE : HS_FAULT;
    home_busy = 0;

    if (r != HOME_OK) {
        x_ref_valid = 0;
        y_ref_valid = 0;
        home_offset_ok = 0;   /* DOSA/SPIRAL stay blocked until PY or reboot */
        y_home_offset_ok = 0;
        home_report(r);
        return 0;
    }
    if (calibrating) {
        home_offset = x.dist;
        y_home_offset = y.dist;
        home_offset_ok = y_home_offset_ok = 1;
    }
    at_center = 1; /* both back at the start by pulse count (open loop) */
    send_text("DUAL-AXIS HOMING SUCCESS\r\nBOTH AXES AT DOSA START POSITION\r\n");
    return 1;
}

static int home_both_axes(void)
{
    return home_dual(0);
}

static void cmd_home(void)
{
    stop_requested = 0;
    startup_home_ready = 0;
    y_startup_ready = 0;
    if (!home_offset_ok || !y_home_offset_ok) {
        send_text("ERR BOTH AXIS OFFSETS REQUIRED; RUN PY\r\n");
        return;
    }
    if (home_both_axes()) send_text("HOME OK; X AND Y AT ORIGINAL START\r\n");
    else send_text("ERR DUAL-AXIS HOMING FAILED; DOSA DISABLED\r\n");
}

/* PY: any earlier calibration is discarded first, so DOSA/SPIRAL stay blocked
 * unless this run succeeds completely. */
static void cmd_py(void)
{
    stop_requested = 0;
    startup_home_ready = 0;
    y_startup_ready = 0;
    cal_active = 0;
    home_offset_ok = 0;
    y_home_offset_ok = 0;
    x_ref_valid = 0;
    y_ref_valid = 0;
    if (!at_center) {
        send_text("ERR ARM NOT AT ORIGINAL START POSE; POSITION BOTH AXES BY HAND AND SEND CENTER\r\n");
        return;
    }
    if (!home_dual(1)) {
        send_text("DUAL-AXIS CALIBRATION FAILED; DOSA DISABLED; CHECK POSITION BEFORE RETRY\r\n");
        return;
    }
    if (cal_save(home_offset, y_home_offset))
        send_text("DUAL-AXIS CALIBRATION SUCCESS; BOTH OFFSETS PERSISTED\r\n");
    else
        send_text("DUAL-AXIS CALIBRATION WORKED IN RAM ONLY; DO NOT RESET; FLASH SAVE FAILED\r\n");
    send_text("XYZ CALIBRATION SUCCESS; ALL THREE AXES RETURNED TO CENTER\r\n");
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
    uint32_t saved_x = 0, saved_y = 0;
    const cal_state_t c = cal_load(&saved_x, &saved_y);
    send_fmt("FLASH=%s X_OFFSET=%lu Y_OFFSET=%lu ADDR=0x%08lX AUTO_HOME=%s\r\n",
             cal_state_text[c], (unsigned long)saved_x, (unsigned long)saved_y,
             (unsigned long)CAL_FLASH_ADDR, AUTO_HOME_ON_BOOT ? "ON" : "OFF");
    send_fmt("Y SWITCH=%s PIN=%s GPIO=%s HOME_DIR=CCW Y_OFFSET_OK=%s\r\n",
             y_limit_active() ? "ACTIVE" : "RELEASED", Y_LIMIT_PIN_NAME,
             y_limit_gpio_ok ? "OK" : "FAILED", y_home_offset_ok ? "YES" : "NO");
    send_fmt("Y FAST_SEEK_US=%lu (%lu STEPS/SEC) Y_RETURN_US=%lu (%lu STEPS/SEC)\r\n",
             (unsigned long)y_seek_us,
             (unsigned long)(1000000UL / (HIGH_US + y_seek_us)),
             (unsigned long)y_return_us,
             (unsigned long)(1000000UL / (HIGH_US + y_return_us)));
}

static void cmd_hcal(void)
{
    stop_requested = 0;
    cal_active = 0;
    send_text("HCAL START\r\n");
    home_result_t r = home_x_axis();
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

/* HJOG CW|CCW <pulses> and HSET SPEED|YSEEK|YRETURN|LATCH|EMERG|OFFSET <value>. */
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
        } else if (!strcmp(word, "YSEEK") && v >= Y_FAST_SEEK_MIN_LOW_US && v <= MAX_LOW_US) {
            y_seek_us = v;
        } else if (!strcmp(word, "YRETURN") && v >= MIN_LOW_US && v <= MAX_LOW_US) {
            y_return_us = v;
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
    const int y_toward_switch = (mask & Y_AXIS_MASK) && (cw == Y_HOME_CW);
    uint32_t y_guard_samples = 0;
    limit_guard_reset();
    for (uint32_t i = 0; i < pulses; i++) {
        poll_uart(1);
        if (stop_requested) break;
        if (x_toward_switch && limit_guard_hit()) break;
#if X_HOMI