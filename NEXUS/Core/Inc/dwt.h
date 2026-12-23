/**
 * @file  dwt.h
 * @brief Cortex-M4 DWT cycle counter (free-running 32-bit, 1 tick = 1 CPU cycle).
 *        At 84 MHz it wraps every ~51 s.
 */
#ifndef DWT_H
#define DWT_H

#include <stdint.h>
#include "stm32f4xx.h"

static inline void DWT_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;
}

static inline uint32_t DWT_GetCycles(void)
{
    return DWT->CYCCNT;
}

#endif /* DWT_H */
