/* Builds the PlayStation's sample bank from the player's own game data.
 *
 * The DOS game's music and sound effects are scores for an AdLib's FM
 * chip, which the console does not have. Its sound chip plays samples, so
 * this plays each of the game's AdLib instruments once on an emulated
 * chip (ymfm, from the game's source tree) and keeps the note as a
 * sample: the attack, and then either a loop of the held tone or the whole
 * of a sound that dies away. ps1/sound.c plays the scores with them.
 *
 *   soundbank --timbres GAMEDAT/WINGLDR.TIM --music GAMEDAT/MUSIC.MID
 *             --budget BYTES --output SOUND.BNK [--wav FOLDER]
 *
 * The bank: "WCSB", version, the instrument count, the sample bytes; the
 * game's 48-byte instrument records; a 16-byte sample record for each;
 * the samples, as the sound chip's ADPCM blocks. */
#include "ymfm_opl.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "originfx_tables.h"

#define TIMBRE_SIZE 48
#define OPL_CLOCK 3579545U
#define BLOCK_SAMPLES 28
#define SPU_RATE 44100.0
#define SPU_MAX_PITCH 0x3fff
#define BANK_VERSION 1

#define SAMPLE_IGNORES_NOTE_OFF 1
#define SAMPLE_FIXED_PITCH 2
#define SAMPLE_LOOPS 4

typedef std::vector<unsigned char> Bytes;

static void Fail(const std::string &text)
{
    fprintf(stderr, "soundbank: %s\n", text.c_str());
    exit(1);
}

static Bytes ReadFile(const char *path)
{
    FILE *stream = fopen(path, "rb");
    Bytes bytes;
    unsigned char buffer[65536];
    size_t count;

    if (stream == 0)
        Fail(std::string("cannot read ") + path);
    while ((count = fread(buffer, 1, sizeof(buffer), stream)) != 0)
        bytes.insert(bytes.end(), buffer, buffer + count);
    fclose(stream);
    return bytes;
}

static unsigned int Little32(const unsigned char *bytes)
{
    return bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) |
        ((unsigned int)bytes[3] << 24);
}

static unsigned int Big32(const unsigned char *bytes)
{
    return ((unsigned int)bytes[0] << 24) | (bytes[1] << 16) |
        (bytes[2] << 8) | bytes[3];
}

/* The game's packets are LZW with 9 to 12 bit codes, 256 to clear the
 * dictionary and 257 to stop. */
static Bytes Unpack(const unsigned char *source, size_t sourceSize,
                    size_t size)
{
    std::vector<int> prefix(4096);
    std::vector<unsigned char> value(4096);
    std::vector<unsigned char> text;
    Bytes output;
    size_t bit = 0;
    int width = 9;
    int count = 258;
    int previous = -1;

    for (;;) {
        int code = 0;
        int index;
        int entry;
        unsigned char first;

        for (index = 0; index < width; index++, bit++) {
            if ((bit >> 3) >= sourceSize)
                Fail("a packet ends early");
            code |= ((source[bit >> 3] >> (bit & 7)) & 1) << index;
        }
        if (code == 257)
            break;
        if (code == 256) {
            width = 9;
            count = 258;
            previous = -1;
            continue;
        }
        if (code > count || (code == count && previous < 0))
            Fail("a packet is damaged");
        entry = code == count ? previous : code;
        text.clear();
        while (entry >= 258) {
            text.push_back(value[entry]);
            entry = prefix[entry];
        }
        text.push_back((unsigned char)entry);
        first = text.back();
        output.insert(output.end(), text.rbegin(), text.rend());
        if (code == count)
            output.push_back(first);
        if (previous >= 0 && count < 4096) {
            prefix[count] = previous;
            value[count] = first;
            count++;
            if (count == (1 << width) && width < 12)
                width++;
        }
        previous = code;
    }
    if (output.size() != size)
        Fail("a packet has the wrong size");
    return output;
}

static std::vector<Bytes> Sections(const Bytes &archive)
{
    std::vector<Bytes> sections;
    unsigned int total;
    unsigned int directory;
    unsigned int count;
    unsigned int index;

    if (archive.size() < 8)
        Fail("an archive is too short");
    total = Little32(&archive[0]);
    directory = Little32(&archive[4]) & 0xffffff;
    if (total > archive.size() || directory < 8 || directory > total)
        Fail("an archive is damaged");
    count = directory / 4 - 1;
    for (index = 0; index < count; index++) {
        unsigned int entry = Little32(&archive[4 + index * 4]);
        unsigned int offset = entry & 0xffffff;
        unsigned int end = index + 1 == count
            ? total : Little32(&archive[8 + index * 4]) & 0xffffff;

        if (end <= offset || end > total) {
            sections.push_back(Bytes());
        } else if ((entry >> 24) == 1) {
            sections.push_back(Unpack(&archive[offset + 4], end - offset - 4,
                                      Little32(&archive[offset])));
        } else {
            sections.push_back(Bytes(archive.begin() + offset,
                                     archive.begin() + end));
        }
    }
    return sections;
}

