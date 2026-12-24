/* MAX32690 EvKit_V1: three TMC2209 step/dir axes over UART2.
 * DOSA [1|2|3] [SMALL|MEDIUM|LARGE]: dispense by area, spread, and return.
 * SPIRAL [SMALL|MEDIUM|LARGE]: spread without dispensing. Both require CR/LF.
 * CENTER: teach and save XYZ offsets; previously acknowledge that the spreader is at the starting pose.
 * MOVE X|Y|Z|ALL CW|CCW <pulses> <low_us>, STOP, PING, STATUS.
 * Single-word commands work without a line ending.
 *
 * X/Y-axis limit-switch homing (X_HOMING_ENABLED):
 * PY       restore saved XYZ center (alias for HOME; never teaches).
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
/* V6 uses the existing TMR0 homing clock for normal motion too. */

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

/* Recipe geometry; retain the original staggered direction (20 degrees from -Y). */
#define DOSA_CLEAR_GAP_MM 10.0f
#define DOSA_MAX_COUNT 3
#define DOSA_DIR_X (53.4246575f / 156.0f)
#define DOSA_DIR_Y (-146.5667287f / 156.0f)
typedef struct { const char *name; float diameter_mm; } dosa_config_t;
static const dosa_config_t recipes[] = {
    { "SMALL", 75.0f }, { "MEDIUM", 90.0f }, { "LARGE", 100.0f }
};
#define DEFAULT_RECIPE (&recipes[2])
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

#define REFERENCE_DISPENSE_MS 5000U
#define REFERENCE_DIAMETER_MM 96.0f
#define SPREADER_Y_PULSES     7000U
#define Y_CRUISE_LOW_US       350UL /* incremental speed trial; verify on hardware */
#define PRE_SPREAD_WAIT_MS    400U /* trial settling time */
#define START_WAIT_MS         3000U
#define WAIT_SLICE_MS         10U
#define TRANSFER_MS           600U /* inter-dosa transfers unchanged */
#define NOZZLE_TRANSFER_MS    350U /* incremental speed trial; verify on hardware */
#define RETURN_MS             2000U
#define TRANSITION_SLICE_MS   10U

/* ---- X-axis limit-switch homing: configuration --------------------------
 * X_HOMING_ENABLED 0 builds the previous behaviour (no limit input, no homing).
 * Items tagged [CALIBRATE] are placeholders until measured on the machine.
 */
#ifndef X_HOMING_ENABLED
#define X_HOMING_ENABLED 1
#endif
#if X_HOMING_ENABLED != 1
#error "V6 requires XYZ homing and TMR0"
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
#define Y_FAST_SEEK_LOW_US     185UL /* incremental speed trial; verify on hardware */
#endif
#define Y_FAST_SEEK_MIN_LOW_US 185UL /* incremental speed trial; verify on hardware */
#define Y_SEEK_ACCEL           4000.0f /* incremental speed trial; verify on hardware */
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
/* Conservative Z calibration timing. Larger LOW_US means a slower STEP rate.
 * Start slowly to reduce missed steps/stalling under the Z-axis load. */
#define Z_CAL_SEEK_LOW_US   1500UL
#define Z_CAL_RETURN_LOW_US 252UL /* existing Z return speed; intentionally unchanged */
/* PY's three-axis SEEK-only timing, estimated from the user's measured pulse
 * counts and arrival times. These values aim for roughly 10 s to each switch.
 * X/Y/Z are launched by the same ax_run3 scheduler. Backoff/latch/return speeds
 * below remain the existing values. Verify Z at reduced mechanical load first. */
#define XYZ_X_SEEK_LOW_US   825UL /* incremental speed trial; verify on hardware */
#define XYZ_Z_SEEK_LOW_US    330UL /* incremental speed trial; verify on hardware */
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
#define CYCLE_NEEDS_HOMING(wb) (X_HOMING_ENABLED)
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
/* Optional first-dosa nozzle Z direction override. Dosa 1 now uses the
 * normal direction (left for this machine); dosas 2 and 3 remain unchanged. */
static int first_dosa_nozzle_z_reverse = 0;
static int at_center = 0; /* Unknown after reset, even with saved offsets. */
static int position_valid = 0; /* RAM only: open-loop position confidence. */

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
    position_valid = 0;
    at_center = 0;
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
#define CAL_VERSION    4UL /* single-touch reference; reteach CENTER */
#define Z_HOME_TRAVEL_MAX 100000UL
static uint32_t z_home_offset;
static int z_home_offset_ok;
#ifndef AUTO_HOME_ON_BOOT
#define AUTO_HOME_ON_BOOT 0
#endif

