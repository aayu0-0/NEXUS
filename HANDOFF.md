# NEXUS (STM32F401CCU6, FreeRTOS fault injection) - handoff

Updated 24 Dec 2026.

## Done
- 10 scenarios, selected at run time over ST-Link/SWD (tools/nexus_gui.py)
- All 10 verified on hardware before the HardFault and timing changes
- HardFault decode: PC, LR, HFSR, BFAR (when valid), CFSR, stack pointer check
- Priority inheritance wait logged in DWT cycles; tools/nexus_bench.py

## Verified on the new build
- Scenario 8: PC=0, LR in TriggerFault_HardFault, HFSR FORCED, CFSR INVSTATE
- Scenario 9 with inheritance: 13,372,002 cycles (159.19 ms), 10 of 10 runs

## To do
- Re-run scenarios 1-7, 9 without inheritance, and 10 on the new build
- Save the GUI screenshot as tools/gui_hardfault.png
- Commit, push, check the README on GitHub

## Not tested
- EVT_HF_BFAR and EVT_HF_BAD_SP paths (no scenario triggers them)

## Decided against
- .noinit crash black box

## Run
`pip install pyocd`, build and flash (Debug), end the debug session,
`python tools/nexus_gui.py`, choose the .elf, Connect, Run.
Benchmark (GUI closed): `python tools/nexus_bench.py "NEXUS/Debug/Phase 1.elf" -n 10`
