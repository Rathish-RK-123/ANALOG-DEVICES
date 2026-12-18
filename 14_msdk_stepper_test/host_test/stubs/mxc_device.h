#pragma once
#include <stdint.h>
typedef struct { uint32_t outen_clr, outen_set, outen, vssel, inen, padctrl0, padctrl1; } mxc_gpio_regs_t;
extern mxc_gpio_regs_t sim_p0, sim_p2;
#define MXC_GPIO0 (&sim_p0)
#define MXC_GPIO2 (&sim_p2)
#define P(n) (1u<<(n))
#define MXC_GPIO_PIN_7 (1u<<7)
#define MXC_GPIO_PIN_8 P(8)
#define MXC_GPIO_PIN_9 P(9)
#define MXC_GPIO_PIN_10 P(10)
#define MXC_GPIO_PIN_24 P(24)
#define MXC_GPIO_PIN_26 P(26)
#define MXC_GPIO_PIN_27 P(27)
#define MXC_GPIO_PIN_28 P(28)
#define MXC_GPIO_PIN_29 P(29)
#define PeripheralClock 60000000UL
