#!/usr/bin/env python3
"""RetroVega's sounds for the PlayStation's sound chip.

The DOS game plays its music on an OPL3, an FM chip, with its own bank of
instruments (RVOPL.BNK), and mixes its sound effects (SFX.DAT) itself.
The console's chip plays samples, twenty-four at once, from half a megabyte
of its own memory. So this makes one file for that memory:

  - each instrument the songs use, played once through the game's own
    driver on an emulated OPL3 (the game's tools/oplrender) and kept as a
    sample: its attack and then a loop of the held tone, or the whole of a
    sound that dies away. An instrument played over many octaves is kept
    at several pitches.
  - each sound effect, at the lowest rate that keeps what is in it.

ps1/rv/sound.c plays them.

  rvsound.py --game BUILD/dos --songs RVSONGS.DAT --oplrender TOOL
             --output RVSOUND.BNK [--budget BYTES] [--work FOLDER]

The file: "RVSB", version, patch count, zone count, effect count, sample
bytes; a patch record for each of the bank's patches (first zone, zones);
a zone record for each sample (20 bytes); an effect record for each sound
(8 bytes); the samples, as the chip's ADPCM blocks.
"""
import argparse
import math
import os
import struct
import subprocess
import sys
import wave

import numpy as np
from scipy import signal

OPL_RATE = 49716
SPU_RATE = 44100.0
BLOCK = 28
RENDER_VELOCITY = 100
HOLD = 4.0          # seconds a note is held for its recording
DRUM_HOLD = 0.1     # a drum's: struck and let go, as the songs play them
TAIL = 2.0
ZONE_SPAN = 20      # semitones one sample serves at most
FNUM = [345, 365, 387, 410, 435, 460, 488, 517, 547, 580, 615, 651]
ATT40 = [63] * 9 + [
    61, 59, 57, 55, 53, 51, 49, 48, 47, 45, 44, 43, 42, 41, 40, 39, 38, 37,
    36, 35, 34, 33, 33, 32, 31, 31, 30, 29, 29, 28, 27, 27, 26, 26, 25, 25,
    24, 24, 23, 23, 22, 22, 21, 21, 20, 20, 19, 19, 19, 18, 18, 17, 17, 17,
    16, 16, 16, 15, 15, 14, 14, 14, 13, 13, 13, 13, 12, 12, 12, 11, 11, 11,
    10, 10, 10, 10, 9, 9, 9, 8, 8, 8, 8, 7, 7, 7, 7, 6, 6, 6, 6, 6, 5, 5, 5,
    5, 4, 4, 4, 4, 4, 3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 0, 0, 0]

FLAG_LOOPS = 1
FLAG_FIXED = 2


def fail(text):
    sys.exit("rvsound: " + text)


# --- the bank and what the songs play ---

class Bank:
    def __init__(self, data):
        if data[:6] != b"RVOPL\x1a" or data[6] != 1:
            fail("not an RVOPL.BNK")
        self.count = data[7]
        self.program = data[8:136]
        self.drum = data[136:264]
        self.patches = [data[264 + i * 44:308 + i * 44]
                        for i in range(self.count)]

    def fixed_note(self, patch):
        return self.patches[patch][41]

    def transpose(self, patch):
        return struct.unpack("b", self.patches[patch][11:12])[0]


def songs_usage(songs, bank):
    """For each patch, the notes the songs play on it and how often."""
    if songs[:4] != b"RVSG":
        fail("not an RVSONGS.DAT")
    count = songs[4]
    sizes = [struct.unpack_from("<I", songs, 8 + 4 * i)[0]
             for i in range(count)]
    usage = {}
    at = 4096
    for size in sizes:
        events = songs[at:at + size]
        at += (size + 2047) // 2048 * 2048
        program = [0] * 16
        for i in range(0, len(events) - 5, 6):
            _, status, d1, d2, _ = struct.unpack_from("<HBBBB", events, i)
            channel = status & 15
            if status & 0xf0 == 0xc0:
                program[channel] = d1 & 127
            elif status & 0xf0 == 0x90 and d2:
                if channel == 9:
                    patch = bank.drum[d1 & 127]
                    if patch == 0xff or patch >= bank.count:
                        continue
                    key = ("drum", d1 & 127)
                else:
                    patch = bank.program[program[channel]]
                    if patch >= bank.count:
                        patch = 0
                    key = ("program", d1 & 127)
                notes = usage.setdefault(patch, {})
                notes[key] = notes.get(key, 0) + 1
    return usage


