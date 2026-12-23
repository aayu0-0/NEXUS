/**
 * @file  fault_priority_inversion.c
 * @brief NEXUS - Priority inversion fault injection
 *
 * Three priorities, deterministic ordering:
 *     Low  (prio 1) - this entry task itself. Takes the shared resource,
 *                     then spawns High and Med, then does a fixed amount of
 *                     work (iteration count, NOT a tick/time comparison) and
 *                     releases the resource.
 *     High (prio 3) - spawned while Low holds the resource; blocks on it with
 *                     a timeout.
 *     Med  (prio 2) - spawned last; needs no resource and spins forever.
 *
 * g_pi_use_inheritance = 0 (default): the resource is a binary semaphore, which
 *   has no priority inheritance. Med permanently preempts Low, so Low can never
 *   finish its work and never releases. High times out ->
 *   EVT_PI_STARVATION (LVL_FAULT, payload = wait in ticks), buffer is dumped.
 *
 * g_pi_use_inheritance = 1: the resource is a FreeRTOS mutex. High blocking on it
 *   boosts Low to priority 3, Low finishes, High acquires ->
 *   EVT_PI_HIGH_ACQUIRED (payload = wait in ticks). No fault is raised, so the
 *   task dumps the buffer explicitly. Compare the two wait times.
 *
 * Event IDs: EVT_PI_LOW_ACQUIRED 0x60, EVT_PI_LOW_RELEASED 0x61,
 *            EVT_PI_HIGH_WAITING 0x62, EVT_PI_HIGH_ACQUIRED 0x63,
 *            EVT_PI_STARVATION 0x64,
 *            EVT_PI_WAIT_CYCLES 0x65.
 */

#include "fault_priority_inversion.h"
#include "Logger.h"
#include "dwt.h"

#include <stddef.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

uint8_t g_pi_use_inheritance = 0u;

#define PRIO_LOW                  (tskIDLE_PRIORITY + 1u)   /* must equal the NEXUS entry task priority */
#define PRIO_MED                  (tskIDLE_PRIORITY + 2u)
#define PRIO_HIGH                 (tskIDLE_PRIORITY + 3u)

#define PI_LOW_WORK_ITERATIONS     1000000u  /* fixed work, independent of the tick */
#define HIGH_WAIT_TIMEOUT_MS       5000u
#define PI_NORMAL_CYCLES           10u
#define PI_PERIOD_MS               30u
#define PI_SUBTASK_STACK_WORDS     384u

static SemaphoreHandle_t s_resource = NULL;

/* Medium priority: pure CPU hog, never blocks. */
static void MedTask(void *pvParameters)
{
    (void)pvParameters;

    for (;;)
    {
        __NOP();
    }
}

/* High priority: wants the resource Low is holding. */
static void HighTask(void *pvParameters)
{
    (void)pvParameters;

    TickType_t start = xTaskGetTickCount();
    uint32_t   start_cycles;

    LOG_INFO(EVT_PI_HIGH_WAITING, 0u);
    start_cycles = DWT_GetCycles();

    if (xSemaphoreTake(s_resource, pdMS_TO_TICKS(HIGH_WAIT_TIMEOUT_MS)) == pdTRUE)
    {
        uint32_t cycles = DWT_GetCycles() - start_cycles;
        uint32_t waited = (uint32_t)(xTaskGetTickCount() - start);

        LOG_INFO(EVT_PI_WAIT_CYCLES, cycles);
        LOG_INFO(EVT_PI_HIGH_ACQUIRED, waited);      /* recovery, not a fault */
        xSemaphoreGive(s_resource);

        Logger_DumpUART();                           /* no fault -> dump by hand */
        vTaskSuspend(NULL);
    }
    else
    {
        uint32_t waited = (uint32_t)(xTaskGetTickCount() - start);

        /* Highest-priority task never got the resource: unbounded priority
         * inversion. LVL_FAULT dumps the log over UART. */
        LOG_FAULT(EVT_PI_STARVATION, waited);

        taskDISABLE_INTERRUPTS();

        for (;;)
        {
            __NOP();
        }
    }
}

/* Entry task == Low priority task. */
void Task_FaultPriorityInversion(void *pvParameters)
{
    (void)pvParameters;

    /* Enable the cycle counter unless the logger already has. */
    if ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0u)
    {
        DWT_Init();
    }

    for (uint32_t i = 0u; i < PI_NORMAL_CYCLES; i++)
    {
        LOG_INFO(EVT_TASK_START, i);

        vTaskDelay(pdMS_TO_TICKS(PI_PERIOD_MS));

        LOG_INFO(EVT_TASK_END, i);
    }

    s_resource = (g_pi_use_inheritance != 0u)
               ? xSemaphoreCreateMutex()             /* has priority inheritance */
               : xSemaphoreCreateBinary();           /* NO priority inheritance */

    if (s_resource == NULL)
    {
        LOG_FAULT(EVT_TASK_CREATE_FAIL, 0u);
        taskDISABLE_INTERRUPTS();
        for (;;) { __NOP(); }
    }

    if (g_pi_use_inheritance == 0u)
    {
        xSemaphoreGive(s_resource);                  /* binary sems start empty */
    }

    (void)xSemaphoreTake(s_resource, portMAX_DELAY);
    LOG_INFO(EVT_PI_LOW_ACQUIRED, 0u);

    /* High first: it preempts immediately and blocks on the resource. */
    if (xTaskCreate(HighTask, "PI_High", PI_SUBTASK_STACK_WORDS, NULL, PRIO_HIGH, NULL) != pdPASS)
    {
        LOG_FAULT(EVT_TASK_CREATE_FAIL, 1u);
        taskDISABLE_INTERRUPTS();
        for (;;) { __NOP(); }
    }

    /* Then Med: from here on it hogs the CPU whenever Low is not boosted. */
    if (xTaskCreate(MedTask, "PI_Med", PI_SUBTASK_STACK_WORDS, NULL, PRIO_MED, NULL) != pdPASS)
    {
        LOG_FAULT(EVT_TASK_CREATE_FAIL, 2u);
        taskDISABLE_INTERRUPTS();
        for (;;) { __NOP(); }
    }

    /* Fixed amount of work while holding the resource. */
    for (volatile uint32_t n = 0u; n < PI_LOW_WORK_ITERATIONS; n++)
    {
        __NOP();
    }

    /* Log first: the give lets High preempt, and Med then starves Low. */
    LOG_INFO(EVT_PI_LOW_RELEASED, 0u);
    xSemaphoreGive(s_resource);

    vTaskDelete(NULL);
}
