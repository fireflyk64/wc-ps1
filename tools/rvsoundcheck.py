#!/usr/bin/env python3
"""RetroVega's console sound driver against the game's own.

Each song is played twice on this machine: through ps1/rv/sound.c and a
model of the console's sound chip (tests/rv_sound_test.cpp), and through
the game's OPL3 driver on an emulated chip (the game's tools/oplrender).
The two are compared a tenth of a second at a time: how loud each is,
and which notes of the scale sound. A wrong instrument, a missing voice,
a note at the wrong pitch or time shows as a low likeness.

  rvsoundcheck.py --game GAME --data RVDATA --test out/tests/rv_sound_test
                  [--songs 0,1,5] [--seconds 20] [--least 0.8] [--keep DIR]
"""
import argparse
import os
import re
import struct
import subprocess
import sys
import tempfile
import wave

import numpy as np

MUSIC_LEVEL = 1.75      # ps1/rv/sound.c plays the music this much louder


def read_wave(path):
    with wave.open(path) as stream:
        rate = stream.getframerate()
        data = np.frombuffer(stream.readframes(stream.getnframes()),
                             dtype="<i2").astype(np.float64)
    return rate, data.reshape(-1, 2).mean(axis=1) / 32768.0


def frames(rate, data, seconds):
    """Each tenth of a second's level and its twelve notes' strengths."""
    size = rate // 10
    count = min(len(data) // size, int(seconds * 10))
    window = np.hanning(size)
    frequencies = np.fft.rfftfreq(size, 1.0 / rate)
    keep = (frequencies > 60) & (frequencies < 4000)
    notes = np.round(12 * np.log2(frequencies[keep] / 440.0)).astype(int) % 12
    levels = np.zeros(count)
    chroma = np.zeros((count, 12))
    for index in range(count):
        piece = data[index * size:(index + 1) * size]
        levels[index] = np.sqrt((piece ** 2).mean())
        spectrum = np.abs(np.fft.rfft(piece * window))[keep] ** 2
        np.add.at(chroma[index], notes, spectrum)
    return levels, chroma


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--game", required=True)
    parser.add_argument("--data", required=True)
    parser.add_argument("--test", required=True)
    parser.add_argument("--songs", default="")
    parser.add_argument("--seconds", type=float, default=20)
    parser.add_argument("--least", type=float, default=0)
    parser.add_argument("--keep", default=None)
    options = parser.parse_args()

    with open(os.path.join(options.game, "src", "rvdata.h")) as stream:
        text = stream.read()
    files = re.search(r"#define RV_MUSIC_FILES(.*?)\n(?!.*\\\n)", text,
                      re.S).group(1)
    names = re.findall(r'"([A-Z0-9]+\.MID)"', files)
    with open(os.path.join(options.data, "RVSONGS.DAT"), "rb") as stream:
        songs = stream.read()
    count = songs[4]
    sizes = [struct.unpack_from("<I", songs, 8 + 4 * i)[0]
             for i in range(count)]
    wanted = ([int(s) for s in options.songs.split(",")] if options.songs
              else range(count))
    work = options.keep or tempfile.mkdtemp()
    os.makedirs(work, exist_ok=True)
    render = os.path.join(options.game, "build", "oplrender")
    test = os.path.abspath(options.test)
    failed = 0
    for song in wanted:
        # The song's length: its events' waits, 240 to the second.
        at = 4096 + sum((s + 2047) // 2048 * 2048 for s in sizes[:song])
        ticks = sum(struct.unpack_from("<H", songs, at + i)[0]
                    for i in range(0, sizes[song] - 5, 6))
        seconds = min(options.seconds, ticks / 240.0)
        ours = os.path.abspath(os.path.join(work, "console%02d.wav" % song))
        theirs = os.path.join(work, "opl3_%02d.wav" % song)
        subprocess.run([test, "--songs", "RVSONGS.DAT", "--bank", "RVOPL.BNK",
                        "--song", str(song), "--seconds", str(seconds),
                        "--wav", ours], check=True, cwd=options.data,
                       stdout=subprocess.DEVNULL)
        subprocess.run([render, "--bank",
                        os.path.join(options.data, "RVOPL.BNK"), "--mid",
                        os.path.join(options.game, "build", "dos",
                                     names[song]), "--out",
                        theirs, "--seconds", str(seconds)], check=True,
                       stdout=subprocess.DEVNULL)
        rate_a, a = read_wave(ours)
        rate_b, b = read_wave(theirs)
        level_a, chroma_a = frames(rate_a, a, seconds)
        level_b, chroma_b = frames(rate_b, b * MUSIC_LEVEL, seconds)
        n = min(len(level_a), len(level_b))
        level_a, level_b = level_a[:n], level_b[:n]
        chroma_a, chroma_b = chroma_a[:n], chroma_b[:n]
        loud = level_b > level_b.max() * 0.03
        if not loud.any():
            print("song %2d %-12s silent in the reference" % (song,
                                                              names[song]))
            continue
        gain = 20 * np.log10(np.sqrt((level_a[loud] ** 2).mean()) /
                             np.sqrt((level_b[loud] ** 2).mean()) + 1e-9)
        dot = (chroma_a * chroma_b).sum(axis=1)
        norm = (np.sqrt((chroma_a ** 2).sum(axis=1)) *
                np.sqrt((chroma_b ** 2).sum(axis=1)) + 1e-20)
        likeness = float((dot / norm)[loud].mean())
        envelope = float(np.corrcoef(level_a, level_b)[0, 1]) if n > 3 else 1
        peak = float(np.abs(a).max())
        bad = options.least > 0 and (likeness < options.least or
                                     abs(gain) > 4 or peak > 0.99)
        failed += bad
        print("song %2d %-12s %5.1f s  notes alike %.2f  loudness %+5.1f dB"
              "  its rise and fall %.2f  peak %.2f%s"
              % (song, names[song], seconds, likeness, gain, envelope, peak,
                 "  FAILED" if bad else ""))
    if failed:
        sys.exit("%d songs failed" % failed)


if __name__ == "__main__":
    main()
