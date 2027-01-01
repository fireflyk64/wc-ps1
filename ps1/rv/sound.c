/* RetroVega's music and sound effects on the console's sound chip.
 *
 * The DOS game's music engine (music.c) turns its songs into MIDI events
 * and hands them to its OPL3 driver (opl.c), which plays them on the FM
 * chip with the game's own bank of instruments; its sound effects are
 * 8-bit recordings that sfx.c mixes for a Sound Blaster. The console has
 * neither chip: it plays samples from half a megabyte of its own, twenty
 * four at once. So the disc carries RVSOUND.BNK (tools/rvsound.py): each
 * instrument of the bank recorded from an emulated OPL3, and the effects;
 * and this file is those two units of the game over again:
 *
 *   - opl.c's interface, for sixteen of the chip's voices: the same
 *     choice of voice, the same loudness curves, a recorded note played
 *     at the pitch asked for.
 *   - sfx.c's interface, for the other eight: a sound is one voice, at
 *     its volume and pitch.
 *
 * The music engine itself is the game's, unchanged. Its events come from
 * its timer interrupt, which the port runs in the vertical blank (hle.c),
 * so the music goes on while the disc is read.
 * (The songs themselves are songs.c's.) */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <psxspu.h>
#include <hwregs_c.h>

/* The sound chip's registers at the address Sony's own libraries use
 * (0x1f80....), not the library's mirror of it (0xbf80....). On a
 * console they are the same registers. PCSX-ReARMed before August 2026
 * (the browser's build, a handheld's) knew the chip only at the first:
 * every write through the mirror was lost, and the game was silent. */
#undef IOBASE
#define IOBASE 0x1f800000

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

#define RV_MUSIC_VOICES 16
#define RV_EFFECT_VOICES 8
#define RV_ZONES 96
#define RV_EFFECTS 40
#define RV_PATCHES 64
#define RV_SPU_FIRST 0x1010U
#define RV_SPU_SIZE 0x80000U
#define RV_SPU_CHUNK 4096U
#define RV_TICKS_20TH 12

#define RV_ZONE_LOOPS 1
#define RV_ZONE_FIXED 2

/* The bank's samples are scaled to 30,000 of 32,768, and the chip plays
 * a voice at volume 0x4000 as loud as recorded; the music is played at
 * 1.75 times the OPL3's level in the game's own renderings, which leaves
 * a full score short of clipping. A level is of 65536: in 4096ths. */
#define RV_MUSIC_SCALE 1957     /* 32768/30000 * 1.75 / 4 */
/* An effect at the game's full volume (256), beside that music, as the
 * game's native build mixes the two (host/pcm.c). In 65536ths. */
#define RV_EFFECT_SCALE 4433    /* 32768/30000 * 0.1416 * 1.75 / 4 */

typedef struct RvZone {
    uint32_t address;       /* in the chip's memory */
    uint32_t pitch;         /* the chip's rate at the recorded note, x16 */
    uint16_t level;         /* its peak at full velocity, 65536 full scale */
    uint16_t attack;        /* the envelope's two registers */
    uint16_t adsr;
    uint8_t note;
    uint8_t top;            /* the highest note it serves */
    uint8_t flags;
} RvZone;

typedef struct RvEffect {
    uint32_t address;       /* 0: none */
    uint16_t pitch;
    uint16_t level;
    uint16_t fields;        /* how long it lasts at its own pitch */
} RvEffect;

typedef struct RvVoice {
    uint8_t channel;        /* 0xff: quiet since the last silence */
    uint8_t note;
    uint8_t velocity;
    uint8_t on;
    uint8_t held;           /* key up, the pedal keeps it */
    uint8_t life;
    uint8_t release;
    uint16_t at;            /* the clock at key on, or at key off */
    const RvZone *zone;
} RvVoice;

typedef struct RvChannel {
    uint8_t program;
    uint8_t volume;
    uint8_t expression;
    uint8_t pan;
    uint8_t sustain;
} RvChannel;

