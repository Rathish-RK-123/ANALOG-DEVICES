/* MAX32690 EvKit_V1: three TMC2209 step/dir axes over UART2.
 * [N] SMALL|LARGE, DOSA: prepare N (1..3, default 1) dosas of 100 mm (SMALL) or
 *          125 mm (LARGE) diameter with a 25 mm clear gap; DOSA = 1 LARGE. Each
 *          command needs Enter (CR or LF). Nozzle, relay for five seconds,
 *          spread and return for each dosa, then back to the calibrated start.
 * SPIRAL: spread (48 mm radius) and return without dispensing.
 * CENTER: set the manually positioned XYZ pose as the new calibration center.
 * MOVE X|Y|Z|ALL CW|CCW <pulses> <low_us>, STOP, PING, STATUS.
 * Single-word commands work without a line ending.
 *
 * X/Y/Z limit-switch homing (X_HOMING_ENABLED). All three axes start together,
 * each touches its switch ONCE, stops, and all return together. Cruise periods
 * are planned from each axis's travel so that they arrive at the same time.
 * PY       calibrate XYZ: seek each limit once, return by measured counts, save XYZ offsets.
 * HOME     home, then return all axes by saved XYZ offsets.
 * PZ       legacy Z-only measurement; use PY for full XYZ calibration.
 * HSTAT    homing status, switch level and settings.
 * HCAL     X only: home to the switch and stay there.
 * HJOG CW|CCW <pulses>   calibration jog (switch monitored), then HACCEPT.
 * HACCEPT  take the jogged distance as the return offset (RAM only).
 * HSET SPEED|YSEEK|ZSEEK|YRETURN|ZRETURN|EMERG|TIMEOUT|OFFSET <value>   (RAM only)
 *          SPEED/YSEEK/ZSEEK/..RETURN are the fastest low time an axis may use.
 * Startup and DOSA/SPIRAL home all three; cycles are blocked on any failure.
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

#define OUTER_RADIUS_MM      48.0f /* SPIRAL command only */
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

/* Multi-dosa layout. Consecutive centres are 2R + 25 mm apart, giving a
 * 25 mm clear edge-to-edge gap. LARGE is reduced to 125 mm diameter so three
 * large dosas can fit the reachable staggered layout. Dosa 1 remains at the
 * calibrated start; dosa 2 uses -70 deg and dosa 3 uses -105 deg. Every centre,
 * full spiral and nozzle pose is still checked against IK and limit-switch
 * margins before any motor motion. */
#define DOSA_SMALL_RADIUS_MM  50.0f
#define DOSA_LARGE_RADIUS_MM  62.5f
#define DOSA_EDGE_GAP_MM      25.0f
#define DOSA_MAX_COUNT        3
#define DOSA_SMALL_A_COS      0.34202014f  /* cos(-70 deg) */
#define DOSA_SMALL_A_SIN     (-0.93969262f) /* sin(-70 deg) */
#define DOSA_SMALL_B_COS      0.34202014f  /* cos(-70 deg) */
#define DOSA_SMALL_B_SIN     (-0.93969262f) /* sin(-70 deg) */
#define DOSA_LARGE_A_COS      0.34202014f  /* cos(-70 deg) */
#define DOSA_LARGE_A_SIN     (-0.93969262f) /* sin(-70 deg) */
#define DOSA_LARGE_B_COS     (-0.25881905f) /* cos(-105 deg) */
#define DOSA_LARGE_B_SIN     (-0.96592583f) /* sin(-105 deg) */
/* A path may bring X or Z no closer than this to its calibrated limit switch. */
#define DOSA_SWITCH_MARGIN_PULSES 400L
/* Dosa-to-dosa hops take TRANSFER_MS per this much pitch, so a longer hop is not
 * squeezed into the same time (the 3-dosa layout this grew from had 156 mm). */
#define DOSA_REF_PITCH_MM     156.0f
/* Keep every path point this far inside the arm's reach |L1-l2| .. L1+l2, away
 * from the straight/folded singularities. */
#define DOSA_REACH_MARGIN_MM  5.0f
#define DISPENSE_MS           5000U
#define SPREADER_Y_PULSES     7000U
#define Y_CRUISE_LOW_US       238UL /* about 80% faster than 429 us */
#define PRE_SPREAD_WAIT_MS    1200U
#define START_WAIT_MS         3000U
#define WAIT_SLICE_MS         10U
#define TRANSFER_MS           430U  /* was 600; 1.4x faster */
#define RETURN_MS             1430U /* was 2000; 1.4x faster */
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
 * Therefore homing seeks CCW and returns CW to the start pose.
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
#define Y_HOME_RETURN_LOW_US 69UL /* about 70% faster than 117 us */
/* Y seek is 50% faster than the previous 340 us setting. The planner may
 * slow an axis from its fastest value so all three arrive together. */
#ifndef Y_FAST_SEEK_LOW_US
#define Y_FAST_SEEK_LOW_US     134UL
#endif
#define Y_FAST_SEEK_MIN_LOW_US 134UL /* fastest value HSET YSEEK accepts */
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
#define Z_CAL_LOW_US 235UL /* about 70% faster than 400 us */
#define Z_CAL_TIMEOUT_MS 120000UL /* fault protection only; no travel-distance target */
#define Z_SEEK_MIN_LOW_US 235UL   /* fastest value HSET ZSEEK / ZRETURN accepts */
/* Fault ceiling: about one Z output revolution (measured travel 17297). */
#define Z_HOME_EMERGENCY_PULSES 31000UL
#define Z_HOME_RELEASE_MAX_PULSES 1000UL

/* Travel measured on the machine, used to plan speeds until a calibration or a
 * successful homing run supplies a newer count. */
#define X_NOMINAL_PULSES 7403UL
#define Y_NOMINAL_PULSES 24477UL
#define Z_NOMINAL_PULSES 17297UL
/* One homing STEP period is HIGH_US + low + this, held on a fixed timeline so
 * loop jitter cannot accumulate. 20 us is what the earlier free-running loop
 * added (measured X and Y seeks), so a given setting keeps its tested speed. */
#define PULSE_OVERHEAD_US 20UL
#define PULSE_LATE_MAX_US 50UL /* later than this: re-anchor, never burst */
/* Fault timeout for one seek; never shorter than twice the planned time. */
#define HOME_SEEK_TIMEOUT_MS 30000UL
#define Y_HOME_TRAVEL_ABS_MAX 100000UL
#if X_HOMING_ENABLED && !X_LIMIT_PIN_VERIFIED
#warning "X limit pin P2.7 is not marked verified; check wiring and board mapping"
#endif

#define X_PULSES_FRAC(d)  ((uint32_t)(X_PULSES_PER_REV / (d)))

/* X homing speeds, as the STEP low time. Seek and return defaults are 50%
 * faster than the previous settings. One pulse takes HIGH_US + low time, so
 * speed = 1000000 / (HIGH_US + low) pulses/s. Moves still ramp from
 * START_LOW_US. TMC2209 needs only about 100 ns for STEP high and low. */
#define HOME_SEEK_LOW_US         445UL  /* about 70% faster than 756 us */
#define HOME_RETURN_LOW_US      246UL  /* about 70% faster than 419 us */
#define HOME_SEEK_MIN_LOW_US     400UL  /* fastest value HSET SPEED accepts */
#define HOME_DEBOUNCE_US        3000UL  /* switch must stay in a state this long (min 2 samples) */
#define HOME_REST_SAMPLES        20U    /* 1 ms apart, taken before any motion */
#define HOME_CONFIRM_SAMPLES     10U    /* 1 ms apart, taken after each stop */
#define HOME_SETTLE_MS           30U
#define HOME_MAX_GLITCHES         8U    /* broken partial detections tolerated per homing */
#define HOME_GUARD_SAMPLES        4U    /* consecutive samples to trip the motion guard */

