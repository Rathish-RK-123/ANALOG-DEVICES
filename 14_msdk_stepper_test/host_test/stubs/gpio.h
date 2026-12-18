#pragma once
#include "mxc_device.h"
typedef struct { mxc_gpio_regs_t *port; uint32_t mask; int func, pad, vssel, drvstr; } mxc_gpio_cfg_t;
enum { MXC_GPIO_FUNC_IN, MXC_GPIO_PAD_NONE, MXC_GPIO_PAD_PULL_UP, MXC_GPIO_VSSEL_VDDIOH, MXC_GPIO_DRVSTR_0 };
int MXC_GPIO_Config(const mxc_gpio_cfg_t *);
void MXC_GPIO_OutSet(mxc_gpio_regs_t *, uint32_t); void MXC_GPIO_OutClr(mxc_gpio_regs_t *, uint32_t);
uint32_t MXC_GPIO_InGet(mxc_gpio_regs_t *, uint32_t);
