"""NEXUS over ST-Link/SWD: pick a scenario and read the RAM log with pyocd."""
import struct
import time

from elftools.elf.elffile import ELFFile

BKP0R = 0x40002850
CMD_MAGIC = 0x4E580000
ENTRY = struct.Struct("<IBBI")          # LogEntry_t: time, level, event, payload
SLOTS = 512                             # LOG_BUFFER_SIZE
HEADER = SLOTS * ENTRY.size             # offset of head, tail, count, ...
BOOT_WAIT_S = 0.5


class Elf:
    def __init__(self, path):
        with open(path, "rb") as fh:
            elf = ELFFile(fh)
            symtab = elf.get_section_by_name(".symtab")
            found = symtab and symtab.get_symbol_by_name("s_log")
            if not found:
                raise RuntimeError("s_log not found: is this the NEXUS .elf?")
            self.s_log = found[0]["st_value"]
            if not HEADER + 24 <= found[0]["st_size"] <= HEADER + 32:
                raise RuntimeError("s_log size differs: was LOG_BUFFER_SIZE changed?")
            self.flash = [(s["p_paddr"], s.data()) for s in elf.iter_segments()
                          if s["p_type"] == "PT_LOAD" and s["p_filesz"]
                          and 0x08000000 <= s["p_paddr"] < 0x08100000]


class Board:
    def __init__(self, target, elf):
        self.target, self.elf = target, elf
        self.scenario = None
        self.restart()

    def restart(self):
        """Forget what was read, so the next poll fetches the whole buffer."""
        self.boots = [[]]
        self.seen = 0               # entries read from the current boot
        self.last = b""             # raw copy of the newest one
        self.lost = self.dropped = 0

    def check_image(self):
        for addr, data in self.elf.flash:
            if bytes(self.target.read_memory_block8(addr, len(data))) != data:
                raise RuntimeError("Flash does not match this .elf. Flash the board "
                                   "with this exact build, or choose the right file.")

    def reset(self):
        from pyocd.core.target import Target
        self.target.reset(Target.ResetType.SYSRESETREQ)
        time.sleep(BOOT_WAIT_S)

    def select(self, number, inherit):
        # The first reset gives an idle boot, which enables backup-domain writes.
        self.reset()
        value = CMD_MAGIC | (int(bool(inherit)) << 8) | number
        self.target.write32(BKP0R, value)
        self.target.flush()
        if self.target.read32(BKP0R) != value:
            raise RuntimeError("BKP0R write did not stick: is the new firmware running?")
        self.reset()
        self.scenario = (number, int(bool(inherit)))
        self.restart()

    def _header(self):
        head, tail, count, overflow, dropped, mutex = self.target.read_memory_block32(
            self.elf.s_log + HEADER, 6)
        total = overflow + count
        valid = (mutex != 0 and count <= SLOTS and tail < SLOTS
                 and head == (tail + count) % SLOTS == total % SLOTS)
        return (total, dropped) if valid else None

    def _read(self, first, end):
        """Raw entries numbered first..end-1 (at most SLOTS of them)."""
        out = bytearray()
        while first < end:
            slot = first % SLOTS
            n = min(end - first, SLOTS - slot)
            out += bytes(self.target.read_memory_block8(
                self.elf.s_log + slot * ENTRY.size, n * ENTRY.size))
            first += n
        return bytes(out)

    def poll(self):
        """Collect new log entries without halting the core. True if any."""
        header = self._header()
        if header is None:          # still booting, or caught mid-update
            return False
        total, dropped = header
        rebooted = total < self.seen or (
            0 < self.seen and total - self.seen < SLOTS
            and self._read(self.seen - 1, self.seen) != self.last)
        seen = 0 if rebooted else self.seen
        first = max(seen, total - SLOTS)
        raw = self._read(first, total)
        after = self._header()
        if after is None or after[0] < total:
            return False            # reset during the read: try again
        keep = first if after[0] == total else max(first, after[0] - SLOTS + 1)
        keep = min(keep, total)
        raw = raw[(keep - first) * ENTRY.size:]
        if rebooted and self.boots[-1]:
            self.boots.append([])
        self.lost += keep - seen
        self.seen, self.dropped = total, dropped
        if raw:
            self.last = raw[-ENTRY.size:]
            self.boots[-1] += [e for e in ENTRY.iter_unpack(raw) if e[1] <= 4]
        return bool(raw)

    def text(self):
        """The capture in the same text format nexus_decode.py already reads."""
        lines = ["#RUN %d %d" % self.scenario] if self.scenario else []
        for rows in (b for b in self.boots if b):
            lines += ["#BOOT", "#DUMP"]
            lines += ["%d,%d,%d,%d" % row for row in rows]
            lines.append("#END")
        return "".join(line + "\n" for line in lines)
