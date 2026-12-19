#!/usr/bin/env python3
"""Fail on word/long accesses to odd absolute RAM addresses.

The 68000 traps ADDRESS ERROR on any word or long access at an odd
address. GCC on m68k can emit one for (int16_t)(fx_value >> 8) read
straight from memory: on big-endian the truncated result is the word
at address+1. That crashed the training ball capture on its first
simulated step (movew ball+1). Host tests cannot see 68000 codegen,
so build.sh runs this over the objdump of the linked ROM.

Only absolute RAM operands (e0ff...., the form this linker emits
for work RAM) are judged. Register
indirect operands are skipped: the base register may itself be odd,
making an odd displacement even in effect. lea/pea compute an
address without accessing it, so they are not flagged.
"""
import re
import sys

WORD_LONG_OPS = re.compile(
    r"^(move[wl]|movea[wl]|add[wl]|sub[wl]|cmp[wl]|and[wl]|or[wl]|"
    r"eor[wl]|tst[wl]|clr[wl]|neg[wl]|not[wl]|addq[wl]|subq[wl]|"
    r"movem[wl]|muls|mulu|divs|divu)$")
LINE = re.compile(r"^\s*([0-9a-f]+):\t[0-9a-f ]+\t(\S+)\s+(.*)$")
ABS_RAM = re.compile(r"\be0ff([0-9a-f]{4})\b")


def main():
    bad = []
    for line in sys.stdin:
        m = LINE.match(line)
        if not m:
            continue
        addr, op, args = m.groups()
        if not WORD_LONG_OPS.match(op):
            continue
        for low in ABS_RAM.findall(args):
            if int(low, 16) & 1:
                bad.append((addr, op, args.strip()))
    for addr, op, args in bad:
        print("odd-address %s at %s: %s %s" % (op, addr, op, args))
    if bad:
        print("check_alignment FAIL: %d odd-address accesses" % len(bad))
        return 1
    print("check_alignment PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