typedef struct RvSound {
    uint8_t on;
    uint8_t id;
    int16_t volume;
    uint32_t started;       /* in fields */
    uint32_t ends;
} RvSound;

static uint8_t g_abRvPatchZone[RV_PATCHES];
static uint8_t g_abRvPatchZones[RV_PATCHES];
static RvZone g_astRvZones[RV_ZONES];
static RvEffect g_astRvEffects[RV_EFFECTS];
static unsigned int g_nRvPatches;
static unsigned int g_nRvEffects;
static int g_nRvLoaded;         /* 0 not tried, 1 in, -1 none */

static const unsigned char *g_pbRvBank;     /* RVOPL.BNK, the game's */
static RvVoice g_astRvVoices[RV_MUSIC_VOICES];
static RvChannel g_astRvChannels[16];
static uint16_t g_wRvNow;
static uint8_t g_bRvFade;
unsigned long opl_steals;
int opl_peak;

static volatile uint32_t g_dwRvKeysOn;
static volatile uint32_t g_dwRvKeysOff;
static volatile uint8_t g_abRvEffectKey[RV_EFFECT_VOICES];
static RvSound g_astRvSounds[RV_EFFECT_VOICES];
static int g_bRvEffectsOn;
static unsigned int g_nRvNotesPlayed;
static unsigned int g_nRvEffectsPlayed;
static uint32_t g_dwRvEffectFields;

/* 40 log10(127 / x) in 0.75 dB steps, at most 63: the game's (opl.c). */
static const uint8_t g_abRvAtt40[128] = {
    63, 63, 63, 63, 63, 63, 63, 63, 63, 61, 59, 57, 55, 53, 51, 49, 48, 47,
    45, 44, 43, 42, 41, 40, 39, 38, 37, 36, 35, 34, 33, 33, 32, 31, 31, 30,
    29, 29, 28, 27, 27, 26, 26, 25, 25, 24, 24, 23, 23, 22, 22, 21, 21, 20,
    20, 19, 19, 19, 18, 18, 17, 17, 17, 16, 16, 16, 15, 15, 14, 14, 14, 13,
    13, 13, 13, 12, 12, 12, 11, 11, 11, 10, 10, 10, 10, 9, 9, 9, 8, 8, 8, 8,
    7, 7, 7, 7, 6, 6, 6, 6, 6, 5, 5, 5, 5, 4, 4, 4, 4, 4, 3, 3, 3, 3, 3, 2,
    2, 2, 2, 2, 1, 1, 1, 1, 1, 0, 0, 0
};

/* What so many 0.75 dB steps down leave, of 32768. */
static const uint16_t g_awRvGain[96] = {
    32768, 30057, 27571, 25290, 23198, 21279, 19519, 17904, 16423, 15064,
    13818, 12675, 11627, 10665, 9783, 8973, 8231, 7550, 6925, 6353, 5827,
    5345, 4903, 4497, 4125, 3784, 3471, 3184, 2920, 2679, 2457, 2254, 2068,
    1896, 1740, 1596, 1464, 1343, 1232, 1130, 1036, 950, 872, 800, 734, 673,
    617, 566, 519, 476, 437, 401, 368, 337, 309, 284, 260, 239, 219, 201,
    184, 169, 155, 142, 130, 120, 110, 101, 92, 85, 78, 71, 65, 60, 55, 50,
    46, 42, 39, 36, 33, 30, 28, 25, 23, 21, 20, 18, 16, 15, 14, 13, 12, 11,
    10, 9
};

/* A semitone's steps up, of 65536. */
static const uint32_t g_adwRvSemitone[12] = {
    65536, 69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218,
    116772, 123715
};

/* --- the bank into the chip's memory --- */

/* What the library's SpuInit sets, again at the registers' own address
 * (see IOBASE above): the chip on and unmuted, every voice at rest, the
 * main volume up. */
