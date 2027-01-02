#!/usr/bin/env python3
"""Makes the PlayStation disc's files for RetroVega from the game's own
build (games/retrovega/build/dos, made by its build.sh): the data files
the console can use as they are, and the ships' views repacked for a
machine with 2 MB.

The DOS game keeps a fighter's views every 6 degrees, each at 13 sizes:
5 to 10 MB a ship type, 16 MB a mission. The console's sets are made by
the game's own tool (tools/rvsprites.c there) from fewer views: the
lattice thinned to WC1's own 30 degrees (37 views a symmetric ship), at
half size (a capital ship at a quarter), which the game draws turned and
scaled as 2 x 2 (4 x 4) blocks, as its DOS block mode does."""
import argparse
import os
import shutil
import struct
import subprocess
import sys

# The game's files the console reads as the DOS build has them.
PLAIN = ["RVGAME.DAT", "RV.DAT", "RVBASE1.DAT", "BALLS.DAT", "SHAPES.DAT",
         "EXPLODE.DAT", "RVOPL.BNK"]
# The biggest rock kept of an asteroid field's ladder of sizes: a nearer
# one is drawn from it as blocks, as the game draws those past its
# biggest. The DOS file goes to 128 pixels and is 7 MB, read whole as the
# player nears a field.
ROCK_PIXELS = 32


# A room's backdrop is 640 x 400, a quarter megabyte: a second and more
# from the disc. The console shows this small copy of it at once (every
# fourth pixel of every fourth row, in the room's own palette) and draws
# the backdrop's rows over it as they come.
PREVIEW_STEP = 4


