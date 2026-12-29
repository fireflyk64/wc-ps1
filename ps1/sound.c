/* Music and sound effects. The DOS game's are MIDI scores for an AdLib,
 * played by its OriginFX driver. The console's sound chip plays samples
 * instead, so the disc carries one of each AdLib instrument
 * (tools/soundbank.cpp makes them from the player's data), and this is
 * the driver over again for the chip's 24 voices: the sequencer, the
 * instruments' pitch envelopes and vibrato, and the sound effects, as
 * the game's SDL2 port has them in src/port/audio/originfx.cpp.
 *
 * The samples and the packed scores live in the sound chip's own half
 * megabyte, so the music costs the game's memory one score at a time.
 * The driver runs sixty times a second in the vertical blank interrupt. */
#include "wc1.h"
#include "ps1.h"

#include <psxgpu.h>
#include <psxspu.h>
#include <stdlib.h>
#include <string.h>

#include "originfx_tables.h"

#define PS1_TIMBRE_SIZE 48
#define PS1_TIMBRE_LIMIT 128
#define PS1_SONG_LIMIT 64
#define PS1_TRACK_LIMIT 32
#define PS1_CHANNEL_COUNT 26
#define PS1_SYNTH_VOICES 12
#define PS1_EFFECT_SLOTS 32
#define PS1_EFFECT_CHANNELS 8
#define PS1_FIRST_EFFECT_CHANNEL 1
#define PS1_EVENTS_PER_TICK 4096

/* The sound chip's memory: its first 0x1000 bytes are its capture
 * buffers, and a silent block follows them. */
#define PS1_SPU_SIZE 0x80000U
#define PS1_SPU_FIRST 0x1010U
#define PS1_SPU_CHUNK 4096U

#define PS1_SAMPLE_IGNORES_NOTE_OFF 1
#define PS1_SAMPLE_FIXED_PITCH 2
#define PS1_SAMPLE_LOOPS 4

/* One voice at the AdLib's own level is quiet beside a console's games;
 * this many times it, in 64ths. Twice is as far as a full score goes
 * without its peaks clipping. */
#define PS1_VOICE_LEVEL 128

int SdlDecompressOriginLzw(const unsigned char *source, size_t sourceSize,
                           unsigned char *destination,
                           size_t destinationSize, size_t *writtenSize);

typedef struct Ps1Sample {
    unsigned int address;       /* in the chip's memory, 0 for none */
    unsigned int frequency;     /* the AdLib's, at the recorded pitch */
    unsigned short pitch;       /* the chip's rate for the recorded pitch */
    unsigned short level;       /* its peak, 65536 the AdLib's full scale */
    short recordedPitch;
    unsigned char flags;
    unsigned char release;
} Ps1Sample;

typedef struct Ps1Track {
    const unsigned char *start;
    const unsigned char *end;
    const unsigned char *cursor;
    unsigned int wait;
    unsigned char runningStatus;
    unsigned char done;
} Ps1Track;

typedef struct Ps1Song {
    unsigned char *midi;
    Ps1Track tracks[PS1_TRACK_LIMIT];
    unsigned int trackCount;
    unsigned int division;
    unsigned int tempo;
    unsigned int tickTime;
    int number;
    int position;
    unsigned char started;
    unsigned char leaveAtLoop;
    unsigned char finished;
} Ps1Song;

typedef struct Ps1Channel {
    unsigned short pitchBend;
    unsigned short volume;
    unsigned short modulationDepth;
    unsigned char program;
    unsigned char modulationRate;
    unsigned char pan;
    unsigned char bendRange;    /* its instrument's */
} Ps1Channel;

typedef struct Ps1Voice {
    const unsigned char *timbre;
    unsigned int age;
    unsigned int startTick;
    int envelopePitch;
    int modulationPitch;
    unsigned int restTick;      /* until when its let-go note still sounds */
    unsigned int retireTick;    /* when it has died away */
    unsigned short scale;       /* of its volume, 256 for all of it */
    unsigned short progress;    /* of the attack when it was let go */
    unsigned short startProgress;
    unsigned char channel;
    unsigned char note;
    unsigned char velocity;
    unsigned char envelopeState;
    unsigned char modulationPhase;
    unsigned char active;
} Ps1Voice;

/* An AdLib's worth of voices: one for the music, one for the effects. */
typedef struct Ps1Synth {
    Ps1Channel channels[PS1_CHANNEL_COUNT];
    Ps1Voice voices[PS1_SYNTH_VOICES];
    unsigned int nextAge;
    unsigned int ticks;         /* sixtieths it has run for */
    unsigned int gain;          /* 0 to 0x7fff, the player's setting */
    int firstVoice;             /* of the chip's */
} Ps1Synth;

typedef struct Ps1Effect {
    const unsigned char *record;
    unsigned int age;
    int tag;
    int priority;
    unsigned short remainingTicks;
    unsigned char channel;
    unsigned char currentNote;
    unsigned char volume;
    unsigned char pan;
    unsigned char active;
} Ps1Effect;

static unsigned char g_abPs1Timbres[PS1_TIMBRE_LIMIT * PS1_TIMBRE_SIZE];
static Ps1Sample g_aPs1Samples[PS1_TIMBRE_LIMIT];
static unsigned int g_nPs1TimbreCount;
/* The packed scores: where MUSIC.MID sits in the chip's memory, and its
 * directory. */
static unsigned int g_nPs1MusicAddress;
static unsigned int g_nPs1MusicSize;
static unsigned int g_anPs1SongOffsets[PS1_SONG_LIMIT + 1];
static unsigned char g_abPs1SongPacked[PS1_SONG_LIMIT];
static unsigned int g_nPs1SongCount;

static Ps1Synth g_stPs1Music;
static Ps1Synth g_stPs1Effects;
static Ps1Effect g_aPs1Effects[PS1_EFFECT_SLOTS];
static unsigned int g_nPs1NextEffectAge = 1;
static unsigned int g_nPs1RapidFireTag;
static Ps1Song g_aPs1Songs[2];
static Ps1Song *volatile g_pPs1Song;
static Ps1Song *volatile g_pPs1QueuedSong;
/* Scores the interrupt is done with, for the game's side to free. */
static unsigned char *volatile g_apPs1Spent[4];
static int g_nPs1MusicSetting = -1;
static int g_nPs1EffectSetting = -1;
static int g_nPs1FieldRate = 60;
static int g_nPs1ServiceTime;
static unsigned int g_nPs1KeysOn;
static unsigned int g_nPs1KeysOff;
static volatile int g_nPs1SoundLock;
static volatile int g_nPs1MissedTicks;
static int g_bPs1SoundReady;

static void Ps1LockSound(void)
{
    g_nPs1SoundLock++;
}

static void Ps1UnlockSound(void)
{
    g_nPs1SoundLock--;
}

/* The instruments. */
static int Ps1Signed16(const unsigned char *bytes)
{
    return (short)(bytes[0] | (bytes[1] << 8));
}

static int Ps1ShiftRight(int value, unsigned int count)
{
    if (count >= 31)
        return value < 0 ? -1 : 0;
    return value >> count;
}

static const unsigned char *Ps1FindTimbre(unsigned int program)
{
    const unsigned char *timbre = g_abPs1Timbres;
    unsigned int index;

    for (index = 0; index < g_nPs1TimbreCount; index++) {
        if (timbre[47] == program)
            return timbre;
        timbre += PS1_TIMBRE_SIZE;
    }
    return g_abPs1Timbres;
}

/* An instrument may be several, sounded together. */
static const unsigned char *Ps1NextTimbre(const unsigned char *timbre)
{
    if (timbre[38] == 0 ||
        timbre + PS1_TIMBRE_SIZE >=
            g_abPs1Timbres + g_nPs1TimbreCount * PS1_TIMBRE_SIZE)
        return 0;
    return timbre + PS1_TIMBRE_SIZE;
}