static void RvSpuInit(void)
{
    int voice;

    SPU_CTRL = 0x0000;
    SPU_MASTER_VOL_L = 0;
    SPU_MASTER_VOL_R = 0;
    SPU_REVERB_VOL_L = 0;
    SPU_REVERB_VOL_R = 0;
    SPU_KEY_OFF1 = 0xffff;
    SPU_KEY_OFF2 = 0x00ff;
    SPU_FM_MODE1 = 0;
    SPU_FM_MODE2 = 0;
    SPU_NOISE_MODE1 = 0;
    SPU_NOISE_MODE2 = 0;
    SPU_REVERB_ON1 = 0;
    SPU_REVERB_ON2 = 0;
    SPU_REVERB_ADDR = 0xfffe;
    SPU_CD_VOL_L = 0;
    SPU_CD_VOL_R = 0;
    SPU_EXT_VOL_L = 0;
    SPU_EXT_VOL_R = 0;
    SPU_DMA_CTRL = 0x0004;
    SPU_CTRL = 0xc001;
    for (voice = 0; voice < 24; voice++) {
        SPU_CH_VOL_L(voice) = 0;
        SPU_CH_VOL_R(voice) = 0;
        SPU_CH_FREQ(voice) = 0x1000;
        SPU_CH_ADDR(voice) = 0x200;
        SPU_CH_ADSR1(voice) = 0;
        SPU_CH_ADSR2(voice) = 0;
    }
    SPU_MASTER_VOL_L = 0x3fff;
    SPU_MASTER_VOL_R = 0x3fff;
    SPU_CD_VOL_L = 0x7fff;
    SPU_CD_VOL_R = 0x7fff;
}

/* A block into the chip's memory by DMA. (The library's SpuWrite waits
 * for the chip's status to show the transfer mode, for a third of a
 * second when it does not: an emulator that never shows it made the
 * bank's hundred blocks a minute's loading. Here the wait is a
 * millisecond at most, which is many times what the chip needs.) */
static void RvSpuStatus(uint16_t value)
{
    unsigned int patience;

    for (patience = 4096; patience != 0; patience--)
        if ((SPU_STAT & 0x0030) == value)
            break;
}

static void RvSpuWrite(unsigned int address, const uint32_t *data,
                       unsigned int bytes)
{
    BUS_SPU_CFG &= ~(0xfU << 24);
    SPU_CTRL &= 0xffcf;
    RvSpuStatus(0x0000);
    SPU_ADDR = (uint16_t)(address / 8);
    SPU_CTRL |= 0x0020;
    RvSpuStatus(0x0020);
    DMA_MADR(4) = (uint32_t)data;
    DMA_BCR(4) = 16 | ((bytes / 64) << 16);
    DMA_CHCR(4) = 0x01000201;
}

static void RvWaitTransfer(void)
{
    unsigned int patience;

    for (patience = 0x200000; patience != 0; patience--) {
        if ((DMA_CHCR(4) & (1U << 24)) == 0)
            break;
    }
    for (patience = 0x200000; patience != 0; patience--) {
        if ((SPU_STAT & 0x0400) == 0)
            break;
    }
}

static unsigned int RvLittle32(const unsigned char *bytes)
{
    return bytes[0] | bytes[1] << 8 | bytes[2] << 16 |
        (unsigned int)bytes[3] << 24;
}

