/**
 * @file  nexus_app.h
 * @brief NEXUS - scenario selector. Exactly one fault scenario runs per boot.
 *
 * The scenario is chosen at runtime over UART (see nexus_cmd.h).
 */

#ifndef NEXUS_APP_H
#define NEXUS_APP_H

#ifdef __cplusplus
extern "C" {
#endif

#define NEXUS_SCN_STACK_OVERFLOW      1
#define NEXUS_SCN_QUEUE_OVERFLOW      2
#define NEXUS_SCN_MEM_EXHAUSTION      3
#define NEXUS_SCN_TASK_CREATE_FAIL    4
#define NEXUS_SCN_COMM_TIMEOUT        5
#define NEXUS_SCN_WATCHDOG_TIMEOUT    6   /* software watchdog */
#define NEXUS_SCN_WATCHDOG_RESET      7   /* real IWDG hardware reset */
#define NEXUS_SCN_HARD_FAULT          8
#define NEXUS_SCN_PRIORITY_INVERSION  9
#define NEXUS_SCN_FAULT_CHAIN         10

/* Entry task priority/stack. Priority MUST stay below configTIMER_TASK_PRIORITY
 * (2): the watchdog scenarios hang the entry task in a busy loop and rely on
 * the timer task being able to preempt it. */
#define NEXUS_TASK_STACK_WORDS        512u

/* Creates the entry task for the scenario requested over UART (none = idle).
 * Call from MX_FREERTOS_Init(). */
void NEXUS_Start(void);

#ifdef __cplusplus
}
#endif

#endif /* NEXUS_APP_H */