/* The instruments, and the pitches the scores play each at. */
static Bytes g_timbres;
static unsigned int g_timbreCount;
static std::vector<std::vector<int> > g_pitches;

static const unsigned char *Timbre(unsigned int index)
{
    return &g_timbres[1 + index * TIMBRE_SIZE];
}

static int Signed16(const unsigned char *bytes)
{
    return (short)(bytes[0] | (bytes[1] << 8));
}

static int ShiftRight(int value, unsigned int count)
{
    if (count >= 31)
        return value < 0 ? -1 : 0;
    return value >= 0 ? value >> count : -((-value + (1 << count) - 1) >> count);
}

/* The driver's pitch for a note of an instrument, in 256ths of a
 * semitone, before its envelope, vibrato and bend. */
static int NotePitch(const unsigned char *timbre, int note)
{
    int keyPitch = (note - 60) * 256;
    int tracking = (signed char)timbre[39];
    unsigned int shift;

    if (tracking < 0) {
        keyPitch = -keyPitch;
        shift = (unsigned char)~tracking;
    } else {
        shift = tracking;
    }
    return ShiftRight(keyPitch, shift) + 60 * 256 + Signed16(timbre + 36);
}

/* The chip's frequency number and octave for a pitch, as the driver
 * finds them. */
static void PitchFrequency(int pitch, int *frequency, int *block)
{
    int note = pitch >> 8;
    int fraction = pitch & 0xff;
    int index = (note + 6) % 12;

    if (index < 0)
        index += 12;
    *block = (note + 6 - index) / 12 - 2;
    if (*block < 0)
        *block = 0;
    else if (*block > 7)
        *block = 7;
    *frequency = g_anPs1FrequencyNumbers[index] +
        (g_anPs1FrequencyNumbers[index + 1] -
         g_anPs1FrequencyNumbers[index]) * fraction / 256;
    if (*frequency > 0x3ff)
        *frequency = 0x3ff;
}

static int FindTimbre(unsigned int program)
{
    unsigned int index;

    for (index = 0; index < g_timbreCount; index++) {
        if (Timbre(index)[47] == program)
            return index;
    }
    return 0;
}

static void NotePlayed(unsigned int program, int note)
{
    int index = FindTimbre(program);

    for (;;) {
        g_pitches[index].push_back(NotePitch(Timbre(index), note));
        if (Timbre(index)[38] == 0 || index + 1 >= (int)g_timbreCount)
            break;
        index++;
    }
}

static unsigned int Variable(const Bytes &song, size_t *position, size_t end)
{
    unsigned int value = 0;
    unsigned char byte;

    do {
        if (*position >= end)
            return value;
        byte = song[(*position)++];
        value = (value << 7) | (byte & 0x7f);
    } while (byte & 0x80);
    return value;
}

/* Notes every note a score plays, by instrument. */
static void ScanSong(const Bytes &song)
{
    size_t position;

    if (song.size() < 14 || memcmp(&song[0], "MThd", 4) != 0)
        return;
    position = 8 + Big32(&song[4]);
    while (position + 8 <= song.size()) {
        size_t length = Big32(&song[position + 4]);
        size_t cursor = position + 8;
        size_t end = std::min(cursor + length, song.size());
        unsigned char running = 0;
        unsigned char programs[16];
        int isTrack = memcmp(&song[position], "MTrk", 4) == 0;

        position = cursor + length;
        if (!isTrack)
            continue;
        memset(programs, Timbre(0)[47], sizeof(programs));
        while (cursor < end) {
            unsigned char status;

            Variable(song, &cursor, end);
            if (cursor >= end)
                break;
            status = song[cursor];
            if (status >= 0x80) {
                cursor++;
                if (status < 0xf0)
                    running = status;
            } else {
                status = running;
            }
            if (status < 0x80)
                break;
            if (status < 0xf0) {
                unsigned int channel = status & 15;
                unsigned int kind = status & 0xf0;
                unsigned int first = cursor < end ? song[cursor] : 0;
                unsigned int second = 0;

                cursor++;
                if (kind != 0xc0 && kind != 0xd0) {
                    second = cursor < end ? song[cursor] : 0;
                    cursor++;
                }
                if (kind == 0xc0) {
                    programs[channel] = first;
                } else if (kind == 0x90 && second != 0) {
                    if (channel != 9) {
                        NotePlayed(programs[channel], first);
                    } else if (first < G_ABPS1PERCUSSIONCHANNELS_COUNT &&
                               g_abPs1PercussionChannels[first] != 0) {
                        unsigned int drum =
                            g_abPs1PercussionChannels[first] - 1 - 9;
                        if (drum < G_ABPS1PERCUSSIONPROGRAMS_COUNT)
                            NotePlayed(g_abPs1PercussionPrograms[drum],
                                       g_abPs1PercussionPitches[first]);
                    }
                }
            } else if (status == 0xfe) {
                if (cursor + 2 > end)
                    break;
                cursor += 2 + song[cursor + 1];
            } else if (status == 0xff) {
                unsigned int type = cursor < end ? song[cursor] : 0x2f;
                unsigned int size;

                cursor++;
                size = Variable(song, &cursor, end);
                cursor += size;
                if (type == 0x2f)
                    break;
            } else {
                unsigned int size = Variable(song, &cursor, end);
                cursor += size;
            }
        }
    }
}

