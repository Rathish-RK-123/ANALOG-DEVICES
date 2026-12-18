/*
 * Limit switch test for the MAX32690 EVKit_V1.
 *
 * Wiring:  switch NC  -> JH4 pin 2 (P2.7, header label "7", PORT 2)
 *          switch COM -> JH4 pin 10 (GND)
 *          switch NO  -> not connected
 *
 * Released: COM-NC closed, pin pulled to GND        -> GPIO = 0
 * Pressed:  COM-NC open, internal pull-up wins      -> GPIO = 1
 * A broken or unplugged wire also reads as PRESSED (fail-safe).
 */

#include <stdio.h>
#include "mxc_device.h"
#include "gpio.h"
#include "mxc_delay.h"

#define SWITCH_PORT MXC_GPIO2
#define SWITCH_PIN MXC_GPIO_PIN_7

#define SAMPLE_PERIOD_MS 5
#define DEBOUNCE_SAMPLES 4 /* level must hold for 4 x 5 ms = 20 ms */

static int read_switch(void)
{
    return MXC_GPIO_InGet(SWITCH_PORT, SWITCH_PIN) ? 1 : 0;
}

static void print_state(int level)
{
    printf("RAW GPIO=%d | SWITCH=%s\n\n", level, level ? "PRESSED" : "RELEASED");
}

static int switch_init(void)
{
    const mxc_gpio_cfg_t cfg = {
        .port = SWITCH_PORT,
        .mask = SWITCH_PIN,
        .func = MXC_GPIO_FUNC_IN,
        .pad = MXC_GPIO_PAD_PULL_UP, /* strong (about 25 kOhm) pull-up */
        .vssel = MXC_GPIO_VSSEL_VDDIOH, /* 3.3 V */
        .drvstr = MXC_GPIO_DRVSTR_0,
    };
    int err;

    /* The generated PinInit() leaves GPIO configuration locked. */
    MXC_GPIO_SetConfigLock(MXC_GPIO_CONFIG_UNLOCKED);
    err = MXC_GPIO_Config(&cfg);
    MXC_GPIO_SetConfigLock(MXC_GPIO_CONFIG_LOCKED);

    return err;
}

int main(void)
{
    int stable;
    int candidate;
    int count = 0;

    if (switch_init() != E_NO_ERROR) {
        printf("GPIO INIT FAILED\n");
        while (1) {}
    }

    MXC_Delay(MXC_DELAY_MSEC(10)); /* let the pull-up settle */

    printf("LIMIT SWITCH TEST READY\n\n");

    stable = candidate = read_switch();
    print_state(stable);

    while (1) {
        int raw = read_switch();

        if (raw != candidate) {
            candidate = raw;
            count = 0;
        } else if (candidate != stable && ++count >= DEBOUNCE_SAMPLES) {
            stable = candidate;
            print_state(stable);
        }

        MXC_Delay(MXC_DELAY_MSEC(SAMPLE_PERIOD_MS));
    }
}
