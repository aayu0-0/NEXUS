#!/usr/bin/env python3
"""Run scenario 9 (with inheritance) repeatedly and report the High task wait.

Usage: python nexus_bench.py firmware.elf [-n 10]
Close the control panel and any CubeIDE debug session first.
"""
import argparse
import statistics
import time

import nexus_swd
from nexus_decode import CPU_HZ
from pyocd.core.helpers import ConnectHelper

WAIT_CYCLES = 0x65
TIMEOUT_S = 10.0


def one_run(board):
    board.select(9, 1)
    end = time.monotonic() + TIMEOUT_S
    while time.monotonic() < end:
        board.poll()
        for rows in board.boots:
            for _, _, event, payload in rows:
                if event == WAIT_CYCLES:
                    return payload
        time.sleep(0.05)
    raise RuntimeError("No EVT_PI_WAIT_CYCLES: is the new firmware flashed?")


def main():
    ap = argparse.ArgumentParser(description="Benchmark priority inheritance")
    ap.add_argument("elf")
    ap.add_argument("-n", "--runs", type=int, default=10)
    args = ap.parse_args()
    if args.runs < 1:
        ap.error("--runs must be at least 1")

    elf = nexus_swd.Elf(args.elf)
    session = ConnectHelper.session_with_chosen_probe(
        blocking=False, return_first=True,
        options={"target_override": "cortex_m", "connect_mode": "attach",
                 "resume_on_disconnect": True})
    if session is None:
        raise SystemExit("No ST-Link found")

    results = []
    with session:
        board = nexus_swd.Board(session.target, elf)
        board.check_image()
        for i in range(1, args.runs + 1):
            cycles = one_run(board)
            results.append(cycles)
            print(f"run {i:>2}: {cycles} cycles = {cycles * 1e3 / CPU_HZ:.3f} ms")
        board.reset()

    for name, value in (("min", min(results)), ("avg", statistics.mean(results)),
                        ("max", max(results))):
        print(f"{name}: {value:.0f} cycles = {value * 1e3 / CPU_HZ:.3f} ms")


if __name__ == "__main__":
    main()