static void ScanSoundEffects(void)
{
    unsigned int index;

    for (index = 0; index < G_AABPS1SOUNDRECORDS_COUNT; index++) {
        const unsigned char *record = g_aabPs1SoundRecords[index];
        int note;
        int target;

        if (record[1] == 0)
            continue;
        note = record[2];
        target = (record[0] & 2) ? record[6] : note;
        /* A glide plays every note on its way. */
        for (;;) {
            NotePlayed(record[1] - 1, note);
            if (note == target)
                break;
            note += note < target ? 1 : -1;
        }
    }
}

/* One note of one instrument on the emulated chip, held for SECONDS, at
 * the chip's own sample rate. */
class Chip : public ymfm::ymfm_interface {
};

static void Write(ymfm::ym3812 &chip, unsigned int address,
                  unsigned int value)
{
    chip.write(0, (uint8_t)address);
    chip.write(1, (uint8_t)value);
}

static std::vector<float> PlayNote(const unsigned char *timbre, int pitch,
                                   double seconds, int steady,
                                   double *nativeRate)
{
    static const unsigned char carriers[20] = {
        3, 4, 5, 11, 12, 13, 19, 20, 21,
        3, 4, 5, 11, 12, 13, 19, 20, 18, 21, 17
    };
    static const unsigned char modulators[20] = {
        0, 1, 2, 8, 9, 10, 16, 17, 18,
        0, 1, 2, 8, 9, 10, 16, 20, 18, 21, 17
    };
    static const unsigned char rhythmBits[5] = { 0x10, 0x08, 0x04, 0x02, 0x01 };
    Chip interface;
    ymfm::ym3812 chip(interface);
    ymfm::ym3812::output_data output;
    std::vector<float> samples;
    unsigned int rhythm = timbre[11];
    unsigned int voice = 0;
    unsigned int table = 0;
    unsigned int oplVoice;
    /* The chip's own vibrato and tremolo would keep a held tone from
     * repeating, so a tone that is to loop is played without them. */
    unsigned int mask = steady ? 0x3f : 0xff;
    int frequency;
    int block;
    size_t count;
    size_t index;

    *nativeRate = chip.sample_rate(OPL_CLOCK);
    count = (size_t)(seconds * *nativeRate);
    chip.reset();
    Write(chip, 0x01, 0x20);
    Write(chip, 0x08, 0);
    Write(chip, 0xbd, 0);
    if (rhythm >= 6 && rhythm <= 10) {
        Write(chip, 0xa6, 0);
        Write(chip, 0xb6, 0);
        Write(chip, 0xa7, 0);
        Write(chip, 0xb7, 0x0a);
        Write(chip, 0xa8, 0x54);
        Write(chip, 0xb8, 0x09);
        Write(chip, 0xbd, 0x20);
        voice = rhythm;
        table = rhythm + 9;
    } else {
        rhythm = 0;
    }
    oplVoice = voice > 8 ? 17 - voice : voice;
    Write(chip, 0x20 + modulators[table], timbre[0] & mask);
    Write(chip, 0x40 + modulators[table], timbre[1]);
    Write(chip, 0x60 + modulators[table], timbre[2]);
    Write(chip, 0x80 + modulators[table], timbre[3]);
    Write(chip, 0xe0 + modulators[table], timbre[4]);
    if (rhythm == 0 || rhythm < 7) {
        Write(chip, 0x20 + carriers[table], timbre[5] & mask);
        Write(chip, 0x40 + carriers[table], timbre[6]);
        Write(chip, 0x60 + carriers[table], timbre[7]);
        Write(chip, 0x80 + carriers[table], timbre[8]);
        Write(chip, 0xe0 + carriers[table], timbre[9]);
        Write(chip, 0xc0 + oplVoice, timbre[10]);
    }
    PitchFrequency(pitch, &frequency, &block);
    if (rhythm == 0) {
        Write(chip, 0xa0 + oplVoice, frequency & 0xff);
        Write(chip, 0xb0 + oplVoice,
              ((frequency >> 8) & 3) | (block << 2) | 0x20);
    } else {
        if (voice == 6) {
            Write(chip, 0xa0 + oplVoice, frequency & 0xff);
            Write(chip, 0xb0 + oplVoice, ((frequency >> 8) & 3) | (block << 2));
        }
        Write(chip, 0xbd, 0x20 | rhythmBits[voice - 6]);
    }
    samples.resize(count);
    for (index = 0; index < count; index++) {
        chip.generate(&output);
        samples[index] = (float)output.data[0];
    }
    return samples;
}

