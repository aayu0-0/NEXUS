/**
 * @file  nexus_cmd.c
 * @brief NEXUS - UART command interface.
 *
 * The request is kept in RTC backup register 0, which survives a system reset,
 * so every scenario starts from a clean chip state.
 *
 * USART2 IRQ priority is 1, above configMAX_SYSCALL_INTERRUPT_PRIORITY, so it
 * still runs after a scenario halts with taskDISABLE_INTERRUPTS(). For that
 * reason this file must never call a FreeRTOS API.
 */
#include "nexus_cmd.h"
#include "stm32f4xx_hal.h"

#define CMD_MAGIC       0x4E580000u
#define CMD_MAGIC_MASK  0xFFFF0000u
#define CMD_IRQ_PRIO    1u
#define CMD_MAX_LEN     16u

static char     s_line[CMD_MAX_LEN];
static uint32_t s_len = 0u;

static void backup_unlock(void)
{
    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();
}

static const char *read_num(const char *p, uint32_t *out)
{
    uint32_t v = 0u;

    while (*p == ' ') { p++; }
    while ((*p >= '0') && (*p <= '9')) { v = (v * 10u) + (uint32_t)(*p++ - '0'); }
    *out = v;
    return p;
}

static void execute(const char *line)
{
    uint32_t scn, inherit;
    const char *p;

    if ((line[0] != 'R') || (line[1] != 'U') || (line[2] != 'N') || (line[3] != ' '))
    {
        return;
    }

    p = read_num(line + 4, &scn);
    (void)read_num(p, &inherit);

    if (scn > 10u)
    {
        return;
    }

    backup_unlock();
    RTC->BKP0R = CMD_MAGIC | ((inherit != 0u ? 1u : 0u) << 8) | scn;
    __DSB();
    NVIC_SystemReset();
}

void NexusCmd_Poll(void)
{
    uint32_t sr = USART2->SR;

    if ((sr & (USART_SR_RXNE | USART_SR_ORE)) == 0u)
    {
        return;
    }

    char c = (char)USART2->DR;          /* SR then DR read also clears ORE */

    if ((c == '\r') || (c == '\n'))
    {
        s_line[s_len] = '\0';
        s_len = 0u;
        execute(s_line);
    }
    else if (s_len < (CMD_MAX_LEN - 1u))
    {
        s_line[s_len++] = c;
    }
    else
    {
        s_len = 0u;                     /* overlong line: discard */
    }
}

void USART2_IRQHandler(void)
{
    NexusCmd_Poll();
}

void NexusCmd_Init(void)
{
    USART2->CR1 |= USART_CR1_RXNEIE;
    HAL_NVIC_SetPriority(USART2_IRQn, CMD_IRQ_PRIO, 0u);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
}

uint32_t NexusCmd_TakeRequest(uint32_t *inherit)
{
    uint32_t v;

    backup_unlock();
    v = RTC->BKP0R;
    RTC->BKP0R = 0u;

    *inherit = 0u;

    if ((v & CMD_MAGIC_MASK) != CMD_MAGIC)
    {
        return 0u;
    }

    *inherit = (v >> 8) & 1u;
    return v & 0xFFu;
}
