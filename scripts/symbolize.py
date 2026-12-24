#!/usr/bin/env python3
"""Names the functions in the crash report of a Windows build.

    scripts/symbolize.py loompixel.crash.log LoomPixel.map

The map belongs to exactly one build: it is the artifact LoomPixel-windows-x64-map of the
run that made the MSI. Names are shown readable if llvm-undname is installed.
"""

import bisect
import re
import shutil
import subprocess
import sys


def functions(path):
    """(offset in the module, name), sorted."""
    base = None
    found = []
    with open(path, encoding="utf-8", errors="replace") as lines:
        for line in lines:
            if base is None:
                if match := re.search(r"Preferred load address is ([0-9a-fA-F]+)", line):
                    base = int(match[1], 16)
                continue
            if match := re.match(r"\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\b", line):
                address = int(match[2], 16)
                if address >= base:
                    found.append((address - base, match[1]))
    return sorted(found)


def readable(name):
    tool = shutil.which("llvm-undname")
    if not tool or not name.startswith("?"):
        return name
    text = subprocess.run([tool, name], capture_output=True, text=True, check=False).stdout.split("\n")
    return next((line for line in text[1:] if line.strip()), name)


def symbolize(lines, known, module="LoomPixel.exe"):
    offsets = [offset for offset, _ in known]
    for line in lines:
        line = line.rstrip()
        if (match := re.match(rf"\s+{re.escape(module)}\+0x([0-9a-fA-F]+)$", line)) and known:
            offset = int(match[1], 16)
            index = bisect.bisect_right(offsets, offset) - 1
            if index >= 0:
                line += f"  {readable(known[index][1])} + 0x{offset - offsets[index]:x}"
        yield line


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], encoding="utf-8", errors="replace") as report:
        for shown in symbolize(report, functions(sys.argv[2])):
            print(shown)