/* The same note again costs nothing: each try at a lower quality asks
 * for most of them. */
static const std::vector<float> &PlayedNote(unsigned int index, int pitch,
                                            double seconds, int steady,
                                            double *nativeRate)
{
    static std::map<std::pair<std::pair<unsigned int, int>, int>,
                    std::vector<float> > notes;
    static double rate;
    std::pair<std::pair<unsigned int, int>, int> key(
        std::make_pair(index, pitch), steady);

    if (notes.find(key) == notes.end())
        notes[key] = PlayNote(Timbre(index), pitch, seconds, steady, &rate);
    *nativeRate = rate;
    return notes[key];
}

/* SOURCE at SOURCE_RATE as COUNT samples at RATE, through a windowed sinc
 * that keeps what the lower of the two rates can carry. */
static std::vector<float> Resample(const std::vector<float> &source,
                                   double sourceRate, double rate,
                                   size_t count)
{
    const int halfWidth = 24;
    const int steps = 512;
    static std::vector<float> kernel;
    double step = sourceRate / rate;
    double cutoff = std::min(1.0, rate / sourceRate) * 0.94;
    std::vector<float> output(count);
    size_t index;

    if (kernel.empty()) {
        int entry;

        kernel.resize(halfWidth * steps + 2);
        for (entry = 0; entry < (int)kernel.size(); entry++) {
            double distance = (double)entry / steps;
            double window = distance >= halfWidth
                ? 0 : 0.5 + 0.5 * cos(M_PI * distance / halfWidth);
            double sinc = distance < 1e-9
                ? 1.0 : sin(M_PI * distance) / (M_PI * distance);

            kernel[entry] = (float)(sinc * window);
        }
    }
    for (index = 0; index < count; index++) {
        double centre = index * step;
        long first = (long)ceil(centre - halfWidth / cutoff);
        long last = (long)floor(centre + halfWidth / cutoff);
        double sum = 0;
        long tap;

        if (first < 0)
            first = 0;
        if (last >= (long)source.size())
            last = (long)source.size() - 1;
        for (tap = first; tap <= last; tap++) {
            double distance = fabs(tap - centre) * cutoff * steps;
            int entry = (int)distance;
            double part = distance - entry;

            if (entry >= halfWidth * steps)
                continue;
            sum += source[tap] *
                (kernel[entry] + (kernel[entry + 1] - kernel[entry]) * part);
        }
        output[index] = (float)(sum * cutoff);
    }
    return output;
}

struct Sample {
    std::vector<float> wave;    /* at RATE, a whole number of blocks */
    size_t loopStart;           /* a sample index, when it loops */
    double rate;
    double peak;                /* of the chip's full scale */
    int referencePitch;
    int flags;
    int used;
};

struct Quality {
    double rate;                /* the sample rate to aim for */
    double longest;             /* seconds of a sound that dies away */
    double attack;              /* seconds before a held tone's loop */
    double noiseLoop;           /* seconds of a held noise's loop */
};

static double Energy(const std::vector<float> &wave, size_t start,
                     size_t length)
{
    double sum = 0;
    size_t index;

    for (index = start; index < start + length && index < wave.size(); index++)
        sum += (double)wave[index] * wave[index];
    return sqrt(sum / length);
}

static double Likeness(const std::vector<float> &wave, size_t first,
                       size_t second, size_t length)
{
    double cross = 0;
    double firstEnergy = 0;
    double secondEnergy = 0;
    size_t index;

    for (index = 0; index < length; index++) {
        double a = wave[first + index];
        double b = wave[second + index];

        cross += a * b;
        firstEnergy += a * a;
        secondEnergy += b * b;
    }
    if (firstEnergy <= 0 || secondEnergy <= 0)
        return 0;
    return cross / sqrt(firstEnergy * secondEnergy);
}

/* The pitch to sample an instrument at: low among the notes the scores
 * play, so that most are played faster than recorded and keep their
 * brightness, but within the sound chip's reach of the highest. */
