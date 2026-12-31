#!/usr/bin/env python3
"""Builds the PlayStation disc image: the program, SYSTEM.CNF and the
player's DOS game data, with mkpsxiso."""
import argparse
import os
import re
import subprocess
import sys
from xml.sax.saxutils import quoteattr

# What the game reads from its folder: ISO 9660 level 1 names only.
NAME = re.compile(r"^[A-Z0-9_]{1,8}(\.[A-Z0-9_]{1,3})?$")


def entries(directory):
    files = []
    for name in sorted(os.listdir(directory)):
        path = os.path.join(directory, name)
        if os.path.isfile(path) and NAME.match(name.upper()):
            files.append((name.upper(), os.path.abspath(path)))
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mkpsxiso", required=True)
    parser.add_argument("--program", required=True)
    parser.add_argument("--system", required=True)
    parser.add_argument("--data", required=True, help="the DOS game's folder")
    parser.add_argument("--arguments", default="", help="the game's command line")
    parser.add_argument("--extra", action="append", default=[],
                        help="another file for the disc's top folder")
    parser.add_argument("--name", default="wc1",
                        help="the image's name: wc1 or wc2")
    parser.add_argument("--folder", default="GAMEDAT",
                        help="the folder of the data that holds the game's "
                        "files, and its name on the disc")
    parser.add_argument("--output", required=True)
    options = parser.parse_args()

    gamedat = None
    for name in os.listdir(options.data):
        if name.upper() == options.folder.upper():
            gamedat = os.path.join(options.data, name)
    if gamedat is None:
        sys.exit("No %s in %s" % (options.folder, options.data))

    # The console starts the program SYSTEM.CNF names.
    program = options.name.upper() + ".EXE"
    with open(options.system) as stream:
        system_text = stream.read().replace("WC1.EXE", program)
    system = os.path.join(options.output, "SYSTEM.CNF")
    with open(system, "w") as stream:
        stream.write(system_text)

    lines = [
        '<?xml version="1.0" encoding="UTF-8"?>',
        '<iso_project image_name="%s.bin" cue_sheet="%s.cue">'
        % (options.name, options.name),
        '<track type="data">',
        '<identifiers system="PLAYSTATION" application="PLAYSTATION" volume="%s"/>'
        % options.name.upper(),
        '<directory_tree>',
        '<file name="SYSTEM.CNF" type="data" source=%s/>'
        % quoteattr(os.path.abspath(system)),
        '<file name=%s type="data" source=%s/>'
        % (quoteattr(program), quoteattr(os.path.abspath(options.program))),
    ]
    if options.arguments.strip():
        arguments = os.path.join(options.output, "ARGS.TXT")
        with open(arguments, "w") as stream:
            stream.write(options.arguments.strip() + "\n")
        lines.append('<file name="ARGS.TXT" type="data" source=%s/>'
                     % quoteattr(os.path.abspath(arguments)))
    for path in options.extra:
        lines.append('<file name=%s type="data" source=%s/>'
                     % (quoteattr(os.path.basename(path).upper()),
                        quoteattr(os.path.abspath(path))))
    for name, path in entries(options.data):
        if name.endswith((".CFG", ".WLD")):
            lines.append('<file name=%s type="data" source=%s/>'
                         % (quoteattr(name), quoteattr(path)))
    # The console's own start reads one sector of the top folder: the
    # game's many files are in a folder of their own.
    lines.append('<dir name=%s>' % quoteattr(options.folder.upper()))
    # The files go on the disc in this order. A folder's ORDER.TXT names
    # those the game reads first, in the order it reads them, so the
    # drive reads on from one into the next and does not seek; the rest
    # follow by name.
    files = entries(gamedat)
    order = os.path.join(gamedat, "ORDER.TXT")
    if os.path.isfile(order):
        with open(order) as stream:
            first = [line.strip().upper() for line in stream if line.strip()]
        rank = dict((name, index) for index, name in enumerate(first))
        files = [entry for entry in files if entry[0] != "ORDER.TXT"]
        files.sort(key=lambda entry: (rank.get(entry[0], len(rank)),
                                      entry[0]))
    for name, path in files:
        lines.append('<file name=%s type="data" source=%s/>'
                     % (quoteattr(name), quoteattr(path)))
    lines.append('</dir>')
    lines += ['<dummy sectors="1024"/>', '</directory_tree>',
              '</track>', '</iso_project>']

    project = os.path.join(options.output, options.name + "-disc.xml")
    with open(project, "w") as stream:
        stream.write("\n".join(lines) + "\n")
    subprocess.check_call([options.mkpsxiso, "-y", "-q", options.name + "-disc.xml"],
                          cwd=options.output)


if __name__ == "__main__":
    main()