# --- one note through the game's driver ---

def variable(value):
    out = [value & 127]
    value >>= 7
    while value:
        out.insert(0, 0x80 | (value & 127))
        value >>= 7
    return bytes(out)


def note_midi(channel, program, note, hold):
    """A MIDI file: one note held HOLD seconds, 1000 ticks a second."""
    track = b"\x00\xff\x51\x03\x07\xa1\x20"         # 500,000 us a quarter
    track += bytes([0, 0xb0 | channel, 7, 127])
    if program is not None:
        track += bytes([0, 0xc0 | channel, program])
    track += bytes([0, 0x90 | channel, note, RENDER_VELOCITY])
    track += variable(int(hold * 1000)) + bytes([0x80 | channel, note, 0])
    track += variable(int(TAIL * 1000)) + bytes([0xb0 | channel, 123, 0])
    track += b"\x00\xff\x2f\x00"
    return (b"MThd" + struct.pack(">IHHH", 6, 0, 1, 500) +
            b"MTrk" + struct.pack(">I", len(track)) + track)


def render(arguments, bank_path, name, channel, program, note, hold=None):
    hold = HOLD if hold is None else hold
    midi = os.path.join(arguments.work, name + ".mid")
    wav = os.path.join(arguments.work, name + ".wav")
    with open(midi, "wb") as stream:
        stream.write(note_midi(channel, program, note, hold))
    subprocess.run([arguments.oplrender, "--bank", bank_path, "--mid", midi,
                    "--out", wav, "--seconds", str(hold + TAIL)],
                   check=True, stdout=subprocess.DEVNULL)
    with wave.open(wav) as stream:
        frames = stream.readframes(stream.getnframes())
    data = np.frombuffer(frames, dtype="<i2").astype(np.float64)
    data = data.reshape(-1, 2).mean(axis=1) / 32768.0
    if not arguments.keep:
        os.remove(midi)
        os.remove(wav)
    return data


def frequency(key):
    """The OPL3's frequency for a key, as the driver sets it."""
    key = max(0, min(127, key))
    block = key // 12 - 1
    fnum = FNUM[key % 12]
    if block < 0:
        fnum >>= -block
        block = 0
    while block > 7:
        fnum <<= 1
        block -= 1
    return min(fnum, 1023) * OPL_RATE / float(1 << (20 - block))


def envelope(wave_, window):
    """The RMS level over windows of WINDOW samples."""
    count = len(wave_) // window
    blocks = wave_[:count * window].reshape(count, window)
    return np.sqrt((blocks ** 2).mean(axis=1) + 1e-20)


def needed_rate(wave_, ceiling, quality):
    """The lowest sample rate that keeps what can be heard of the sound:
    its highest frequency within some decibels of its strongest."""
    spectrum = np.abs(np.fft.rfft(wave_ * np.hanning(len(wave_))))
    # Smoothed over 100 Hz, so one stray bin does not count.
    width = max(1, int(100.0 * len(wave_) / OPL_RATE))
    smooth = np.convolve(spectrum, np.ones(width) / width, mode="same")
    floor = smooth.max() * 10 ** (-(35 + 10 * quality) / 20.0)
    heard = np.nonzero(smooth > floor)[0]
    top = heard[-1] * OPL_RATE / float(len(wave_))
    return max(8000.0, min(ceiling, top * 2.2))


def resample_to(wave_, count):
    """WAVE_ as COUNT samples over the same time."""
    # Twice the length, so that the end the transform wraps round to is
    # not the end kept.
    padded = np.concatenate([wave_, wave_[::-1]])
    return signal.resample(padded, count * 2)[:count]


class Sample:
    pass


