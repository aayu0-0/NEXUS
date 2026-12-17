# NEXUS

A fault-injection framework for **STM32 + FreeRTOS** that deliberately triggers real-time failures and records what the system did as a structured event log, dumped over UART as CSV.

> Status: work in progress. All 10 fault scenarios build and are implemented; the priority-inheritance comparison (`PI_USE_INHERITANCE`) is ready to run and still needs measured results.

## Why this exists

RTOS bugs such as priority inversion, task starvation and stack overflow are timing problems. They are hard to reproduce and harder to prove. NEXUS makes them repeatable: each fault is injected on purpose and logged as a timestamped event, so you can see what happened and when.

This matters wherever a frozen task or missed deadline is unacceptable, such as automotive, medical and industrial controllers.

## Features

- **10 fault scenarios**, one selected per build (`Core/Inc/nexus_app.h`)
- **Ring-buffer event logger** (`Logger.h` / `Logger.c`): 512 entries, fixed event IDs, mutex-protected from tasks, interrupt-safe from ISRs
- **Automatic dump**: every `LVL_FAULT` entry dumps the whole buffer over UART2 as CSV
- **Deterministic starvation**: `EVT_PI_STARVATION` fires because a medium-priority task permanently hogs the CPU while the low-priority task holds the resource (the low task's work is a fixed loop count, not a time check)
- **Priority-inheritance switch**: build with `PI_USE_INHERITANCE=1` to run the same scenario with a mutex and compare the wait

Timestamps are in **milliseconds** (`HAL_GetTick`) by default. Define `LOG_TIMESTAMP_CYCLES=1` to log DWT CPU cycles instead (84 MHz, wraps every ~51 s).

## Hardware and toolchain

| Item | Value |
|---|---|
| MCU | STM32F401CCU6, 84 MHz (HSI + PLL) |
| RTOS | FreeRTOS kernel V10.3.1 via CMSIS-RTOS v2, heap_4, 20 KB heap, 1 kHz tick |
| IDE / toolchain | STM32CubeIDE, arm-none-eabi-gcc (CubeMX project `Logging.ioc`) |
| Output | USART2, 115200 8N1, TX = PA2, RX = PA3 |

## Fault scenarios

Set `NEXUS_SCENARIO` in `Core/Inc/nexus_app.h` (or as a compiler define) to the number below.

| # | Scenario | Terminal event | What it demonstrates |
|---|---|---|---|
| 1 | Stack overflow | `EVT_STACK_OVERFLOW` (0x12) | Runaway recursion caught by the FreeRTOS stack check; `EVT_STACK_WARNING` precedes it |
| 2 | Queue overflow | `EVT_QUEUE_OVERFLOW` (0x31) | Producer fills a queue nobody drains; messages are dropped |
| 3 | Memory exhaustion | `EVT_MEM_ALLOC_FAIL` (0x20) | Sustained `EVT_LOW_HEAP` phase, then `pvPortMalloc()` fails |
| 4 | Task creation failure | `EVT_TASK_CREATE_FAIL` (0x30) | Dummy tasks eat the heap until `xTaskCreate()` fails |
| 5 | Comm timeout | `EVT_COMM_ERROR` (0x41) | Mock bus dies; retries (`EVT_COMM_TIMEOUT`) then declared fault |
| 6 | Watchdog timeout (software) | `EVT_WDT_TIMEOUT` (0x04) | Entry task hangs, software timer watchdog fires |
| 7 | Watchdog reset (hardware IWDG) | `EVT_WDT_HW_RESET` (0x05) | Real IWDG reset; reported on the next boot from `RCC_CSR` |
| 8 | HardFault | `EVT_HARD_FAULT` (0x10) | NULL function-pointer call; payload = CFSR |
| 9 | Priority inversion | `EVT_PI_STARVATION` (0x64) | Low holds the resource, Med hogs the CPU, High starves (no inheritance) |
| 10 | Fault chain | `EVT_WDT_TIMEOUT` (0x04) | Comm failure, queue backup, memory pressure, watchdog kill, in one run |

## Event log format

Each entry is `timestamp_ms,level,event_id,payload`, one per line, sent on USART2 (levels: 0 debug, 1 info, 2 warn, 3 error, 4 fault). Event IDs are defined in `Logger.h`; priority-inversion events use `0x60`-`0x64`. The buffer is dumped in full on every fault, so a run with several faults repeats earlier rows.

## Project structure

```
NEXUS/                      (repo root)
├── NEXUS/                  (CubeIDE project)
│   ├── Core/
│   │   ├── Inc/            Logger.h, nexus_app.h, fault_*.h
│   │   └── Src/            Logger.c, nexus_app.c, fault_*.c, main.c, freertos.c
│   ├── Logging.ioc
│   └── STM32F401CCUX_FLASH.ld
├── README.md
└── .gitignore
```

## Build and run

1. Clone: `git clone https://github.com/aayu0-0/NEXUS.git`
2. In STM32CubeIDE: File > Import > Existing Projects into Workspace, select the repo, then build.
3. Pick a scenario in `Core/Inc/nexus_app.h` (`NEXUS_SCENARIO`).
4. Flash, connect a USB-serial adapter (adapter RX to PA2, GND to GND), open a terminal at 115200 8N1 and reset the board.
5. The log appears when the fault fires. Scenario 9 with `PI_USE_INHERITANCE=1` has no fault and dumps once after High acquires.

## Next milestone

Measure how long the High task waits in scenario 9, without and with priority inheritance (`PI_USE_INHERITANCE=0` and `1`), and publish both results here.

## Author

Aayush Sardana, [@aayu0-0](https://github.com/aayu0-0)
