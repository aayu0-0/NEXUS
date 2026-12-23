/**
 * @file  nexus_cmd.h
 * @brief NEXUS - UART command interface for runtime scenario selection.
 *
 * Commands (115200 8N1, newline terminated):
 *   RUN <1..10> [0|1]   reset the board and run a scenario
 *                       (second value: priority inheritance, scenario 9)
 *   RUN 0               reset to idle
 */
#ifndef NEXUS_CMD_H
#define NEXUS_CMD_H

#include <stdint.h>

/* Enables the RX interrupt. Call after USART2 is initialised. */
void NexusCmd_Init(void);

/* Services one received byte, if any. Used where the RX interrupt cannot run
 * (inside HardFault). */
void NexusCmd_Poll(void);

/* Returns the requested scenario (0 = idle) and clears the request, so a
 * later manual reset comes up idle. */
uint32_t NexusCmd_TakeRequest(uint32_t *inherit);

#endif /* NEXUS_CMD_H */