static const Ps1Sample *Ps1TimbreSample(const unsigned char *timbre)
{
    return &g_aPs1Samples[(timbre - g_abPs1Timbres) / PS1_TIMBRE_SIZE];
}

static int Ps1ChipVoice(const Ps1Synth *synth, const Ps1Voice *voice)
{
    return synth->firstVoice + (int)(voice - synth->voices);
}

/* The chip takes its key register once a sample, and a second write in
 * that time replaces the first: a chord's notes would lose all but one.
 * So the keys gather here and go to the chip together, once a tick. */
static void Ps1KeyOn(int chipVoice)
{
    g_nPs1KeysOn |= 1U << chipVoice;
    g_nPs1KeysOff &= ~(1U << chipVoice);
}

static void Ps1KeyOff(int chipVoice)
{
    g_nPs1KeysOff |= 1U << chipVoice;
    g_nPs1KeysOn &= ~(1U << chipVoice);
}

static void Ps1WriteKeys(void)
{
    if (g_nPs1KeysOff != 0) {
        SPU_KEY_OFF1 = (unsigned short)g_nPs1KeysOff;
        SPU_KEY_OFF2 = (unsigned short)(g_nPs1KeysOff >> 16);
        g_nPs1KeysOff = 0;
    }
    if (g_nPs1KeysOn != 0) {
        SPU_KEY_ON1 = (unsigned short)g_nPs1KeysOn;
        SPU_KEY_ON2 = (unsigned short)(g_nPs1KeysOn >> 16);
        g_nPs1KeysOn = 0;
    }
}

/* The AdLib's frequency for a pitch in 256ths of a semitone, as the
 * driver sets it: a frequency number, and the octave to shift it by. */
static unsigned int Ps1PitchFrequency(int pitch, int *octave)
{
    int note = pitch >> 8;
    int fraction = pitch & 0xff;
    int index = (note + 6) % 12;
    int block;
    int frequency;

    if (index < 0)
        index += 12;
    block = (note + 6 - index) / 12 - 2;
    if (block < 0)
        block = 0;
    else if (block > 7)
        block = 7;
    frequency = g_anPs1FrequencyNumbers[index] +
        (g_anPs1FrequencyNumbers[index + 1] -
         g_anPs1FrequencyNumbers[index]) * fraction / 256;
    if (frequency > 0x3ff)
        frequency = 0x3ff;
    *octave = block;
    return (unsigned int)frequency;
}

/* A voice's pitch now: its note through the instrument's key tracking,
 * with its tuning, pitch envelope, vibrato and the channel's bend. */
static int Ps1VoicePitch(const Ps1Synth *synth, const Ps1Voice *voice)
{
    const Ps1Channel *channel = &synth->channels[voice->channel];
    int keyPitch = (voice->note - 60) * 256;
    int keyTracking = (signed char)voice->timbre[39];
    unsigned int trackingShift;

    if (keyTracking < 0) {
        keyPitch = -keyPitch;
        trackingShift = (unsigned char)~keyTracking;
    } else {
        trackingShift = keyTracking;
    }
    return Ps1ShiftRight(keyPitch, trackingShift) + 60 * 256 +
        voice->envelopePitch + Ps1Signed16(voice->timbre + 36) +
        voice->modulationPitch +
        Ps1ShiftRight((channel->pitchBend - 0x2000) *
                      channel->bendRange, 8);
}

static void Ps1WriteVoiceFrequency(Ps1Synth *synth, Ps1Voice *voice)
{
    const Ps1Sample *sample = Ps1TimbreSample(voice->timbre);
    unsigned int rate = sample->pitch;
    int octave;

    if (sample->address == 0)
        return;
    if ((sample->flags & PS1_SAMPLE_FIXED_PITCH) == 0) {
        rate = sample->pitch *
            Ps1PitchFrequency(Ps1VoicePitch(synth, voice), &octave);
        rate = (rate << octave) / sample->frequency;
        if (rate > 0x3fff)
            rate = 0x3fff;
        else if (rate == 0)
            rate = 1;
    }
    SPU_CH_FREQ(Ps1ChipVoice(synth, voice)) = (unsigned short)rate;
}

/* How far a voice's attack has come by now, 4096 for all the way. The
 * sample has the instrument's attack in it and goes on rising after the
 * key is up, where the AdLib would fall away from the level it had
 * reached: a run of very short notes, as the fly-by is, would be far too
 * loud. So a note let go early is turned down to the level it reached.
 * And as on the AdLib, a note on a voice that has only just been let go
 * takes up the attack where that one left it, so such a run swells.
 *
 * The AdLib's attack halves its time with every four steps of its rate:
 * four times the carrier's setting, and a little more the higher the
 * note. */
static unsigned int Ps1AttackProgress(const Ps1Synth *synth,
                                      const Ps1Voice *voice)
{
    /* Ticks of a rate's attack times 256, for the four rates of an
     * octave: 339 ticks at rate 0. */
    static const unsigned int lengths[4] = { 86835, 73020, 61402, 51633 };
    const unsigned char *timbre = voice->timbre;
    unsigned int attack = timbre[7] >> 4;
    unsigned int elapsed = (synth->ticks - voice->startTick) << 8;
    unsigned int length;
    unsigned int frequency;
    unsigned int progress;
    int octave;
    int rate;

    if (attack == 15 || timbre[11] >= 7)
        return 4096;
    frequency = Ps1PitchFrequency(Ps1VoicePitch(synth, voice), &octave);
    rate = octave * 2 + (int)(frequency >> 9);
    if ((timbre[5] & 0x10) == 0)
        rate >>= 2;
    rate += (int)attack * 4;
    length = lengths[rate & 3] >> (rate >> 2);
    if (elapsed >= length || elapsed >= 0x80000U)
        return 4096;
    progress = voice->startProgress + elapsed * 4096U / length;
    return progress > 4096 ? 4096 : progress;
}

/* The level at that point of the attack, 256 at the end of it: the
 * AdLib's creeps at first and then comes up quickly. */
static unsigned int Ps1AttackLevel(unsigned int progress)
{
    static const unsigned short levels[17] = {
        0, 1, 2, 8, 26, 54, 90, 126, 159, 185, 206, 221, 232, 239, 245, 250,
        256
    };
    unsigned int index = progress >> 8;
    unsigned int part = progress & 0xff;

    if (index >= 16)
        return 256;
    return levels[index] + (((levels[index + 1] - levels[index]) * part) >> 8);
}

/* The carrier's level in the AdLib's 0.75 dB steps of attenuation, for a
 * note's velocity and its channel's volume. */
static int Ps1CarrierLevel(const unsigned char *timbre,
                           unsigned int velocity, unsigned int volume)
{
    unsigned int sensitivity = timbre[12];
    int level = timbre[6] & 0x3f;

    if (sensitivity == 0 && volume >= 0x100U)
        return level;
    if (sensitivity > 7)
        sensitivity = 7;
    level += Ps1ShiftRight(63 - (int)velocity, 7 - sensitivity);
    level = 63 - Ps1ShiftRight((int)volume * (63 - level), 8);
    if (level < 0)
        level = 0;
    else if (level > 63)
        level = 63;
    return level;
}

static int Ps1PannedLevel(int level, unsigned int pan, int right)
{
    unsigned int scale;
    unsigned int divisor;

    if (right) {
        if (pan >= 64)
            return level;
        scale = pan;
        divisor = 64;
    } else {
        if (pan <= 64)
            return level;
        scale = 127 - pan;
        divisor = 63;
    }
    return 63 - (int)(scale * (63 - level) / divisor);
}

/* The chip's volume for a sample played STEPS of 0.75 dB below the level
 * it was recorded at (above, when negative): eight steps halve it. */
