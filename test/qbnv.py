#!/usr/bin/env python3
"""qbnv.py -- Q*bert's options in its NVRAM, for the tests (the bytes are
src/qbert/qbopts.h's).

    qbnv.py show FILE     the options of a 4K NVRAM (qbert.nv, the same as
                          MAME's nvram/qbert/nvram), on one line:
                          "lives 5 bonus 8000 every 14000 normal 1 coin 1 play sum ok"
    qbnv.py make FILE LIVES BONUS EVERY normal|hard COINS PLAYS [--bad-sum]
                          a new NVRAM (all $FF, as MAME starts one) with
                          these options and their sum (--bad-sum: one off)
"""
import struct
import sys

SUM, FIRST, LAST = 0x0BB1, 0x0BB3, 0x0BBC


def show(nv):
    coins, plays, lives, bonus, every, diff = struct.unpack_from("<BBHHHH", nv, FIRST)
    s = sum(nv[FIRST:LAST + 1])
    ok = s and s == struct.unpack_from("<H", nv, SUM)[0]
    hard = {0: "normal", 0x19: "hard"}.get(diff, "difficulty %#x" % diff)
    return "lives %d bonus %d every %d %s %d coin %d play sum %s" % (lives, bonus, every, hard, coins, plays,
                                                                     "ok" if ok else "BAD")


def main():
    a = sys.argv[1:]
    if len(a) == 2 and a[0] == "show":
        nv = open(a[1], "rb").read()
        if len(nv) != 4096:
            sys.exit("%s: %d bytes, not 4096" % (a[1], len(nv)))
        print(show(nv))
    elif len(a) in (8, 9) and a[0] == "make":
        nv = bytearray(b"\xff" * 4096)
        lives, bonus, every, coins, plays = int(a[2]), int(a[3]), int(a[4]), int(a[6]), int(a[7])
        struct.pack_into("<BBHHHH", nv, FIRST, coins, plays, lives, bonus, every, 0x19 if a[5] == "hard" else 0)
        s = sum(nv[FIRST:LAST + 1]) + (1 if a[8:] == ["--bad-sum"] else 0)
        struct.pack_into("<H", nv, SUM, s)
        open(a[1], "wb").write(nv)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
