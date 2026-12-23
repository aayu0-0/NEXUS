# NEXUS

A fault-injection framework for **STM32 + FreeRTOS** that deliberately triggers real-time failures and records what the system did as a structured event log, dumped over UART as CSV.

> Status: all 10 scenarios verified on an STM32F401CCU6 board over ST-Link/SWD. HardFault decode and cycle timing added and verified in December 2026.

## Why this exists

RTOS bugs such as priority inversion, task starvation and stack overflow are timing problems. They are hard to reproduce and harder to prove. NEXUS makes them repeatable: each fault is injected on purpose and logged as a timestamped event, so you can see what happened and when.

This matters wherever a frozen task or missed deadline is unacceptable, such as automotive, medical and industrial controllers.

## Features

- **10 fault scenarios**, selected at run time from the PC (no rebuild)
- **Ring-buffer event logger** (`Logger.h` / `Logger.c`): 512 entries, fixed event IDs, mutex-protected from tasks, interrupt-safe from ISRs
- **Automatic dump**: every `LVL_FAULT` entry dumps the whole buffer over UART2 as CSV
- **Deterministic starvation**: `EVT_PI_STARVATION` fires because a medium-priority task permanently hogs the CPU while the low-priority task holds the resource (the low task's work is a fixed loop count, not a time check)
- **Priority-inheritance switch**: tick it in the control panel to run scenario 9 with a mutex and compare the wait

Timestamps are in **milliseconds** (`HAL_GetTick`) by default. Define `LOG_TIMESTAMP_CYCLES=1` to log DWT CPU cycles instead (84 MHz, wraps every ~51 s).

## Hardware and toolchain

| Item | Value |
|---|---|
| MCU | STM32F401CCU6, 84 MHz (HSI + PLL) |
| RTOS | FreeRTOS kernel V10.3.1 via CMSIS-RTOS v2, heap_4, 20 KB heap, 1 kHz tick |
| IDE / toolchain | STM32CubeIDE, arm-none-eabi-gcc (CubeMX project `Logging.ioc`) |
| Output | USART2, 115200 8N1, TX = PA2, RX = PA3 |

## Fault scenarios

Pick the scenario by number in the control panel (see *Running over ST-Link*).

| # | Scenario | Terminal event | What it demonstrates |
|---|---|---|---|
| 1 | Stack overflow | `EVT_STACK_OVERFLOW` (0x12) | Runaway recursion caught by the FreeRTOS stack check; `EVT_STACK_WARNING` precedes it |
| 2 | Queue overflow | `EVT_QUEUE_OVERFLOW` (0x31) | Producer fills a queue nobody drains; messages are dropped |
| 3 | Memory exhaustion | `EVT_MEM_ALLOC_FAIL` (0x20) | Sustained `EVT_LOW_HEAP` phase, then `pvPortMalloc()` fails |
| 4 | Task creation failure | `EVT_TASK_CREATE_FAIL` (0x30) | Dummy tasks eat the heap until `xTaskCreate()` fails |
| 5 | Comm timeout | `EVT_COMM_ERROR` (0x41) | Mock bus dies; retries (`EVT_COMM_TIMEOUT`) then declared fault |
| 6 | Watchdog timeout (software) | `EVT_WDT_TIMEOUT` (0x04) | Entry task hangs, software timer watchdog fires |
| 7 | Watchdog reset (hardware IWDG) | `EVT_WDT_HW_RESET` (0x05) | Real IWDG reset; reported on the next boot from `RCC_CSR` |
| 8 | HardFault | `EVT_HARD_FAULT` (0x10) | NULL function-pointer call; logs PC, LR, HFSR, BFAR (when valid) and CFSR |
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
3. Flash with an ST-Link and end the debug session. (A USB-serial adapter on PA2 at 115200 8N1 also shows the dumps, but is not needed.)
4. Select a scenario from the control panel (see *Running over ST-Link*).
5. The log appears in the control panel as the scenario runs. Scenario 9 with inheritance has no fault.

## HardFault decode

Before `EVT_HARD_FAULT`, the handler logs `EVT_HF_PC`, `EVT_HF_LR`, `EVT_HF_HFSR` and, when valid, `EVT_HF_BFAR` (IDs `0x13`-`0x16`). If the stacked frame is unusable it logs `EVT_HF_BAD_SP` (`0x17`) instead of PC and LR. The decoder names the addresses from the `.elf`:

`python tools/nexus_decode.py capture.log -e path/to/firmware.elf`

![HardFault decode in the control panel](NEXUS/Screenshots/gui_hardfault.png)

## Priority inversion: cycle timing

With inheritance on, `EVT_PI_WAIT_CYCLES` (`0x65`) records the wait in DWT cycles. To repeat the run and get min, average and max:

`python tools/nexus_bench.py path/to/firmware.elf -n 10`

## Priority inversion: measured result

Scenario 9, time the High task waits for the resource held by Low while Med hogs the CPU:

| Priority inheritance | High task wait | Outcome |
|---|---|---|
| Off | Not acquired within 5000 ms (its timeout) | `EVT_PI_STARVATION` |
| On | 159.19 ms (13,372,002 cycles at 84 MHz) | Acquired, no fault |

With inheritance on, 10 of 10 runs from reset gave the same cycle count. The wait is mostly the time Low needs to finish its fixed workload, so it is not the overhead of inheritance itself.

## Author

Aayush Sardana, [@aayu0-0](https://github.com/aayu0-0)

## Running over ST-Link (no UART cable)

1. `pip install pyocd`
2. Flash the firmware, then end the debug session.
3. `python tools/nexus_gui.py`, choose the built `.elf`, Connect, pick a scenario, Run.

Scenarios are selected at run time. The board stays idle until it gets one.
