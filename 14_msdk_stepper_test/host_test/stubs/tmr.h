#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef struct { int pres, mode, bitMode, clock; uint32_t cmp_cnt; unsigned pol; } mxc_tmr_cfg_t;
typedef int mxc_tmr_regs_t; extern mxc_tmr_regs_t sim_tmr;
#define MXC_TMR0 (&sim_tmr)
enum { MXC_TMR_PRES_1, MXC_TMR_MODE_CONTINUOUS, MXC_TMR_BIT_MODE_32, MXC_TMR_APB_CLK };
int MXC_TMR_Init(mxc_tmr_regs_t *, mxc_tmr_cfg_t *, bool); void MXC_TMR_Start(mxc_tmr_regs_t *); uint32_t MXC_TMR_GetCount(mxc_tmr_regs_t *);