static unsigned short Ps1StepVolume(const Ps1Synth *synth,
                                    const Ps1Sample *sample, int steps,
                                    unsigned int scale)
{
    static const unsigned short eighths[8] = {
        32768, 30048, 27554, 25268, 23170, 21247, 19484, 17867
    };
    unsigned int volume;
    int shift;

    steps += 64;
    volume = (sample->level * (unsigned int)eighths[steps & 7]) >> 15;
    /* 0x4000 is the chip's full volume, for a sample at full scale. */
    volume = volume * PS1_VOICE_LEVEL >> 8;
    volume = volume * (synth->gain >> 3) >> 12;
    volume = volume * scale >> 8;
    shift = (steps >> 3) - 8;
    if (shift >= 0)
        volume >>= shift;
    else if (volume >= (0x4000U >> -shift))
        volume = 0x3fff;
    else
        volume <<= -shift;
    return (unsigned short)(volume > 0x3fff ? 0x3fff : volume);
}

static void Ps1WriteVoiceLevels(Ps1Synth *synth, Ps1Voice *voice)
{
    const Ps1Sample *sample = Ps1TimbreSample(voice->timbre);
    Ps1Channel *channel = &synth->channels[voice->channel];
    int chipVoice = Ps1ChipVoice(synth, voice);
    int recorded = voice->timbre[6] & 0x3f;
    int level;

    if (sample->address == 0)
        return;
    level = Ps1CarrierLevel(voice->timbre, voice->velocity, channel->volume);
    SPU_CH_VOL_L(chipVoice) = Ps1StepVolume(
        synth, sample, Ps1PannedLevel(level, channel->pan, 0) - recorded,
        voice->scale);
    SPU_CH_VOL_R(chipVoice) = Ps1StepVolume(
        synth, sample, Ps1PannedLevel(level, channel->pan, 1) - recorded,
        voice->scale);
}

static void Ps1ReleaseVoice(Ps1Synth *synth, Ps1Voice *voice);

/* A free voice, the one let go longest ago; with none, the oldest. */
static Ps1Voice *Ps1ChooseVoice(Ps1Synth *synth)
{
    Ps1Voice *oldestFree = 0;
    Ps1Voice *oldest = &synth->voices[0];
    Ps1Voice *voice;

    for (voice = synth->voices; voice < synth->voices + PS1_SYNTH_VOICES;
         voice++) {
        if (voice->active == 0) {
            if (oldestFree == 0 || voice->age < oldestFree->age)
                oldestFree = voice;
        } else if (voice->age < oldest->age || oldest->active == 0) {
            oldest = voice;
        }
    }
    return oldestFree != 0 ? oldestFree : oldest;
}

static void Ps1StartTimbre(Ps1Synth *synth, unsigned int channelIndex,
                           unsigned int note, unsigned int velocity,
                           const unsigned char *timbre)
{
    const Ps1Sample *sample = Ps1TimbreSample(timbre);
    Ps1Voice *voice = Ps1ChooseVoice(synth);
    int chipVoice = Ps1ChipVoice(synth, voice);

    if (voice->active != 0)
        Ps1ReleaseVoice(synth, voice);
    voice->timbre = timbre;
    voice->age = synth->nextAge++;
    voice->channel = (unsigned char)channelIndex;
    voice->note = (unsigned char)note;
    voice->velocity = (unsigned char)velocity;
    voice->envelopeState = 2;
    voice->modulationPhase = 0;
    voice->envelopePitch = Ps1Signed16(timbre + 18);
    voice->modulationPitch = 0;
    voice->startTick = synth->ticks;
    voice->startProgress =
        (int)(voice->restTick - synth->ticks) > 0 ? voice->progress : 0;
    voice->scale = 256;
    voice->active = 1;
    if (sample->address == 0) {
        Ps1KeyOff(chipVoice);
        return;
    }
    Ps1WriteVoiceLevels(synth, voice);
    Ps1WriteVoiceFrequency(synth, voice);
    SPU_CH_ADDR(chipVoice) = (unsigned short)(sample->address >> 3);
    /* The sample holds the attack and the decay; the chip only lets the
     * note go, at the AdLib's release rate. */
    SPU_CH_ADSR1(chipVoice) = 0x00ff;
    SPU_CH_ADSR2(chipVoice) = (unsigned short)(0x1f20 | sample->release);
    Ps1KeyOn(chipVoice);
}

static void Ps1NoteOn(Ps1Synth *synth, unsigned int channelIndex,
                      unsigned int note, unsigned int velocity)
{
    const unsigned char *timbre =
        Ps1FindTimbre(synth->channels[channelIndex].program);

    while (timbre != 0) {
        Ps1StartTimbre(synth, channelIndex, note, velocity, timbre);
        timbre = Ps1NextTimbre(timbre);
    }
}

static void Ps1ReleaseVoice(Ps1Synth *synth, Ps1Voice *voice)
{
    if (voice->timbre != 0 && voice->channel < PS1_CHANNEL_COUNT) {
        unsigned int release = Ps1TimbreSample(voice->timbre)->release;

        voice->progress = (unsigned short)Ps1AttackProgress(synth, voice);
        /* The chip's release falls 6 dB in four ticks at 11 and in
         * twice the time for each step more. */
        voice->restTick = synth->ticks +
            (release >= 11 ? 4U << (release > 24 ? 13 : release - 11) : 1);
        /* Its pitch is looked after until it has died away: eight times
         * as long, or four seconds at the most. */
        voice->retireTick = voice->restTick - synth->ticks >= 30 ||
            (Ps1TimbreSample(voice->timbre)->flags &
             PS1_SAMPLE_IGNORES_NOTE_OFF) != 0
            ? synth->ticks + 240 : voice->restTick * 8 - synth->ticks * 7;
        if (voice->progress < 4096) {
            voice->scale = (unsigned short)Ps1AttackLevel(voice->progress);
            Ps1WriteVoiceLevels(synth, voice);
        }
    }
    /* A sound that dies away by itself does so key down or up. */
    if (voice->timbre == 0 ||
        (Ps1TimbreSample(voice->timbre)->flags &
         PS1_SAMPLE_IGNORES_NOTE_OFF) == 0)
        Ps1KeyOff(Ps1ChipVoice(synth, voice));
    voice->active = 0;
    voice->envelopeState = 0;
    voice->age = synth->nextAge++;
}

static void Ps1NoteOff(Ps1Synth *synth, unsigned int channelIndex,
                       unsigned int note)
{
    const unsigned char *timbre =
        Ps1FindTimbre(synth->channels[channelIndex].program);
    Ps1Voice *voice;

    while (timbre != 0) {
        for (voice = synth->voices;
             voice < synth->voices + PS1_SYNTH_VOICES; voice++) {
            if (voice->active != 0 && voice->channel == channelIndex &&
                voice->note == note && voice->timbre == timbre) {
                Ps1ReleaseVoice(synth, voice);
                break;
            }
        }
        timbre = Ps1NextTimbre(timbre);
    }
}

/* CHANNEL_INDEX below 0 is every channel. */
static void Ps1AllNotesOff(Ps1Synth *synth, int channelIndex)
{
    Ps1Voice *voice;

    for (voice = synth->voices; voice < synth->voices + PS1_SYNTH_VOICES;
         voice++) {
        if (voice->active != 0 &&
            (channelIndex < 0 || voice->channel == channelIndex))
            Ps1ReleaseVoice(synth, voice);
    }
}

/* Cuts every voice short, the dying sounds too. */
static void Ps1SilenceSynth(Ps1Synth *synth)
{
    Ps1Voice *voice;

    for (voice = synth->voices; voice < synth->voices + PS1_SYNTH_VOICES;
         voice++) {
        Ps1KeyOff(Ps1ChipVoice(synth, voice));
        voice->active = 0;
        voice->envelopeState = 0;
        voice->timbre = 0;
        voice->channel = 0xff;
    }
}