static void RvLoadBank(void)
{
    static uint32_t chunk[RV_SPU_CHUNK / 4];
    unsigned char head[16];
    unsigned char record[20];
    unsigned int zones;
    unsigned int body;
    unsigned int index;
    unsigned int address;
    FILE *file;

    if (g_nRvLoaded != 0)
        return;
    g_nRvLoaded = -1;
    SpuInit();
    RvSpuInit();
    file = fopen("RVSOUND.BNK", "rb");
    if (file == 0) {
        printf("RV: no RVSOUND.BNK on the disc, so no sound\n");
        return;
    }
    if (fread(head, 1, 16, file) != 16 || memcmp(head, "RVSB", 4) != 0 ||
        head[4] != 2) {
        fclose(file);
        return;
    }
    g_nRvPatches = head[6] | head[7] << 8;
    zones = head[8] | head[9] << 8;
    g_nRvEffects = head[10] | head[11] << 8;
    body = RvLittle32(head + 12);
    if (g_nRvPatches > RV_PATCHES || zones > RV_ZONES ||
        g_nRvEffects > RV_EFFECTS ||
        RV_SPU_FIRST + body > RV_SPU_SIZE) {
        fclose(file);
        return;
    }
    for (index = 0; index < g_nRvPatches; index++) {
        fread(record, 1, 2, file);
        g_abRvPatchZone[index] = record[0];
        g_abRvPatchZones[index] = record[1];
    }
    for (index = 0; index < zones; index++) {
        RvZone *zone = &g_astRvZones[index];

        fread(record, 1, 20, file);
        zone->address = RV_SPU_FIRST + RvLittle32(record);
        zone->pitch = RvLittle32(record + 4);
        zone->level = (uint16_t)(record[8] | record[9] << 8);
        zone->attack = (uint16_t)(record[10] | record[11] << 8);
        zone->adsr = (uint16_t)(record[12] | record[13] << 8);
        zone->note = record[14];
        zone->top = record[15];
        zone->flags = record[16];
    }
    for (index = 0; index < g_nRvEffects; index++) {
        RvEffect *effect = &g_astRvEffects[index];
        unsigned int offset;

        fread(record, 1, 8, file);
        offset = RvLittle32(record);
        effect->address = offset == 0xffffffffU ? 0 : RV_SPU_FIRST + offset;
        effect->pitch = (uint16_t)(record[4] | record[5] << 8);
        effect->level = (uint16_t)(record[6] | record[7] << 8);
    }
    /* How long each effect lasts: to the next one's start. */
    for (index = 0; index < g_nRvEffects; index++) {
        RvEffect *effect = &g_astRvEffects[index];
        unsigned int end = RV_SPU_FIRST + body;
        unsigned int next;

        if (effect->address == 0)
            continue;
        for (next = index + 1; next < g_nRvEffects; next++) {
            if (g_astRvEffects[next].address != 0) {
                end = g_astRvEffects[next].address;
                break;
            }
        }
        /* 28 samples in 16 bytes, at pitch/4096 of 44,100 a second. */
        effect->fields = (uint16_t)(
            (end - effect->address) / 16 * 28 * 60 /
            ((unsigned int)effect->pitch * 44100U / 4096U + 1) + 2);
    }
    /* A silent block, where a voice that has ended waits. */
    memset(chunk, 0, 64);
    RvSpuWrite(0x1000, chunk, 64);
    RvWaitTransfer();
    address = RV_SPU_FIRST;
    while (body != 0) {
        unsigned int count = body < RV_SPU_CHUNK ? body : RV_SPU_CHUNK;

        memset(chunk, 0, sizeof(chunk));
        if (fread(chunk, 1, count, file) != count)
            break;
        RvSpuWrite(address, chunk, (count + 63U) & ~63U);
        RvWaitTransfer();
        address += count;
        body -= count;
    }
    fclose(file);
    if (body != 0) {
        printf("RV: RVSOUND.BNK is short\n");
        return;
    }
    g_nRvLoaded = 1;
    printf("RV: sound: %u instrument samples, %u effects, %u KB\n", zones,
           g_nRvEffects, (address - RV_SPU_FIRST) >> 10);
}

/* --- the keys --- */

/* The chip takes its key registers once a sample, and a second write in
 * that time replaces the first: a chord would lose all but one note. So
 * the keys gather and go to the chip together in the vertical blank
 * (RvSoundBlank). The music's are set where its interrupt runs; the
 * effects', set by the game between interrupts, are flags of their own
 * that a blank cannot half-change. */
