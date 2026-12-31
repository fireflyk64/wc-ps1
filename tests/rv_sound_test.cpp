/* RetroVega's sound driver for the console (ps1/rv/sound.c) on this
 * machine: a song's events or a sound effect through the driver, and the
 * sound chip's part played by a small model of it, to a WAV file.
 * tools/rvsoundcheck.py compares that with the game's own rendering of
 * the same song on an emulated OPL3.
 *
 *   rv_sound_test --songs RVSONGS.DAT --bank RVOPL.BNK
 *                 (--song N | --effect N) --seconds S --wav OUT.WAV
 *
 * Run in the folder with RVSOUND.BNK. */
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "psxspu.h"
int opl_bank(const unsigned char *data, unsigned long size);
void opl_init(void);
void opl_event(unsigned char st, unsigned char d1, unsigned char d2);
void opl_tick(void);
int16_t sfx_reserve(void);
int16_t sfx_flight_start(void);
void sfx_play(int16_t id, int16_t volume, int16_t pitch256);
void RvSoundBlank(int musicQuiet);
}

#define SPU_SIZE 0x80000
#define SPU_RATE 44100

static void Fail(const char *text)
{
    fprintf(stderr, "rv_sound_test: %s\n", text);
    exit(1);
}

static std::vector<unsigned char> ReadFile(const char *path)
{
    std::vector<unsigned char> bytes;
    unsigned char buffer[65536];
    size_t count;
    FILE *stream = fopen(path, "rb");

    if (stream == 0)
        Fail(path);
    while ((count = fread(buffer, 1, sizeof(buffer), stream)) != 0)
        bytes.insert(bytes.end(), buffer, buffer + count);
    fclose(stream);
    return bytes;
}

/* --- the chip: ADPCM voices with the envelope's sustain and release --- */

unsigned short g_awHostSpuVoice[24][8];
unsigned short g_awHostSpuKeys[4];
unsigned short g_awHostSpuMaster[2];
static unsigned char g_abSpuMemory[SPU_SIZE];
static unsigned int g_nSpuTransfer;

struct ChipVoice {
    int on;
    int releasing;
    int attacking;
    unsigned int position;
    unsigned int loop;
    unsigned int counter;
    int index;
    int level;
    int count;
    int history1;
    int history2;
    int previous;
    short block[28];
    unsigned char flags;
};
static ChipVoice g_aChip[24];

void SpuInit(void) {}
SPU_TransferMode SpuSetTransferMode(SPU_TransferMode mode) { return mode; }
int SpuIsTransferCompleted(int) { return 1; }

uint32_t SpuSetTransferStartAddr(uint32_t addr)
{
    g_nSpuTransfer = addr;
    return addr;
}

size_t SpuWrite(const uint32_t *data, size_t size)
{
    if (g_nSpuTransfer + size > SPU_SIZE)
        Fail("a write past the sound memory");
    memcpy(g_abSpuMemory + g_nSpuTransfer, data, size);
    return size;
}

static void DecodeBlock(ChipVoice *voice)
{
    static const int filters[5][2] = {
        { 0, 0 }, { 60, 0 }, { 115, -52 }, { 98, -55 }, { 122, -60 }
    };
    const unsigned char *block =
        g_abSpuMemory + (voice->position & (SPU_SIZE - 16));
    int shift = block[0] & 15;
    int filter = std::min(block[0] >> 4, 4);

    voice->flags = block[1];
    if (voice->flags & 4)
        voice->loop = voice->position;
    for (int index = 0; index < 28; index++) {
        int nibble = (block[2 + index / 2] >> ((index & 1) * 4)) & 15;
        int value;

        if (nibble >= 8)
            nibble -= 16;
        value = (nibble << 12 >> shift) +
            ((voice->history1 * filters[filter][0] +
              voice->history2 * filters[filter][1] + 32) >> 6);
        value = std::max(-32768, std::min(32767, value));
        voice->block[index] = (short)value;
        voice->history2 = voice->history1;
        voice->history1 = value;
    }
    voice->index = 0;
}

