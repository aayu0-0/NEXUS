#include "Logger.h"

#include <string.h>
#include <stdio.h>
#include <stddef.h>

#include "FreeRTOS.h"
#include "usart.h"
#include "dwt.h"
#include "semphr.h"
#include "task.h"




#define LOG_BUF_MASK       (LOG_BUFFER_SIZE - 1u)   // Fast ring buffer wrap mask

typedef char _log_pow2_check[
    ((LOG_BUFFER_SIZE & LOG_BUF_MASK) == 0u) ? 1 : -1
];                   // Verify buffer size is power-of-2

#define UART_ROW_BUF_SIZE  160u                     // CSV batch buffer (many rows per UART call)
#define UART_ROW_MAX       32u                      // worst-case length of one CSV row

#if (LOG_TIMESTAMP_CYCLES != 0u)
  #define LOG_NOW()  DWT_GetCycles()
#else
  #define LOG_NOW()  HAL_GetTick()
#endif

/* True when running in an exception handler (HardFault, PendSV, ISRs...).
 * FreeRTOS task-level APIs (mutexes, taskENTER_CRITICAL) must NOT be used
 * there: vPortEnterCritical() asserts, and configASSERT() in this project
 * is an infinite loop, so the system would hang before the log row is stored. */
static inline uint32_t in_handler_mode(void)
{
    return (__get_IPSR() != 0u) ? 1u : 0u;
}

/* Minimal decimal writer - replaces snprintf("%lu"), which pulls in a large
 * chunk of newlib printf and a lot of stack. Returns the new write pointer. */
static char *put_u32(char *p, uint32_t v)
{
    char tmp[10];
    uint32_t n = 0u;

    do { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v != 0u);
    while (n != 0u) { *p++ = tmp[--n]; }
    return p;
}

/* Writes "ts,level,event,payload\r\n" (no terminator); returns new pointer. */
static char *format_row(char *p, uint32_t ts, uint32_t level, uint32_t evt, uint32_t pay)
{
    p = put_u32(p, ts);    *p++ = ',';
    p = put_u32(p, level); *p++ = ',';
    p = put_u32(p, evt);   *p++ = ',';
    p = put_u32(p, pay);   *p++ = '\r'; *p++ = '\n';
    return p;
}
#define NEXUS_FW_VERSION   "1.0"                    // Dump header firmware version

static LogBuffer_t s_log;                           // Global logger state



																// Weak function in case you don't use UART2 and choose smth else
/*__attribute__((weak))
*void Logger_UART_Transmit(const uint8_t *data, uint16_t len)
*{
*    (void)data;
*    (void)len;
*
*}
*/


//Example UART2 implementation   Uncomment after USART2 is configured in CubeMX.


void Logger_UART_Transmit(const uint8_t *data, uint16_t len)
{
     HAL_UART_Transmit(&huart2,
                       (uint8_t *)data,
                       len,
                       HAL_MAX_DELAY);
}



															// Send null-terminated string through logger transport
static inline void uart_send_str(const char *s)
{
    uint16_t len = 0;

    while (s[len]) {
        len++;
    }

    Logger_UART_Transmit((const uint8_t *)s, len);
}



																				// This part is the one to fill the ring buffer properly
static void write_entry_locked(LogLevel_t       level,
                               LogEventID_t     event_id,
                               uint32_t         payload)
{
    /* Callers hold the logger mutex (task context) or are in an ISR; the
     * critical section below keeps task and ISR writers from interleaving. */
    LogEntry_t *slot = &s_log.buffer[s_log.head & LOG_BUF_MASK];

    slot->timestamp = LOG_NOW();
    slot->level     = (uint8_t)level;
    slot->event_id  = (uint8_t)event_id;
    slot->payload   = payload;

    s_log.head = (s_log.head + 1u) & LOG_BUF_MASK;

    if (s_log.count < LOG_BUFFER_SIZE) {
        s_log.count++;
    } else {
        /* Buffer full — advance tail, oldest entry is overwritten */
        s_log.tail = (s_log.tail + 1u) & LOG_BUF_MASK;
        s_log.overflow_count++;
    }
}


																					// Logger initialization
BaseType_t Logger_Init(void)
{
#if (LOG_TIMESTAMP_CYCLES != 0u)
    DWT_Init();
#endif

    memset(&s_log, 0, sizeof(s_log));

    s_log.mutex = xSemaphoreCreateMutex();
    if (s_log.mutex == NULL) {
        return pdFALSE;   															// Exhausted Heap, cannot initialize
    }

    uart_send_str("\r\n#BOOT\r\n");                    // Host tool: new boot

    s_log.min_level = LVL_DEBUG;   													// Lowest level, log everything by default


    Logger_Log(LVL_INFO, EVT_BOOT, 0u);												// Record successful boot

    return pdTRUE;
}


																					// Logging of Data