static void Ps1SetProgram(Ps1Synth *synth, unsigned int channelIndex,
                          unsigned int program)
{
    Ps1Channel *channel = &synth->channels[channelIndex];
    const unsigned char *timbre;
    Ps1Voice *voice;

    Ps1AllNotesOff(synth, (int)channelIndex);
    for (voice = synth->voices; voice < synth->voices + PS1_SYNTH_VOICES;
         voice++) {
        if (voice->timbre != 0 && voice->channel == channelIndex) {
            voice->timbre = 0;
            voice->channel = 0xff;
        }
    }
    channel->program = (unsigned char)program;
    timbre = Ps1FindTimbre(program);
    channel->modulationRate = timbre[16];
    channel->modulationDepth = timbre[17];
    channel->bendRange = timbre[14];
}

static void Ps1UpdateChannelVoices(Ps1Synth *synth,
                                   unsigned int channelIndex,
                                   int frequency, int levels)
{
    Ps1Voice *voice;

    for (voice = synth->voices; voice < synth->voices + PS1_SYNTH_VOICES;
         voice++) {
        if (voice->active != 0 && voice->channel == channelIndex) {
            if (frequency)
                Ps1WriteVoiceFrequency(synth, voice);
            if (levels)
                Ps1WriteVoiceLevels(synth, voice);
        }
    }
}

static void Ps1ApplyControlChange(Ps1Synth *synth,
                                  unsigned int channelIndex,
                                  unsigned int controller,
                                  unsigned int value)
{
    Ps1Channel *channel = &synth->channels[channelIndex];
    const unsigned char *timbre;

    if (controller == 1) {
        timbre = Ps1FindTimbre(channel->program);
        channel->modulationDepth = (unsigned short)(
            ((unsigned int)timbre[15] * value >> 7) + timbre[17]);
    } else if (controller == 7) {
        channel->volume = (unsigned short)(value + 0x80U);
    } else if (controller == 10) {
        channel->pan = (unsigned char)(value > 127 ? 127 : value);
        Ps1UpdateChannelVoices(synth, channelIndex, 0, 1);
    } else if (controller == 123) {
        Ps1AllNotesOff(synth, (int)channelIndex);
    } else if (controller == 121) {
        timbre = Ps1FindTimbre(channel->program);
        channel->modulationDepth = timbre[17];
        channel->volume = 0xff;
        channel->pitchBend = 0x2000;
        Ps1UpdateChannelVoices(synth, channelIndex, 1, 0);
    }
}

/* MIDI's channel 10 is the drums, which the driver spreads over the
 * channels past the sixteenth, an instrument each. */
static void Ps1ControlChange(Ps1Synth *synth, unsigned int channelIndex,
                             unsigned int controller, unsigned int value)
{
    unsigned int drum;

    if (channelIndex == 9) {
        for (drum = 10; drum < PS1_CHANNEL_COUNT; drum++)
            Ps1ApplyControlChange(synth, drum, controller, value);
    }
    Ps1ApplyControlChange(synth, channelIndex, controller, value);
}

static void Ps1ResetSynth(Ps1Synth *synth)
{
    unsigned int index;

    Ps1SilenceSynth(synth);
    for (index = 0; index < PS1_CHANNEL_COUNT; index++) {
        synth->channels[index].pitchBend = 0x2000;
        synth->channels[index].volume = 0xff;
        synth->channels[index].pan = 64;
        Ps1SetProgram(synth, index, g_abPs1Timbres[47]);
    }
    for (index = 0; index < G_ABPS1PERCUSSIONPROGRAMS_COUNT &&
         9 + index < PS1_CHANNEL_COUNT; index++)
        Ps1SetProgram(synth, 9 + index, g_abPs1PercussionPrograms[index]);
}

/* Sixty times a second: each voice's pitch envelope and vibrato. */
static void Ps1ServiceSynth(Ps1Synth *synth)
{
    static const unsigned char rateOffsets[5] = { 32, 0, 20, 24, 28 };
    static const unsigned char targetOffsets[5] = { 34, 0, 22, 26, 30 };
    Ps1Voice *voice;

    synth->ticks++;
    for (voice = synth->voices; voice < synth->voices + PS1_SYNTH_VOICES;
         voice++) {
        const unsigned char *timbre = voice->timbre;
        Ps1Channel *channel;
        unsigned int state = voice->envelopeState;
        int changed = 0;

        if (timbre == 0 || voice->channel >= PS1_CHANNEL_COUNT)
            continue;
        if (voice->active == 0 &&
            (int)(synth->ticks - voice->retireTick) >= 0) {
            voice->timbre = 0;
            voice->channel = 0xff;
            continue;
        }
        if (state < 5 && targetOffsets[state] != 0) {
            int target = Ps1Signed16(timbre + targetOffsets[state]);
            unsigned int rate =
                (unsigned short)Ps1Signed16(timbre + rateOffsets[state]);
            int distance = target - voice->envelopePitch;

            if (distance < 0)
                distance = -distance;
            if ((unsigned int)distance < rate) {
                voice->envelopePitch = target;
                voice->envelopeState++;
            } else if (voice->envelopePitch < target) {
                voice->envelopePitch += (int)rate;
            } else {
                voice->envelopePitch -= (int)rate;
            }
            changed = 1;
        }
        channel = &synth->channels[voice->channel];
        if (channel->modulationRate != 0) {
            unsigned int phase =
                (voice->modulationPhase + channel->modulationRate) & 0xffU;
            int triangle;

            voice->modulationPhase = (unsigned char)phase;
            triangle = phase < 0x80U ? (int)phase : (int)phase - 0x100;
            if (triangle > 63 || triangle < -64) {
                phase = (0x80U - phase) & 0xffU;
                triangle = phase < 0x80U ? (int)phase : (int)phase - 0x100;
            }
            voice->modulationPitch =
                Ps1ShiftRight(channel->modulationDepth * triangle, 4);
            changed = 1;
        }
        if (changed)
            Ps1WriteVoiceFrequency(synth, voice);
    }
}

/* The sound effects: each a record of the game's table, one note of an
 * instrument for so many sixtieths, which may glide, repeat or lead on
 * to the next record. */
static void Ps1StopEffect(Ps1Effect *effect, int releaseChannel)
{
    if (effect->active == 0)
        return;
    if (releaseChannel)
        Ps1ControlChange(&g_stPs1Effects, effect->channel, 123, 0);
    else
        Ps1NoteOff(&g_stPs1Effects, effect->channel, effect->currentNote);
    effect->active = 0;
    effect->record = 0;
}

static int Ps1StartEffectRecord(Ps1Effect *effect)
{
    const unsigned char *record = effect->record;

    if (record == 0 || record[1] == 0) {
        effect->active = 0;
        effect->record = 0;
        return 0;
    }
    Ps1SetProgram(&g_stPs1Effects, effect->channel, record[1] - 1U);
    Ps1ControlChange(&g_stPs1Effects, effect->channel, 7, effect->volume);
    Ps1ControlChange(&g_stPs1Effects, effect->channel, 10, effect->pan);
    effect->currentNote = record[2];
    effect->remainingTicks =
        (unsigned short)(record[4] | ((unsigned int)record[5] << 8));
    Ps1NoteOn(&g_stPs1Effects, effect->channel, effect->currentNote,
              record[3]);
    return 1;
}

