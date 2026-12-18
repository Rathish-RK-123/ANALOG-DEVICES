#pragma once
#define MXC_ICC0 0
static inline void MXC_ICC_Disable(int i){(void)i;}
static inline void MXC_ICC_Enable(int i){(void)i;}
static inline void __disable_irq(void){}
static inline void __enable_irq(void){}
