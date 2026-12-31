#!/usr/bin/env python3
"""Checks that the port's replacements of the game's functions took.

The game's source is built unchanged (ps1/weak.h, ps1/interpose.c and
the Makefile's renames). If the game's source moves on, a replacement
can stop applying without any error from the compiler or the linker;
this is the error.

  interpose_check.py --nm NM --objects DIR --weak ps1/weak.h --interpose OBJECT
      --wrap UNIT=NAME ... --gone SYMBOL ... --elf PROGRAM
"""
import argparse
import os
import re
import subprocess
import sys


def symbols(nm, path):
    out = subprocess.run([nm, path], check=True, capture_output=True,
                         text=True).stdout
    found = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 2:
            found[parts[-1]] = parts[-2]
    return found


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--nm", required=True)
    parser.add_argument("--objects", required=True)
    parser.add_argument("--weak", required=True)
    parser.add_argument("--interpose", required=True)
    parser.add_argument("--wrap", action="append", default=[])
    parser.add_argument("--gone", action="append", default=[])
    parser.add_argument("--elf", required=True)
    args = parser.parse_args()

    failures = []
    game = {}
    for folder, _, names in os.walk(os.path.join(args.objects, "game")):
        for name in sorted(names):
            if name.endswith(".o"):
                game[name] = symbols(args.nm, os.path.join(folder, name))
    port = symbols(args.nm, args.interpose)

    # Each replaced function or variable (nm's W or V): the game still
    # defines it, weakly, and the port defines it too.
    with open(args.weak) as source:
        weak = re.findall(r"^#pragma weak (\w+)", source.read(), re.M)
    for name in weak:
        kinds = [table[name] for table in game.values()
                 if table.get(name, "U") not in "Uwv"]
        if kinds not in (["W"], ["V"]):
            failures.append("%s: the game defines it %s, not once and weakly"
                            % (name, kinds or "nowhere"))
        if port.get(name, "U") not in ("BDR" if kinds == ["V"] else "T"):
            failures.append("%s: interpose.c does not define it" % name)

    # Each wrapped call: the unit calls the wrapper, which is there.
    for wrap in args.wrap:
        unit, name = wrap.split("=")
        if game.get(unit + ".o", {}).get(name) != "U":
            failures.append("%s.c does not call %s" % (unit, name))
        if port.get(name) != "T":
            failures.append("%s: interpose.c does not define it" % name)

    # What the replaced functions alone used is not in the program.
    program = symbols(args.nm, args.elf)
    for name in args.gone:
        if name in program:
            failures.append("%s is still in the program" % name)

    for failure in failures:
        print("Error: interposition: " + failure, file=sys.stderr)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
