#!/usr/bin/env python3
"""Writes, from RetroVega's generated header (src/rvhooks.h), the lists
its split screen needs of the game's fixed block: the tables with an entry
a slot (rvslots.h), and the bytes that are a player's own (rvplayer.h)."""
import argparse
import re
import sys

# A pilot's own of the fixed block: the stick, the target, the damage to
# their systems and cockpit.
PLAYER = ["steerInput", "playerTarget", "systemDamage", "cockpitDamage",
          "rvCockpitDamage", "vduStatus10WhenPlayerHitsSmth"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--header", required=True)
    parser.add_argument("--slots", required=True)
    parser.add_argument("--player", required=True)
    options = parser.parse_args()

    text = open(options.header).read()
    count = int(re.search(r"#define RV_SLOTS (\d+)", text).group(1))
    sizes = dict(re.findall(r"#define (\w+)_SIZE\s+(\d+)", text))
    places = {}
    slots = []
    for name, offset, rest in re.findall(
            r"#define (\w+)\s+\(?\*?RV_AT\([^,]+, (0x[0-9A-Fa-f]+)\)\)?(.*)",
            text):
        places[name] = int(offset, 16)
        each = re.search(r"/\* %d x (\d+) bytes" % count, rest)
        if "[%d]" % count in rest:
            if name not in sizes:
                sys.exit("no size for " + name)
            slots.append((name, int(offset, 16), int(sizes[name])))
        elif each:
            slots.append((name, int(offset, 16), int(each.group(1))))
    if len(slots) < 30:
        sys.exit("the slots' tables were not found in " + options.header)
    with open(options.slots, "w") as stream:
        for name, offset, size in slots:
            stream.write("    { 0x%04x, %d }, /* %s */\n" % (offset, size, name))
    with open(options.player, "w") as stream:
        for name in PLAYER:
            if name not in places:
                sys.exit("no " + name + " in " + options.header)
            size = sizes.get(name)
            if size is None:
                match = re.search(r"#define %s\s.*/\* 1 x (\d+) bytes" % name,
                                  text)
                size = match.group(1) if match else None
            if size is None:
                sys.exit("no size for " + name)
            stream.write("    { 0x%04x, %d }, /* %s */\n"
                         % (places[name], int(size), name))


if __name__ == "__main__":
    main()