static int ReferencePitch(unsigned int index, double rate, int *highest)
{
    std::vector<int> pitches = g_pitches[index];
    const unsigned char *timbre = Timbre(index);
    int rise = 0;
    int offset;
    int reach;
    int reference;

    std::sort(pitches.begin(), pitches.end());
    /* The pitch envelope's highest point, and a bend. */
    for (offset = 18; offset <= 34; offset += 4)
        rise = std::max(rise, Signed16(timbre + offset));
    rise += timbre[14] != 0 ? 2 * 256 : 0;
    rise += 128;
    *highest = pitches.back() + rise;
    reference = pitches[pitches.size() * 3 / 10];
    reach = (int)(12 * 256 * log2(SPU_RATE * SPU_MAX_PITCH / 4096.0 / rate)) - 64;
    if (*highest - reference > reach)
        reference = *highest - reach;
    return reference;
}

static Sample MakeSample(unsigned int index, const Quality &quality)
{
    const unsigned char *timbre = Timbre(index);
    const double seconds = 4.0;
    Sample sample;
    std::vector<float> native;
    std::vector<float> wave;
    std::vector<double> energy;
    double nativeRate;
    double cycle;
    double best = 1e30;
    double peak = 0;
    double last;
    int highest;
    int frequency;
    int block;
    int steady = 0;
    int cycles = 1;
    int blocks = 1;
    int tryCycles;
    size_t length;
    size_t frames;
    size_t frame;
    size_t kept;
    size_t position;

    sample.loopStart = 0;
    sample.flags = 0;
    sample.used = 1;
    sample.referencePitch = ReferencePitch(index, quality.rate, &highest);
    if (timbre[11] >= 7 && timbre[11] <= 10)
        sample.flags |= SAMPLE_FIXED_PITCH;
    if ((timbre[5] & 0x20) == 0)
        sample.flags |= SAMPLE_IGNORES_NOTE_OFF;

    /* The tone repeats every two periods of its note at the longest (an
     * operator may run at half the note's frequency). A whole number of
     * those is made a whole number of the sound chip's blocks, which
     * sets the sample rate. */
    PitchFrequency(sample.referencePitch, &frequency, &block);
    {
        Chip probe;
        nativeRate = ymfm::ym3812(probe).sample_rate(OPL_CLOCK);
    }
    cycle = 2097152.0 / (double)(frequency << block);
    for (tryCycles = 1; tryCycles <= 8; tryCycles++) {
        int tryBlocks = (int)floor(quality.rate * tryCycles * cycle /
                                   (nativeRate * BLOCK_SAMPLES) + 0.5);
        double rate;
        double miss;

        if (tryBlocks < 1)
            tryBlocks = 1;
        rate = nativeRate * BLOCK_SAMPLES * tryBlocks / (tryCycles * cycle);
        /* The highest note must stay within the chip's reach. */
        if (rate * pow(2.0, (highest - sample.referencePitch) / 3072.0) >
            SPU_RATE * SPU_MAX_PITCH / 4096.0)
            continue;
        miss = fabs(log(rate / quality.rate)) + tryCycles * 0.01;
        if (miss < best) {
            best = miss;
            cycles = tryCycles;
            blocks = tryBlocks;
        }
    }
    if (best > 1e29)
        Fail("an instrument's notes are out of the sound chip's reach");
    sample.rate = nativeRate * BLOCK_SAMPLES * blocks / (cycles * cycle);
    length = (size_t)blocks * BLOCK_SAMPLES;

    for (;;) {
        native = PlayedNote(index, sample.referencePitch, seconds, steady,
                            &nativeRate);
        frames = (size_t)(seconds * sample.rate) / length;
        wave = Resample(native, nativeRate, sample.rate, frames * length);
        energy.resize(frames);
        peak = 0;
        for (frame = 0; frame < frames; frame++) {
            energy[frame] = Energy(wave, frame * length, length);
            peak = std::max(peak, energy[frame]);
        }
        last = (energy[frames - 1] + energy[frames - 2] +
                energy[frames - 3] + energy[frames - 4]) / 4;
        if (peak <= 0) {
            sample.used = 0;
            return sample;
        }
        if (last < peak * 0.004) {
            /* It dies away: the whole sound, once. */
            double longest = quality.longest;
            size_t fade;

            kept = frames;
            while (kept > 1 && energy[kept - 1] < peak * 0.003)
                kept--;
            if (kept * length > (size_t)(longest * sample.rate))
                kept = std::max((size_t)1,
                                (size_t)(longest * sample.rate) / length);
            wave.resize(kept * length);
            fade = std::min(wave.size() / 8 + 1, (size_t)(0.05 * sample.rate));
            for (position = 0; position < fade; position++)
                wave[wave.size() - 1 - position] *= (float)position / fade;
            break;
        }

        /* It holds. Where it has settled and repeats, one repeat is the
         * loop. */
        {
            size_t settled = frames;
            size_t limit = std::max((size_t)1,
                                    (size_t)(quality.attack * sample.rate) / length);
            int periodic = 1;

            for (frame = frames - 1; frame > 0; frame--) {
                if (Likeness(wave, (frame - 1) * length,
                             (frames - 1) * length, length) < 0.99 ||
                    fabs(energy[frame - 1] - last) > last * 0.04)
                    break;
                settled = frame - 1;
            }
            if (settled + 8 > frames) {
                /* Not settled in time: still a tone, if it repeats where
                 * the attack is cut. */
                settled = limit;
                periodic = settled + 2 < frames &&
                    Likeness(wave, settled * length,
                             (settled + 1) * length, length) > 0.985;
            } else if (settled > limit) {
                settled = limit;
            }
            if (periodic) {
                settled++;
                sample.loopStart = settled * length;
                wave.resize((settled + 1) * length);
                sample.flags |= SAMPLE_LOOPS;
                break;
            }
            if (!steady && ((timbre[0] | timbre[5]) & 0xc0) != 0) {
                steady = 1;
                continue;
            }
            /* A held noise: a long loop, its end faded into what came
             * before its start. */
            {
                size_t start = std::max((size_t)(0.25 * sample.rate) / length,
                                        (size_t)1);
                size_t loop = std::max((size_t)(quality.noiseLoop * sample.rate) /
                                       length, (size_t)2);
                size_t blend;

                if (start + loop > frames) {
                    start = frames / 3;
                    loop = frames - start;
                }
                blend = std::min(start, loop / 2) * length;
                for (position = 0; position < blend; position++) {
                    double mix = (double)position / blend;
                    size_t at = (start + loop) * length - blend + position;

                    wave[at] = (float)(wave[at] * cos(mix * M_PI / 2) +
                                       wave[start * length - blend + position] *
                                       sin(mix * M_PI / 2));
                }
                sample.loopStart = start * length;
                wave.resize((start + loop) * length);
                sample.flags |= SAMPLE_LOOPS;
            }
            break;
        }
    }

    /* A held tone has to be let go to end. */
    if (sample.flags & SAMPLE_LOOPS)
        sample.flags &= ~SAMPLE_IGNORES_NOTE_OFF;
    peak = 0;
    for (position = 0; position < wave.size(); position++)
        peak = std::max(peak, (double)fabs(wave[position]));
    if (peak < 1) {
        sample.used = 0;
        return sample;
    }
    for (position = 0; position < wave.size(); position++)
        wave[position] = (float)(wave[position] * 30000.0 / peak);
    sample.peak = peak / 32768.0;
    sample.wave = wave;
    return sample;
}