void RvSoundBlank(int musicQuiet)
{
    uint32_t on = 0;
    uint32_t off = 0;
    unsigned int index;

    g_dwRvEffectFields++;
    if (musicQuiet) {
        on = g_dwRvKeysOn;
        off = g_dwRvKeysOff;
        g_dwRvKeysOn = 0;
        g_dwRvKeysOff = 0;
    }
    for (index = 0; index < RV_EFFECT_VOICES; index++) {
        uint8_t key = g_abRvEffectKey[index];

        if (key != 0) {
            g_abRvEffectKey[index] = 0;
            if (key == 1)
                on |= 1U << (RV_MUSIC_VOICES + index);
            else
                off |= 1U << (RV_MUSIC_VOICES + index);
        }
    }
    if (off != 0) {
        SPU_KEY_OFF1 = (uint16_t)off;
        SPU_KEY_OFF2 = (uint16_t)(off >> 16);
    }
    if (on != 0) {
        SPU_KEY_ON1 = (uint16_t)on;
        SPU_KEY_ON2 = (uint16_t)(on >> 16);
    }
}

/* --- the music: opl.c's interface --- */

int opl_bank(const unsigned char *data, unsigned long size)
{
    static const char magic[6] = "RVOPL\x1a";

    if (size < 264 || memcmp(data, magic, 6) != 0 || data[6] != 1 ||
        data[7] == 0 || size < 264 + (unsigned long)data[7] * 44)
        return 0;
    g_pbRvBank = data;
    RvLoadBank();
    return 1;
}

static void RvResetChannels(void)
{
    int channel;

    for (channel = 0; channel < 16; channel++) {
        g_astRvChannels[channel].program = 0;
        g_astRvChannels[channel].volume = 100;
        g_astRvChannels[channel].expression = 127;
        g_astRvChannels[channel].pan = 64;
        g_astRvChannels[channel].sustain = 0;
    }
}

void opl_init(void)
{
    int voice;

    for (voice = 0; voice < RV_MUSIC_VOICES; voice++) {
        g_astRvVoices[voice].channel = 0xff;
        g_astRvVoices[voice].on = 0;
        g_astRvVoices[voice].held = 0;
        SPU_CH_VOL_L(voice) = 0;
        SPU_CH_VOL_R(voice) = 0;
    }
    g_bRvFade = 0;
    RvResetChannels();
}

void opl_tick(void)
{
    g_wRvNow++;
}

/* The voice's loudness: the note's, the channel's, the fade's, as the
 * game turns the OPL3's carrier down. */
static void RvVoiceLevel(int index)
{
    const RvVoice *voice = &g_astRvVoices[index];
    const RvChannel *channel = &g_astRvChannels[voice->channel];
    unsigned int steps = ((g_abRvAtt40[voice->velocity] + 1U) >> 1) +
        g_abRvAtt40[channel->volume] + g_abRvAtt40[channel->expression] +
        g_bRvFade;
    unsigned int level;

    if (steps > 95)
        level = 0;
    else {
        level = ((unsigned int)voice->zone->level * g_awRvGain[steps]) >> 15;
        level = (level * RV_MUSIC_SCALE) >> 12;
        if (level > 0x3fff)
            level = 0x3fff;
    }
    SPU_CH_VOL_L(index) = (uint16_t)(channel->pan > 85 ? 0 : level);
    SPU_CH_VOL_R(index) = (uint16_t)(channel->pan < 43 ? 0 : level);
}

static void RvKeyOff(int index)
{
    RvVoice *voice = &g_astRvVoices[index];

    g_dwRvKeysOff |= 1U << index;
    g_dwRvKeysOn &= ~(1U << index);
    voice->on = 0;
    voice->held = 0;
    voice->at = g_wRvNow;
}

/* The voice for a new note: one never used, else the one longest
 * released past its sound's end, else longest released, else the oldest
 * past its life, else the oldest: the game's rule. */