static int Ps1ChooseEffectChannel(int priority)
{
    unsigned char used[PS1_EFFECT_CHANNELS];
    Ps1Effect *victim = 0;
    Ps1Effect *effect;
    unsigned int channel;

    memset(used, 0, sizeof(used));
    for (effect = g_aPs1Effects; effect < g_aPs1Effects + PS1_EFFECT_SLOTS;
         effect++) {
        channel = (unsigned int)effect->channel - PS1_FIRST_EFFECT_CHANNEL;
        if (effect->active != 0 && channel < PS1_EFFECT_CHANNELS)
            used[channel] = 1;
    }
    for (channel = 0; channel < PS1_EFFECT_CHANNELS; channel++) {
        if (used[channel] == 0)
            return (int)(channel + PS1_FIRST_EFFECT_CHANNEL);
    }
    for (effect = g_aPs1Effects; effect < g_aPs1Effects + PS1_EFFECT_SLOTS;
         effect++) {
        if (effect->active != 0 && effect->priority <= priority &&
            (victim == 0 || effect->age < victim->age))
            victim = effect;
    }
    if (victim == 0)
        return -1;
    channel = victim->channel;
    Ps1StopEffect(victim, 0);
    return (int)channel;
}

static void Ps1ServiceEffects(void)
{
    const unsigned char *recordsEnd =
        &g_aabPs1SoundRecords[0][0] + sizeof(g_aabPs1SoundRecords);
    Ps1Effect *effect;

    for (effect = g_aPs1Effects; effect < g_aPs1Effects + PS1_EFFECT_SLOTS;
         effect++) {
        const unsigned char *record = effect->record;
        unsigned int flags;
        int restart = 0;

        if (effect->active == 0 || record == 0)
            continue;
        flags = record[0];
        if ((flags & 4U) != 0)
            continue;
        if (--effect->remainingTicks != 0)
            continue;
        Ps1NoteOff(&g_stPs1Effects, effect->channel, effect->currentNote);
        if ((flags & 2U) != 0 && record[6] > effect->currentNote) {
            effect->currentNote++;
            restart = 1;
        } else if ((flags & 2U) != 0 && record[6] < effect->currentNote) {
            effect->currentNote--;
            restart = 1;
        } else {
            effect->currentNote = record[2];
        }
        if ((flags & 8U) != 0)
            restart = 1;
        if (restart) {
            Ps1NoteOn(&g_stPs1Effects, effect->channel, effect->currentNote,
                      record[3]);
            effect->remainingTicks = (unsigned short)(
                record[4] | ((unsigned int)record[5] << 8));
        } else if ((flags & 1U) != 0 && record + 8 < recordsEnd) {
            effect->record = record + 8;
            Ps1StartEffectRecord(effect);
        } else {
            effect->active = 0;
            effect->record = 0;
            Ps1ControlChange(&g_stPs1Effects, effect->channel, 123, 0);
        }
    }
}

/* The sequencer. */
static int Ps1ReadVariableLength(const unsigned char **cursor,
                                 const unsigned char *end,
                                 unsigned int *value)
{
    unsigned int result = 0;
    unsigned int count = 0;
    unsigned char byte;

    do {
        if (*cursor >= end || count == 4)
            return 0;
        byte = *(*cursor)++;
        result = (result << 7) | (byte & 0x7fU);
        count++;
    } while ((byte & 0x80U) != 0);
    *value = result;
    return 1;
}

static void Ps1ChannelEvent(unsigned int status, unsigned int data1,
                            unsigned int data2)
{
    Ps1Synth *synth = &g_stPs1Music;
    unsigned int channelIndex = status & 0x0fU;
    unsigned int note = data1;

    switch (status & 0xf0U) {
    case 0x80:
    case 0x90:
        if (channelIndex == 9) {
            if (note >= G_ABPS1PERCUSSIONCHANNELS_COUNT ||
                g_abPs1PercussionChannels[note] == 0)
                break;
            channelIndex = g_abPs1PercussionChannels[note] - 1U;
            note = g_abPs1PercussionPitches[note];
        }
        if ((status & 0xf0U) == 0x80 || data2 == 0)
            Ps1NoteOff(synth, channelIndex, note);
        else
            Ps1NoteOn(synth, channelIndex, note, data2);
        break;
    case 0xb0:
        Ps1ControlChange(synth, channelIndex, data1, data2);
        break;
    case 0xc0:
        Ps1SetProgram(synth, channelIndex, data1);
        break;
    case 0xe0:
        synth->channels[channelIndex].pitchBend =
            (unsigned short)(data1 | (data2 << 7));
        Ps1UpdateChannelVoices(synth, channelIndex, 1, 0);
        break;
    }
}

static void Ps1FinishSong(Ps1Song *song)
{
    Ps1AllNotesOff(&g_stPs1Music, -1);
    song->finished = 1;
}

/* Plays a track's next event and reads the wait after it. Origin's 0xFE
 * events loop (0), end a song that is leaving (1), jump while leaving
 * (2), mark a place (3) or branch (4, 5). */
static void Ps1PlayTrackEvent(Ps1Song *song, Ps1Track *track)
{
    const unsigned char *position = track->cursor;
    const unsigned char *end = track->end;
    const unsigned char *data;
    unsigned int status;
    unsigned int type = 0;
    unsigned int length;

    if (position >= end)
        goto done;
    status = *position;
    if (status >= 0x80U) {
        position++;
        if (status < 0xf0U)
            track->runningStatus = (unsigned char)status;
    } else if (track->runningStatus == 0) {
        goto done;
    } else {
        status = track->runningStatus;
    }
    if (status < 0xf0U) {
        length = (status & 0xe0U) == 0xc0U ? 1U : 2U;
    } else if (status == 0xfeU) {
        if (end - position < 2)
            goto done;
        type = position[0];
        length = position[1];
        position += 2;
    } else if (status == 0xffU) {
        if (position >= end)
            goto done;
        type = *position++;
        if (!Ps1ReadVariableLength(&position, end, &length))
            goto done;
    } else if (status == 0xf0U || status == 0xf7U) {
        if (!Ps1ReadVariableLength(&position, end, &length))
            goto done;
    } else {
        goto done;
    }
    if ((unsigned int)(end - position) < length)
        goto done;
    data = position;
    track->cursor = position + length;

    if (status < 0xf0U) {
        Ps1ChannelEvent(status, data[0], length == 2 ? data[1] : 0);
    } else if (status == 0xffU) {
        if (type == 0x2fU)
            goto done;
        if (type == 0x51U && length == 3) {
            unsigned int tempo = ((unsigned int)data[0] << 16) |
                ((unsigned int)data[1] << 8) | data[2];

            if (tempo != 0)
                song->tempo = tempo > 60000000U ? 60000000U : tempo;
        }
    } else if (status == 0xfeU) {
        int jump = 0;

        switch (type) {
        case 0:
            jump = song->leaveAtLoop == 0;
            break;
        case 1:
            if (song->leaveAtLoop != 0) {
                Ps1FinishSong(song);
                return;
            }
            break;
        case 2:
            jump = song->leaveAtLoop != 0;
            break;
        case 3:
            if (length != 0)
                song->position = data[0];
            break;
        case 4:
            jump = length >= 3 && data[2] != nFuneralSequenceActive;
            break;
        case 5:
            jump = length >= 3 && data[2] == nFuneralSequenceActive;
            break;
        }
        if (jump && length >= 2) {
            int offset = data[0] | (data[1] << 8);
            int target;

            if (offset >= 0x8000)
                offset -= 0x10000;
            target = (int)(data - track->start) - offset;
            Ps1ControlChange(&g_stPs1Music, track->runningStatus & 0x0fU,
                             123, 0);
            if (target < 0 || target >= track->end - track->start)
                goto done;
            track->cursor = track->start + target;
        }
    }
    if (Ps1ReadVariableLength(&track->cursor, track->end, &track->wait))
        return;
done:
    track->done = 1;
}

/* Plays every event that is due, the first due track's each time. The
 * song ends with its last track. */