/* The sound chip's ADPCM: 28 samples a block, each block with the best
 * of five predictors and a shift. */
static Bytes Encode(const Sample &sample, std::vector<short> *decoded)
{
    static const int filters[5][2] = {
        { 0, 0 }, { 60, 0 }, { 115, -52 }, { 98, -55 }, { 122, -60 }
    };
    size_t blocks = sample.wave.size() / BLOCK_SAMPLES;
    size_t loopBlock = sample.loopStart / BLOCK_SAMPLES;
    Bytes output(blocks * 16);
    int previous1 = 0;
    int previous2 = 0;
    size_t block;

    for (block = 0; block < blocks; block++) {
        const float *input = &sample.wave[block * BLOCK_SAMPLES];
        double bestError = 1e30;
        int bestFilter = 0;
        int bestShift = 0;
        int bestNibbles[BLOCK_SAMPLES];
        int bestPrevious1 = 0;
        int bestPrevious2 = 0;
        short bestDecoded[BLOCK_SAMPLES];
        /* A block that play jumps to cannot lean on what came before. */
        int filterCount = block == 0 ||
            ((sample.flags & SAMPLE_LOOPS) && block == loopBlock) ? 1 : 5;
        int filter;
        int shift;
        int index;
        unsigned char flags = 0;

        for (filter = 0; filter < filterCount; filter++) {
            for (shift = 0; shift <= 12; shift++) {
                int s1 = previous1;
                int s2 = previous2;
                int nibbles[BLOCK_SAMPLES];
                short values[BLOCK_SAMPLES];
                double error = 0;

                for (index = 0; index < BLOCK_SAMPLES; index++) {
                    int predicted = (s1 * filters[filter][0] +
                                     s2 * filters[filter][1] + 32) >> 6;
                    int target = (int)floor(input[index] + 0.5);
                    int step = 1 << (12 - shift);
                    int nibble = (int)floor(
                        (double)(target - predicted) / step + 0.5);
                    int value;

                    if (nibble < -8)
                        nibble = -8;
                    else if (nibble > 7)
                        nibble = 7;
                    value = predicted + nibble * step;
                    if (value < -32768)
                        value = -32768;
                    else if (value > 32767)
                        value = 32767;
                    error += (double)(value - target) * (value - target);
                    nibbles[index] = nibble;
                    values[index] = (short)value;
                    s2 = s1;
                    s1 = value;
                }
                if (error < bestError) {
                    bestError = error;
                    bestFilter = filter;
                    bestShift = shift;
                    bestPrevious1 = s1;
                    bestPrevious2 = s2;
                    memcpy(bestNibbles, nibbles, sizeof(nibbles));
                    memcpy(bestDecoded, values, sizeof(values));
                }
            }
        }
        previous1 = bestPrevious1;
        previous2 = bestPrevious2;
        if (sample.flags & SAMPLE_LOOPS) {
            if (block == loopBlock)
                flags |= 4;
            if (block + 1 == blocks)
                flags |= 3;
        } else if (block + 1 == blocks) {
            flags |= 1;
        }
        output[block * 16] = (unsigned char)(bestShift | (bestFilter << 4));
        output[block * 16 + 1] = flags;
        for (index = 0; index < BLOCK_SAMPLES; index += 2)
            output[block * 16 + 2 + index / 2] = (unsigned char)(
                (bestNibbles[index] & 15) | ((bestNibbles[index + 1] & 15) << 4));
        if (decoded != 0)
            decoded->insert(decoded->end(), bestDecoded,
                            bestDecoded + BLOCK_SAMPLES);
    }
    return output;
}

