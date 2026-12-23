#!/usr/bin/env python3
"""Offline decoder for NEXUS captures.

Usage: python nexus_decode.py capture.log [-o decoded.csv]
"""
import argparse
import csv
import re
import shutil
import subprocess

SCENARIOS = {
    1: "Stack overflow", 2: "Queue overflow", 3: "Memory exhaustion",
    4: "Task creation failure", 5: "Comm timeout",
    6: "Watchdog timeout (software)", 7: "Watchdog reset (IWDG)",
    8: "HardFault", 9: "Priority inversion", 10: "Fault chain",
}
LEVELS = ["DEBUG", "INFO", "WARN", "ERROR", "FAULT"]
# event id: (name, payload description)
EVENTS = {
    0x01: ("WDG_RESET", "value"), 0x02: ("BOOT", ""),
    0x03: ("WDT_KICK", "kick count"), 0x04: ("WDT_TIMEOUT", "kicks before timeout"),
    0x05: ("WDT_HW_RESET", "RCC_CSR"), 0x10: ("HARD_FAULT", "CFSR"),
    0x11: ("ASSERT_FAIL", "value"), 0x12: ("STACK_OVERFLOW", "recursion depth"),
    0x13: ("HF_PC", "address"), 0x14: ("HF_LR", "address"),
    0x15: ("HF_HFSR", "HFSR"), 0x16: ("HF_BFAR", "address"),
    0x17: ("HF_BAD_SP", "SP"),
    0x20: ("MEM_ALLOC_FAIL", "successful allocations"),
    0x21: ("LOW_HEAP", "free heap bytes"),
    0x30: ("TASK_CREATE_FAIL", "count/stage"), 0x31: ("QUEUE_OVERFLOW", "dropped messages"),
    0x32: ("TASK_START", "cycle"), 0x33: ("TASK_END", "cycle"),
    0x34: ("STACK_WARNING", "words left"), 0x35: ("TASK_CREATE_OK", "tasks created"),
    0x40: ("COMM_TIMEOUT", "attempt"), 0x41: ("COMM_ERROR", "total attempts"),
    0x60: ("PI_LOW_ACQUIRED", ""), 0x61: ("PI_LOW_RELEASED", ""),
    0x62: ("PI_HIGH_WAITING", ""), 0x63: ("PI_HIGH_ACQUIRED", "wait ms"),
    0x64: ("PI_STARVATION", "wait ms"),
    0x65: ("PI_WAIT_CYCLES", "wait cycles"),
}
CFSR_BITS = {
    0: "IACCVIOL", 1: "DACCVIOL", 3: "MUNSTKERR", 4: "MSTKERR", 5: "MLSPERR",
    7: "MMARVALID", 8: "IBUSERR", 9: "PRECISERR", 10: "IMPRECISERR",
    11: "UNSTKERR", 12: "STKERR", 13: "LSPERR", 15: "BFARVALID",
    16: "UNDEFINSTR", 17: "INVSTATE", 18: "INVPC", 19: "NOCP",
    24: "UNALIGNED", 25: "DIVBYZERO",
}
CPU_HZ = 84_000_000
HFSR_BITS = {1: "VECTTBL", 30: "FORCED", 31: "DEBUGEVT"}
CSR_BITS = {25: "BOR", 26: "PIN", 27: "POR", 28: "SOFTWARE",
            29: "IWDG", 30: "WWDG", 31: "LOW_POWER"}
ROW = re.compile(r"^(\d+),([0-4]),(\d+),(\d+)$")
FIELDS = ["boot", "time_ms", "level", "event", "payload", "meaning"]


def bit_names(value, table):
    return "|".join(n for b, n in table.items() if value >> b & 1) or "none"


def symbolize(address, elf):
    """'function (file:line)' for a code address, using the .elf."""
    address &= ~1                                   # drop the Thumb bit
    if not 0x08000000 <= address < 0x08100000:
        return "not in flash"
    if not elf:
        return "no .elf"
    tool = shutil.which("arm-none-eabi-addr2line")
    if tool:
        out = subprocess.run([tool, "-f", "-s", "-e", elf, hex(address)],
                             capture_output=True, text=True).stdout.split("\n")
        if len(out) >= 2 and out[0] != "??":
            return f"{out[0]} ({out[1]})"
    try:                                            # fallback: symbol table only
        from elftools.elf.elffile import ELFFile
        with open(elf, "rb") as fh:
            for sym in ELFFile(fh).get_section_by_name(".symtab").iter_symbols():
                start = sym["st_value"] & ~1
                if (sym["st_info"]["type"] == "STT_FUNC"
                        and start <= address < start + sym["st_size"]):
                    return f"{sym.name}+0x{address - start:X}"
    except (ImportError, OSError):
        pass
    return "unknown"