static void Ps1PlayDueEvents(Ps1Song *song)
{
    unsigned int trackIndex;
    unsigned int eventCount = 0;

    while (song->finished == 0) {
        trackIndex = 0;
        while (trackIndex < song->trackCount &&
               (song->tracks[trackIndex].done != 0 ||
                song->tracks[trackIndex].wait != 0))
            trackIndex++;
        if (trackIndex == song->trackCount)
            break;
        /* A loop that takes no time would hold the interrupt forever. */
        if (++eventCount > PS1_EVENTS_PER_TICK) {
            Ps1FinishSong(song);
            return;
        }
        Ps1PlayTrackEvent(song, &song->tracks[trackIndex]);
    }
    if (song->finished != 0)
        return;
    for (trackIndex = 0; trackIndex < song->trackCount; trackIndex++) {
        if (song->tracks[trackIndex].done == 0)
            return;
    }
    Ps1FinishSong(song);
}

/* A field's worth of the song. A MIDI tick is tempo / division
 * microseconds; tickTime counts fields times division times a million. */
static void Ps1AdvanceSong(Ps1Song *song)
{
    unsigned int tickLength;
    unsigned int trackIndex;

    if (song->started == 0) {
        song->started = 1;
        Ps1PlayDueEvents(song);
        return;
    }
    song->tickTime += song->division * 1000000U;
    tickLength = song->tempo * (unsigned int)g_nPs1FieldRate;
    while (song->finished == 0 && song->tickTime >= tickLength) {
        song->tickTime -= tickLength;
        for (trackIndex = 0; trackIndex < song->trackCount; trackIndex++) {
            if (song->tracks[trackIndex].done == 0)
                song->tracks[trackIndex].wait--;
        }
        Ps1PlayDueEvents(song);
        tickLength = song->tempo * (unsigned int)g_nPs1FieldRate;
    }
}

static void Ps1DiscardSong(Ps1Song *song)
{
    unsigned int index;

    for (index = 0; index < sizeof(g_apPs1Spent) / sizeof(g_apPs1Spent[0]);
         index++) {
        if (g_apPs1Spent[index] == 0) {
            g_apPs1Spent[index] = song->midi;
            break;
        }
    }
    song->midi = 0;
}

static void Ps1BeginSong(Ps1Song *song)
{
    Ps1ResetSynth(&g_stPs1Music);
    g_pPs1Song = song;
}

/* The vertical blank interrupt's call. */
void Ps1SoundTick(void)
{
    Ps1Song *song;
    int ticks;

    if (!g_bPs1SoundReady)
        return;
    if (g_nPs1SoundLock != 0) {
        g_nPs1MissedTicks++;
        return;
    }
    ticks = 1 + g_nPs1MissedTicks;
    g_nPs1MissedTicks = 0;
    if (ticks > 4)
        ticks = 4;
    while (ticks-- > 0) {
        /* The instruments and the effects count in sixtieths, which a
         * 50 Hz console's fields have six of in five. */
        int steps = 0;

        g_nPs1ServiceTime += 60;
        while (g_nPs1ServiceTime >= g_nPs1FieldRate) {
            g_nPs1ServiceTime -= g_nPs1FieldRate;
            steps++;
            Ps1ServiceEffects();
            Ps1ServiceSynth(&g_stPs1Effects);
        }
        song = g_pPs1Song;
        if (song == 0)
            continue;
        Ps1AdvanceSong(song);
        while (steps-- > 0)
            Ps1ServiceSynth(&g_stPs1Music);
        if (song->finished == 0)
            continue;
        /* As the game's driver does, a queued song starts the moment
         * the playing one ends. */
        Ps1DiscardSong(song);
        g_pPs1Song = 0;
        if (g_pPs1QueuedSong != 0) {
            Ps1BeginSong(g_pPs1QueuedSong);
            g_pPs1QueuedSong = 0;
        } else {
            nMusicTrackComplete = 1;
        }
    }
    Ps1WriteKeys();
}

/* The chip's memory. Its transfers are in 64-byte blocks, and one has
 * to be over before the next is set up: the SDK's own wait watches only
 * the chip's busy flag, which is not up yet when the transfer has just
 * been asked for, so this watches the transfer's channel as well. */
static void Ps1WaitSoundTransfer(void)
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

static void Ps1WriteSoundMemory(unsigned int address,
                                const unsigned char *data, unsigned int size)
{
    static unsigned int chunk[PS1_SPU_CHUNK / 4];
    unsigned int count;

    SpuSetTransferMode(SPU_TRANSFER_BY_DMA);
    while (size != 0) {
        count = size < PS1_SPU_CHUNK ? size : PS1_SPU_CHUNK;
        memset(chunk, 0, sizeof(chunk));
        memcpy(chunk, data, count);
        SpuSetTransferStartAddr(address);
        SpuWrite(chunk, (count + 63U) & ~63U);
        Ps1WaitSoundTransfer();
        address += count;
        data += count;
        size -= count;
    }
}

/* SIZE bytes from ADDRESS, in memory the caller frees; 0 without it. */
static unsigned char *Ps1ReadSoundMemory(unsigned int address,
                                         unsigned int size,
                                         unsigned char **contents)
{
    unsigned int first = address & ~63U;
    unsigned int length = (address + size - first + 63U) & ~63U;
    unsigned char *buffer = malloc(length);

    if (buffer == 0)
        return 0;
    SpuSetTransferMode(SPU_TRANSFER_BY_DMA);
    SpuSetTransferStartAddr(first);
    SpuRead((uint32_t *)buffer, length);
    Ps1WaitSoundTransfer();
    *contents = buffer + (address - first);
    return buffer;
}

static unsigned int Ps1Little32(const unsigned char *bytes)
{
    return bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) |
        ((unsigned int)bytes[3] << 24);
}

static unsigned int Ps1Big32(const unsigned char *bytes)
{
    return ((unsigned int)bytes[0] << 24) | (bytes[1] << 16) |
        (bytes[2] << 8) | bytes[3];
}

/* A score from the chip's memory into SONG, ready to play. */
static int Ps1LoadSong(Ps1Song *song, int number)
{
    unsigned int offset = g_anPs1SongOffsets[number];
    unsigned int packedSize = g_anPs1SongOffsets[number + 1] - offset;
    unsigned char *packed;
    unsigned char *holder;
    unsigned char *midi = 0;
    const unsigned char *cursor;
    const unsigned char *end;
    unsigned int size = 0;
    unsigned int headerLength;
    unsigned int trackCount;
    unsigned int division;
    unsigned int index;

    if ((int)packedSize <= 4)
        return 0;
    holder = Ps1ReadSoundMemory(g_nPs1MusicAddress + offset, packedSize,
                                &packed);
    if (holder == 0)
        return 0;
    if (g_abPs1SongPacked[number]) {
        size_t written = 0;

        size = Ps1Little32(packed);
        if (size != 0 && size < 0x40000U)
            midi = malloc(size);
        if (midi != 0 &&
            !SdlDecompressOriginLzw(packed + 4, packedSize - 4, midi, size,
                                    &written)) {
            free(midi);
            midi = 0;
        }
    } else {
        size = packedSize;
        midi = malloc(size);
        if (midi != 0)
            memcpy(midi, packed, size);
    }
    free(holder);
    if (midi == 0)
        return 0;

    memset(song, 0, sizeof(*song));
    if (size < 14 || memcmp(midi, "MThd", 4) != 0)
        goto failed;
    headerLength = Ps1Big32(midi + 4);
    trackCount = (midi[10] << 8) | midi[11];
    division = (midi[12] << 8) | midi[13];
    if (headerLength < 6 || headerLength > size - 8 || trackCount == 0 ||
        trackCount > PS1_TRACK_LIMIT || (division & 0x8000U) != 0 ||
        division == 0 || division > 2000)
        goto failed;
    cursor = midi + 8 + headerLength;
    end = midi + size;
    index = 0;
    while (index < trackCount && end - cursor >= 8) {
        unsigned int chunkLength = Ps1Big32(cursor + 4);
        Ps1Track *track;

        if ((unsigned int)(end - cursor) - 8 < chunkLength)
            break;
        if (memcmp(cursor, "MTrk", 4) == 0) {
            track = &song->tracks[index++];
            track->start = cursor + 8;
            track->end = track->start + chunkLength;
            track->cursor = track->start;
            if (!Ps1ReadVariableLength(&track->cursor, track->end,
                                       &track->wait))
                track->done = 1;
        }
        cursor += 8 + chunkLength;
    }
    if (index == 0)
        goto failed;
    song->midi = midi;
    song->trackCount = index;
    song->division = division;
    song->tempo = 500000;
    song->number = number;
    return 1;

failed:
    free(midi);
    return 0;
}