/* Seek is switch-triggered: X runs toward the switch until it trips.
 * EMERGENCY protection only, for a failed switch or wiring: homing faults if no
 * switch is seen after this many pulses (270 deg of the X output shaft), or on
 * the seek timeout. It is not a mechanical safe limit: a hard stop may be
 * reached first. Change at run time with HSET EMERG <n>. */
#ifndef HOME_EMERGENCY_PULSES
#define HOME_EMERGENCY_PULSES   20610UL
#endif
/* Cap (one output revolution) for the emergency setting and any offset. */
#define HOME_TRAVEL_ABS_MAX     X_PULSES_FRAC(1.0f)
_Static_assert(HOME_EMERGENCY_PULSES <= 27480UL, "emergency limit above one revolution");
/* Release limit on the return move: 5 deg of output shaft. Small on purpose so
 * a stuck or open switch fails after a short move. */
#define HOME_RELEASE_MAX_PULSES X_PULSES_FRAC(72.0f)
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

typedef struct {
    float x, y;               /* spiral centre, mm */
    joint_steps_t center, nozzle;
    joint_steps_t lo;         /* lowest X and Z steps of centre, spiral and nozzle */
} dosa_pos_t;

static const axis_t axes[3] = {
    { MXC_GPIO0, X_STEP, X_DIR },
    { MXC_GPIO2, Y_STEP, Y_DIR },
    { MXC_GPIO2, Z_STEP, Z_DIR }
};

static char rxbuf[96];
static unsigned rxlen;
static int rx_overflow;
static volatile int stop_requested;
static int at_center = 1; /* Software pose flag; CENTER confirms the manual physical pose. */
#if X_HOMING_ENABLED
static int center_commanded;
#endif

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

typedef enum { XM_UNTIL_ACTIVE, XM_FIXED_WATCH } xmode_t;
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
 *      Accel ramp only; MV_LIMIT if max_pulses is reached first.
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
    HOME_E_RELEASE, HOME_E_CONFIRM, HOME_E_RETURN_HIT, HOME_E_BUSY
} home_result_t;

static const char *const home_result_text[] = {
    "OK", "STOPPED", "BAD CONFIG OR LIMIT GPIO NOT READY",
    "SWITCH ACTIVE AT START (PRESSED, STUCK, SHORTED OR NC WIRE OPEN)",
    "SWITCH INPUT UNSTABLE AT REST (FLOATING OR NOISY)",
    "EMERGENCY LIMIT, SWITCH NOT DETECTED; CHECK SWITCH AND WIRING", "TIMEOUT", "TOO MANY SWITCH GLITCHES",
    "SWITCH DID NOT RELEASE ON RETURN", "SWITCH CHANGED STATE AFTER STOP",
    "SWITCH ACTIVE AFTER OR DURING RETURN MOVE", "HOMING ALREADY ACTIVE"
};

typedef enum {
    HS_IDLE, HS_PRECHECK, HS_SEEK, HS_CONFIRM,
    HS_RETURN, HS_DONE, HS_FAULT
} home_state_t;

static const char *const home_state_text[] = {
    "IDLE", "PRECHECK", "SEEK", "CONFIRM", "RETURN", "DONE", "FAULT"
};

/* Run-time settings (RAM only; the #defines are the power-up values). */
static uint32_t home_seek_us = HOME_SEEK_LOW_US;
static uint32_t y_seek_us = Y_FAST_SEEK_LOW_US;
static uint32_t home_return_us = HOME_RETURN_LOW_US;
static uint32_t y_return_us = Y_HOME_RETURN_LOW_US;
static uint32_t z_seek_us = Z_CAL_LOW_US;
static uint32_t z_return_us = Z_CAL_LOW_US;
static uint32_t home_timeout_ms = HOME_SEEK_TIMEOUT_MS;
static uint32_t z_last_dist; /* 0 = not measured since reset */
static uint32_t home_emergency = HOME_EMERGENCY_PULSES;
static uint32_t home_offset = HOME_RETURN_OFFSET_PULSES;
static int home_offset_ok = HOME_RETURN_OFFSET_CONFIRMED;

static home_state_t home_state = HS_IDLE;
static home_result_t home_last = HOME_OK;
static int home_busy;
/* One-shot: successful startup homing can be reused by the next DOSA/SPIRAL. */
static int startup_home_ready;
static uint32_t home_n_seek;
static int cal_active;
static uint32_t cal_offset;

/* ---- saved calibration ---------------------------------------------------- */
/* Last 16 KB page of flash bank 0, excluded from the program by
 * max32690_cal.ld. Append version-3 XYZ records without erasing the last
 * verified calibration. The original record at the first slot still works.
 * Older records are rejected: run CENTER, then PY to calibrate and save XYZ. */
#define CAL_FLASH_ADDR 0x102FC000UL
#define CAL_FLASH_SIZE 0x4000UL
#define CAL_MAGIC      0x4C414358UL /* "XCAL" */
#define CAL_VERSION    3UL
#ifndef AUTO_HOME_ON_BOOT
#define AUTO_HOME_ON_BOOT 0
#endif

typedef struct {
    uint32_t magic, version, x_offset, y_offset, z_offset, crc;
    uint32_t reserved[2]; /* 32-byte aligned record; reserved words are zero. */
} cal_record_t;
_Static_assert(sizeof(cal_record_t) == 32, "calibration record must remain 32 bytes");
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

static cal_state_t cal_validate(const cal_record_t *r)
{
    if (r->magic != CAL_MAGIC) return CAL_NOT_FOUND;
    if (r->version != CAL_VERSION) return CAL_BAD_VERSION;
    if (r->crc != crc32(r, offsetof(cal_record_t, crc))) return CAL_BAD_CRC;
    if (r->x_offset == 0 || r->x_offset > HOME_TRAVEL_ABS_MAX ||
        r->y_offset == 0 || r->y_offset > Y_HOME_TRAVEL_ABS_MAX ||
        r->z_offset == 0 || r->z_offset > Z_HOME_EMERGENCY_PULSES) return CAL_BAD_VALUE;
    return CAL_VALID;
}

static int cal_slot_erased(const cal_record_t *rec)
{
    const uint8_t *bytes = (const uint8_t *)rec;
    for (size_t i = 0; i < sizeof(*rec); i++)
        if (bytes[i] != UINT8_MAX) return 0;
    return 1;
}

/* Scan newest first. A record interrupted during programming is skipped.
 * Append only beyond the last occupied slot, even if that slot was invalid. */
static cal_state_t cal_find(cal_record_t *rec, uint32_t *next)
{
    cal_state_t last = CAL_NOT_FOUND;
    const uint32_t end = CAL_FLASH_ADDR + CAL_FLASH_SIZE;
    *next = CAL_FLASH_ADDR;
    for (uint32_t addr = end; addr > CAL_FLASH_ADDR;) {
        addr -= sizeof(*rec);
        MXC_FLC_Read(addr, rec, sizeof(*rec));
        if (cal_slot_erased(rec)) continue;
        if (*next == CAL_FLASH_ADDR) *next = addr + sizeof(*rec);
        const cal_state_t state = cal_validate(rec);
        if (state == CAL_VALID) return state;
        if (last == CAL_NOT_FOUND) last = state;
    }
    return last;
}

