#pragma once
#include <stdint.h>
#define MXC_DELAY_USEC(u) ((uint32_t)(u))
#define MXC_DELAY_MSEC(m) ((uint32_t)(m)*1000u)
int MXC_Delay(uint32_t); int MXC_DelayAsync(uint32_t, void *); int MXC_DelayCheck(void); void MXC_DelayAbort(void); void MXC_DelayHandler(void);