static int RvTakeVoice(void)
{
    int index;
    int best = 0;
    int busy = 0;
    unsigned int bestScore = 0;

    for (index = 0; index < RV_MUSIC_VOICES; index++) {
        const RvVoice *voice = &g_astRvVoices[index];
        unsigned int age = (uint16_t)(g_wRvNow - voice->at);
        unsigned int score;

        if (age > 0x3fff)
            age = 0x3fff;
        if (voice->channel == 0xff)
            score = 0xffff;
        else if (!voice->on)
            score = age >= (unsigned int)voice->release * RV_TICKS_20TH ?
                0xc000 + age : 0x4000 + age;
        else if (voice->life != 0 &&
                 age >= (unsigned int)voice->life * RV_TICKS_20TH)
            score = 0x8000 + age;
        else
            score = age;
        if (score < 0x8000)
            busy++;
        if (score > bestScore || index == 0) {
            bestScore = score;
            best = index;
        }
    }
    if (bestScore < 0x4000)
        opl_steals++;
    if (busy + 1 > opl_peak)
        opl_peak = busy + 1;
    return best;
}

static void RvNoteOn(int channelIndex, int note, int velocity)
{
    const unsigned char *patch;
    const RvZone *zone;
    RvVoice *voice;
    unsigned int patchIndex;
    unsigned int zoneIndex;
    unsigned int pitch;
    int index;

    if (g_pbRvBank == 0 || g_nRvLoaded != 1)
        return;
    patchIndex = channelIndex == 9 ? g_pbRvBank[136 + note] :
        g_pbRvBank[8 + g_astRvChannels[channelIndex].program];
    if (patchIndex == 0xff || patchIndex >= g_pbRvBank[7]) {
        if (channelIndex == 9)
            return;
        patchIndex = 0;
    }
    if (patchIndex >= g_nRvPatches || g_abRvPatchZones[patchIndex] == 0)
        return;
    zoneIndex = g_abRvPatchZone[patchIndex];
    zone = &g_astRvZones[zoneIndex];
    for (index = 1; index < g_abRvPatchZones[patchIndex]; index++) {
        if (note <= zone->top)
            break;
        zone++;
    }
    patch = g_pbRvBank + 264 + patchIndex * 44;
    index = RvTakeVoice();
    voice = &g_astRvVoices[index];
    voice->channel = (uint8_t)channelIndex;
    voice->note = (uint8_t)note;
    voice->velocity = (uint8_t)velocity;
    voice->zone = zone;
    voice->on = 1;
    voice->held = 0;
    voice->at = g_wRvNow;
    voice->life = patch[15];
    voice->release = patch[16];

    pitch = zone->pitch;
    if (!(zone->flags & RV_ZONE_FIXED)) {
        int interval = note - zone->note;
        int octave = 0;

        while (interval < 0) {
            interval += 12;
            octave--;
        }
        while (interval >= 12) {
            interval -= 12;
            octave++;
        }
        /* The rate is 16ths of the chip's unit; 65536ths the semitone. */
        pitch = (unsigned int)(((uint64_t)pitch * g_adwRvSemitone[interval])
                               >> 16);
        if (octave >= 0)
            pitch <<= octave;
        else
            pitch >>= -octave;
    }
    pitch >>= 4;
    if (pitch > 0x3fff)
        pitch = 0x3fff;
    RvVoiceLevel(index);
    SPU_CH_FREQ(index) = (uint16_t)pitch;
    SPU_CH_ADDR(index) = (uint16_t)(zone->address >> 3);
    SPU_CH_ADSR1(index) = zone->attack;
    SPU_CH_ADSR2(index) = zone->adsr;
    g_dwRvKeysOn |= 1U << index;
    g_dwRvKeysOff &= ~(1U << index);
    g_nRvNotesPlayed++;
}

static void RvNoteOff(int channel, int note)
{
    int index;

    for (index = 0; index < RV_MUSIC_VOICES; index++) {
        RvVoice *voice = &g_astRvVoices[index];

        if (voice->channel == channel && voice->note == note && voice->on &&
            !voice->held) {
            if (g_astRvChannels[channel].sustain)
                voice->held = 1;
            else
                RvKeyOff(index);
        }
    }
}