static void Put16(Bytes &bytes, unsigned int value)
{
    bytes.push_back(value & 0xff);
    bytes.push_back((value >> 8) & 0xff);
}

static void Put32(Bytes &bytes, unsigned int value)
{
    Put16(bytes, value & 0xffff);
    Put16(bytes, value >> 16);
}

static void WriteWave(const std::string &path, const std::vector<short> &wave,
                      double rate)
{
    FILE *stream = fopen(path.c_str(), "wb");
    Bytes header;

    if (stream == 0)
        return;
    header.insert(header.end(), { 'R', 'I', 'F', 'F' });
    Put32(header, 36 + wave.size() * 2);
    header.insert(header.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    Put32(header, 16);
    Put16(header, 1);
    Put16(header, 1);
    Put32(header, (unsigned int)rate);
    Put32(header, (unsigned int)rate * 2);
    Put16(header, 2);
    Put16(header, 16);
    header.insert(header.end(), { 'd', 'a', 't', 'a' });
    Put32(header, wave.size() * 2);
    fwrite(&header[0], 1, header.size(), stream);
    fwrite(&wave[0], 2, wave.size(), stream);
    fclose(stream);
}

int main(int argumentCount, char **arguments)
{
    static const Quality qualities[] = {
        { 22050, 3.0, 0.6, 0.5 }, { 18900, 2.6, 0.55, 0.45 },
        { 16000, 2.2, 0.5, 0.4 }, { 14500, 2.0, 0.5, 0.4 },
        { 13000, 1.8, 0.45, 0.35 }, { 11025, 1.6, 0.4, 0.3 },
        { 9000, 1.3, 0.35, 0.25 }, { 7500, 1.0, 0.3, 0.2 }
    };
    const char *timbrePath = 0;
    const char *musicPath = 0;
    const char *outputPath = 0;
    const char *wavePath = 0;
    size_t budget = 300 * 1024;
    std::vector<Bytes> sections;
    std::vector<Sample> samples;
    std::vector<Bytes> encoded;
    Bytes bank;
    size_t total = 0;
    unsigned int index;
    unsigned int level;
    int argument;

    for (argument = 1; argument + 1 < argumentCount; argument += 2) {
        if (strcmp(arguments[argument], "--timbres") == 0)
            timbrePath = arguments[argument + 1];
        else if (strcmp(arguments[argument], "--music") == 0)
            musicPath = arguments[argument + 1];
        else if (strcmp(arguments[argument], "--output") == 0)
            outputPath = arguments[argument + 1];
        else if (strcmp(arguments[argument], "--budget") == 0)
            budget = strtoul(arguments[argument + 1], 0, 0);
        else if (strcmp(arguments[argument], "--wav") == 0)
            wavePath = arguments[argument + 1];
        else
            Fail(std::string("unknown option ") + arguments[argument]);
    }
    if (timbrePath == 0 || musicPath == 0 || outputPath == 0)
        Fail("usage: soundbank --timbres WINGLDR.TIM --music MUSIC.MID "
             "--output SOUND.BNK [--budget BYTES] [--wav FOLDER]");

    /* WINGLDR.TIM's second section is the AdLib's instruments. */
    sections = Sections(ReadFile(timbrePath));
    if (sections.size() < 2 || sections[1].size() < 1 + TIMBRE_SIZE)
        Fail("WINGLDR.TIM has no AdLib instruments");
    g_timbres = sections[1];
    g_timbreCount = g_timbres[0];
    if (g_timbres.size() < 1 + (size_t)g_timbreCount * TIMBRE_SIZE)
        Fail("WINGLDR.TIM's AdLib instruments are cut short");
    g_pitches.resize(g_timbreCount);

    sections = Sections(ReadFile(musicPath));
    for (index = 0; index < sections.size(); index++)
        ScanSong(sections[index]);
    ScanSoundEffects();

    for (level = 0; level < sizeof(qualities) / sizeof(qualities[0]); level++) {
        samples.clear();
        encoded.clear();
        total = 0;
        for (index = 0; index < g_timbreCount; index++) {
            Sample sample;

            if (g_pitches[index].empty()) {
                sample.used = 0;
                sample.loopStart = 0;
                sample.flags = 0;
            } else {
                sample = MakeSample(index, qualities[level]);
            }
            samples.push_back(sample);
            total += sample.used ? sample.wave.size() / BLOCK_SAMPLES * 16 : 0;
        }
        if (total <= budget)
            break;
        fprintf(stderr, "soundbank: %u KB at %g Hz is over the %u KB there "
                "is room for; trying lower.\n", (unsigned int)(total >> 10),
                qualities[level].rate, (unsigned int)(budget >> 10));
    }
    if (total > budget)
        Fail("the samples do not fit the sound memory");

    bank.insert(bank.end(), { 'W', 'C', 'S', 'B' });
    Put16(bank, BANK_VERSION);
    Put16(bank, g_timbreCount);
    Put32(bank, total);
    bank.insert(bank.end(), g_timbres.begin() + 1,
                g_timbres.begin() + 1 + g_timbreCount * TIMBRE_SIZE);
    total = 0;
    for (index = 0; index < g_timbreCount; index++) {
        const Sample &sample = samples[index];
        const unsigned char *timbre = Timbre(index);
        std::vector<short> decoded;
        int frequency = 0;
        int block = 0;
        int release;
        unsigned int pitch = 0;
        unsigned int gain = 0;

        if (sample.used) {
            encoded.push_back(Encode(sample, wavePath != 0 ? &decoded : 0));
            PitchFrequency(sample.referencePitch, &frequency, &block);
            pitch = (unsigned int)floor(sample.rate * 4096.0 / SPU_RATE + 0.5);
            gain = (unsigned int)std::min(65535.0, sample.peak * 65536.0);
            if (wavePath != 0) {
                char name[64];

                sprintf(name, "/timbre%02u.wav", index);
                WriteWave(std::string(wavePath) + name, decoded, sample.rate);
            }
        } else {
            encoded.push_back(Bytes());
        }
        /* The chip's release for the carrier's release rate: both halve
         * their time with each step. */
        release = 17 - (timbre[8] & 15);
        Put32(bank, sample.used ? total : 0xffffffffU);
        Put32(bank, (unsigned int)(frequency << block));
        Put16(bank, pitch);
        Put16(bank, gain);
        Put16(bank, (unsigned int)(sample.referencePitch & 0xffff));
        bank.push_back((unsigned char)sample.flags);
        bank.push_back((unsigned char)release);
        if (sample.used) {
            printf("%2u program %3u: %5.0f Hz, %5.2f s%s, %3u KB, pitch %5.1f, "
                   "level %.3f\n", index, timbre[47], sample.rate,
                   sample.wave.size() / sample.rate,
                   (sample.flags & SAMPLE_LOOPS) ? " looped" : "       ",
                   (unsigned int)(encoded.back().size() + 512) >> 10,
                   sample.referencePitch / 256.0, sample.peak);
        }
        total += encoded.back().size();
    }
    for (index = 0; index < g_timbreCount; index++)
        bank.insert(bank.end(), encoded[index].begin(), encoded[index].end());
    {
        FILE *stream = fopen(outputPath, "wb");

        if (stream == 0 ||
            fwrite(&bank[0], 1, bank.size(), stream) != bank.size())
            Fail(std::string("cannot write ") + outputPath);
        fclose(stream);
    }
    printf("%s: %u instruments, %u KB of samples at about %g Hz\n",
           outputPath, g_timbreCount, (unsigned int)(total >> 10),
           qualities[level].rate);
    return 0;
}