/* The settings' steps to a gain of 0 to 0x7fff, as the game's own table
 * has them. */
static unsigned int Ps1SettingGain(int setting)
{
    int index = setting / 2;
    int level;

    if (index < 0)
        index = 0;
    else if (index > 10)
        index = 10;
    level = anVolumeLevels[index];
    if (level < 0)
        level = 0;
    else if (level > 64000)
        level = 64000;
    return (unsigned int)(level * 0x7fffL / 64000L);
}

static void Ps1StopEffects(void)
{
    Ps1Effect *effect;

    for (effect = g_aPs1Effects; effect < g_aPs1Effects + PS1_EFFECT_SLOTS;
         effect++)
        Ps1StopEffect(effect, 1);
    Ps1AllNotesOff(&g_stPs1Effects, -1);
}

/* The game's side, every time it looks at its controllers: the volume
 * settings, and the scores the interrupt has finished with. */
void Ps1ServiceSound(void)
{
    unsigned int index;

    if (!g_bPs1SoundReady)
        return;
    for (index = 0; index < sizeof(g_apPs1Spent) / sizeof(g_apPs1Spent[0]);
         index++) {
        unsigned char *spent;

        Ps1LockSound();
        spent = g_apPs1Spent[index];
        g_apPs1Spent[index] = 0;
        Ps1UnlockSound();
        free(spent);
    }
    if (g_nPs1MusicSetting != nMusicVolumeSetting) {
        g_nPs1MusicSetting = nMusicVolumeSetting;
        g_stPs1Music.gain = Ps1SettingGain(g_nPs1MusicSetting);
    }
    if (g_nPs1EffectSetting != nSfxVolumeSetting) {
        g_nPs1EffectSetting = nSfxVolumeSetting;
        g_stPs1Effects.gain = Ps1SettingGain(g_nPs1EffectSetting);
        if (g_stPs1Effects.gain == 0) {
            Ps1LockSound();
            Ps1StopEffects();
            Ps1UnlockSound();
        }
    }
}

void Ps1InitializeSound(void)
{
    unsigned char *bank;
    unsigned char *music;
    const unsigned char *record;
    unsigned int sampleBytes;
    unsigned int address;
    unsigned int directory;
    unsigned int index;
    int size = 0;

    SpuInit();
    SPU_MASTER_VOL_L = 0x3fff;
    SPU_MASTER_VOL_R = 0x3fff;
    g_nPs1FieldRate = GetVideoMode() == MODE_PAL ? 50 : 60;
    g_stPs1Music.firstVoice = 0;
    g_stPs1Effects.firstVoice = PS1_SYNTH_VOICES;

    bank = Ps1LoadFile("/SOUND.BNK", &size);
    if (bank == 0 || size < 12 || memcmp(bank, "WCSB", 4) != 0 ||
        bank[4] != 1) {
        printf("WC1: no SOUND.BNK on the disc, so no sound\n");
        free(bank);
        return;
    }
    g_nPs1TimbreCount = bank[6] | (bank[7] << 8);
    sampleBytes = Ps1Little32(bank + 8);
    if (g_nPs1TimbreCount == 0 || g_nPs1TimbreCount > PS1_TIMBRE_LIMIT ||
        12 + g_nPs1TimbreCount * (PS1_TIMBRE_SIZE + 16) + sampleBytes >
            (unsigned int)size ||
        PS1_SPU_FIRST + sampleBytes > PS1_SPU_SIZE) {
        free(bank);
        return;
    }
    memcpy(g_abPs1Timbres, bank + 12, g_nPs1TimbreCount * PS1_TIMBRE_SIZE);
    record = bank + 12 + g_nPs1TimbreCount * PS1_TIMBRE_SIZE;
    for (index = 0; index < g_nPs1TimbreCount; index++, record += 16) {
        Ps1Sample *sample = &g_aPs1Samples[index];
        unsigned int offset = Ps1Little32(record);

        sample->address = offset == 0xffffffffU ? 0 : PS1_SPU_FIRST + offset;
        sample->frequency = Ps1Little32(record + 4);
        sample->pitch = (unsigned short)(record[8] | (record[9] << 8));
        sample->level = (unsigned short)(record[10] | (record[11] << 8));
        sample->recordedPitch = (short)(record[12] | (record[13] << 8));
        sample->flags = record[14];
        sample->release = record[15] > 31 ? 31 : record[15];
        if (sample->frequency == 0 || sample->pitch == 0)
            sample->address = 0;
    }
    Ps1WriteSoundMemory(PS1_SPU_FIRST, record, sampleBytes);
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
    {
        /* The samples read back, against what was sent. */
        unsigned int wrong = 0;
        unsigned int firstWrong = 0;
        unsigned int at;

        for (at = 0; at < sampleBytes; at += 4096) {
            unsigned int count = sampleBytes - at < 4096 ? sampleBytes - at : 4096;
            unsigned char *got;
            unsigned char *holder =
                Ps1ReadSoundMemory(PS1_SPU_FIRST + at, count, &got);
            unsigned int index;

            if (holder == 0)
                break;
            for (index = 0; index < count; index++) {
                if (got[index] != record[at + index]) {
                    if (wrong == 0)
                        firstWrong = at + index;
                    wrong++;
                }
            }
            free(holder);
        }
        printf("WC1: sound memory: %u of %u bytes differ, the first at %u\n",
               wrong, sampleBytes, firstWrong);
    }
#endif
    free(bank);
    address = (PS1_SPU_FIRST + sampleBytes + 63U) & ~63U;

    /* The scores, packed as the game ships them. */
    music = Ps1LoadFile("/GAMEDAT/MUSIC.MID", &size);
    if (music != 0 && size >= 8) {
        directory = Ps1Little32(music + 4) & 0xffffffU;
        g_nPs1SongCount = directory / 4 - 1;
        if (directory >= 8 && directory <= (unsigned int)size &&
            g_nPs1SongCount <= PS1_SONG_LIMIT &&
            address + (unsigned int)size <= PS1_SPU_SIZE) {
            for (index = 0; index < g_nPs1SongCount; index++) {
                unsigned int entry = Ps1Little32(music + 4 + index * 4);

                g_anPs1SongOffsets[index] = entry & 0xffffffU;
                g_abPs1SongPacked[index] = (entry >> 24) == 1;
            }
            g_anPs1SongOffsets[g_nPs1SongCount] = Ps1Little32(music);
            Ps1WriteSoundMemory(address, music, (unsigned int)size);
            g_nPs1MusicAddress = address;
            g_nPs1MusicSize = (unsigned int)size;
        } else {
            g_nPs1SongCount = 0;
        }
    }
    free(music);

    Ps1ResetSynth(&g_stPs1Music);
    Ps1ResetSynth(&g_stPs1Effects);
    g_bPs1SoundReady = 1;
    Ps1ServiceSound();
    printf("WC1: sound: %u instruments in %u KB, %u scores in %u KB\n",
           g_nPs1TimbreCount, sampleBytes >> 10, g_nPs1SongCount,
           g_nPs1MusicSize >> 10);
}

