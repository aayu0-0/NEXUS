/**
 * @file  nexus_app.c
 * @brief NEXUS - starts the scenario requested over UART as a FreeRTOS task.
 */

#include "nexus_app.h"
#include "Logger.h"
#include "nexus_cmd.h"
#include "usart.h"
#include <stdio.h>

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

/* Index = scenario number (see nexus_app.h). */
static const TaskFunction_t s_scenarios[] = {
    NULL,
    Task_FaultStackOverflow,
    Task_FaultQueueOverflow,
    Task_FaultMemExhaustion,
    Task_FaultTaskCreateFail,
    Task_FaultCommTimeout,
    Task_FaultWatchdogTimeout,
    Task_FaultWatchdogReset,
    Task_FaultHardFault,
    Task_FaultPriorityInversion,
    Task_FaultChain,
};

static void announce(const char *text)
{
    uint16_t len = 0u;

    while (text[len] != '\0') { len++; }
    Logger_UART_Transmit((const uint8_t *)text, len);
}

void NEXUS_Start(void)
{
    uint32_t inherit = 0u;
    uint32_t scn;
    char     msg[24];

    NexusCmd_Init();
    scn = NexusCmd_TakeRequest(&inherit);

    if ((scn == 0u) || (scn >= (sizeof(s_scenarios) / sizeof(s_scenarios[0]))))
    {
        announce("#IDLE\r\n");
        return;
    }

    g_pi_use_inheritance = (uint8_t)inherit;

    (void)snprintf(msg, sizeof(msg), "#RUN %u %u\r\n",
                   (unsigned)scn, (unsigned)inherit);
    announce(msg);

    /* Priority 1 = tskIDLE_PRIORITY + 1, below the timer task (2). */
    if (xTaskCreate(s_scenarios[scn],
                    "NEXUS",
                    NEXUS_TASK_STACK_WORDS,
                    NULL,
                    tskIDLE_PRIORITY + 1u,
                    NULL) != pdPASS)
    {
        LOG_FAULT(EVT_TASK_CREATE_FAIL, 0xFFu);
    }
}