static void ChipKeys(void)
{
    unsigned int on = g_awHostSpuKeys[0] | (g_awHostSpuKeys[1] << 16);
    unsigned int off = g_awHostSpuKeys[2] | (g_awHostSpuKeys[3] << 16);

    memset(g_awHostSpuKeys, 0, sizeof(g_awHostSpuKeys));
    for (int index = 0; index < 24; index++) {
        ChipVoice *voice = &g_aChip[index];

        if (off & (1U << index))
            voice->releasing = 1;
        if (on & (1U << index)) {
            memset(voice, 0, sizeof(*voice));
            voice->on = 1;
            voice->attacking = 1;
            voice->position = g_awHostSpuVoice[index][3] * 8U;
            voice->loop = voice->position;
            DecodeBlock(voice);
        }
    }
}

static void ChipSample(int *left, int *right)
{
    *left = 0;
    *right = 0;
    for (int index = 0; index < 24; index++) {
        ChipVoice *voice = &g_aChip[index];
        const unsigned short *registers = g_awHostSpuVoice[index];
        int current;
        int sample;
        int shift;
        int step = -8;
        int exponential;
        int falling;

        if (!voice->on)
            continue;
        current = voice->block[voice->index];
        sample = voice->previous +
            (int)(((long long)(current - voice->previous) *
                   (int)voice->counter) >> 12);
        sample = sample * voice->level >> 15;
        *left += sample * (short)(registers[0] << 1) >> 15;
        *right += sample * (short)(registers[1] << 1) >> 15;

        if (voice->attacking && !voice->releasing) {
            int rise = 7 - ((registers[4] >> 8) & 3);

            shift = (registers[4] >> 10) & 31;
            if (shift < 11)
                rise <<= 11 - shift;
            if (++voice->count >= (1 << std::max(0, shift - 11))) {
                voice->count = 0;
                voice->level += rise;
                if (voice->level >= 0x7fff) {
                    voice->level = 0x7fff;
                    voice->attacking = 0;
                }
            }
            falling = 0;
            exponential = 0;
        } else if (voice->releasing) {
            shift = registers[5] & 31;
            exponential = registers[5] & 0x20;
            falling = 1;
        } else {
            shift = (registers[5] >> 8) & 31;
            exponential = registers[5] & 0x8000;
            falling = registers[5] & 0x4000;
        }
        if (falling) {
            if (shift < 11)
                step <<= 11 - shift;
            if (exponential)
                step = step * voice->level >> 15;
            if (++voice->count >= (1 << std::max(0, shift - 11))) {
                voice->count = 0;
                voice->level += step;
                if (voice->level <= 0) {
                    voice->level = 0;
                    if (voice->releasing)
                        voice->on = 0;
                }
            }
        }
        voice->counter += std::min((int)registers[2], 0x3fff);
        while (voice->counter >= 0x1000) {
            voice->counter -= 0x1000;
            voice->previous = voice->block[voice->index];
            if (++voice->index < 28)
                continue;
            if (voice->flags & 1) {
                voice->position = voice->loop;
                if (!(voice->flags & 2)) {
                    voice->on = 0;
                    break;
                }
            } else {
                voice->position += 16;
            }
            DecodeBlock(voice);
        }
    }
}

