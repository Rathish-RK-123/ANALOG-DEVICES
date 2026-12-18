#pragma once
#include <stdint.h>
void MXC_FLC_Read(int address, void *buffer, int len);
int MXC_FLC_PageErase(uint32_t address);
int MXC_FLC_Write(uint32_t address, uint32_t length, uint32_t *buffer);