def meaning(event, payload, elf=None):
    label = EVENTS.get(event, ("", "value"))[1]
    if not label:
        return ""
    if event == 0x10:
        return f"CFSR=0x{payload:08X} ({bit_names(payload, CFSR_BITS)})"
    if event == 0x13:                   # stacked PC is the faulting instruction
        return f"PC=0x{payload:08X} {symbolize(payload, elf)}"
    if event == 0x14:                   # step back into the calling instruction
        where = symbolize((payload & ~1) - 2, elf)
        return f"LR=0x{payload:08X} {where}"
    if event == 0x15:
        return f"HFSR=0x{payload:08X} ({bit_names(payload, HFSR_BITS)})"
    if event in (0x16, 0x17):
        return f"{label}=0x{payload:08X}"
    if event == 0x65:
        return f"wait: {payload} cycles = {payload * 1e6 / CPU_HZ:.1f} us"
    if event == 0x05:
        return f"reset flags: {bit_names(payload, CSR_BITS)}"
    return f"{label}: {payload}"


def merge(have, new):
    """Append a dump to the rows already seen, dropping the repeated part."""
    for start in range(len(have) + 1):
        overlap = len(have) - start
        if overlap <= len(new) and have[start:] == new[:overlap]:
            return have + new[overlap:]
    return have + new


def decode(text, elf=None):
    """Return (scenario, inherit, rows). scenario is None if not recorded."""
    scenario, inherit = None, 0
    boots = [[]]          # merged raw rows, one list per boot
    dump = []

    def flush():
        boots[-1] = merge(boots[-1], dump)
        dump.clear()

    for line in text.splitlines():
        line = line.strip()
        match = ROW.match(line)
        if match:
            dump.append(tuple(int(x) for x in match.groups()))
        elif line.startswith("#RUN "):
            parts = line.split()
            if len(parts) == 3 and parts[1].isdigit() and parts[2].isdigit():
                scenario, inherit = int(parts[1]), int(parts[2])
        elif line in ("#BOOT", "#DUMP", "#END"):
            flush()
            if line == "#BOOT" and boots[-1]:
                boots.append([])
    flush()

    rows = []
    for boot, raw in enumerate((b for b in boots if b), 1):
        for ts, level, event, payload in raw:
            rows.append({
                "boot": boot, "time_ms": ts, "level": LEVELS[level],
                "event": EVENTS.get(event, (f"0x{event:02X}",))[0],
                "payload": payload, "meaning": meaning(event, payload, elf),
            })
    return scenario, inherit, rows


def title(scenario, inherit):
    if scenario is None:
        return "Scenario not recorded"
    name = SCENARIOS.get(scenario, "?")
    if scenario == 9:
        name += " (with inheritance)" if inherit else " (no inheritance)"
    return f"{scenario}. {name}"


def summary(rows):
    faults = [r for r in rows if r["level"] == "FAULT"]
    warns = sum(r["level"] == "WARN" for r in rows)
    text = f"{len(rows)} events, {warns} warnings, {len(faults)} faults"
    if faults:
        f = faults[0]
        text += f"; first fault {f['event']} at {f['time_ms']} ms"
    return text


def write_csv(path, rows):
    with open(path, "w", newline="", encoding="utf-8") as fh:
        writer = csv.DictWriter(fh, FIELDS)
        writer.writeheader()
        writer.writerows(rows)


def main():
    ap = argparse.ArgumentParser(description="Decode a NEXUS capture")
    ap.add_argument("capture")
    ap.add_argument("-e", "--elf", help="the flashed .elf, to name PC and LR")
    ap.add_argument("-o", "--output", help="write decoded CSV here")
    args = ap.parse_args()

    with open(args.capture, encoding="utf-8", errors="replace") as fh:
        scenario, inherit, rows = decode(fh.read(), args.elf)

    print(title(scenario, inherit))
    for r in rows:
        print(f"{r['boot']:>2} {r['time_ms']:>8}  {r['level']:<5} "
              f"{r['event']:<18} {r['meaning']}")
    print(summary(rows))
    if args.output:
        write_csv(args.output, rows)


if __name__ == "__main__":
    main()
