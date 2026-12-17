#!/usr/bin/env python3
"""Checks that the IRAM-safe interrupt handlers reach nothing that lives in flash.

An interrupt registered with ESP_INTR_FLAG_IRAM also runs while the flash cache
is off (every write to NVS or to the filesystem). If it then calls a function,
or reads a constant, that the linker left in flash, the CPU raises a CacheError
and the board restarts. Marking the handler IRAM_ATTR is not enough: a
`static inline` helper stays out of line, in flash, in a debug build (-Og).
That is how the tachometer interrupt restarted the bench board on 2026-12-13.

The check disassembles each handler of the list below in the ELF of the build
and fails if a call target or a literal points into the flash-mapped ranges.
It looks one level deep: what the handler calls must itself be IRAM-safe code
of ESP-IDF or of the ROM.

Usage: check_isr_iram.py <project dir> [<project dir> ...]
Needs the toolchain of ESP-IDF in the PATH (export.sh / export.ps1).
"""

import os
import re
import subprocess
import sys

# Handlers registered as IRAM-safe, per project (name as it appears in the
# symbol, without namespace or arguments). A project with none is not checked.
HANDLERS = {
    "motherBoard": ["fanTachIsr", "_drdy_isr_static", "isr_trampoline"],
    "Display_HMI": [],
}

PREFIX = "xtensa-esp32s3-elf-"

# ESP32-S3: instructions and constants read through the flash cache.
FLASH_RANGES = (
    (0x42000000, 0x44000000, "flash code"),
    (0x3C000000, 0x3E000000, "flash constants"),
)

CALL_RE = re.compile(r"\bcall(?:0|4|8|12)\s+([0-9a-f]+)\s+<([^>]*)>")
LITERAL_RE = re.compile(r"\bl32r\s+\S+\s+[0-9a-f]+\s+<[^>]*>\s+\(([0-9a-f]+)(?:\s+<([^>]*)>)?\)")


def run(tool, *args):
    out = subprocess.run([PREFIX + tool, *args], capture_output=True, text=True, check=True)
    return out.stdout.splitlines()


def in_flash(addr):
    for low, high, what in FLASH_RANGES:
        if low <= addr < high:
            return what
    return None


def find_elf(project):
    build = os.path.join(project, "build")
    elfs = [f for f in os.listdir(build) if f.endswith(".elf")] if os.path.isdir(build) else []
    if len(elfs) != 1:
        raise SystemExit(f"{project}: expected one .elf in build/, found {len(elfs)} (build it first)")
    return os.path.join(build, elfs[0])


def check_handler(elf, name, symbols):
    matches = [s for s in symbols if re.search(r"\b" + re.escape(name) + r"\b", s[2])]
    if len(matches) != 1:
        return [f"{name}: {len(matches)} symbols with that name (renamed, or removed from the list?)"]
    start, size, shown = matches[0]
    problems = []
    if in_flash(start):
        return [f"{shown}: the handler itself is in flash (0x{start:08x}); IRAM_ATTR is missing"]
    lines = run("objdump", "-d", "-C", f"--start-address=0x{start:x}",
                f"--stop-address=0x{start + size:x}", elf)
    for line in lines:
        m = CALL_RE.search(line)
        if m and in_flash(int(m.group(1), 16)):
            problems.append(f"{shown}: calls {m.group(2)} at 0x{m.group(1)}, which is in flash")
        m = LITERAL_RE.search(line)
        if m:
            what = in_flash(int(m.group(1), 16))
            if what:
                target = m.group(2) or "an address"
                problems.append(f"{shown}: uses {target} at 0x{m.group(1)} ({what})")
    return problems


def check_project(project):
    name = os.path.basename(os.path.normpath(project))
    handlers = HANDLERS.get(name)
    if handlers is None:
        raise SystemExit(f"{project}: no entry for '{name}' in HANDLERS")
    if not handlers:
        print(f"{name}: no IRAM-safe handlers of ours, nothing to check")
        return []
    elf = find_elf(project)
    symbols = []
    for line in run("nm", "-S", "-C", elf):
        parts = line.split(None, 3)
        if len(parts) == 4 and parts[2] in "tT":
            symbols.append((int(parts[0], 16), int(parts[1], 16), parts[3]))
    problems = []
    for handler in handlers:
        found = check_handler(elf, handler, symbols)
        problems += found
        if not found:
            print(f"{name}: {handler} reaches nothing in flash")
    return problems


def main(argv):
    if len(argv) < 2:
        raise SystemExit(__doc__)
    problems = []
    for project in argv[1:]:
        problems += check_project(project)
    for p in problems:
        print("ERROR: " + p)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