typedef struct {
    uint32_t magic, version, x_offset, y_offset, z_offset, crc;
    uint32_t reserved[2]; /* 32-byte aligned record; reserved words are zero. */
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

static cal_state_t cal_load(uint32_t *x_offset, uint32_t *y_offset, uint32_t *z_offset)
{
    cal_record_t r;
    MXC_FLC_Read(CAL_FLASH_ADDR, &r, sizeof(r));
    if (r.magic != CAL_MAGIC) return CAL_NOT_FOUND;
    if (r.version != CAL_VERSION) return CAL_BAD_VERSION;
    if (r.crc != crc32(&r, offsetof(cal_record_t, crc))) return CAL_BAD_CRC;
    if (r.x_offset == 0 || r.x_offset > HOME_TRAVEL_ABS_MAX ||
        r.y_offset == 0 || r.y_offset > Y_HOME_TRAVEL_ABS_MAX ||
        !r.z_offset || r.z_offset > Z_HOME_TRAVEL_MAX) return CAL_BAD_VALUE;
    *x_offset = r.x_offset;
    *y_offset = r.y_offset;
    *z_offset = r.z_offset;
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

static int cal_save(uint32_t x_offset, uint32_t y_offset, uint32_t z_offset)
{
    uint32_t sx = 0, sy = 0, sz = 0;
    if (cal_load(&sx, &sy, &sz) == CAL_VALID && sx == x_offset && sy == y_offset && sz == z_offset) {
        send_text("BOTH AXIS CALIBRATIONS ALREADY SAVED; NO FLASH WRITE\r\n");
        return 1;
    }
    cal_record_t r = { CAL_MAGIC, CAL_VERSION, x_offset, y_offset, z_offset, 0, {0, 0} };
    r.crc = crc32(&r, offsetof(cal_record_t, crc));
    sx = sy = sz = 0;
    if (cal_flash(&r) && cal_load(&sx, &sy, &sz) == CAL_VALID &&
        sx == x_offset && sy == y_offset && sz == z_offset)
        send_text("XYZ CALIBRATIONS SAVED TO FLASH AND VERIFIED\r\n");
    else {
        send_text("ERR FLASH SAVE/VERIFY FAILED; CALIBRATIONS REMAIN RAM ONLY\r\n");
        return 0;
    }
    return 1;
}

static void cmd_calclear(void)
{
    position_valid = at_center = 0;
    uint32_t sx = 0, sy = 0, sz = 0;
    home_offset_ok = 0;
    y_home_offset_ok = 0;
    z_home_offset_ok = 0;
    startup_home_ready = 0;
    y_startup_ready = 0;
    if (cal_flash(NULL) && cal_load(&sx, &sy, &sz) == CAL_NOT_FOUND)
        send_text("SAVED XYZ CALIBRATIONS CLEARED; SEND CENTER\r\n");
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
            send_text("AXIS POSITION UNKNOWN; CHECK MECHANISM; USE HOME TO RESTORE SAVED CENTER\r\n");
    }
}

/* ---- cycle integration -------------------------------------------------- */
static int home_cycle_precheck(int with_batter)
{
    if (!CYCLE_NEEDS_HOMING(with_batter)) return 1;
    if (!limit_gpio_ok || !y_limit_gpio_ok || !z_limit_gpio_ok) {
        send_text("ERR X/Y/Z HOME LIMIT GPIO NOT READY; NO MOTION\r\n");
        return 0;
    }
    if (!home_offset_ok || !y_home_offset_ok || !z_home_offset_ok) {
        send_text("ERR XYZ OFFSETS NOT CALIBRATED; SEND CENTER; NO MOTION\r\n");
        return 0;
    }
    return 1;
}

/* Forward declaration: dual-axis homing is implemented below. */
static int home_both_axes(void);
static int y_limit_active(void);
static int z_limit_active(void);

static int home_before_cycle(int with_batter)
{
    if (!CYCLE_NEEDS_HOMING(with_batter)) return 1;
    if (limit_raw_active() || y_limit_active() || z_limit_active()) {
        position_valid = at_center = 0;
        send_text("ERR LIMIT ACTIVE; CHECK SWITCH AND POSITION BEFORE RETRY\r\n");
        return 0;
    }
    send_text("MANDATORY XYZ HOMING BEFORE CYCLE; RESTORING SAVED CENTER\r\n");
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
    position_valid = x_ref_valid && y_ref_valid && !stop_requested &&
                     !limit_raw_active() && !y_limit_active() && !z_limit_active();
    if (!position_valid) {
        at_center = 0;
        send_text("WARN POSITION NOT VALID; HOME REQUIRED BEFORE NEXT CYCLE\r\n");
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
    const uint32_t low_us = Z_CAL_SEEK_LOW_US;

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

/* Z switch must be stable before seek and after return-to-center. */
static home_result_t z_window(const ax_t *z, int expect, uint32_t samples,
                              home_result_t wrong)
{
    int first = ax_switch(z), same = 1;
    for (uint32_t i = 1; i < samples; i++) {
        if (!home_wait_ms(1)) return HOME_E_STOPPED;
        if (ax_switch(z) != first) same = 0;
    }
    if (same && first == expect) return HOME_OK;
    send_text("Z: SWITCH NOT IN EXPECTED STABLE STATE\r\n");
    return same ? wrong : HOME_E_UNSTABLE;
}

/* Measured with TMR0 from the common start to each first switch detection, plus
 * the Y low time that would have matched X (same acceleration model). */
static void seek_report(const ax_t *x, const ax_t *y, const ax_t *z)
{
    const ax_t *const ax[3] = { x, y, z };
    uint32_t lo = UINT32_MAX, hi = 0;
    for (int i = 0; i < 3; ++i) {
        uint32_t ms = (uint32_t)((ax[i]->hit_us - x->t0) / 1000U);
        if (ms < lo) lo = ms;
        if (ms > hi) hi = ms;
        send_fmt("%s SEEK: PULSES=%lu TIME_MS=%lu LOW_US=%lu\r\n", ax[i]->name,
                 (unsigned long)ax[i]->n, (unsigned long)ms, (unsigned long)ax[i]->cruise);
    }
    send_fmt("XYZ SEEK MAX ARRIVAL DIFFERENCE=%lu MS\r\n", (unsigned long)(hi-lo));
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
        (!calibrating && (!home_offset_ok || !y_home_offset_ok || !z_home_offset_ok || !home_offset || !y_home_offset || !z_home_offset)))
        return HOME_E_CONFIG;
    r = dual_window(x, y, 0, HOME_REST_SAMPLES, HOME_E_ACTIVE_AT_START);
    if (r != HOME_OK) return r;
    r = z_window(z, 0, HOME_REST_SAMPLES, HOME_E_ACTIVE_AT_START);
    if (r != HOME_OK) return r;

    home_state = HS_SEEK;
    if (ax_switch(x) || ax_switch(y) || ax_switch(z)) return HOME_E_ACTIVE_AT_START;
    /* Prepare all three moves first; ax_run3 then services their STEP edges
     * from one shared timer loop, so no axis waits for another to finish. */
    ax_until(x, 1, x->home_cw, x->emergency, XYZ_X_SEEK_LOW_US, HOME_E_TRAVEL);
    y->accel = Y_SEEK_ACCEL;
    ax_until(y, 1, y->home_cw, y->emergency, y_seek_us, HOME_E_TRAVEL);
    ax_until(z, 1, z->home_cw, z->emergency, XYZ_Z_SEEK_LOW_US, HOME_E_TRAVEL);
    send_text("XYZ SINGLE-TOUCH SIMULTANEOUS SEEK STARTED: X CCW; Y CCW/UP; Z CCW\r\n");
    r = ax_run3(x, y, z, "LIMIT DETECTED");
    y->accel = 0.0f;
    z->seek = z->n;
    
    x->seek = x->n;
    y->seek = y->n;
    if (r != HOME_OK) return r;
    send_text("ALL THREE LIMIT SWITCHES DETECTED; X/Y/Z SEEK COMPLETE\r\n");
    seek_report(x, y, z);


    /* Single-touch reference for both teaching and routine homing. */
    home_state = HS_CONFIRM;
    r = dual_window(x, y, 1, HOME_CONFIRM_SAMPLES, HOME_E_CONFIRM);
    if (r != HOME_OK) return r;
    r = z_window(z, 1, HOME_CONFIRM_SAMPLES, HOME_E_CONFIRM);
    if (r != HOME_OK) return r;
    x->back = y->back = z->back = 0;
    x->latch = y->latch = z->latch = 0;
    send_text("ALL THREE REFERENCES CONFIRMED\r\n");
    x_pos = 0;
    x_ref_valid = 0;
    y_ref_valid = 0;

    ax_t *const ax[3] = { x, y, z };
    for (int i = 0; i < 3; i++) {
        ax_t *a = ax[i];
        if (a->seek + a->latch <= a->back) return HOME_E_CONFIG;
        a->dist = a->seek;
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

    send_fmt("Z DISTANCE %lu CALIBRATED %lu\r\n", (unsigned long)z->dist, (unsigned long)(calibrating ? z->dist : z_home_offset));
    home_state = HS_RETURN;
    send_text("X/Y/Z: RETURNING TO ORIGINAL CENTER TOGETHER\r\n");
    ax_fixed(x, calibrating ? x->dist : home_offset, x->return_us, 0, HOME_E_RETURN_HIT);
    ax_fixed(y, calibrating ? y->dist : y_home_offset, y->return_us, 0, HOME_E_RETURN_HIT);
    ax_fixed(z, calibrating ? z->dist : z_home_offset, z->return_us, 0, HOME_E_RETURN_HIT);
    r = ax_run3(x, y, z, "RETURN COMPLETE");
    home_n_return = x->n;
    if (r != HOME_OK) return r;
    const uint64_t tx = (x->done_us - x->t0) / 1000U;
    const uint64_t ty = (y->done_us - y->t0) / 1000U;
    const uint64_t tz = (z->done_us - z->t0) / 1000U;
    const uint64_t tmin = tx < ty ? (tx < tz ? tx : tz) : (ty < tz ? ty : tz);
    const uint64_t tmax = tx > ty ? (tx > tz ? tx : tz) : (ty > tz ? ty : tz);
    send_fmt("RETURN TIME: X=%lu MS; Y=%lu MS; Z=%lu MS; MAX ARRIVAL DIFFERENCE=%lu MS\r\n",
             (unsigned long)tx, (unsigned long)ty, (unsigned long)tz,
             (unsigned long)(tmax - tmin));
    if (!home_wait_ms(HOME_SETTLE_MS)) return HOME_E_STOPPED;
    r = dual_window(x, y, 0, HOME_CONFIRM_SAMPLES, HOME_E_RETURN_HIT);
    if (r != HOME_OK) return r;
    r = z_window(z, 0, HOME_CONFIRM_SAMPLES, HOME_E_RETURN_HIT);
    if (r == HOME_OK) { x_ref_valid = 1; y_ref_valid = 1; }
    return r;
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
        .home_cw = Z_HOME_CW, .seek_us = Z_CAL_SEEK_LOW_US, .latch_us = Z_CAL_SEEK_LOW_US,
        .return_us = Z_CAL_RETURN_LOW_US, .emergency = 100000UL,
        .release_max = 430UL, .travel_max = Z_HOME_TRAVEL_MAX
    };

    if (home_busy) return 0;
    position_valid = at_center = 0;
    home_busy = 1;
    x_ref_valid = 0;
    y_ref_valid = 0;
    home_delta = 0;
    send_text(calibrating ? "XYZ SIMULTANEOUS CALIBRATION STARTED\r\n" : "XYZ SIMULTANEOUS HOMING STARTED\r\n");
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
        /* A failed routine HOME invalidates position, not the saved recipe. */
        if (calibrating) home_offset_ok = y_home_offset_ok = z_home_offset_ok = 0;
        home_report(r);
        return 0;
    }
    if (calibrating) {
        home_offset = x.dist;
        y_home_offset = y.dist;
        z_home_offset = z.dist;
        z_home_offset_ok = 1;
        home_offset_ok = y_home_offset_ok = 1;
    }
    at_center = 1;
    position_valid = !calibrating; /* CENTER becomes valid after flash verify. */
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
    if (!home_offset_ok || !y_home_offset_ok || !z_home_offset_ok) {
        send_text("ERR XYZ OFFSETS REQUIRED; SEND CENTER\r\n");
        return;
    }
    if (home_both_axes()) send_text("HOME OK; XYZ AT SAVED CENTER\r\n");
    else send_text("ERR DUAL-AXIS HOMING FAILED; DOSA DISABLED\r\n");
}

/* CENTER: any earlier calibration is discarded first, so DOSA/SPIRAL stay blocked
 * unless this run succeeds completely. */
static void run_cycle(int with_batter, int dosa_count, const dosa_config_t *const batch[]);

static void cmd_py(void)
{
    position_valid = at_center = 0;
    stop_requested = 0;
    startup_home_ready = 0;
    y_startup_ready = 0;
    cal_active = 0;
    home_offset_ok = 0;
    y_home_offset_ok = 0;
    z_home_offset_ok = 0;
    x_ref_valid = 0;
    y_ref_valid = 0;
    relay_set(0);
    send_text("CENTER TEACH: XYZ HOMING IN 3 S; SEND STOP TO CANCEL\r\n");
    if (!home_wait_ms(START_WAIT_MS)) return;
    if (!home_dual(1)) {
        send_text("XYZ CALIBRATION FAILED; DOSA DISABLED; CHECK POSITION BEFORE RETRY\r\n");
        return;
    }
    if (!cal_save(home_offset, y_home_offset, z_home_offset)) {
        home_offset_ok = y_home_offset_ok = z_home_offset_ok = 0;
        send_text("ERR CENTER NOT SAVED; DOSA DISABLED\r\n");
        return;
    }
    position_valid = 1;
    send_text("CENTER SET; XYZ OFFSETS SAVED TO FLASH\r\n");

    /* Calibration ends at the initial center. Wait for an explicit DOSA command. */
    startup_home_ready = 1;
    y_startup_ready = 1;
    at_center = 1;
    send_text("XYZ CALIBRATION COMPLETE; ALL AXES AT INITIAL CENTER\r\n");
    send_text("READY; SEND DOSA 1|2|3 SIZE OR DOSA MIX SIZE [SIZE] [SIZE] WITH CR/LF\r\n");
}

static void cmd_hstat(void)
{
    send_fmt("XYZ POSITION=%s AT_CENTER=%s NEXT_CYCLE_HOME=%s\r\n",
             position_valid ? "VALID (OPEN LOOP)" : "UNKNOWN",
             at_center ? "YES" : "NO", "ALWAYS");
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
        position_valid = at_center = 0;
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
            send_text("ERR USE CENTER TO CHANGE GLOBAL OFFSET\r\n");
            return;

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

/* V6: polled hardware timebase; never compress pulse widths to catch up. */
static int motion_wait_us(uint32_t us)
{
    if (!timer_hw_ok) { request_stop(); return 0; }
    uint64_t start = time_now_us();
    do { poll_uart(1); if (stop_requested) return 0; }
    while (time_now_us() - start < us);
    return 1;
}

static float smooth5(float t)
{
    return t*t*t*(10.0f + t*(-15.0f + 6.0f*t));
}

static uint32_t motion_low(uint32_t i, uint32_t n, uint32_t cruise)
{
    uint32_t ramp = n/2;
    if (ramp > RAMP_STEPS) ramp = RAMP_STEPS;
    if (!ramp || cruise >= START_LOW_US) return cruise;
    uint32_t edge = i < n-1-i ? i : n-1-i;
    if (edge >= ramp) return cruise;
    float f = smooth5((float)edge/ramp);
    return (uint32_t)lroundf(START_LOW_US - (START_LOW_US-cruise)*f);
}

static void motion_report(const char *stage, uint64_t start)
{
    send_fmt("TIMING %s=%lu MS\r\n", stage,
             (unsigned long)((time_now_us()-start)/1000U));
}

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
        if (!motion_wait_us(HIGH_US)) break;
        MXC_GPIO_OutClr(MXC_GPIO0, step0);
        MXC_GPIO_OutClr(MXC_GPIO2, step2);
        if (!motion_wait_us(motion_low(i, pulses, cruise))) break;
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
    const int z_dir_high = (((dz > 0) != Z_DIR_INVERT) ^
                            first_dosa_nozzle_z_reverse);
    if (z_dir_high) MXC_GPIO_OutSet(MXC_GPIO2, Z_DIR);
    else MXC_GPIO_OutClr(MXC_GPIO2, Z_DIR);
    MXC_Delay(MXC_DELAY_USEC(DIR_SETUP_US));
    const int x_cw = ((dx > 0) != X_DIR_INVERT);
    for (int32_t i = 0; i < ticks; ++i) {
        poll_uart(1);
        if (stop_requested) return 0;
        if (nx && x_cw == X_HOME_CW) {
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
        int high_ok = motion_wait_us(HIGH_US);
        if (px) MXC_GPIO_OutClr(MXC_GPIO0, px);
        if (pz) MXC_GPIO_OutClr(MXC_GPIO2, pz);
        if (!high_ok || !motion_wait_us(low_us)) return 0;
        if (px) x_track(x_cw);
    }
    return 1;
}

/* The outward spiral and full closing circle use the original path and timing. */
static int walk_spiral(int execute, float path_center_x, float path_center_y,
                       float outer_radius, joint_steps_t *end_pose)
{
    float previous, elbow;
    if (!solve_ik(path_center_x, path_center_y, L2_MM, &previous, &elbow)) return -1;
    int32_t x_steps = to_steps(previous, X_PULSES_PER_REV);
    int32_t z_steps = to_steps(elbow, Z_PULSES_PER_REV);
    const float spiral_end = SPIRAL_TURNS*2.0f*PI;

    for (int phase = 0; phase < 2; ++phase) {
        float end = phase ? 2.0f*PI : spiral_end;
        int segments = (int)ceilf(end/PATH_STEP_RAD);
        float old_theta = 0.0f;
        float old_x = path_center_x + (phase ? outer_radius : 0.0f);
        float old_y = path_center_y;
        for (int i = 1; i <= segments; ++i) {
            float theta = fminf(i*PATH_STEP_RAD, end);
            float progress = phase ? 1.0f : theta/spiral_end;
            float radius = phase ? outer_radius :
                           outer_radius*powf(progress, SPIRAL_PITCH);
            float angle = phase ? spiral_end + theta : theta;
            float x = path_center_x + radius*cosf(angle);
            float y = path_center_y + radius*sinf(angle);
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
                /* Trial Cartesian speed ceiling; preserve existing edge slowdown. */
                float chord_us = hypotf(x-old_x,y-old_y)*1000000.0f/120.0f;
                if (desired_us < chord_us) desired_us = chord_us;
                if (ticks == 0) {
                    poll_uart(1);
                    if (stop_requested) return 0;
                    if (!motion_wait_us((uint32_t)lroundf(desired_us))) return 0;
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
            old_x = x; old_y = y;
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
    uint32_t span = (uint32_t)labs(to.x-from.x);
    if ((uint32_t)labs(to.z-from.z) > span) span = (uint32_t)labs(to.z-from.z);
    /* Quintic peak normalized velocity is 1.875. Leave scheduling margin. */
    uint32_t min_ms = (uint32_t)ceilf(1.875f * span * (HIGH_US+MIN_LOW_US+20U)/1000.0f);
    if (duration_ms < min_ms) duration_ms = min_ms;
    duration_ms = ((duration_ms + TRANSITION_SLICE_MS-1)/TRANSITION_SLICE_MS)*TRANSITION_SLICE_MS;
    for (uint32_t elapsed = TRANSITION_SLICE_MS; elapsed <= duration_ms;
         elapsed += TRANSITION_SLICE_MS) {
        float t = (float)elapsed / duration_ms;
        float progress = smooth5(t);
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
            if (!motion_wait_us(slice_us)) return 0;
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

static int dispense_batter(uint32_t dispense_ms)
{
    send_fmt("NOZZLE CENTERED; DISPENSING FOR %lu MS\r\n", (unsigned long)dispense_ms);
    poll_uart(1);
    if (stop_requested) return 0;
    if (MXC_DelayAsync(MXC_DELAY_MSEC(dispense_ms), NULL) != E_NO_ERROR) return -1;

    relay_set(1);
    while (!stop_requested && MXC_DelayCheck() == E_BUSY) poll_uart(1);
    relay_set(0);
    if (stop_requested) MXC_DelayAbort();
    return !stop_requested;
}

static int run_motion(int with_batter, float path_center_x, float path_center_y,
                      joint_steps_t center, joint_steps_t nozzle,
                      int reverse_first_nozzle_z, float outer_radius, uint32_t dispense_ms)
{
    uint64_t stage_start = time_now_us();
    if (with_batter) {
        send_text("MOVING NOZZLE TO CENTER\r\n");
        /* Only dosa 1 reverses Z for this nozzle approach. Keep the same
         * override for the return from nozzle pose to spreader-center pose. */
        first_dosa_nozzle_z_reverse = reverse_first_nozzle_z;
        if (!move_between(center, nozzle, NOZZLE_TRANSFER_MS)) {
            first_dosa_nozzle_z_reverse = 0;
            return 0;
        }
        first_dosa_nozzle_z_reverse = 0;
        motion_report("NOZZLE_APPROACH", stage_start);
        stage_start = time_now_us();
        int result = dispense_batter(dispense_ms);
        if (result != 1) return result;
        motion_report("DISPENSE", stage_start);
        stage_start = time_now_us();
        send_text("MOVING SPREADER TO CENTER\r\n");
        first_dosa_nozzle_z_reverse = reverse_first_nozzle_z;
        if (!move_between(nozzle, center, NOZZLE_TRANSFER_MS)) {
            first_dosa_nozzle_z_reverse = 0;
            return 0;
        }
        first_dosa_nozzle_z_reverse = 0;
        send_text("MOVING Y CW\r\n");
        if (!move_axes(Y_AXIS_MASK, 1, SPREADER_Y_PULSES, Y_CRUISE_LOW_US)) return 0;
        if (!wait_or_stop(PRE_SPREAD_WAIT_MS)) return 0;
    }

    if (with_batter) motion_report("SPREADER_SETUP", stage_start);
    stage_start = time_now_us();
    send_text("SPIRAL SPREADING\r\n");
    joint_steps_t end_pose;
    int result = walk_spiral(1, path_center_x, path_center_y, outer_radius, &end_pose);
    if (result != 1) return result;
    motion_report("SPIRAL", stage_start);
    if (with_batter) {
        send_text("MOVING Y CCW\r\n");
        if (!move_axes(Y_AXIS_MASK, 0, SPREADER_Y_PULSES, Y_CRUISE_LOW_US)) return 0;
    }
    send_text("RETURNING TO START\r\n");
    return move_between(end_pose, center, RETURN_MS);
}

static int make_dosa_at(float path_center_x, float path_center_y,
                        float outer_radius, joint_steps_t *center_out, joint_steps_t *nozzle_out)
{
    float shoulder, elbow;
    joint_steps_t nozzle = { 0, 0 };

    if (!solve_ik(path_center_x, path_center_y, L2_MM, &shoulder, &elbow))
        return 0;

    joint_steps_t center = {
        to_steps(shoulder, X_PULSES_PER_REV),
        to_steps(elbow, Z_PULSES_PER_REV)
    };

    /* Validate the full spiral at this Cartesian center before moving. */
    if (walk_spiral(0, path_center_x, path_center_y, outer_radius, NULL) != 1)
        return 0;

    if (nozzle_out != NULL) {
        float nozzle_l2 = hypotf(L2_MM, NOZZLE_LATERAL_MM);
        float nozzle_angle = atan2f(NOZZLE_LATERAL_MM, L2_MM);
        if (!solve_ik(path_center_x, path_center_y, nozzle_l2,
                      &shoulder, &elbow))
            return 0;

        /* IK gives the angle to the nozzle. Recover the physical elbow angle. */
        elbow -= nozzle_angle;
        nozzle = (joint_steps_t) {
            to_steps(shoulder, X_PULSES_PER_REV),
            to_steps(elbow, Z_PULSES_PER_REV)
        };
    }

    *center_out = center;
    if (nozzle_out != NULL) *nozzle_out = nozzle;
    return 1;
}

static void run_cycle(int with_batter, int dosa_count, const dosa_config_t *const batch[])
{
    joint_steps_t center[DOSA_MAX_COUNT], nozzle[DOSA_MAX_COUNT] = {{0,0}};
    float cx[DOSA_MAX_COUNT], cy[DOSA_MAX_COUNT];
    if (!batch || dosa_count < 1 || dosa_count > DOSA_MAX_COUNT) return;
    float radius[DOSA_MAX_COUNT], pitch[DOSA_MAX_COUNT] = {0};
    uint32_t dispense_ms[DOSA_MAX_COUNT];
    float distance = 0.0f;
    const float norm = sqrtf(DOSA_DIR_X*DOSA_DIR_X + DOSA_DIR_Y*DOSA_DIR_Y);
    for (int i = 0; i < dosa_count; ++i) {
        if (!batch[i]) return;
        radius[i] = batch[i]->diameter_mm / 2.0f;
        const float scale = batch[i]->diameter_mm / REFERENCE_DIAMETER_MM;
        dispense_ms[i] = (uint32_t)lroundf(REFERENCE_DISPENSE_MS * scale * scale);
        if (i) {
            pitch[i] = radius[i-1] + radius[i] + DOSA_CLEAR_GAP_MM;
            distance += pitch[i];
        }
        cx[i] = CENTER_X_MM + distance * DOSA_DIR_X / norm;
        cy[i] = CENTER_Y_MM + distance * DOSA_DIR_Y / norm;
        if (!make_dosa_at(cx[i], cy[i], radius[i], &center[i], with_batter ? &nozzle[i] : NULL)) {
            send_fmt("ERR DOSA %d PATH/IK; NO MOTION\r\n", i+1);
            return;
        }
    }
    if (!home_cycle_precheck(with_batter)) return;
    stop_requested = 0;
    int mixed = 0;
    for (int i = 1; i < dosa_count; ++i) if (batch[i] != batch[0]) mixed = 1;
    if (!mixed) {
        send_fmt("%s MODE: SIZE=%s COUNT=%d DIAMETER=%.1f GAP=%.1f PITCH=%.1f MM PUMP_MS=%lu\r\n",
                 with_batter ? "DOSA" : "SPIRAL", batch[0]->name, dosa_count,
                 (double)batch[0]->diameter_mm, (double)DOSA_CLEAR_GAP_MM,
                 (double)(batch[0]->diameter_mm + DOSA_CLEAR_GAP_MM),
                 (unsigned long)(with_batter ? dispense_ms[0] : 0));
    } else {
        send_fmt("%s MODE: SIZE=MIX COUNT=%d GAP=%.1f MM\r\n",
                 with_batter ? "DOSA" : "SPIRAL", dosa_count, (double)DOSA_CLEAR_GAP_MM);
    }
    for (int i = 0; i < dosa_count; ++i) {
        send_fmt("DOSA %d CENTER X=%.1f Y=%.1f MM\r\n", i+1, (double)cx[i], (double)cy[i]);
        send_fmt("DOSA %d SIZE=%s DIAMETER=%.1f PUMP_MS=%lu PITCH_FROM_PREV=%.1f MM\r\n",
                 i+1, batch[i]->name, (double)batch[i]->diameter_mm,
                 (unsigned long)(with_batter ? dispense_ms[i] : 0), (double)pitch[i]);
    }
    send_text("DOSA/SPIRAL START IN 3 S; XYZ HOME ALWAYS\r\n");
    if (!wait_or_stop(START_WAIT_MS)) { send_text("STOPPED\r\n"); return; }
    uint64_t cycle_start = time_now_us();
    if (!home_before_cycle(with_batter)) return;
    motion_report("HOME", cycle_start);
    limit_guard_reset();
    position_valid = at_center = 0;
    for (int i = 0; i < dosa_count; ++i) {
        if (i && !move_between(center[i-1], center[i], TRANSFER_MS)) goto failed;
        send_fmt("DOSA %d/%d: STARTING\r\n", i+1, dosa_count);
        uint64_t dosa_start = time_now_us();
        if (run_motion(with_batter, cx[i], cy[i], center[i], nozzle[i], 0, radius[i], dispense_ms[i]) != 1)
            goto failed;
        motion_report("DOSA", dosa_start);
        send_fmt("DOSA %d/%d COMPLETE\r\n", i+1, dosa_count);
    }
    for (int i = dosa_count-1; i > 0; --i)
        if (!move_between(center[i], center[i-1], i == 1 ? RETURN_MS : TRANSFER_MS)) goto failed;
    at_center = 1;
    home_after_cycle();
    if (!position_valid) {
        send_text("CYCLE MOTION COMPLETE; CENTER NOT VERIFIED; HOME REQUIRED\r\n");
        return;
    }
    motion_report("BATCH_INCLUDING_HOME", cycle_start);
    if (with_batter) send_fmt("DOSA CYCLE COMPLETE; %d DOSA(S); AT INITIAL POSITION\r\n", dosa_count);
    else send_text("SPIRAL DONE; AT INITIAL POSITION\r\n");
    return;
failed:
    relay_set(0);
    request_stop();
    guard_report();
    send_text("STOPPED/ERROR; POSITION UNKNOWN; VERIFY START POSE BEFORE RETRY\r\n");
}

static void cmd_pz(void)
{
    if (!home_offset_ok || !y_home_offset_ok || !z_home_offset_ok || !at_center) {
        send_text("ERR RUN PY FIRST; X/Y MUST BE CALIBRATED AND AT CENTER BEFORE Z CAL\r\n");
        return;
    }
    send_text("USE CENTER TO TEACH ALL THREE AXES; PZ DOES NOT CHANGE SAVED CENTER\r\n");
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
        request_stop();
        if (!moving) send_text("IDLE; POSITION INVALIDATED\r\n");
        return;
    }
    if (moving) {
        send_text("ERR BUSY\r\n");
        return;
    }
    if (!strcmp(cmd, "PING")) { send_text("PONG\r\n"); return; }
    if (!strcmp(cmd, "STATUS")) { send_text("READY\r\n"); return; }
    /* Recipe commands require CR/LF so a shorter prefix cannot start motion. */
    if ((!strncmp(cmd, "DOSA", 4) && (cmd[4] == 0 || isspace((unsigned char)cmd[4]))) ||
        (!strncmp(cmd, "SPIRAL", 6) && (cmd[6] == 0 || isspace((unsigned char)cmd[6])))) {
        const int with_batter = cmd[0] == 'D';
        const char *arg = cmd + (with_batter ? 4 : 6);
        int count = with_batter ? 3 : 1;
        const dosa_config_t *recipe = DEFAULT_RECIPE;
        const dosa_config_t *batch[DOSA_MAX_COUNT];
        while (isspace((unsigned char)*arg)) ++arg;
        if (!strncmp(arg, "MIX", 3) && isspace((unsigned char)arg[3])) {
            arg += 3;
            count = 0;
            while (*arg) {
                while (isspace((unsigned char)*arg)) ++arg;
                if (!*arg) break;
                if (count == DOSA_MAX_COUNT) goto bad_recipe;
                const char *end = arg;
                while (*end && !isspace((unsigned char)*end)) ++end;
                recipe = NULL;
                for (unsigned i = 0; i < sizeof(recipes)/sizeof(recipes[0]); ++i)
                    if (strlen(recipes[i].name) == (size_t)(end-arg) &&
                        !strncmp(arg, recipes[i].name, (size_t)(end-arg))) recipe = &recipes[i];
                if (!recipe) goto bad_recipe;
                batch[count++] = recipe;
                arg = end;
            }
            if (!count) goto bad_recipe;
            goto start_batch;
        }
        if (with_batter && *arg) {
            if (*arg < '1' || *arg > '3' || (arg[1] && !isspace((unsigned char)arg[1]))) goto bad_recipe;
            count = *arg++ - '0';
            while (isspace((unsigned char)*arg)) ++arg;
        }
        if (*arg) {
            recipe = NULL;
            for (unsigned i = 0; i < sizeof(recipes)/sizeof(recipes[0]); ++i)
                if (!strcmp(arg, recipes[i].name)) recipe = &recipes[i];
            if (!recipe) goto bad_recipe;
        }
        for (int i = 0; i < count; ++i) batch[i] = recipe;
    start_batch:
        startup_home_ready = 0;
        y_startup_ready = 0;
        run_cycle(with_batter, count, batch);
        return;
    bad_recipe:
        send_text("ERR USE DOSA 1|2|3 [SIZE], SPIRAL [SIZE], OR DOSA/SPIRAL MIX SIZE [SIZE] [SIZE]\r\n");
        return;
    }
    if (!strcmp(cmd, "CENTER")) {
        cmd_py();
        return;
    }

#if X_HOMING_ENABLED
    if (!strcmp(cmd, "PY")) { cmd_home(); return; }
    if (!strcmp(cmd, "PZ")) { cmd_pz(); return; }
    if (!strcmp(cmd, "CALCLEAR")) { cmd_calclear(); return; }
    if (!strcmp(cmd, "HOME")) { cmd_home(); return; }
    if (!strcmp(cmd, "HSTAT")) { cmd_hstat(); return; }
    if (!strcmp(cmd, "HCAL")) { send_text("USE CENTER\r\n"); return; }
    if (!strcmp(cmd, "HACCEPT")) { send_text("USE CENTER\r\n"); return; }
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
        position_valid = at_center = 0;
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
    /* DOSA and SPIRAL require a line ending for optional arguments. */
    if (!strcmp(s, "PING") || !strcmp(s, "STATUS") ||
        !strcmp(s, "STOP") || !strcmp(s, "CENTER")) return 1;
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
/* After reset: with a valid saved calibration, home X and return to the saved
 * start position. Then remain idle until the user explicitly sends DOSA or
 * SPIRAL. The first cycle reuses this completed homing operation. */
static void boot_autohome(void)
{
    uint32_t saved_x = 0, saved_y = 0, saved_z = 0;
    const cal_state_t c = cal_load(&saved_x, &saved_y, &saved_z);
    send_fmt("DUAL-AXIS CALIBRATION STORAGE: %s\r\n", cal_state_text[c]);
    if (c != CAL_VALID) {
        send_text("POSITION ARM AT WORKING START; SEND CENTER TO SAVE XYZ\r\n");
        return;
    }
    home_offset = saved_x;
    y_home_offset = saved_y;
    z_home_offset = saved_z;
    z_home_offset_ok = 1;
    home_offset_ok = y_home_offset_ok = 1;
    send_fmt("SAVED OFFSETS: X=%lu Y=%lu Z=%lu\r\n",
             (unsigned long)saved_x, (unsigned long)saved_y, (unsigned long)saved_z);
    if (!AUTO_HOME_ON_BOOT) {
        send_text("BOOT HOMING DISABLED; EVERY DOSA/SPIRAL WILL HOME\r\n");
        return;
    }
    if (!limit_gpio_ok || !y_limit_gpio_ok || !z_limit_gpio_ok) {
        send_text("AUTOMATIC HOMING NOT STARTED: CHECK X P2.7, Y P0.7 AND Z P2.8 GPIO\r\n");
        return;
    }
    stop_requested = 0;
    send_text("AUTOMATIC X/Y/Z HOMING TOGETHER IN 3 S; SEND STOP TO CANCEL\r\n");
    if (!wait_or_stop(START_WAIT_MS)) {
        send_text("STOPPED; X/Y POSITION NOT REFERENCED; DOSA DISABLED\r\n");
        return;
    }
    if (!home_both_axes()) {
        send_text("STARTUP X/Y HOMING FAILED; DOSA NOT STARTED\r\n");
        return;
    }
    at_center = 1;
    startup_home_ready = 1;
    y_startup_ready = 1;
    send_text("X/Y/Z HOME SUCCESS; ALL THREE AXES RETURNED TO CENTER\r\n");
    send_text("READY; TYPE DOSA WHEN REQUIRED\r\n");
}
#endif

int main(void)
{
    int relay_ready = relay_init();
    if (motor_init() != 0) while (1) {}
#if X_HOMING_ENABLED
    limit_gpio_ok = limit_init(); /* X switch P2.7 */
    y_limit_gpio_ok = y_limit_init(); /* Y switch P0.7 */
    z_limit_gpio_ok = z_limit_init(); /* Z switch P2.8 */
    timer_init();
#endif
    if (MXC_UART_Init(MXC_UART2, UART_BAUD, MXC_UART_APB_CLK) < 0)
        while (1) {}
    MXC_UART_ClearRXFIFO(MXC_UART2);
    if (!relay_ready) {
        send_text("ERR RELAY GPIO INIT\r\n");
        while (1) {}
    }
    send_text("MAX32690 READY; AUTOMATIC HOMING DISABLED; SEND CENTER TO TEACH XYZ\r\n");
#if X_HOMING_ENABLED
    send_fmt("X LIMIT=%s GPIO=%s; Y LIMIT=%s GPIO=%s; Z LIMIT=%s GPIO=%s (CCW HOME)\r\n",
             X_LIMIT_PIN_NAME, limit_gpio_ok ? "OK" : "FAILED",
             Y_LIMIT_PIN_NAME, y_limit_gpio_ok ? "OK" : "FAILED",
             Z_LIMIT_PIN_NAME, z_limit_gpio_ok ? "OK" : "FAILED");
    if (!limit_gpio_ok || !y_limit_gpio_ok || !z_limit_gpio_ok)
        send_text("ERR X/Y/Z LIMIT GPIO INIT; DOSA DISABLED\r\n");
    if (!z_limit_gpio_ok)
        send_text("WARN Z CALIBRATION UNAVAILABLE: CHECK P2.8\r\n");
#endif
#if X_HOMING_ENABLED
    boot_autohome();
#endif
    while (1) poll_uart(0);
}