static void RvControl(int channelIndex, int controller, int value)
{
    RvChannel *channel = &g_astRvChannels[channelIndex];
    int index;

    switch (controller) {
    case 7:
    case 11:
        if (controller == 7)
            channel->volume = (uint8_t)value;
        else
            channel->expression = (uint8_t)value;
        for (index = 0; index < RV_MUSIC_VOICES; index++) {
            if (g_astRvVoices[index].channel == channelIndex)
                RvVoiceLevel(index);
        }
        break;
    case 10:
        channel->pan = (uint8_t)value;
        break;
    case 64:
        channel->sustain = value >= 64;
        if (!channel->sustain) {
            for (index = 0; index < RV_MUSIC_VOICES; index++) {
                if (g_astRvVoices[index].channel == channelIndex &&
                    g_astRvVoices[index].held)
                    RvKeyOff(index);
            }
        }
        break;
    case 121:
        channel->expression = 127;
        RvControl(channelIndex, 64, 0);
        break;
    case 120:
    case 123:
        for (index = 0; index < RV_MUSIC_VOICES; index++) {
            if (g_astRvVoices[index].channel == channelIndex &&
                g_astRvVoices[index].on)
                RvKeyOff(index);
        }
        break;
    }
}

void opl_event(unsigned char status, unsigned char data1,
               unsigned char data2)
{
    int channel = status & 15;

    data1 &= 127;
    data2 &= 127;
    switch (status & 0xf0) {
    case 0x90:
        if (data2 != 0) {
            RvNoteOn(channel, data1, data2);
            break;
        }
        /* A key on at velocity 0 is a key off. */
    case 0x80:
        RvNoteOff(channel, data1);
        break;
    case 0xb0:
        RvControl(channel, data1, data2);
        break;
    case 0xc0:
        g_astRvChannels[channel].program = data1;
        break;
    }
}

void opl_fade(int level)
{
    uint8_t steps = level >= 1024 ? 0 : level <= 0 ? 63 :
        (uint8_t)((g_abRvAtt40[(level * 127) >> 10] + 1) >> 1);
    int index;

    if (steps == g_bRvFade)
        return;
    g_bRvFade = steps;
    for (index = 0; index < RV_MUSIC_VOICES; index++) {
        if (g_astRvVoices[index].channel != 0xff)
            RvVoiceLevel(index);
    }
}

void opl_uncache(void)
{
}

void opl_silence(void)
{
    int index;

    for (index = 0; index < RV_MUSIC_VOICES; index++) {
        RvVoice *voice = &g_astRvVoices[index];

        if (voice->channel != 0xff) {
            /* The fastest release. */
            SPU_CH_ADSR2(index) = (uint16_t)(voice->zone->adsr & 0xffc0);
            g_dwRvKeysOff |= 1U << index;
            g_dwRvKeysOn &= ~(1U << index);
        }
        voice->channel = 0xff;
        voice->on = 0;
        voice->held = 0;
    }
    RvResetChannels();
}

/* --- the sound effects: sfx.c's interface --- */

int16_t sfx_reserve(void)
{
    RvLoadBank();
    return g_nRvLoaded == 1 && g_nRvEffects != 0;
}

static void RvStopEffects(void)
{
    int index;

    for (index = 0; index < RV_EFFECT_VOICES; index++) {
        if (g_astRvSounds[index].on)
            g_abRvEffectKey[index] = 2;
        g_astRvSounds[index].on = 0;
    }
}

int16_t sfx_flight_start(void)
{
    if (g_nRvLoaded != 1 || g_nRvEffects == 0)
        return 0;
    RvStopEffects();
    g_bRvEffectsOn = 1;
    return 1;
}

