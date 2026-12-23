/**
 * @file  fault_hard_fault.c
 * @brief NEXUS — Cortex-M HardFault fault injection
 *
 * Strategy:
 *   Phase 1 — Normal operation cycles.
 *   Phase 2 — Dereference a NULL function pointer, triggering a
 *             genuine Cortex-M HardFault exception.
 *   Phase 3 — HardFault_Handler (defined in stm32f4xx_it.c, inside the
 *             USER CODE BEGIN/END HardFault_IRQn 0 markers so it
 *             survives CubeMX regeneration) branches into
 *             HardFault_LogAndHalt() below, which extracts CFSR and
 *             logs EVT_HARD_FAULT before halting.
 *
 * Requirements:
 *   - stm32f4xx_it.c must contain the asm trampoline inside
 *     HardFault_Handler (see project notes). This file does NOT
 *     define HardFault_Handler itself — only HardFault_LogAndHalt,
 *     which the trampoline branches to.
 */

#include "fault_hard_fault.h"
#include "Logger.h"
#include "nexus_cmd.h"

#include <stddef.h>
#include "FreeRTOS.h"
#include "task.h"
#include "stm32f4xx.h"

#define HF_NORMAL_CYCLES     20u
#define HF_PERIOD_MS         30u

/* -----------------------------------------------------------
 * Fault trigger — NULL function pointer call
 *
 * Volatile + function-pointer indirection prevents the compiler
 * from optimizing away or diagnosing the NULL deref at build time.
 * ----------------------------------------------------------*/

typedef void (*FaultFunc_t)(void);

void TriggerFault_HardFault(void)
{
    volatile FaultFunc_t bad_func = (FaultFunc_t)NULL;

    bad_func();   /* Branches to address 0x00000000 -> HardFault */
    __NOP();      /* stops a tail call, so LR points back into this function */
}

/* -----------------------------------------------------------
 * Fault injection task
 * ----------------------------------------------------------*/

void Task_FaultHardFault(void *pvParameters)
{
    (void)pvParameters;

    for (uint32_t i = 0u; i < HF_NORMAL_CYCLES; i++)
    {
        LOG_INFO(EVT_TASK_START, i);

        vTaskDelay(pdMS_TO_TICKS(HF_PERIOD_MS));

        LOG_INFO(EVT_TASK_END, i);
    }

    TriggerFault_HardFault();

    /* Never reached */
    for (;;)
    {
        __NOP();
    }
}

/* -----------------------------------------------------------
 * HardFault landing function
 *
 * Called from the asm trampoline in stm32f4xx_it.c's
 * HardFault_Handler, with the stacked frame pointer in r0.
 * Frame layout: r0,r1,r2,r3,r12,LR,PC,xPSR
 *
 * Context goes in as LVL_ERROR rows; EVT_HARD_FAULT (CFSR) is last
 * because LVL_FAULT dumps the buffer.
 * ----------------------------------------------------------*/

#define RAM_START     0x20000000u
#define RAM_END       0x20010000u   /* 64 KB on the STM32F401CC */
#define FRAME_BYTES   32u

void HardFault_LogAndHalt(uint32_t *stacked_frame)
{
    uint32_t sp   = (uint32_t)stacked_frame;
    uint32_t cfsr = SCB->CFSR;
    uint32_t hfsr = SCB->HFSR;
    uint32_t bfar = SCB->BFAR;

    /* The frame is garbage if SP left RAM or stacking itself faulted. */
    if ((sp < RAM_START) || (sp > (RAM_END - FRAME_BYTES)) || ((sp & 3u) != 0u) ||
        ((cfsr & (SCB_CFSR_STKERR_Msk | SCB_CFSR_MSTKERR_Msk)) != 0u))
    {
        LOG_ERROR(EVT_HF_BAD_SP, sp);
    }
    else
    {
        LOG_ERROR(EVT_HF_PC, stacked_frame[6]);
        LOG_ERROR(EVT_HF_LR, stacked_frame[5]);
    }

    LOG_ERROR(EVT_HF_HFSR, hfsr);

    if ((cfsr & SCB_CFSR_BFARVALID_Msk) != 0u)
    {
        LOG_ERROR(EVT_HF_BFAR, bfar);
    }

    LOG_FAULT(EVT_HARD_FAULT, cfsr);

    taskDISABLE_INTERRUPTS();

    for (;;)
    {
        NexusCmd_Poll();    /* no IRQ can preempt HardFault */
    }
}