def room_previews(dat):
    """ROOMPRE.DAT: for each room of RV.DAT, in order, its two backdrops
    at a quarter of their width and height (the file's layout is the game's
    src/rvasset.h, packed)."""
    if dat[:5] != b"RVDAT":
        sys.exit("not the art's file")
    assets, directory, rooms, rooms_at = struct.unpack_from("<HIHI", dat, 10)
    room_size, = struct.unpack_from("<H", dat, 28)
    out = bytearray()
    for room in range(rooms):
        # (the room's backdrop, then the one behind a face up close: a
        # blurred picture, which the console never reads at its full
        # size)
        for which in (18, 22):
            back, = struct.unpack_from(
                "<H", dat, rooms_at + room * room_size + which)
            if back >= assets:
                sys.exit("room %d has no backdrop" % room)
            kind, flags, width, height, x, y, at, size = struct.unpack_from(
                "<BBHHhhII", dat, directory + back * 40 + 22)
            if (width, height) != (640, 400) or size != width * height:
                sys.exit("room %d's backdrop is not a plain 640 x 400"
                         % room)
            for row in range(PREVIEW_STEP // 2, height, PREVIEW_STEP):
                start = at + row * width + PREVIEW_STEP // 2
                out += dat[start:start + width:PREVIEW_STEP]
    return bytes(out)


# The deck before a launch is the fighter's picture, Kit in front of it
# and her eyes open or shut: three pictures a megabyte and a half apart
# on the disc, each band of the screen drawn from all three. On the
# console that was a minute of the drive going to and fro, the launch
# music held on one chord meanwhile. Here the three are put together as
# the game would, Kit's eyes open and shut, at a quarter of the width
# and height: two small pictures a fighter, read at once.
DECK_ROOM = 5       # src/rvasset.h RV_R_DECK
DECK_AT = 454       # RvRoom.deck
DECK_SHIPS = 8      # RV_DECK_SHIPS


def deck_previews(dat):
    """After ROOMPRE.DAT's rooms: for each of the deck's fighters (all
    RV_DECK_SHIPS, so that a fighter's place does not depend on how many
    there are), the deck with Kit's eyes open and then shut."""
    import numpy
    assets, directory, rooms, rooms_at = struct.unpack_from("<HIHI", dat, 10)
    room_size, = struct.unpack_from("<H", dat, 28)
    if room_size != 562 or rooms <= DECK_ROOM:
        sys.exit("the rooms' records are not the ones this was written for")
    deck = rooms_at + DECK_ROOM * room_size + DECK_AT
    ships = dat[deck]
    front, clip = struct.unpack_from("<HH", dat, deck + 2)
    if ships > DECK_SHIPS or dat[deck + 10] < 2:
        sys.exit("the deck is not as this was written for")

    def record(asset):
        return struct.unpack_from("<BBHHhhII", dat, directory + asset * 40 + 22)

    def paste(canvas, asset):
        kind, flags, width, height, x, y, at, size = record(asset)
        if kind != 4:
            sys.exit("the deck's %d is not a sprite" % asset)
        pixels, there = _decode_sprite(dat[at:at + size], width, height)
        for row in range(max(0, -y), min(height, 400 - y)):
            left, right = max(0, -x), min(width, 640 - x)
            on = there[row, left:right]
            canvas[y + row, x + left:x + right][on] = pixels[row, left:right][on]

    out = bytearray()
    for ship in range(DECK_SHIPS):
        if ship >= ships:
            out += bytes(2 * (640 // PREVIEW_STEP) * (400 // PREVIEW_STEP))
            continue
        plate, = struct.unpack_from("<H", dat, deck + 30 + ship * 4 + 2)
        kind, flags, width, height, x, y, at, size = record(plate)
        if (kind, width, height, x, y, size) != (3, 640, 400, 0, 0, 256000):
            sys.exit("the deck's fighter %d is not a plain 640 x 400" % ship)
        base = numpy.frombuffer(dat[at:at + size], numpy.uint8).reshape(400, 640)
        for eyes in range(2):
            canvas = base.copy()
            paste(canvas, front)
            paste(canvas, clip + eyes)
            out += canvas[PREVIEW_STEP // 2::PREVIEW_STEP,
                          PREVIEW_STEP // 2::PREVIEW_STEP].tobytes()
    return bytes(out)


# A face up close is a 300-pixel portrait with its eyes' and mouths'
# pictures: on the console it is shown at half its width and height, in
# the middle of where the full one stood. A quarter of the bytes to
# bring from the disc and to hold in memory. Only the disc's RV.DAT is
# changed: the game's own is as it was.
def _decode_sprite(payload, width, height):
    """A sprite's pixels and which of them are there (src/gfx.c's rows:
    a table of height + 1 offsets, then runs of skip, count, pixels)."""
    import numpy
    pixels = numpy.zeros((height, width), numpy.uint8)
    there = numpy.zeros((height, width), bool)
    table = struct.unpack_from("<%dL" % (height + 1), payload, 0)
    base = 4 * (height + 1)
    for row in range(height):
        at = base + table[row]
        x = 0
        while True:
            skip, count = payload[at], payload[at + 1]
            at += 2
            if not skip and not count:
                break
            x += skip
            pixels[row, x:x + count] = list(payload[at:at + count])
            there[row, x:x + count] = True
            at += count
            x += count
    return pixels, there


def _encode_sprite(pixels, there):
    """As the game's tools/rvpack.py sprite_payload."""
    height, width = pixels.shape
    rows, offsets, at = [], [], 0
    for y in range(height):
        out = bytearray()
        x = 0
        on = there[y]
        while x < width:
            skip = 0
            while x < width and not on[x]:
                x += 1
                skip += 1
            if x >= width:
                break
            count = 0
            while x + count < width and on[x + count] and count < 255:
                count += 1
            while skip > 255:
                out += bytes((255, 0))
                skip -= 255
            out += bytes((skip, count)) + bytes(pixels[y, x:x + count])
            x += count
        out += b"\0\0"
        offsets.append(at)
        rows.append(bytes(out))
        at += len(out)
    offsets.append(at)
    return struct.pack("<%dL" % (height + 1), *offsets) + b"".join(rows)


def _halve(pixels, there, x, y, colours, first):
    """The picture at (x, y) at half size: each pixel the palette's
    colour nearest the mean of the four it stands for (of those that are
    there; there itself if two or more are). The fours are those of the
    face's own grid, so that a patch lies on the face as it did. Returns
    the pixels, which are there, and the place."""
    import numpy
    height, width = pixels.shape
    x0, y0 = -(-x // 2), -(-y // 2)
    x1, y1 = (x + width) // 2, (y + height) // 2
    if x1 <= x0 or y1 <= y0:
        return (numpy.zeros((0, 0), numpy.uint8), numpy.zeros((0, 0), bool),
                x0, y0)
    cut = pixels[2 * y0 - y:2 * y1 - y, 2 * x0 - x:2 * x1 - x]
    on = there[2 * y0 - y:2 * y1 - y, 2 * x0 - x:2 * x1 - x]
    rows, columns = y1 - y0, x1 - x0
    rgb = colours[cut.astype(numpy.int32)].astype(numpy.float32)
    rgb *= on[..., None]
    total = rgb.reshape(rows, 2, columns, 2, 3).sum(axis=(1, 3))
    count = on.reshape(rows, 2, columns, 2).sum(axis=(1, 3))
    mean = total / numpy.maximum(count, 1)[..., None]
    palette = colours[first:].astype(numpy.float32)
    flat = mean.reshape(-1, 3)
    out = numpy.zeros(len(flat), numpy.uint8)
    for start in range(0, len(flat), 4096):
        part = flat[start:start + 4096]
        distance = ((part[:, None, :] - palette[None]) ** 2).sum(-1)
        out[start:start + 4096] = distance.argmin(axis=1) + first
    return out.reshape(rows, columns), count >= 2, x0, y0


def half_faces(dat):
    """RV.DAT with every person's face, eyes and mouths at half size
    (the file's layout is the game's src/rvasset.h, packed)."""
    import numpy
    if dat[:5] != b"RVDAT":
        sys.exit("not the art's file")
    assets, directory, rooms, rooms_at, people, people_at = struct.unpack_from(
        "<HIHIHI", dat, 10)
    room_size, person_size = struct.unpack_from("<HH", dat, 28)
    RECORD = "<22sBBHHhhII"
    records = [list(struct.unpack_from(RECORD, dat, directory + index * 40))
               for index in range(assets)]
    payloads = {}
    out = bytearray(dat)
    for person in range(people):
        at = people_at + person * person_size
        palpart, face, mouth0, eyes0, top = struct.unpack_from("<HHHHh", dat,
                                                               at + 10)
        if face >= assets:
            continue
        # The person's colours (a PALPART: first, count, then 6-bit RGB).
        kind, flags, w, h, x, y, where, size = records[palpart][1:]
        first, count = dat[where], dat[where + 1]
        colours = numpy.zeros((256, 3), numpy.float32)
        colours[first:first + count] = numpy.frombuffer(
            dat, numpy.uint8, count * 3, where + 2).reshape(count, 3)
        kind, flags, w, h, x, y, where, size = records[face][1:]
        if kind != 4 or face in payloads:
            continue
        # (in the middle of where the whole one stood)
        shift_x, shift_y = w // 4, h // 4
        pixels, there = _decode_sprite(dat[where:where + size], w, h)
        pixels, there, nx, ny = _halve(pixels, there, x, y, colours, first)
        payloads[face] = (_encode_sprite(pixels, there), pixels.shape[1],
                          pixels.shape[0], nx + shift_x, ny + shift_y)
        for patch in (list(range(mouth0, mouth0 + 9)) +
                      list(range(eyes0, eyes0 + 3))):
            if patch >= assets or patch in payloads:
                continue
            kind, flags, w, h, x, y, where, size = records[patch][1:]
            if kind != 3 or w == 0 or h == 0 or size != w * h:
                continue
            pixels = numpy.frombuffer(dat, numpy.uint8, size, where).reshape(
                h, w)
            pixels, there, nx, ny = _halve(pixels, numpy.ones((h, w), bool),
                                           x, y, colours, first)
            payloads[patch] = (bytes(pixels), pixels.shape[1], pixels.shape[0],
                               nx + shift_x, ny + shift_y)
        struct.pack_into("<h", out, at + 18, top // 2 + shift_y)
    # The file again: what is before the first asset as it is, then the
    # assets in the file's order, each where the last one ends.
    order = sorted(range(assets), key=lambda index: records[index][7])
    start = min(record[7] for record in records if record[8])
    body = bytearray(out[:start])
    moved = {}
    for index in order:
        name, kind, flags, w, h, x, y, where, size = records[index]
        if index in payloads:
            payload, w, h, x, y = payloads[index]
            records[index][3:7] = [w, h, x, y]
        else:
            payload = dat[where:where + size]
        # (two assets of the same bytes are kept as one)
        if index not in payloads and (where, size) in moved:
            records[index][7] = moved[where, size]
            continue
        if index not in payloads:
            moved[where, size] = len(body)
        records[index][7] = len(body)
        records[index][8] = len(payload)
        body += payload
    for index in range(assets):
        struct.pack_into(RECORD, body, directory + index * 40, *records[index])
    return bytes(body)


def thin_rocks(data, most):
    """ROCKS.DAT with its big sizes up to MOST pixels only (the file's
    layout is in the game's tools/rocks.py)."""
    if data[:8] != b"RVROCKS\0":
        sys.exit("not the rocks' file")
    (version, kinds, frames, small_frames, small, nbig, big_max,
     zero) = struct.unpack_from("<8H", data, 8)
    at = 24
    sizes = list(data[at:at + nbig])
    at += nbig + (nbig & 1)
    small_bytes = kinds * small_frames * sum(d * d for d in range(1, small + 1))
    smalls = data[at:at + small_bytes]
    at += small_bytes
    index = struct.unpack_from("<%dI" % (kinds * frames * nbig), data, at)
    keep = [k for k, d in enumerate(sizes) if d <= most]
    kept = bytes(sizes[k] for k in keep)
    head = (data[:8] + struct.pack("<8H", version, kinds, frames, small_frames,
                                   small, len(keep), sizes[keep[-1]], zero) +
            kept + (b"\0" if len(kept) & 1 else b""))
    table = len(head) + len(smalls)
    place = table + 4 * kinds * frames * len(keep)
    offsets = []
    records = bytearray()
    for kind in range(kinds):
        for frame in range(frames):
            for k in keep:
                start = index[(kind * frames + frame) * nbig + k]
                rows, heads = struct.unpack_from("<HH", data, start)
                pixels = 0
                cursor = start + 4
                for _ in range(rows):
                    runs = data[cursor]
                    cursor += 1
                    for _ in range(runs):
                        pixels += data[cursor + 1]
                        cursor += 2
                length = 4 + heads + pixels
                if (place + len(records)) & 1:
                    records.append(0)
                offsets.append(place + len(records))
                records += data[start:start + length]
    return (head + smalls + struct.pack("<%dI" % len(offsets), *offsets) +
            bytes(records))


def thin(data, step):
    """A ship's views file with every STEP-th band and heading of its
    lattice (the bands 180 / (bands + 1) degrees apart, pole to pole; the
    headings from the nose round to the tail)."""
    b0 = struct.unpack_from("<I", data, 4)[0] & 0xFFFFFF
    b1 = struct.unpack_from("<I", data, 8)[0] & 0xFFFFFF
    record = bytearray(data[b1:])
    if record[:4] != b"RVSH":
        sys.exit("not a ship's views")
    count = record[5] | record[6] << 8
    asymmetric = record[7] & 1
    bands, headings = record[11] or 5, record[12] or 7
    total = struct.unpack_from("<I", data, b0)[0]
    stored = ((struct.unpack_from("<I", data, b0 + 4)[0] & 0xFFFFFF) - 4) // 4
    offsets = [struct.unpack_from("<I", data, b0 + 4 + 4 * i)[0] & 0xFFFFFF
               for i in range(stored)] + [total]
    views = [data[b0 + offsets[i]:b0 + offsets[i + 1]] for i in range(stored)]
    if (bands + 1) % step or (headings - 1) % step:
        return data, bands, headings
    new_bands = (bands + 1) // step - 1
    new_headings = (headings - 1) // step + 1
    keep = [views[0]]
    for band in range(new_bands):
        old = (band + 1) * step - 1
        for heading in range(new_headings):
            keep.append(views[1 + old * headings + heading * step])
    keep.append(views[1 + bands * headings])
    if asymmetric and count > 2 + bands * headings:
        # The other side's headings, between the nose and the tail.
        base = 2 + bands * headings
        for band in range(new_bands):
            old = (band + 1) * step - 1
            for heading in range(1, new_headings - 1):
                keep.append(views[base + old * (headings - 2) +
                                  heading * step - 1])
    table = 4 + 4 * len(keep)
    block = bytearray()
    at = table
    for view in keep:
        block += struct.pack("<I", at)
        at += len(view)
    block = struct.pack("<I", at) + bytes(block) + b"".join(keep)
    record[5] = len(keep) & 255
    record[6] = len(keep) >> 8
    record[11] = new_bands
    record[12] = new_headings
    out = struct.pack("<III", 12 + len(block) + len(record), 12,
                      12 + len(block)) + block + bytes(record)
    return out, new_bands, new_headings


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", required=True,
                        help="the RetroVega source tree, built (build/dos)")
    parser.add_argument("--output", required=True,
                        help="the folder to make RVDATA in")
    parser.add_argument("--degrees", type=int, default=30,
                        help="the fighters' views' lattice: 30, 18 or 6")
    options = parser.parse_args()

    dos = os.path.join(options.game, "build", "dos")
    if not os.path.isfile(os.path.join(dos, "RV.DAT")):
        sys.exit("No build/dos/RV.DAT in %s: run its build.sh first."
                 % options.game)
    out = os.path.join(options.output, "RVDATA")
    work = os.path.join(options.output, "work")
    os.makedirs(out, exist_ok=True)
    os.makedirs(work, exist_ok=True)
    for name in PLAIN:
        source = os.path.join(dos, name)
        if os.path.isfile(source):
            shutil.copyfile(source, os.path.join(out, name))
    with open(os.path.join(dos, "RV.DAT"), "rb") as file:
        art = file.read()
    previews = room_previews(art) + deck_previews(art)
    with open(os.path.join(out, "RV.DAT"), "wb") as file:
        file.write(half_faces(art))
    with open(os.path.join(out, "ROOMPRE.DAT"), "wb") as file:
        file.write(previews)

    # The songs as the game keeps them once it has read its MIDI files
    # (rvsongs.c), and the instruments and effects for the sound chip
    # (rvsound.py).
    here = os.path.dirname(os.path.abspath(__file__))
    host = ["-m32", "-O1", "-w", "-std=gnu99", "-funsigned-char",
            "-DRV_HOST=1", "-DRV_HOST_GAME=1",
            "-include", os.path.join(options.game, "host", "rvhost.h"),
            "-I", os.path.join(options.game, "host", "dos"),
            "-I", os.path.join(options.game, "host"),
            "-I", os.path.join(options.game, "src")]
    songs_tool = os.path.join(work, "rvsongs")
    subprocess.check_call(
        ["cc"] + host + ["-o", songs_tool,
                         os.path.join(here, "rvsongs.c")])
    songs = os.path.abspath(os.path.join(out, "RVSONGS.DAT"))
    subprocess.check_call([os.path.abspath(songs_tool), songs], cwd=dos)
    render = os.path.join(options.game, "build", "oplrender")
    if not os.path.isfile(render):
        subprocess.check_call(
            ["sh", os.path.join(options.game, "tools", "oplrender.sh")],
            env=dict(os.environ, OPL="ymfm"))
    subprocess.check_call(
        [sys.executable, os.path.join(here, "rvsound.py"), "--game", dos,
         "--songs", songs, "--oplrender", render,
         "--output", os.path.join(out, "RVSOUND.BNK"),
         "--work", os.path.join(work, "sound")])

    # The order the game reads its files in when it starts (disc.py).
    for name in os.listdir(out):
        if name.endswith(".MID"):
            os.remove(os.path.join(out, name))
    with open(os.path.join(out, "ORDER.TXT"), "w") as stream:
        stream.write("\n".join(
            ["RVGAME.DAT", "RVOPL.BNK", "RVSOUND.BNK", "RVSONGS.DAT",
             "BALLS.DAT", "SHAPES.DAT", "EXPLODE.DAT", "RV.DAT",
             "ROCKS.DAT"]) + "\n")

    with open(os.path.join(dos, "ROCKS.DAT"), "rb") as stream:
        rocks = thin_rocks(stream.read(), ROCK_PIXELS)
    with open(os.path.join(out, "ROCKS.DAT"), "wb") as stream:
        stream.write(rocks)
    print("ROCKS.DAT: %d KB" % (len(rocks) // 1024))

    tool = os.path.join(work, "rvsprites")
    subprocess.check_call(
        ["cc", "-std=gnu99", "-O2", "-I", os.path.join(options.game, "src"),
         "-o", tool, os.path.join(options.game, "src", "lightfield.c"),
         os.path.join(options.game, "tools", "rvsprites.c")])
    ships = os.path.join(options.game, "art", "ships")
    total = 0
    for name in sorted(os.listdir(ships)):
        if not (name.startswith("SHIP") and name.endswith(".RV")):
            continue
        with open(os.path.join(ships, name), "rb") as stream:
            data = stream.read()
        capital = int(name[4:6], 16) >= 0x20
        # The lattice as it is: its bands 180 / (bands + 1) degrees apart.
        record = data[struct.unpack_from("<I", data, 8)[0] & 0xFFFFFF:]
        step = max(1, options.degrees * ((record[11] or 5) + 1) // 180)
        thinned, bands, headings = thin(data, step)
        views = os.path.join(work, name)
        with open(views, "wb") as stream:
            stream.write(thinned)
        target = os.path.join(out, name[:-3] + ".RVH")
        # The ladder only, on every view, at half or quarter size.
        subprocess.check_call([tool, views, target, "0", "0", "0", "1",
                               "4" if capital else "2"],
                              stdout=subprocess.DEVNULL)
        size = os.path.getsize(target)
        total += size
        print("%s: %d x %d views, %d KB" % (name[:-3] + ".RVH", bands,
                                            headings, size // 1024))
    print("the ships' sets: %d KB" % (total // 1024))


if __name__ == "__main__":
    main()