static cal_state_t cal_load(uint32_t *x_offset, uint32_t *y_offset, uint32_t *z_offset)
{
    cal_record_t rec;
    uint32_t next;
    const cal_state_t state = cal_find(&rec, &next);
    if (state == CAL_VALID) {
        *x_offset = rec.x_offset;
        *y_offset = rec.y_offset;
        *z_offset = rec.z_offset;
    }
    return state;
}

/* Erasure is reserved for CALCLEAR. PY programs an unused aligned slot. */
static int cal_flash(uint32_t addr, cal_record_t *rec)
{
    __disable_irq();
    MXC_ICC_Disable(MXC_ICC0);
    const int err = rec ? MXC_FLC_Write(addr, sizeof(*rec), (uint32_t *)rec)
                        : MXC_FLC_PageErase(addr);
    MXC_ICC_Enable(MXC_ICC0);
    __enable_irq();
    return err == E_NO_ERROR;
}

static int cal_save(uint32_t x_offset, uint32_t y_offset, uint32_t z_offset)
{
    cal_record_t saved;
    uint32_t next;
    if (cal_find(&saved, &next) == CAL_VALID &&
        saved.x_offset == x_offset && saved.y_offset == y_offset && saved.z_offset == z_offset) {
        send_text("XYZ CALIBRATIONS ALREADY SAVED; NO FLASH WRITE\r\n");
        return 1;
    }
    cal_record_t r = { CAL_MAGIC, CAL_VERSION, x_offset, y_offset, z_offset, 0, {0, 0} };
    r.crc = crc32(&r, offsetof(cal_record_t, crc));
    if (next == CAL_FLASH_ADDR + CAL_FLASH_SIZE) {
        send_text("ERR CALIBRATION STORAGE FULL; EXISTING RECORD KEPT\r\n");
        return 0;
    }
    if (cal_validate(&r) != CAL_VALID) {
        send_text("ERR MEASURED CALIBRATION OFFSETS OUT OF RANGE\r\n");
        return 0;
    }
    const int written = cal_flash(next, &r);
    MXC_FLC_Read(next, &saved, sizeof(saved));
    if (written && !memcmp(&r, &saved, sizeof(r)))
        send_text("X, Y AND Z CALIBRATIONS SAVED TO FLASH AND VERIFIED\r\n");
    else {
        send_text("ERR FLASH SAVE/VERIFY FAILED\r\n");
        return 0;
    }
    return 1;
}

