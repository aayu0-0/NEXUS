/**
 * @file  fault_hard_fault.h
 * @brief NEXUS — Cortex-M HardFault fault injection
 *
 * Triggers a genuine Cortex-M HardFault exception (NULL pointer
 * dereference) during normal operation. The HardFault_Handler
 * captures CPU fault status registers and logs EVT_HARD_FAULT
 * with diagnostic payload before halting.
 */

#ifndef FAULT_HARD_FAULT_H
#define FAULT_HARD_FAULT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void TriggerFault_HardFault(void);
void Task_FaultHardFault(void *pvParameters);

/* Landing function branched to from HardFault_Handler (stm32f4xx_it.c).
 * Takes the stacked exception frame pointer in r0. Never returns. */
void HardFault_LogAndHalt(uint32_t *stacked_frame);

#ifdef __cplusplus
}
#endif

#endif /* FAULT_HARD_FAULT_H */