def make_drum(wave_, fixed, quality):
    """The chip's sample of a drum or a cymbal: struck and let go as the
    songs play it, and all of what sounds then. (Recorded held, as a
    tune's notes are, a cymbal rang for a second where the song has a
    tick of it, and the driver's letting go did not end it: four a
    second over one another were a rustle under the whole of the bar's
    music, "a constant crinkling paper".)"""
    sample = Sample()
    window = OPL_RATE // 100
    levels = envelope(wave_, window)
    if np.abs(wave_).max() < 1e-5:
        return None
    loudest = int(levels.argmax())
    quiet = np.nonzero(levels[loudest:] < levels[loudest] * 10 ** (-40 / 20.0))[0]
    end = (loudest + quiet[0] + 1) / 100.0 if len(quiet) else DRUM_HOLD + TAIL
    end = max(0.03, min(end, 0.5 + 0.25 * quality))
    piece = wave_[:int(end * OPL_RATE)].copy()
    ceiling = min(SPU_RATE, 32000.0 * quality)
    rate = needed_rate(piece, ceiling, quality)
    count = max(BLOCK, int(len(piece) * rate / OPL_RATE))
    count = (count + BLOCK - 1) // BLOCK * BLOCK
    rate = count * OPL_RATE / float(len(piece))
    data = resample_to(piece, count)
    fade = max(1, min(count, max(int(0.01 * rate), count // 5)))
    data[count - fade:] *= np.linspace(1, 0, fade)
    sample.flags = FLAG_FIXED if fixed else 0
    sample.sustain = 0x1f00
    sample.attack_register = 0
    sample.loop = None
    # (let go, it is gone in a twentieth of a second)
    sample.release = int(round(math.log2(0.05 / 3.45 * SPU_RATE) - 1))
    top = np.abs(data).max()
    velocity_gain = 10 ** (-0.75 * ((ATT40[RENDER_VELOCITY] + 1) >> 1) / 20.0)
    sample.level = top / velocity_gain
    sample.data = np.round(data / top * 30000).astype(np.int64)
    sample.rate = rate
    return sample


def make_sample(arguments, wave_, f0, fixed, quality):
    """The chip's sample of a note recorded at the OPL3's rate."""
    sample = Sample()
    held = int(HOLD * OPL_RATE)
    window = OPL_RATE // 100
    levels = envelope(wave_, window)
    peak_level = levels[:held // window].max()
    peak = np.abs(wave_).max()
    if peak < 1e-5:
        return None
    # The release: the time the level takes to fall 30 dB after the key
    # goes up.
    start = held // window
    base = levels[start - 1]
    after = levels[start:]
    below = np.nonzero(after < base * 10 ** (-30 / 20.0))[0]
    release_time = (below[0] + 1) / 100.0 if len(below) else TAIL
    time_constant = release_time / 3.45
    sample.release = int(max(0, min(31, round(
        math.log2(max(time_constant, 1e-4) * SPU_RATE) - 1))))
    # While held: how fast it dies away, from a tenth of a second on.
    db = 20 * np.log10(levels[:start] / peak_level)
    quiet = np.nonzero(db[10:] < -40)[0]
    dies_at = (quiet[0] + 10) / 100.0 if len(quiet) else None
    ceiling = min(SPU_RATE, 32000.0 * quality)
    sample.flags = FLAG_FIXED if fixed else 0
    sample.sustain = 0x1f00         # held level: as it is
    sample.attack_register = 0      # the fastest attack
    lead = 0.0
    if dies_at is not None and dies_at <= 1.0:
        # A sound that dies away: all of it, to 45 dB down.
        quieter = np.nonzero(db[5:] < -45)[0]
        end = (quieter[0] + 5) / 100.0 if len(quieter) else HOLD
        end = min(end, 0.4 * quality + 0.4)
        piece = wave_[:int(end * OPL_RATE)].copy()
        rate = needed_rate(piece, ceiling, quality)
        count = max(BLOCK, int(len(piece) * rate / OPL_RATE))
        count = (count + BLOCK - 1) // BLOCK * BLOCK
        rate = count * OPL_RATE / float(len(piece))
        data = resample_to(piece, count)
        fade = min(count, int(0.01 * rate))
        data[count - fade:] *= np.linspace(1, 0, fade)
        sample.loop = None
    else:
        # A held tone: the attack, then a loop of whole periods.
        # Its level smoothed over 150 ms, past any beating of its layers.
        power = np.convolve(levels[:start] ** 2, np.ones(15) / 15.0,
                            mode="same")
        smooth = 10 * np.log10(power / power.max() + 1e-12)
        # How fast it dies away while held, from half a second on.
        times_ = np.arange(50, start - 10) / 100.0
        slope = np.polyfit(times_, smooth[50:start - 10], 1)[0]
        if dies_at is None and slope > -1.5:
            slope = 0.0
        steady = np.median(smooth[100:start - 10]) if slope == 0.0 else None
        attack = 0.10 + 0.08 * quality
        lead = 0.0
        if steady is not None:
            # Whether it rises to its held level slowly: a swell is the
            # chip's envelope's, and only the held tone is kept. Else
            # when it has come down to it from its attack.
            near = np.nonzero(smooth[:start - 10] >= steady - 3)[0]
            rise = near[0] / 100.0 if len(near) else 0.0
            if rise > 0.12:
                # A straight rise is 3 dB short of full 0.7 of the way.
                # 7 a step from nothing to 0x7fff: 0.106 s at shift 11,
                # twice that for each more.
                shift = int(round(11 + math.log2(rise / 0.7 / 0.106)))
                sample.attack_register = max(11, min(shift, 31)) << 10
                lead = max(rise / 0.7, 0.5)
                attack = 0.06
            else:
                away = np.nonzero(np.abs(smooth[:80] - steady) > 2)[0]
                settled = (away[-1] + 1) / 100.0 if len(away) else 0.0
                attack = min(max(attack, settled + 0.03), 0.3 + 0.2 * quality)
        if slope < -1.5:
            tau = 8.686 / -slope
            shift = int(max(0, min(31, round(
                math.log2(tau * SPU_RATE) - 1))))
            sample.sustain = 0xc000 | (shift << 8)
            tau = (1 << (shift + 1)) / SPU_RATE
            times = np.arange(len(wave_)) / float(OPL_RATE)
            wave_ = wave_ * np.exp(np.minimum(times, HOLD) / tau)
        if lead:
            # From the held tone on, begun and ended softly.
            wave_ = wave_[int(lead * OPL_RATE):].copy()
            ramp = int(0.01 * OPL_RATE)
            wave_[:ramp] *= np.linspace(0, 1, ramp)
        # The loop's length: whole periods, the best match of the wave
        # with itself among lengths from 30 ms up.
        period = OPL_RATE / f0
        begin = int(attack * OPL_RATE)
        probe = int(0.03 * OPL_RATE)
        reference = wave_[begin:begin + probe]
        best = None
        longest = 0.05 + 0.10 * quality
        cycles = max(1, int(math.ceil(0.03 * f0)))
        while cycles / f0 <= longest or (
                # Two detuned layers beat slowly: such a tone finds its
                # match only a whole beat on.
                best is not None and best[2] > 0.05 and
                cycles / f0 <= 0.6):
            length = cycles * period
            at = begin + int(round(length))
            other = wave_[at:at + probe]
            error = ((other - reference) ** 2).sum() / (
                (reference ** 2).sum() + 1e-20)
            # A longer loop must be that much better to be worth it.
            score = error + 0.02 * cycles / f0
            if best is None or score < best[0]:
                best = (score, cycles, error)
            cycles += 1
        cycles = best[1]
        length = cycles / f0                    # seconds
        piece = wave_[:int((attack + length) * OPL_RATE) + probe]
        rate = needed_rate(piece, ceiling, quality)
        loop_blocks = max(1, int(round(length * rate / BLOCK)))
        rate = loop_blocks * BLOCK / length
        attack_blocks = max(1, int(round(attack * rate / BLOCK)))
        attack = attack_blocks * BLOCK / rate
        count = (attack_blocks + loop_blocks) * BLOCK
        source = wave_[:int(round((attack + length) * OPL_RATE))]
        data = resample_to(source, count)
        # The loop's end faded into what came before its start, so the
        # join is the wave going on.
        loop_start = attack_blocks * BLOCK
        fade = min(loop_start, loop_blocks * BLOCK // 2, int(0.02 * rate))
        ramp = np.linspace(0, 1, fade)
        data[count - fade:] = (data[count - fade:] * (1 - ramp) +
                               data[loop_start - fade:loop_start] * ramp)
        sample.flags |= FLAG_LOOPS
        sample.loop = loop_start
    top = np.abs(data).max()
    if sample.loop is not None and lead:
        # Two layers a little apart beat, and the loop is one moment of
        # that: as loud as the tone held is on the whole.
        whole = np.sqrt((wave_[:int(2.5 * OPL_RATE)] ** 2).mean())
        looped = np.sqrt((data[sample.loop:] ** 2).mean())
        loudness = whole / (looped + 1e-12)
    else:
        loudness = 1.0
    sample.rate = rate
    # The level a full-velocity note has, the OPL3's full scale 1.
    velocity_gain = 10 ** (-0.75 * ((ATT40[RENDER_VELOCITY] + 1) >> 1) / 20.0)
    sample.level = top * loudness / velocity_gain
    sample.data = np.round(data / top * 30000).astype(np.int64)
    return sample


# --- the chip's ADPCM ---

FILTERS = [(0, 0), (60, 0), (115, -52), (98, -55), (122, -60)]


def encode(data, loop):
    """DATA (whole blocks) as the chip's ADPCM; LOOP its loop's first
    sample, None for a sound played once. With its own decoding."""
    blocks = len(data) // BLOCK
    out = bytearray()
    shifts = np.arange(13)
    filter_index = np.repeat(np.arange(5), 13)
    shift = np.tile(shifts, 5)
    k0 = np.array([FILTERS[f][0] for f in filter_index], dtype=np.int64)
    k1 = np.array([FILTERS[f][1] for f in filter_index], dtype=np.int64)
    scale = 12 - shift
    h1 = h2 = 0
    for block in range(blocks):
        chunk = data[block * BLOCK:(block + 1) * BLOCK]
        p1 = np.full(65, h1, dtype=np.int64)
        p2 = np.full(65, h2, dtype=np.int64)
        error = np.zeros(65)
        nibbles = np.zeros((BLOCK, 65), dtype=np.int64)
        for index in range(BLOCK):
            predicted = (p1 * k0 + p2 * k1 + 32) >> 6
            want = chunk[index] - predicted
            nibble = np.clip((want + (1 << scale >> 1)) >> scale, -8, 7)
            value = np.clip(predicted + (nibble << scale), -32768, 32767)
            error += (value - chunk[index]) ** 2.0
            nibbles[index] = nibble
            p2 = p1
            p1 = value
        if loop is not None and block * BLOCK == loop:
            # The loop's first block must not lean on what came before
            # it: it is come to from the loop's end as well.
            error[13:] = np.inf
        choice = int(np.argmin(error))
        h1 = int(p1[choice])
        h2 = int(p2[choice])
        flags = 0
        if loop is not None:
            if block * BLOCK == loop:
                flags |= 4
            if block == blocks - 1:
                flags |= 3
            else:
                flags |= 2 if block * BLOCK >= loop else 0
        elif block == blocks - 1:
            flags = 1
        out.append((int(shift[choice])) | (int(filter_index[choice]) << 4))
        out.append(flags)
        column = nibbles[:, choice] & 15
        for index in range(0, BLOCK, 2):
            out.append(int(column[index]) | (int(column[index + 1]) << 4))
    return bytes(out)


# --- the sound effects ---

def effects(path, quality):
    with open(path, "rb") as stream:
        data = stream.read()
    if data[:5] != b"RVSFX":
        fail("not an SFX.DAT")
    count = data[10] | data[11] << 8
    rate = data[12] | data[13] << 8
    sounds = []
    for index in range(count):
        at, length = struct.unpack_from("<II", data, 16 + 8 * index)
        raw = np.frombuffer(data[at:at + length], dtype=np.int8)
        wave_ = raw.astype(np.float64) / 128.0
        if len(wave_) < 64:
            sounds.append(None)
            continue
        spectrum = np.abs(np.fft.rfft(wave_)) ** 2
        running = np.cumsum(spectrum) / (spectrum.sum() + 1e-30)
        top = np.searchsorted(running, 0.997) * rate / float(len(wave_))
        new_rate = max(7000.0, min(rate, top * 2.3, rate * quality))
        samples = int(len(wave_) * new_rate / rate)
        samples = (samples + BLOCK - 1) // BLOCK * BLOCK
        sample = Sample()
        sample.rate = samples * rate / float(len(wave_))
        resampled = resample_to(wave_, samples)
        peak = np.abs(resampled).max() + 1e-9
        sample.level = peak
        sample.data = np.round(resampled / peak * 30000).astype(np.int64)
        sample.loop = None
        sounds.append(sample)
    return sounds


# --- the file ---

def zones_for(bank, patch, notes):
    """The notes to record PATCH at: (how to play it, note, top note)."""
    fixed = bank.fixed_note(patch)
    programs = [p for p in range(128) if bank.program[p] == patch]
    by_program = sorted(n for (kind, n) in notes if kind == "program")
    by_drum = sorted(n for (kind, n) in notes if kind == "drum")
    if fixed:
        # A drum at its own pitch whatever key plays it.
        if by_drum:
            return [(9, None, by_drum[0], 127, 0)]
        return [(0, programs[0], 60, 127, 0)]
    if by_program and programs:
        channel, program, used = 0, programs[0], by_program
    else:
        channel, program, used = 9, None, by_drum
    low, high = used[0], used[-1]
    count = max(1, int(math.ceil((high - low + 1) / float(ZONE_SPAN))))
    zones = []
    for index in range(count):
        first = low + (high - low + 1) * index // count
        if index == 0:
            first = low
        last = low + (high - low + 1) * (index + 1) // count - 1
        inside = [n for n in used if first <= n <= last]
        if channel == 9:
            # Only the keys that are this patch can be played.
            note = inside[len(inside) // 2] if inside else used[0]
        else:
            # Above the middle: a sample played lower than recorded is
            # duller, one played higher is not.
            note = (first + 2 * last) // 3
        top = 127 if index == count - 1 else last
        zones.append((channel, program, note, top, max(0, note - first)))
    return zones


def build(arguments, quality):
    with open(os.path.join(arguments.game, "RVOPL.BNK"), "rb") as stream:
        bank = Bank(stream.read())
    with open(arguments.songs, "rb") as stream:
        usage = songs_usage(stream.read(), bank)
    bank_path = os.path.join(arguments.game, "RVOPL.BNK")
    patches = []
    zones = []
    for patch in range(bank.count):
        if patch not in usage:
            patches.append((0, 0))
            continue
        first = len(zones)
        for channel, program, note, top, below in zones_for(bank, patch,
                                                            usage[patch]):
            name = "p%02d_%03d" % (patch, note)
            fixed = bank.fixed_note(patch)
            drum = bool(fixed) or channel == 9
            wave_ = arguments.cache.get((patch, note))
            if wave_ is None:
                wave_ = render(arguments, bank_path, name, channel, program,
                               note, DRUM_HOLD if drum else None)
                arguments.cache[(patch, note)] = wave_
            key = (fixed if fixed else note) + bank.transpose(patch)
            if drum:
                sample = make_drum(wave_, bool(fixed), quality)
            else:
                sample = make_sample(arguments, wave_, frequency(key),
                                     bool(fixed), quality)
            if sample is None:
                continue
            sample.note = note
            sample.top = top
            sample.patch = patch
            zones.append(sample)
        patches.append((first, len(zones) - first))
    sounds = effects(os.path.join(arguments.game, "SFX.DAT"),
                     arguments.effect_quality)
    return bank, patches, zones, sounds


def size_of(samples):
    return sum(len(s.data) // BLOCK * 16 for s in samples if s is not None)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--game", required=True)
    parser.add_argument("--songs", required=True)
    parser.add_argument("--oplrender", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--budget", type=int, default=0x80000 - 0x1010 - 64)
    parser.add_argument("--effect-quality", type=float, default=1.0)
    parser.add_argument("--work", default=None)
    parser.add_argument("--keep", action="store_true")
    arguments = parser.parse_args()
    if arguments.work is None:
        arguments.work = os.path.dirname(os.path.abspath(arguments.output))
    os.makedirs(arguments.work, exist_ok=True)
    arguments.cache = {}
    # The instruments at the best quality that fits beside the effects.
    quality = 2.0
    while True:
        bank, patches, zones, sounds = build(arguments, quality)
        total = size_of(zones) + size_of(sounds)
        if total <= arguments.budget:
            break
        quality *= max(0.7, 0.97 * arguments.budget / float(total))
        if quality < 0.1:
            fail("the sounds do not fit %d bytes" % arguments.budget)
    body = bytearray()
    zone_records = bytearray()
    for sample in zones:
        adpcm = encode(sample.data, sample.loop)
        pitch = int(round(sample.rate / SPU_RATE * 4096 * 16))
        level = int(round(sample.level * 65536))
        zone_records += struct.pack(
            "<IIHHHBBBBH", len(body), pitch, min(65535, level),
            sample.attack_register | 0x00ff,
            sample.sustain | 0x20 | sample.release, sample.note,
            sample.top, sample.flags, 0, 0)
        body += adpcm
    effect_records = bytearray()
    for sample in sounds:
        if sample is None:
            effect_records += struct.pack("<IHH", 0xffffffff, 0, 0)
            continue
        pitch = int(round(sample.rate / SPU_RATE * 4096))
        level = int(round(sample.level * 65536))
        effect_records += struct.pack("<IHH", len(body), min(0x3fff, pitch),
                                      min(65535, level))
        body += encode(sample.data, None)
    header = struct.pack("<4sHHHHI", b"RVSB", 2, len(patches), len(zones),
                         len(sounds), len(body))
    patch_records = b"".join(struct.pack("<BB", first, count)
                             for first, count in patches)
    with open(arguments.output, "wb") as stream:
        stream.write(header + patch_records + zone_records + effect_records +
                     body)
    print("rvsound: %d instrument samples (%d KB) at quality %.2f, "
          "%d effects (%d KB)" % (len(zones), size_of(zones) // 1024, quality,
                                  len(sounds), size_of(sounds) // 1024))


if __name__ == "__main__":
    main()