void sfx_flight_end(void)
{
    if (g_bRvEffectsOn)
        RvStopEffects();
    g_bRvEffectsOn = 0;
}

void sfx_play(int16_t id, int16_t volume, int16_t pitch256)
{
    const RvEffect *effect;
    uint32_t now = g_dwRvEffectFields;
    unsigned int pitch;
    unsigned int level;
    int index;
    int chosen = -1;
    int same = 0;
    int oldest = -1;

    if (!g_bRvEffectsOn || id < 0 || id >= (int)g_nRvEffects || volume < 6)
        return;
    effect = &g_astRvEffects[id];
    if (effect->address == 0)
        return;
    if (volume > 256)
        volume = 256;
    for (index = 0; index < RV_EFFECT_VOICES; index++) {
        RvSound *sound = &g_astRvSounds[index];

        if (sound->on && (int32_t)(now - sound->ends) >= 0)
            sound->on = 0;
        if (!sound->on) {
            if (chosen < 0)
                chosen = index;
            continue;
        }
        if (sound->id == id) {
            same++;
            if (oldest < 0 ||
                (int32_t)(sound->started -
                          g_astRvSounds[oldest].started) < 0)
                oldest = index;
        }
    }
    /* Three of one sound at most: the oldest of them gives way. */
    if (same >= 3)
        chosen = oldest;
    if (chosen < 0) {
        /* All playing: the quietest gives way, if it is quieter. */
        chosen = 0;
        for (index = 1; index < RV_EFFECT_VOICES; index++) {
            if (g_astRvSounds[index].volume < g_astRvSounds[chosen].volume)
                chosen = index;
        }
        if (g_astRvSounds[chosen].volume > volume)
            return;
    }
    if (pitch256 < 128)
        pitch256 = 128;
    if (pitch256 > 512)
        pitch256 = 512;
    pitch = ((unsigned int)effect->pitch * (unsigned int)pitch256) >> 8;
    if (pitch > 0x3fff)
        pitch = 0x3fff;
    level = ((unsigned int)effect->level * (unsigned int)volume) >> 8;
    level = (level * RV_EFFECT_SCALE) >> 16;
    if (level > 0x3fff)
        level = 0x3fff;
    g_astRvSounds[chosen].on = 1;
    g_astRvSounds[chosen].id = (uint8_t)id;
    g_astRvSounds[chosen].volume = volume;
    g_astRvSounds[chosen].started = now;
    g_astRvSounds[chosen].ends = now +
        (unsigned int)effect->fields * 256U / (unsigned int)pitch256;
    /* Not keyed while its registers change. */
    g_abRvEffectKey[chosen] = 0;
    index = RV_MUSIC_VOICES + chosen;
    SPU_CH_VOL_L(index) = (uint16_t)level;
    SPU_CH_VOL_R(index) = (uint16_t)level;
    SPU_CH_FREQ(index) = (uint16_t)pitch;
    SPU_CH_ADDR(index) = (uint16_t)(effect->address >> 3);
    SPU_CH_ADSR1(index) = 0x00ff;
    SPU_CH_ADSR2(index) = 0x1f28;
    g_abRvEffectKey[chosen] = 1;
    g_nRvEffectsPlayed++;
}

/* The tests' line: what has been played, and the chip's voices sounding
 * now (their envelopes' levels are not nothing). */
void RvSoundReport(void)
{
    unsigned int sounding = 0;
    int index;

    for (index = 0; index < 24; index++) {
        if (SPU_CH_ADSR_VOL(index) != 0)
            sounding++;
    }
    printf("RV: sound: %u notes and %u effects played, %u voices sounding\n",
           g_nRvNotesPlayed, g_nRvEffectsPlayed, sounding);
}

void sfx_poll(void)
{
}

/* The DOS game counts the samples it has mixed, for its tests: here,
 * as many as the time the effects have been on would have. */
uint32_t sfx_mixed(void)
{
    return g_bRvEffectsOn ? g_dwRvEffectFields * (22050 / 60) : 0;
}