int main(int argumentCount, char **arguments)
{
    const char *songs = 0;
    const char *bank = 0;
    const char *wav = 0;
    int song = -1;
    int effect = -1;
    double seconds = 10;
    std::vector<unsigned char> bankBytes;
    std::vector<unsigned char> events;
    std::vector<short> output;
    size_t cursor = 0;
    unsigned int wait = 0;
    int havePending = 0;
    unsigned int notes = 0;

    for (int index = 1; index + 1 < argumentCount; index += 2) {
        std::string option = arguments[index];
        const char *value = arguments[index + 1];

        if (option == "--songs") songs = value;
        else if (option == "--bank") bank = value;
        else if (option == "--wav") wav = value;
        else if (option == "--song") song = atoi(value);
        else if (option == "--effect") effect = atoi(value);
        else if (option == "--seconds") seconds = atof(value);
        else Fail("an option it does not know");
    }
    if (bank == 0 || wav == 0 || (song < 0 && effect < 0))
        Fail("usage: --songs FILE --bank FILE (--song N | --effect N) "
             "--seconds S --wav FILE");
    bankBytes = ReadFile(bank);
    if (!opl_bank(bankBytes.data(), bankBytes.size()))
        Fail("not the game's bank");
    opl_init();
    if (!sfx_reserve() || !sfx_flight_start())
        Fail("no RVSOUND.BNK here");
    if (song >= 0) {
        std::vector<unsigned char> all = ReadFile(songs);
        size_t at = 4096;

        if (song >= all[4])
            Fail("no such song");
        for (int index = 0; index < song; index++) {
            unsigned int size = all[8 + index * 4] | all[9 + index * 4] << 8 |
                all[10 + index * 4] << 16;

            at += (size + 2047) / 2048 * 2048;
        }
        events.assign(all.begin() + at,
                      all.begin() + at +
                      (all[8 + song * 4] | all[9 + song * 4] << 8 |
                       all[10 + song * 4] << 16));
    }
    for (int field = 0; field < (int)(seconds * 60); field++) {
        if (effect >= 0 && field == 0)
            sfx_play((int16_t)effect, 256, 256);
        /* The music's interrupt, four times a field. */
        for (int tick = 0; tick < 4 && !events.empty(); tick++) {
            opl_tick();
            for (;;) {
                const unsigned char *event = events.data() + cursor * 6;

                if (!havePending) {
                    wait = event[0] | event[1] << 8;
                    havePending = 1;
                }
                if (wait != 0) {
                    wait--;
                    break;
                }
                havePending = 0;
                if (event[2] >= 0x80) {
                    opl_event(event[2], event[3], event[4]);
                    if ((event[2] & 0xf0) == 0x90 && event[4] != 0)
                        notes++;
                }
                cursor++;
                if ((event[5] & 1) || (cursor + 1) * 6 > events.size())
                    cursor = 0;
            }
        }
        RvSoundBlank(1);
        ChipKeys();
        for (int sample = 0; sample < SPU_RATE / 60; sample++) {
            int left;
            int right;

            ChipSample(&left, &right);
            output.push_back((short)std::max(-32768, std::min(32767, left)));
            output.push_back((short)std::max(-32768,
                                             std::min(32767, right)));
        }
    }
    {
        FILE *stream = fopen(wav, "wb");
        unsigned int data = (unsigned int)output.size() * 2;
        unsigned int value;
        unsigned short word;

        if (stream == 0)
            Fail(wav);
        fwrite("RIFF", 1, 4, stream);
        value = 36 + data; fwrite(&value, 4, 1, stream);
        fwrite("WAVEfmt ", 1, 8, stream);
        value = 16; fwrite(&value, 4, 1, stream);
        word = 1; fwrite(&word, 2, 1, stream);
        word = 2; fwrite(&word, 2, 1, stream);
        value = SPU_RATE; fwrite(&value, 4, 1, stream);
        value = SPU_RATE * 4; fwrite(&value, 4, 1, stream);
        word = 4; fwrite(&word, 2, 1, stream);
        word = 16; fwrite(&word, 2, 1, stream);
        fwrite("data", 1, 4, stream);
        fwrite(&data, 4, 1, stream);
        fwrite(output.data(), 2, output.size(), stream);
        fclose(stream);
    }
    printf("rv_sound_test: %u notes\n", notes);
    return 0;
}