/* The memory card's routines run on the same interrupt as the driver's
 * clock and fail while it works: they hold it meanwhile (card.c). The
 * ticks missed are made up after. */
void Ps1HoldSound(int hold)
{
    if (hold)
        Ps1LockSound();
    else
        Ps1UnlockSound();
}

/* What the game asks of its SDL2 port's OriginFX player. */
int SdlUsingOriginFxMusic(void)
{
    return 1;
}

int SdlUsingOriginFxSoundEffects(void)
{
    return SdlUsingDosData();
}

/* MusicCommand: commands 1 and 3 queue the track for the playing song's
 * next exit, 0 and 2 start it at once. A queued or playing track is
 * ignored. */
int SdlOriginFxMusicCommand(int track, int command)
{
    Ps1Song *song;
    Ps1Song *playing;
    int ignored;

#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
    printf("WC1: score %d asked for, command %d\n", track, command);
#endif
    if (!g_bPs1SoundReady || track < 0 ||
        (unsigned int)track >= g_nPs1SongCount)
        return 0;
    Ps1ServiceSound();
    Ps1LockSound();
    playing = g_pPs1Song;
    ignored = g_pPs1QueuedSong != 0 ||
        (playing != 0 && playing->number == track);
    Ps1UnlockSound();
    if (ignored)
        return 0;
    /* With nothing queued, the interrupt can only end the playing song,
     * so the other of the two is free to load into. */
    song = playing == &g_aPs1Songs[0] ? &g_aPs1Songs[1] : &g_aPs1Songs[0];
    if (!Ps1LoadSong(song, track)) {
        printf("WC1: score %d cannot be read\n", track);
        return 0;
    }
    Ps1LockSound();
    playing = g_pPs1Song;
    if ((command == 1 || command == 3) && playing != 0) {
        playing->leaveAtLoop = 1;
        g_pPs1QueuedSong = song;
    } else {
        if (playing != 0) {
            Ps1AllNotesOff(&g_stPs1Music, -1);
            Ps1DiscardSong(playing);
        }
        Ps1BeginSong(song);
        nMusicTrackComplete = 0;
    }
    Ps1UnlockSound();
    return 1;
}

static void Ps1DropQueuedSong(void)
{
    if (g_pPs1QueuedSong != 0) {
        Ps1DiscardSong(g_pPs1QueuedSong);
        g_pPs1QueuedSong = 0;
    }
}

/* The playing song ends at its next exit, and the game waits for that. */
void SdlOriginFxMusicBreakpoint(void)
{
    if (!g_bPs1SoundReady)
        return;
    Ps1LockSound();
    Ps1DropQueuedSong();
    if (g_pPs1Song != 0)
        g_pPs1Song->leaveAtLoop = 1;
    Ps1UnlockSound();
}

void SdlStopOriginFxMusic(void)
{
    if (!g_bPs1SoundReady)
        return;
    Ps1LockSound();
    Ps1DropQueuedSong();
    if (g_pPs1Song != 0) {
        Ps1AllNotesOff(&g_stPs1Music, -1);
        Ps1DiscardSong(g_pPs1Song);
        g_pPs1Song = 0;
        nMusicTrackComplete = 1;
    }
    Ps1UnlockSound();
}

int SdlGetOriginFxMusicSequencePosition(void)
{
    Ps1Song *song = g_pPs1Song;

    return song != 0 ? song->position : -1;
}

void SdlServiceOriginFxMusic(void)
{
    Ps1ServiceSound();
}

int SdlPlayDosSoundEffect(int soundNumber, int volume, int pan, int tag,
                          int priority)
{
    Ps1Effect *effect;
    Ps1Effect *freeEffect = 0;
    unsigned int channelAge = 0;
    int channel = -1;
    int channelPriority = priority;
    int result = 0;

    if (!g_bPs1SoundReady || g_stPs1Effects.gain == 0 || soundNumber <= 0 ||
        soundNumber > G_AABPS1SOUNDRECORDS_COUNT)
        return 0;
    /* The guns' rapid fire takes two channels in turn. */
    if (soundNumber == 8) {
        tag = 64 + (int)(g_nPs1RapidFireTag & 1U);
        g_nPs1RapidFireTag++;
    }
    if (volume < 0)
        volume = 0;
    else if (volume > 127)
        volume = 127;
    if (pan < 0)
        pan = 0;
    else if (pan > 127)
        pan = 127;

    Ps1LockSound();
    for (effect = g_aPs1Effects; effect < g_aPs1Effects + PS1_EFFECT_SLOTS;
         effect++) {
        if (effect->active != 0 && effect->tag == tag) {
            /* The same source again takes its own channel over. */
            channel = effect->channel;
            channelAge = effect->age;
            channelPriority = effect->priority;
            Ps1StopEffect(effect, 0);
            freeEffect = effect;
            break;
        }
        if (effect->active == 0)
            freeEffect = effect;
    }
    if (channel < 0)
        channel = Ps1ChooseEffectChannel(priority);
    if (channel >= 0 && freeEffect != 0) {
        effect = freeEffect;
        memset(effect, 0, sizeof(*effect));
        effect->record = g_aabPs1SoundRecords[soundNumber - 1];
        effect->age = channelAge != 0 ? channelAge : g_nPs1NextEffectAge++;
        effect->tag = tag;
        effect->priority = channelPriority;
        effect->channel = (unsigned char)channel;
        effect->volume = (unsigned char)volume;
        effect->pan = (unsigned char)pan;
        effect->active = 1;
        result = Ps1StartEffectRecord(effect);
    }
    Ps1UnlockSound();
    return result;
}

void SdlStopDosSoundEffects(void)
{
    bAfterburnerSfxEnabled = 0;
    if (!g_bPs1SoundReady)
        return;
    Ps1LockSound();
    Ps1StopEffects();
    Ps1UnlockSound();
}

int SdlHandlesGameSoundEffects(void)
{
    return 1;
}

/* The pan, 0 (left) to 127 (right), for a unit direction from the eye. */
int SdlSoundEffectPan(const FixedVector *direction)
{
    int scaledPan;
    int pan;

    scaledPan = dot_product(direction, &aShipRightVector[EYE_OBJECT]) * 64;
    if (scaledPan < 0)
        scaledPan = -((-scaledPan + 0xff) / 0x100);
    else
        scaledPan /= 0x100;
    pan = 64 + scaledPan;
    if (pan < 0)
        pan = 0;
    else if (pan > 127)
        pan = 127;
    return pan;
}

/* A sound of the flight, from an object in space or (-1) the cockpit:
 * fainter with distance, and to the side it comes from. */
int SdlPlayGameSoundEffect(int soundNumber, int sourceObject, int looping)
{
    FixedVector delta;
    long magnitude = 0;
    int volume = 127;
    int pan = 64;

    if (sourceObject != -1) {
        if (sourceObject < 0 || sourceObject >= SPACE_OBJECT_COUNT)
            return 0;
        ComputeVectorDelta(&aShipPositionsArray[EYE_OBJECT],
                           &aShipPositionsArray[sourceObject], &delta);
        magnitude = Vector_magnitude(&delta);
        NormalizeFixedVector(&delta);
        pan = SdlSoundEffectPan(&delta);
        volume -= (int)((magnitude / 500L) >> 8);
    }
    if (volume < 10)
        return 0;
    /* The driver takes a priority where the game passes looping; the
     * fly-by plays at priority 8. */
    if (!SdlPlayDosSoundEffect(soundNumber, volume, pan, sourceObject,
                               soundNumber == 2 ? 8 : looping))
        return 0;
    if (sourceObject != -1)
        aiSoundEffectSourceActiveArray[sourceObject] = 1;
    else
        bAfterburnerSfxEnabled = soundNumber == 12;
    return 1;
}

void SdlPlayDosStartupIntro(void)
{
}