void Logger_Log(LogLevel_t level, LogEventID_t event_id, uint32_t payload)
{
    BaseType_t do_dump = pdFALSE;


    if (s_log.mutex == NULL) {
        return;                 /* Logger_Init() not called yet */
    }

    if (in_handler_mode() != 0u)
    {
        /* Exception context (e.g. HardFault, stack-overflow hook in PendSV):
         * use the interrupt-safe write, no mutex. A fault still dumps. */
        Logger_Log_FromISR(level, event_id, payload, NULL);

        if (level == LVL_FAULT) {
            Logger_DumpUART();
        }
        return;
    }

    if ((level < s_log.min_level) && (level != LVL_FAULT)) {
        return;
    }

    if (xSemaphoreTake(s_log.mutex,
                       pdMS_TO_TICKS(LOG_MUTEX_TIMEOUT_MS)) == pdTRUE)
    {
        taskENTER_CRITICAL();
        write_entry_locked(level, event_id, payload);
        taskEXIT_CRITICAL();

        if (level == LVL_FAULT) {
            do_dump = pdTRUE;   													// always dump fault immediately
        }

        xSemaphoreGive(s_log.mutex);
    }
    else
    {
        s_log.dropped_count++;														// lost entry — mutex contention, not buffer wraparound
    }

    if (do_dump == pdTRUE) {
        Logger_DumpUART();
    }
}


																					// Logging in case of ISR
void Logger_Log_FromISR(LogLevel_t       level,
                        LogEventID_t     event_id,
                        uint32_t         payload,
                        BaseType_t      *pxHigherPriorityTaskWoken)
{
    /* A FreeRTOS mutex must never be taken from an ISR (no priority
     * inheritance / ownership outside a task), so the ISR path uses a short
     * interrupt-safe critical section instead. */
    UBaseType_t saved;

    if (s_log.mutex == NULL) {
        return;
    }

    if ((level < s_log.min_level) && (level != LVL_FAULT)) {
        return;
    }

    saved = taskENTER_CRITICAL_FROM_ISR();
    write_entry_locked(level, event_id, payload);
    taskEXIT_CRITICAL_FROM_ISR(saved);

    (void)pxHigherPriorityTaskWoken;   /* nothing is unblocked by a log write */
}


																					// A function to dump everything in buffer when you require it
void Logger_StreamUART(LogLevel_t level,
                       LogEventID_t event_id,
                       uint32_t payload)
{
    char row[UART_ROW_MAX];
    char *end = format_row(row, LOG_NOW(), (uint32_t)level, (uint32_t)event_id, payload);

    Logger_UART_Transmit((const uint8_t *)row, (uint16_t)(end - row));
}


																					// A function that stores the logs in buffer and show properly to debug afterwards
void Logger_DumpUART(void)
{
    char buf[UART_ROW_BUF_SIZE];
    char *p = buf;

    uint32_t i;
    uint32_t snapshot_count;
    uint32_t snapshot_tail;

    if (s_log.mutex == NULL) {
        return;
    }

    if (in_handler_mode() != 0u)
    {
        /* Exception context: no mutex allowed; we are about to halt anyway */
        snapshot_count = s_log.count;
        snapshot_tail  = s_log.tail;
    }
    else
    {
        if (xSemaphoreTake(s_log.mutex,
                           pdMS_TO_TICKS(LOG_MUTEX_TIMEOUT_MS)) != pdTRUE)
        {
            return;
        }

        snapshot_count = s_log.count;
        snapshot_tail  = s_log.tail;

        xSemaphoreGive(s_log.mutex);
    }

    uart_send_str("#DUMP\r\n");

    for (i = 0; i < snapshot_count; i++)
    {
        const LogEntry_t *e = &s_log.buffer[(snapshot_tail + i) & LOG_BUF_MASK];

        p = format_row(p, e->timestamp, e->level, e->event_id, e->payload);

        /* Send a whole batch per HAL call instead of one call per row */
        if ((uint32_t)(p - buf) > (UART_ROW_BUF_SIZE - UART_ROW_MAX)) {
            Logger_UART_Transmit((const uint8_t *)buf, (uint16_t)(p - buf));
            p = buf;
        }
    }

    if (p != buf) {
        Logger_UART_Transmit((const uint8_t *)buf, (uint16_t)(p - buf));
    }

    uart_send_str("#END\r\n");
}


																			// Set the minimum level
void Logger_SetMinLevel(LogLevel_t level)
{
    s_log.min_level = level;
}

																			// Tell how many valid logs are currently stored
uint32_t Logger_GetCount(void)
{
    return s_log.count;
}

																			// Tell how many logs have been overwritten
uint32_t Logger_GetOverflowCount(void)
{
    return s_log.overflow_count;
}

																			// Tell how many logs were lost to mutex contention (never made it into the buffer)
uint32_t Logger_GetDroppedCount(void)
{
    return s_log.dropped_count;
}

																			// Restart the log buffer
void Logger_Clear(void)
{
    if (s_log.mutex == NULL) {
        return;
    }

    if (xSemaphoreTake(s_log.mutex,
                       pdMS_TO_TICKS(LOG_MUTEX_TIMEOUT_MS)) == pdTRUE)
    {
        s_log.head           = 0u;
        s_log.tail           = 0u;
        s_log.count          = 0u;
        s_log.overflow_count = 0u;
        s_log.dropped_count  = 0u;
        xSemaphoreGive(s_log.mutex);
    }
}
