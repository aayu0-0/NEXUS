/**
 * @file  nexus_app.c
 * @brief NEXUS - starts the selected fault scenario as a FreeRTOS task.
 */

#include "nexus_app.h"
#include "Logger.h"

#include "FreeRTOS.h"
#include "task.h"

#include "fault_stack_overflow.h"
#include "fault_queue_overflow.h"
#include "fault_memory_exhaustion.h"
#include "fault_task_create_fail.h"
#include "fault_comm_timeout.h"
#include "fault_watchdog_timeout.h"
#include "fault_watchdog_reset.h"
#include "fault_hard_fault.h"
#include "fault_priority_inversion.h"
#include "fault_chain.h"

#if   (NEXUS_SCENARIO == NEXUS_SCN_STACK_OVERFLOW)
  #define NEXUS_ENTRY  Task_FaultStackOverflow
#elif (NEXUS_SCENARIO == NEXUS_SCN_QUEUE_OVERFLOW)
  #define NEXUS_ENTRY  Task_FaultQueueOverflow
#elif (NEXUS_SCENARIO == NEXUS_SCN_MEM_EXHAUSTION)
  #define NEXUS_ENTRY  Task_FaultMemExhaustion
#elif (NEXUS_SCENARIO == NEXUS_SCN_TASK_CREATE_FAIL)
  #define NEXUS_ENTRY  Task_FaultTaskCreateFail
#elif (NEXUS_SCENARIO == NEXUS_SCN_COMM_TIMEOUT)
  #define NEXUS_ENTRY  Task_FaultCommTimeout
#elif (NEXUS_SCENARIO == NEXUS_SCN_WATCHDOG_TIMEOUT)
  #define NEXUS_ENTRY  Task_FaultWatchdogTimeout
#elif (NEXUS_SCENARIO == NEXUS_SCN_WATCHDOG_RESET)
  #define NEXUS_ENTRY  Task_FaultWatchdogReset
#elif (NEXUS_SCENARIO == NEXUS_SCN_HARD_FAULT)
  #define NEXUS_ENTRY  Task_FaultHardFault
#elif (NEXUS_SCENARIO == NEXUS_SCN_PRIORITY_INVERSION)
  #define NEXUS_ENTRY  Task_FaultPriorityInversion
#elif (NEXUS_SCENARIO == NEXUS_SCN_FAULT_CHAIN)
  #define NEXUS_ENTRY  Task_FaultChain
#else
  #error "NEXUS_SCENARIO must be 1..10 (see nexus_app.h)"
#endif

void NEXUS_Start(void)
{
    /* Priority 1 = tskIDLE_PRIORITY + 1, below the timer task (2). */
    if (xTaskCreate(NEXUS_ENTRY,
                    "NEXUS",
                    NEXUS_TASK_STACK_WORDS,
                    NULL,
                    tskIDLE_PRIORITY + 1u,
                    NULL) != pdPASS)
    {
        LOG_FAULT(EVT_TASK_CREATE_FAIL, 0xFFu);
    }
}