static void cmd_calclear(void)
{
    cal_record_t rec;
    uint32_t next;
    home_offset_ok = 0;
    y_home_offset_ok = 0;
    startup_home_ready = 0;
    y_startup_ready = 0;
    z_last_dist = 0;
    center_commanded = 0;
    if (cal_flash(CAL_FLASH_ADDR, NULL) && cal_find(&rec, &next) == CAL_NOT_FOUND &&
        next == CAL_FLASH_ADDR)
        send_text("SAVED XYZ CALIBRATIONS CLEARED; SEND CENTER THEN PY\r\n");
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
    uint32_t n = 0;
    mv_t m;
    int w;

    home_state = HS_PRECHECK;
    if (!limit_gpio_ok || home_seek_us < HOME_SEEK_MIN_LOW_US || home_seek_us > MAX_LOW_US ||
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

    send_text("LIMIT SWITCH ACTIVATED\r\n");
    x_pos = 0;
    x_ref_valid = 1;

    return HOME_OK;
}

static home_result_t home_x_axis(void)
{
    if (home_busy) return HOME_E_BUSY;
    home_busy = 1;
    home_glitches = 0;
    home_n_seek = 0;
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
    if (center_commanded) {
        send_text("ERR RECALIBRATION PENDING; SEND PY TO SAVE OR HOME TO USE SAVED OFFSETS; NO MOTION\r\n");
        return 0;
    }
    if (!limit_gpio_ok || !y_limit_gpio_ok || !z_limit_gpio_ok) {
        send_text("ERR XYZ HOME LIMIT GPIO NOT READY; NO MOTION\r\n");
        return 0;
    }
    if (!home_offset_ok || !y_home_offset_ok || !z_last_dist) {
        send_text("ERR XYZ OFFSETS NOT CALIBRATED; SEND CENTER THEN PY; NO MOTION\r\n");
        return 0;
    }
    return 1;
}

static int home_both_axes(void);

static int home_before_cycle(int with_batter)
{
    if (!CYCLE_NEEDS_HOMING(with_batter)) return 1;
    send_text("HOMING X, Y AND Z TOGETHER BEFORE CYCLE\r\n");
    if (home_both_axes()) return 1;
    send_text("ERR CYCLE NOT STARTED; XYZ HOMING FAILED\r\n");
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

/* ---- simultaneous X/Y/Z homing ---------------------------------------------- */
/* One polled loop times all three motors from TMR0; nothing inside it delays. Each
 * axis keeps its own due time, pulse count, switch debounce and limits, so the
 * STEP trains interleave and each can stop while the others run. Seek and
 * return each start together. A switch is touched once: the axis stops on the
 * first active sample and is filtered while standing still. Serial text is
 * queued and sent only as the UART FIFO has room. Any error or STOP halts all. */
typedef enum { AX_UNTIL, AX_FIXED } ax_mode_t;
typedef enum { AP_STEP, AP_SETTLE, AP_CONFIRM, AP_DONE } ax_phase_t;

typedef struct {
    /* wiring and settings, fixed for one homing run */
    const char *name;
    mxc_gpio_regs_t *out, *sw;
    uint32_t step, dir, sw_pin;
    int sw_level, home_cw;
    uint32_t seek_us, return_us, emergency, release_max, travel_max;
    /* current move */
    ax_mode_t mode;
    ax_phase_t phase;
    home_result_t err, limit_err;
    int target, cw, armed, high, resume;
    uint32_t max, cruise, need, n, ramp, run, samples, low, glitches;
    uint64_t t0, budget, due, edge, next; /* next = scheduled following rise */
    uint64_t hit_us; /* when the target switch state was first seen */
    uint64_t done_us; /* completion timestamp for per-axis timing reports */
    float accel;     /* 0 = the original 200-pulse ramp */
    /* results */
    uint32_t seek, dist;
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
            /* Keep the timeline, but always leave at least half the low time. */
            a->due = a->next > now + a->low / 2 ? a->next : now + a->low / 2;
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
    a->next = (now - a->due > PULSE_LATE_MAX_US ? now : a->due) +
              HIGH_US + low + PULSE_OVERHEAD_US;
    a->n++;
    a->ramp++;
    at_center = 0;
    if (a->out == MXC_GPIO0) x_track(a->cw);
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
            send_fmt("%s: ERR %s AFTER %lu PULSES, SWITCH=%s\r\n", ax[i]->name,
                     home_result_text[ax[i]->err], (unsigned long)ax[i]->n,
                     ax_switch(ax[i]) ? "ACTIVE" : "RELEASED");
    }
    return res;
}

/* All three switches must read `expect` for `samples` readings 1 ms apart. */
static home_result_t all_window(ax_t *const ax[3], int expect, uint32_t samples,
                                home_result_t wrong)
{
    int first[3], same[3] = { 1, 1, 1 };
    for (int i = 0; i < 3; i++) first[i] = ax_switch(ax[i]);
    for (uint32_t k = 1; k < samples; k++) {
        if (!home_wait_ms(1)) return HOME_E_STOPPED;
        for (int i = 0; i < 3; i++)
            if (ax_switch(ax[i]) != first[i]) same[i] = 0;
    }
    home_result_t r = HOME_OK;
    for (int i = 0; i < 3; i++) {
        if (same[i] && first[i] == expect) continue;
        send_fmt("%s: SWITCH NOT RELEASED AND STABLE\r\n", ax[i]->name);
        if (r != HOME_E_UNSTABLE) r = same[i] ? wrong : HOME_E_UNSTABLE;
    }
    return r;
}

/* ---- speed planner -------------------------------------------------------- */
/* Time for `pulses` with the same ramp the scheduler uses: phase 0 = seek
 * (acceleration only), phase 1 = return (accel and decel). */
static uint64_t plan_time_us(const ax_t *a, int phase, uint32_t pulses, uint32_t cruise)
{
    uint64_t t = 0;
    for (uint32_t n = 0; n < pulses; n++) {
        const uint32_t low = phase ? low_time(n, pulses, cruise)
                           : a->accel > 0.0f ? ramp_low_time(n, cruise, a->accel)
                                             : accel_low_time(n, cruise);
        t += HIGH_US + low + PULSE_OVERHEAD_US;
    }
    return t;
}

/* Cruise low time, not faster than `fastest`, whose time is nearest to T. */
static uint32_t plan_cruise(const ax_t *a, int phase, uint32_t pulses, uint32_t fastest,
                            uint64_t T)
{
    uint32_t lo = fastest, hi = MAX_LOW_US;
    while (lo < hi) {
        poll_uart(1); /* keep STOP responsive */
        const uint32_t mid = (lo + hi) / 2;
        if (plan_time_us(a, phase, pulses, mid) < T) lo = mid + 1;
        else hi = mid;
    }
    if (lo > fastest && plan_time_us(a, phase, pulses, lo) - T >
                        T - plan_time_us(a, phase, pulses, lo - 1))
        lo--;
    return lo;
}

/* The axis that needs longest at its fastest speed sets the common time; the
 * others are slowed to match. cruise[] holds the fastest values on entry. */
static uint64_t plan_sync(ax_t *const ax[3], int phase, const uint32_t pulses[3],
                          uint32_t cruise[3])
{
    uint64_t T = 0;
    for (int i = 0; i < 3; i++) {
        const uint64_t t = plan_time_us(ax[i], phase, pulses[i], cruise[i]);
        if (t > T) T = t;
    }
    for (int i = 0; i < 3; i++)
        cruise[i] = plan_cruise(ax[i], phase, pulses[i], cruise[i], T);
    send_fmt("%s PLAN %lu MS; LOW_US X=%lu Y=%lu Z=%lu\r\n", phase ? "RETURN" : "SEEK",
             (unsigned long)(T / 1000U), (unsigned long)cruise[0], (unsigned long)cruise[1],
             (unsigned long)cruise[2]);
    return T;
}

/* Report the times measured with TMR0 from each common start. */
static void sync_report(ax_t *const ax[3], int phase)
{
    const char *const what = phase ? "RETURN" : "SEEK";
    uint32_t ms[3], first = UINT32_MAX, last = 0;
    for (int i = 0; i < 3; i++) {
        const ax_t *a = ax[i];
        const uint64_t us = (phase ? a->done_us : a->hit_us) - a->t0;
        ms[i] = (uint32_t)(us / 1000U);
        if (ms[i] < first) first = ms[i];
        if (ms[i] > last) last = ms[i];
        send_fmt("%s %s: PULSES=%lu TIME_MS=%lu AVG=%lu STEPS/SEC\r\n", a->name, what,
                 (unsigned long)a->n, (unsigned long)ms[i],
                 (unsigned long)(ms[i] ? (uint64_t)a->n * 1000U / ms[i] : 0));
    }
    send_fmt("%s TIME: X=%lu MS; Y=%lu MS; Z=%lu MS; ARRIVAL DIFFERENCE=%lu MS\r\n", what,
             (unsigned long)ms[0], (unsigned long)ms[1], (unsigned long)ms[2],
             (unsigned long)(last - first));
}

static home_result_t dual_sequence(ax_t *x, ax_t *y, ax_t *z, int calibrating)
{
    ax_t *const ax[3] = { x, y, z };
    home_result_t r;

    home_state = HS_PRECHECK;
    if (!limit_gpio_ok || !y_limit_gpio_ok || !z_limit_gpio_ok || !timer_hw_ok ||
        home_seek_us < HOME_SEEK_MIN_LOW_US || home_seek_us > MAX_LOW_US ||
        home_emergency == 0 || home_emergency > HOME_TRAVEL_ABS_MAX ||
        y_return_us < 60UL || y_return_us > MAX_LOW_US ||
        (!calibrating && (!home_offset_ok || !y_home_offset_ok || !home_offset || !y_home_offset || !z_last_dist)))
        return HOME_E_CONFIG;
    r = all_window(ax, 0, HOME_REST_SAMPLES, HOME_E_ACTIVE_AT_START);
    if (r != HOME_OK) return r;

    y->accel = Y_SEEK_ACCEL;
    const uint32_t travel[3] = {
        home_offset_ok && home_offset ? home_offset : X_NOMINAL_PULSES,
        y_home_offset_ok && y_home_offset ? y_home_offset : Y_NOMINAL_PULSES,
        z_last_dist ? z_last_dist : Z_NOMINAL_PULSES
    };
    uint32_t cruise[3] = { x->seek_us, y->seek_us, z->seek_us };
    const uint64_t T = plan_sync(ax, 0, travel, cruise);
    if (stop_requested) return HOME_E_STOPPED;
    uint64_t budget = 1000ULL * home_timeout_ms;
    if (budget < 2 * T) budget = 2 * T;

    home_state = HS_SEEK;
    send_text("X/Y/Z: SEEK CCW TOGETHER\r\n");
    for (int i = 0; i < 3; i++) {
        ax_until(ax[i], 1, ax[i]->home_cw, ax[i]->emergency, cruise[i], HOME_E_TRAVEL);
        ax[i]->budget = budget;
    }
    /* One common time origin for the measured arrival times. */
    for (int i = 1; i < 3; i++) { ax[i]->t0 = x->t0; ax[i]->due = x->due; }
    r = ax_run3(x, y, z, "LIMIT DETECTED");
    for (int i = 0; i < 3; i++) ax[i]->seek = ax[i]->dist = ax[i]->n;
    if (r != HOME_OK) return r;
    send_text("ALL LIMITS DETECTED\r\n");
    sync_report(ax, 0);

    /* The single contact is the reference: seek count = start-to-switch. */
    x_pos = 0;
    x_ref_valid = 1;
    y_ref_valid = 1;
    for (int i = 0; i < 3; i++)
        if (ax[i]->dist == 0 || ax[i]->dist > ax[i]->travel_max) return HOME_E_CONFIG;
    if (calibrating) {
        send_fmt("X CALIBRATED DISTANCE: %lu PULSES\r\n", (unsigned long)x->dist);
        send_fmt("Y CALIBRATED START-TO-SWITCH DISTANCE: %lu PULSES\r\n", (unsigned long)y->dist);
    } else {
        /* A large difference from the calibration means lost steps or a moved axis. */
        send_fmt("X DISTANCE %lu CALIBRATED %lu\r\n", (unsigned long)x->dist,
                 (unsigned long)home_offset);
        send_fmt("Y DISTANCE %lu CALIBRATED %lu\r\n", (unsigned long)y->dist,
                 (unsigned long)y_home_offset);
        send_fmt("Z DISTANCE %lu CALIBRATED %lu\r\n", (unsigned long)z->dist,
                 (unsigned long)z_last_dist);
    }
    send_fmt("Z CALIBRATED DISTANCE: %lu PULSES\r\n", (unsigned long)z->dist);

    const uint32_t back[3] = {
        calibrating ? x->dist : home_offset,
        calibrating ? y->dist : y_home_offset,
        calibrating ? z->dist : z_last_dist
    };
    cruise[0] = x->return_us;
    cruise[1] = y->return_us;
    cruise[2] = z->return_us;
    (void)plan_sync(ax, 1, back, cruise);
    if (!home_wait_ms(HOME_SETTLE_MS)) return HOME_E_STOPPED;

    home_state = HS_RETURN;
    send_text("X/Y/Z: RETURNING TO CENTER TOGETHER\r\n");
    /* armed = 0: each switch is still pressed and must release early on. */
    for (int i = 0; i < 3; i++) ax_fixed(ax[i], back[i], cruise[i], 0, HOME_E_RETURN_HIT);
    for (int i = 0; i < 3; i++) if (ax[i]->release_max > back[i]) ax[i]->release_max = back[i];
    for (int i = 1; i < 3; i++) { ax[i]->t0 = x->t0; ax[i]->due = x->due; }
    r = ax_run3(x, y, z, "RETURN COMPLETE");
    if (r != HOME_OK) return r;
    sync_report(ax, 1);
    if (!home_wait_ms(HOME_SETTLE_MS)) return HOME_E_STOPPED;
    r = all_window(ax, 0, HOME_CONFIRM_SAMPLES, HOME_E_RETURN_HIT);
    if (r == HOME_OK && calibrating) z_last_dist = z->dist;
    return r;
}

/* calibrating: take measured XYZ start-to-switch distances as new offsets.
 * Otherwise return all axes by their saved offsets. 1 = all at the start. */
static int home_dual(int calibrating)
{
    ax_t x = {
        .name = "X", .out = MXC_GPIO0, .step = X_STEP, .dir = X_DIR,
        .sw = X_LIMIT_PORT, .sw_pin = X_LIMIT_PIN, .sw_level = X_LIMIT_ACTIVE_LEVEL,
        .home_cw = X_HOME_CW, .seek_us = home_seek_us,
        .return_us = home_return_us, .emergency = home_emergency,
        .release_max = HOME_RELEASE_MAX_PULSES, .travel_max = HOME_TRAVEL_ABS_MAX
    };
    ax_t y = {
        .name = "Y", .out = MXC_GPIO2, .step = Y_STEP, .dir = Y_DIR,
        .sw = Y_LIMIT_PORT, .sw_pin = Y_LIMIT_PIN, .sw_level = Y_LIMIT_ACTIVE_LEVEL,
        .home_cw = Y_HOME_CW, .seek_us = y_seek_us,
        .return_us = y_return_us, .emergency = Y_HOME_EMERGENCY_PULSES,
        .release_max = Y_HOME_RELEASE_MAX_PULSES, .travel_max = Y_HOME_TRAVEL_ABS_MAX
    };
    ax_t z = {
        .name = "Z", .out = MXC_GPIO2, .step = Z_STEP, .dir = Z_DIR,
        .sw = Z_LIMIT_PORT, .sw_pin = Z_LIMIT_PIN, .sw_level = Z_LIMIT_ACTIVE_LEVEL,
        .home_cw = Z_HOME_CW, .seek_us = z_seek_us,
        .return_us = z_return_us, .emergency = Z_HOME_EMERGENCY_PULSES,
        .release_max = Z_HOME_RELEASE_MAX_PULSES, .travel_max = Z_HOME_EMERGENCY_PULSES
    };

    if (home_busy) return 0;
    home_busy = 1;
    x_ref_valid = 0;
    y_ref_valid = 0;
    send_text(calibrating ? "XYZ CALIBRATION STARTED\r\n" : "XYZ HOMING STARTED\r\n");
    const home_result_t r = dual_sequence(&x, &y, &z, calibrating);
    home_n_seek = x.seek;
    home_glitches = x.glitches;
    home_last = r;
    home_state = (r == HOME_OK) ? HS_DONE : HS_FAULT;
    home_busy = 0;

    if (r != HOME_OK) {
        at_center = 0;
        x_ref_valid = 0;
        y_ref_valid = 0;
        if (calibrating) {
            home_offset_ok = 0;
            y_home_offset_ok = 0;
            z_last_dist = 0;
        }
        home_report(r);
        return 0;
    }
    if (calibrating) {
        home_offset = x.dist;
        y_home_offset = y.dist;
        z_last_dist = z.dist;
        home_offset_ok = y_home_offset_ok = 1;
    }
    at_center = 1; /* all back at the start by pulse count (open loop) */
    send_text("XYZ HOMING SUCCESS\r\nALL THREE AXES AT DOSA START POSITION\r\n");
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
    if (center_commanded || !home_offset_ok || !y_home_offset_ok || !z_last_dist) {
        if (cal_load(&home_offset, &y_home_offset, &z_last_dist) == CAL_VALID)
            home_offset_ok = y_home_offset_ok = 1;
    }
    if (!home_offset_ok || !y_home_offset_ok || !z_last_dist) {
        send_text("ERR XYZ OFFSETS REQUIRED; SEND CENTER THEN PY\r\n");
        return;
    }
    if (home_both_axes()) {
        center_commanded = 0;
        send_text("HOME OK; X, Y AND Z AT ORIGINAL START\r\n");
    } else {
        send_text("ERR XYZ HOMING FAILED; CHECK SWITCHES AND RETRY HOME\r\n");
    }
}

/* PY replaces saved offsets only after CENTER and a successful XYZ measurement. */
static void cmd_py(void)
{
    if (!at_center || !center_commanded) {
        send_text("ERR POSITION ALL THREE AXES AT THE DESIRED START POSE, THEN SEND CENTER BEFORE PY\r\n");
        return;
    }
    stop_requested = 0;
    startup_home_ready = 0;
    y_startup_ready = 0;
    cal_active = 0;
    home_offset_ok = 0;
    y_home_offset_ok = 0;
    z_last_dist = 0;
    x_ref_valid = 0;
    y_ref_valid = 0;
    if (!home_dual(1)) {
        send_text("XYZ CALIBRATION FAILED; DOSA DISABLED; CHECK POSITION BEFORE RETRY\r\n");
        return;
    }
    if (cal_save(home_offset, y_home_offset, z_last_dist)) {
        center_commanded = 0;
        send_text("XYZ CALIBRATION SUCCESS; ALL THREE OFFSETS PERSISTED\r\n");
        send_text("ALL THREE AXES RETURNED TO SAVED CENTER POSITION\r\n");
    } else {
        home_offset_ok = y_home_offset_ok = 0;
        z_last_dist = 0;
        x_ref_valid = y_ref_valid = 0;
        send_text("ERR NEW CENTER NOT SAVED; DOSA DISABLED; USE HOME TO RETRY THE SAVED CENTER\r\n");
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
    send_fmt("HOME CFG SEEK_US=%lu EMERG=%lu OFFSET=%lu OFFSET_OK=%s TIMEOUT_MS=%lu\r\n",
             (unsigned long)home_seek_us, (unsigned long)home_emergency,
             (unsigned long)home_offset, home_offset_ok ? "YES" : "NO",
             (unsigned long)home_timeout_ms);
    send_fmt("HOME LAST SEEK=%lu GLITCH=%lu TIMER=%s\r\n", (unsigned long)home_n_seek,
             (unsigned long)home_glitches, timer_hw_ok ? "TMR0" : "NOMINAL");
    uint32_t saved_x = 0, saved_y = 0, saved_z = 0;
    const cal_state_t c = cal_load(&saved_x, &saved_y, &saved_z);
    send_fmt("FLASH=%s X_OFFSET=%lu Y_OFFSET=%lu Z_OFFSET=%lu ADDR=0x%08lX AUTO_HOME=%s\r\n",
             cal_state_text[c], (unsigned long)saved_x, (unsigned long)saved_y,
             (unsigned long)saved_z, (unsigned long)CAL_FLASH_ADDR, AUTO_HOME_ON_BOOT ? "ON" : "OFF");
    send_fmt("Y SWITCH=%s PIN=%s GPIO=%s HOME_DIR=CCW Y_OFFSET_OK=%s\r\n",
             y_limit_active() ? "ACTIVE" : "RELEASED", Y_LIMIT_PIN_NAME,
             y_limit_gpio_ok ? "OK" : "FAILED", y_home_offset_ok ? "YES" : "NO");
    send_fmt("Y FAST_SEEK_US=%lu (%lu STEPS/SEC) Y_RETURN_US=%lu (%lu STEPS/SEC)\r\n",
             (unsigned long)y_seek_us,
             (unsigned long)(1000000UL / (HIGH_US + y_seek_us)),
             (unsigned long)y_return_us,
             (unsigned long)(1000000UL / (HIGH_US + y_return_us)));
    send_fmt("Z SWITCH=%s PIN=%s GPIO=%s SEEK_US=%lu RETURN_US=%lu LAST_DIST=%lu\r\n",
             z_limit_active() ? "ACTIVE" : "RELEASED", Z_LIMIT_PIN_NAME,
             z_limit_gpio_ok ? "OK" : "FAILED", (unsigned long)z_seek_us,
             (unsigned long)z_return_us, (unsigned long)z_last_dist);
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

/* HJOG CW|CCW <pulses> and HSET (see the header). */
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
        } else if (!strcmp(word, "YRETURN") && v >= 60UL && v <= MAX_LOW_US) {
            y_return_us = v;
        } else if (!strcmp(word, "ZSEEK") && v >= Z_SEEK_MIN_LOW_US && v <= MAX_LOW_US) {
            z_seek_us = v;
        } else if (!strcmp(word, "ZRETURN") && v >= Z_SEEK_MIN_LOW_US && v <= MAX_LOW_US) {
            z_return_us = v;
        } else if (!strcmp(word, "TIMEOUT") && v >= 5000 && v <= 120000) {
            home_timeout_ms = v;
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
#if X_HOMING_ENABLED
        if (y_toward_switch && y_limit_gpio_ok && y_limit_active()) {
            if (++y_guard_samples >= HOME_GUARD_SAMPLES) {
                y_ref_valid = 0;
                send_text("ERR Y LIMIT SWITCH ACTIVE DURING NORMAL MOTION; STOPPING\r\n");
                request_stop();
                break;
            }
        } else {
            y_guard_samples = 0;
        }
#endif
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
        if (nx && x_cw == X_HOME_CW) { /* moving toward the X limit switch */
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

/* The point must be inside the arm's reach for effective link length l2, with
 * DOSA_REACH_MARGIN_MM to spare at both ends. */
static int reach_ok(float x, float y, float l2)
{
    const float d2 = x*x + y*y;
    const float lo = fabsf(L1_MM - l2) + DOSA_REACH_MARGIN_MM;
    const float hi = L1_MM + l2 - DOSA_REACH_MARGIN_MM;
    return d2 >= lo*lo && d2 <= hi*hi;
}

/* The outward spiral and full closing circle use the original path and timing,
 * scaled to `radius`, around (cx, cy). execute = 0 only validates the path. */
static int walk_spiral(int execute, float cx, float cy, float radius,
                       joint_steps_t *end_pose, joint_steps_t *lo)
{
    float previous, elbow;
    if (!reach_ok(cx, cy, L2_MM) || !solve_ik(cx, cy, L2_MM, &previous, &elbow)) return -1;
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
            float rad = phase ? radius : radius*powf(progress, SPIRAL_PITCH);
            float angle = phase ? spiral_end + theta : theta;
            float x = cx + rad*cosf(angle);
            float y = cy + rad*sinf(angle);
            float shoulder;
            if (!reach_ok(x, y, L2_MM) || !solve_ik(x, y, L2_MM, &shoulder, &elbow)) return -1;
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
            if (lo) {
                if (x_steps < lo->x) lo->x = x_steps;
                if (z_steps < lo->z) lo->z = z_steps;
            }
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

static int run_motion(int with_batter, const dosa_pos_t *d, float radius)
{
    if (with_batter) {
        send_text("MOVING NOZZLE TO CENTER\r\n");
        if (!move_between(d->center, d->nozzle, TRANSFER_MS)) return 0;
        int result = dispense_batter();
        if (result != 1) return result;
        send_text("MOVING SPREADER TO CENTER\r\n");
        if (!move_between(d->nozzle, d->center, TRANSFER_MS)) return 0;
        send_text("MOVING Y CW\r\n");
        if (!move_axes(Y_AXIS_MASK, 1, SPREADER_Y_PULSES, Y_CRUISE_LOW_US)) return 0;
        if (!wait_or_stop(PRE_SPREAD_WAIT_MS)) return 0;
    }

    send_text("SPIRAL SPREADING\r\n");
    joint_steps_t end_pose;
    int result = walk_spiral(1, d->x, d->y, radius, &end_pose, NULL);
    if (result != 1) return result;
    if (with_batter) {
        send_text("MOVING Y CCW\r\n");
        if (!move_axes(Y_AXIS_MASK, 0, SPREADER_Y_PULSES, Y_CRUISE_LOW_US)) return 0;
    }
    send_text("RETURNING TO START\r\n");
    return move_between(end_pose, d->center, RETURN_MS);
}

/* Joint-space poses for one dosa centred at d->x, d->y. 1 = ok, 0 = centre or
 * spiral unreachable, -1 = nozzle pose unreachable. */
static int make_dosa(dosa_pos_t *d, float radius, int with_nozzle)
{
    float shoulder, elbow;
    if (!reach_ok(d->x, d->y, L2_MM) || !solve_ik(d->x, d->y, L2_MM, &shoulder, &elbow))
        return 0;
    d->center = (joint_steps_t){ to_steps(shoulder, X_PULSES_PER_REV),
                                 to_steps(elbow, Z_PULSES_PER_REV) };
    d->lo = d->center;
    if (walk_spiral(0, d->x, d->y, radius, NULL, &d->lo) != 1) return 0;
    d->nozzle = (joint_steps_t){ 0, 0 };
    if (with_nozzle) {
        const float nozzle_l2 = hypotf(L2_MM, NOZZLE_LATERAL_MM);
        const float nozzle_angle = atan2f(NOZZLE_LATERAL_MM, L2_MM);
        if (!reach_ok(d->x, d->y, nozzle_l2) ||
            !solve_ik(d->x, d->y, nozzle_l2, &shoulder, &elbow)) return -1;
        /* IK gives the angle to the nozzle. Recover the physical elbow angle. */
        elbow -= nozzle_angle;
        d->nozzle = (joint_steps_t){ to_steps(shoulder, X_PULSES_PER_REV),
                                     to_steps(elbow, Z_PULSES_PER_REV) };
        if (d->nozzle.x < d->lo.x) d->lo.x = d->nozzle.x;
        if (d->nozzle.z < d->lo.z) d->lo.z = d->nozzle.z;
    }
    return 1;
}

/* Centres of `count` dosas of the given radius. Consecutive centres are 2R + gap
 * apart: dosa 2 on heading A from dosa 1, dosa 3 on heading B from dosa 2. */
static void dosa_layout(dosa_pos_t *d, int count, float radius, int large)
{
    const float pitch = 2.0f*radius + DOSA_EDGE_GAP_MM;
    const float ac = large ? DOSA_LARGE_A_COS : DOSA_SMALL_A_COS;
    const float as = large ? DOSA_LARGE_A_SIN : DOSA_SMALL_A_SIN;
    const float bc = large ? DOSA_LARGE_B_COS : DOSA_SMALL_B_COS;
    const float bs = large ? DOSA_LARGE_B_SIN : DOSA_SMALL_B_SIN;
    d[0].x = CENTER_X_MM;
    d[0].y = CENTER_Y_MM;
    if (count > 1) {
        d[1].x = d[0].x + pitch*ac;
        d[1].y = d[0].y + pitch*as;
    }
    if (count > 2) {
        d[2].x = d[1].x + pitch*bc;
        d[2].y = d[1].y + pitch*bs;
    }
}

/* Duration of one hop between neighbouring dosa centres. */
static uint32_t dosa_hop_ms(float pitch)
{
    if (pitch <= DOSA_REF_PITCH_MM) return TRANSFER_MS;
    /* A whole number of slices, or move_between would stop short of its target. */
    return TRANSITION_SLICE_MS * (uint32_t)(TRANSFER_MS*pitch/DOSA_REF_PITCH_MM /
                                            TRANSITION_SLICE_MS + 0.5f);
}

/* Whole millimetres and tenths, without float printf; v is rounded to 0.1 mm. */
#define MM10(v)   ((long)lroundf((v)*10.0f))
#define MM_I(t)   ((t) < 0 ? '-' : ' '), (labs(t)/10), (labs(t)%10)
#define MM_FMT    "%c%ld.%ld"

/* with_batter = 0: SPIRAL, one 48 mm spread at the start. Otherwise `count`
 * dosas of the given size. Everything is validated before any motion. */
static void run_cycle(int with_batter, int homed, int count, int large)
{
    if (!home_cycle_precheck(with_batter)) return;

    if (!at_center) {
        send_text("ERR POSITION UNKNOWN; SEND HOME TO RESTORE SAVED CENTER\r\n");
        return;
    }

    const float radius = !with_batter ? OUTER_RADIUS_MM
                       : large ? DOSA_LARGE_RADIUS_MM : DOSA_SMALL_RADIUS_MM;
    const uint32_t hop_ms = dosa_hop_ms(2.0f*radius + DOSA_EDGE_GAP_MM);
    dosa_pos_t d[DOSA_MAX_COUNT];
    dosa_layout(d, count, radius, large);
    for (int k = 0; k < count; k++) {
        const int ok = make_dosa(&d[k], radius, with_batter);
        if (ok != 1) {
            if (k == 0) {
                send_text(ok < 0 ? "ERR NOZZLE POSE; NO MOTION\r\n"
                                 : "ERR SPIRAL PATH; NO MOTION\r\n");
            } else {
                send_fmt("ERR DOSA %d OUTSIDE WORKSPACE; NO MOTION\r\n", k + 1);
                send_fmt("CHECK DOSA %d CENTER X=" MM_FMT " Y=" MM_FMT " MM\r\n", k + 1,
                         MM_I(MM10(d[k].x)), MM_I(MM10(d[k].y)));
            }
            return;
        }
    }

#if X_HOMING_ENABLED
    /* The calibrated offsets are the pulses from the start pose to the X and Z
     * limit switches. No dosa path may come within the margin of either. */
    for (int k = 0; k < count; k++) {
        const long x_travel = (long)d[0].center.x - d[k].lo.x;
        const long z_travel = (long)d[0].center.z - d[k].lo.z;
        if (x_travel > (long)home_offset - DOSA_SWITCH_MARGIN_PULSES ||
            z_travel > (long)z_last_dist - DOSA_SWITCH_MARGIN_PULSES) {
            send_fmt("ERR DOSA %d PATH REACHES X OR Z LIMIT SWITCH; NO MOTION\r\n", k + 1);
            send_fmt("NEEDS X=%ld OF %lu, Z=%ld OF %lu PULSES TOWARD SWITCH\r\n", x_travel,
                     (unsigned long)home_offset, z_travel, (unsigned long)z_last_dist);
            return;
        }
    }
#endif

    stop_requested = 0;
    if (with_batter) {
        send_fmt("DOSA PLAN: COUNT=%d SIZE=%s DIAMETER=%d MM; EDGE GAP=%d MM; PITCH=%d MM\r\n",
                 count, large ? "LARGE" : "SMALL", (int)(2.0f*radius),
                 (int)DOSA_EDGE_GAP_MM, (int)(2.0f*radius + DOSA_EDGE_GAP_MM));
        for (int k = 0; k < count; k++)
            send_fmt("DOSA %d CENTER X=" MM_FMT " Y=" MM_FMT " MM\r\n", k + 1,
                     MM_I(MM10(d[k].x)), MM_I(MM10(d[k].y)));
    }
    send_text("ASSUME SPREADER AT (161.22,161.22) MM; START IN 3 S\r\n");
    if (!wait_or_stop(START_WAIT_MS)) {
        send_text("STOPPED\r\n");
        return;
    }
    if (!homed && !home_before_cycle(with_batter)) return;
    limit_guard_reset();
    at_center = 0;

    for (int k = 0; k < count; k++) {
        if (with_batter) send_fmt("DOSA %d/%d\r\n", k + 1, count);
        if (k > 0) {
            send_fmt("MOVING TO DOSA %d\r\n", k + 1);
            if (!move_between(d[k - 1].center, d[k].center, hop_ms)) {
                guard_report();
                send_text("STOPPED\r\n");
                return;
            }
        }
        const int result = run_motion(with_batter, &d[k], radius);
        if (result != 1) {
            if (result == 0) { guard_report(); send_text("STOPPED\r\n"); }
            else send_text("ERR CYCLE STOPPED\r\n");
            return;
        }
    }
    /* Retrace the transfers back to the calibrated start. */
    for (int k = count - 1; k > 0; k--) {
        if (k == count - 1) send_text("RETURNING TO START\r\n");
        if (!move_between(d[k].center, d[k - 1].center, k == 1 ? RETURN_MS : hop_ms)) {
            guard_report();
            send_text("STOPPED\r\n");
            return;
        }
    }
    at_center = 1;
    home_after_cycle();
    send_text(with_batter ? "DOSA DONE; AT START\r\n" : "SPIRAL DONE; AT START\r\n");
}

static void cmd_pz(void)
{
    if (!home_offset_ok || !y_home_offset_ok || !at_center) {
        send_text("ERR RUN PY FIRST; X/Y MUST BE CALIBRATED AND AT CENTER BEFORE Z CAL\r\n");
        return;
    }
    (void)z_calibrate_from_center();
}

/* "SMALL", "LARGE", "DOSA" (= LARGE), or "<1-3> SMALL|LARGE", already upper
 * case and trimmed. Returns 1 and sets count and large for a valid command, -1 for
 * a malformed one that starts like a dosa command, 0 if it is something else. */
static int parse_dosa(const char *cmd, int *count, int *large)
{
    char a[8], b[8], extra;
    const int n = sscanf(cmd, "%7s %7s %c", a, b, &extra);
    const int numeric = a[0] >= '0' && a[0] <= '9';
    if (n < 1) return 0;
    if (!numeric && strcmp(a, "SMALL") && strcmp(a, "LARGE") && strcmp(a, "DOSA")) return 0;
    if (n == 1 && !numeric) {
        *count = 1;
        *large = strcmp(a, "SMALL") != 0;
        return 1;
    }
    if (n == 2 && numeric && a[1] == '\0' && a[0] >= '1' && a[0] <= '0' + DOSA_MAX_COUNT &&
        (!strcmp(b, "SMALL") || !strcmp(b, "LARGE"))) {
        *count = a[0] - '0';
        *large = !strcmp(b, "LARGE");
        return 1;
    }
    return -1;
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
    int count, large;
    const int dosa_cmd = parse_dosa(cmd, &count, &large);
    if (dosa_cmd) {
        if (dosa_cmd < 0) {
            send_text("ERR USE SMALL, LARGE, DOSA, 1-3 SMALL OR 1-3 LARGE\r\n");
            return;
        }
        const int already_homed = startup_home_ready && y_startup_ready;
        startup_home_ready = 0;
        y_startup_ready = 0;
        run_cycle(1, already_homed, count, large);
        return;
    }
    if (!strcmp(cmd, "SPIRAL")) {
        const int already_homed = startup_home_ready && y_startup_ready;
        startup_home_ready = 0;
        y_startup_ready = 0;
        run_cycle(0, already_homed, 1, 0);
        return;
    }
    if (!strcmp(cmd, "CENTER")) {
        startup_home_ready = 0;
        y_startup_ready = 0;
        at_center = 1;
#if X_HOMING_ENABLED
        center_commanded = 1;
        x_ref_valid = 0;
        y_ref_valid = 0;
        cal_active = 0;
#endif
        send_text("MANUAL XYZ CENTER CONFIRMED; SAVED OFFSETS KEPT UNTIL PY SAVES NEW ONES\r\n");
        return;
    }

#if X_HOMING_ENABLED
    if (!strcmp(cmd, "PY")) { cmd_py(); return; }
    if (!strcmp(cmd, "PZ")) { cmd_pz(); return; }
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
        if (mask & Y_AXIS_MASK) y_startup_ready = 0;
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
    /* SMALL, LARGE, DOSA and "<n> SMALL|LARGE" start a cycle, so they wait for
     * Enter: a half-typed or mistyped line can never run. */
    if (!strcmp(s, "PING") || !strcmp(s, "STATUS") || !strcmp(s, "SPIRAL") ||
        !strcmp(s, "STOP") || !strcmp(s, "CENTER"))
        return 1;
#if X_HOMING_ENABLED
    if (!strcmp(s, "PY") || !strcmp(s, "PZ") || !strcmp(s, "HOME") || !strcmp(s, "HSTAT") ||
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
/* Optional startup homing. AUTO_HOME_ON_BOOT defaults to 0, so reset/flash
 * leaves all motors idle. DOSA/SPIRAL perform homing on explicit command. */
static void boot_autohome(void)
{
    uint32_t saved_x = 0, saved_y = 0, saved_z = 0;
    const cal_state_t c = cal_load(&saved_x, &saved_y, &saved_z);
    send_fmt("XYZ CALIBRATION STORAGE: %s\r\n", cal_state_text[c]);
    if (c != CAL_VALID) {
        send_text("POSITION XYZ MANUALLY, SEND CENTER, THEN PY TO SAVE ALL OFFSETS\r\n");
        return;
    }
    home_offset = saved_x;
    y_home_offset = saved_y;
    z_last_dist = saved_z;
    home_offset_ok = y_home_offset_ok = 1;
    send_fmt("SAVED OFFSETS: X=%lu Y=%lu Z=%lu\r\n",
             (unsigned long)saved_x, (unsigned long)saved_y, (unsigned long)saved_z);
    if (!AUTO_HOME_ON_BOOT) {
        send_text("AUTOMATIC HOMING DISABLED; DOSA/SPIRAL WILL HOME USING SAVED OFFSETS\r\n");
        return;
    }
    if (!limit_gpio_ok || !y_limit_gpio_ok || !z_limit_gpio_ok) {
        send_text("AUTOMATIC HOMING NOT STARTED: CHECK X P2.7, Y P0.7 AND Z P2.8 GPIO\r\n");
        return;
    }
    stop_requested = 0;
    send_text("AUTOMATIC X, Y AND Z HOMING TOGETHER IN 3 S; SEND STOP TO CANCEL\r\n");
    if (!wait_or_stop(START_WAIT_MS)) {
        send_text("STOPPED; X/Y POSITION NOT REFERENCED; DOSA DISABLED\r\n");
        return;
    }
    if (!home_both_axes()) {
        send_text("STARTUP XYZ HOMING FAILED; DOSA NOT STARTED\r\n");
        return;
    }
    at_center = 1;
    startup_home_ready = 1;
    y_startup_ready = 1;
    send_text("XYZ HOME SUCCESS; ALL AT START POSITIONS\r\n");
    send_text("READY; TYPE DOSA WHEN REQUIRED\r\n");
}
#endif

int main(void)
{
    int relay_ready = relay_init();
    if (motor_init() != 0) while (1) {}
#if X_HOMING_ENABLED
    limit_gpio_ok = limit_init();
    y_limit_gpio_ok = y_limit_init();
    z_limit_gpio_ok = z_limit_init();
    timer_init();
#endif
    if (MXC_UART_Init(MXC_UART2, UART_BAUD, MXC_UART_APB_CLK) < 0)
        while (1) {}
    MXC_UART_ClearRXFIFO(MXC_UART2);
    if (!relay_ready) {
        send_text("ERR RELAY GPIO INIT\r\n");
        while (1) {}
    }
    send_text("MAX32690 READY; MOTORS IDLE; SEND DOSA TO HOME AND RUN\r\n");
#if X_HOMING_ENABLED
    send_fmt("X LIMIT=%s GPIO=%s; Y LIMIT=%s GPIO=%s; Z LIMIT=%s GPIO=%s (CCW HOME)\r\n",
             X_LIMIT_PIN_NAME, limit_gpio_ok ? "OK" : "FAILED",
             Y_LIMIT_PIN_NAME, y_limit_gpio_ok ? "OK" : "FAILED",
             Z_LIMIT_PIN_NAME, z_limit_gpio_ok ? "OK" : "FAILED");
    if (!limit_gpio_ok || !y_limit_gpio_ok || !z_limit_gpio_ok)
        send_text("ERR XYZ LIMIT GPIO INIT; DOSA DISABLED\r\n");
    if (!z_limit_gpio_ok)
        send_text("WARN Z CALIBRATION UNAVAILABLE: CHECK P2.8\r\n");
#endif
#if X_HOMING_ENABLED
    boot_autohome();
#endif
    while (1) poll_uart(0);
}
