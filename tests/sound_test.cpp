/* Plays a score or a sound effect twice on this machine and compares the
 * two: once as the game's own driver does on an emulated AdLib (the
 * game's source, src/port/audio/originfx.cpp), and once as ps1/sound.c
 * does, on a plain model of the PlayStation's sound chip with the sample
 * bank that tools/soundbank.cpp made. Notes at the wrong pitch or the
 * wrong time show as a low likeness.
 *
 *   sound_test --data GAMEDAT --bank SOUND.BNK (--song N | --effect N)
 *              [--seconds S] [--wav PREFIX] [--least LIKENESS]
 */
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "wc1.h"
#include "psxgpu.h"
#include "psxspu.h"
#include "audio/originfx.h"

void Ps1InitializeSound(void);
void Ps1SoundTick(void);
void Ps1ServiceSound(void);
unsigned char *Ps1LoadFile(const char *path, int *size);
int SdlOriginFxMusicCommand(int track, int command);
int SdlPlayDosSoundEffect(int soundNumber, int volume, int pan, int tag,
                          int priority);
int SdlDecompressOriginLzw(const unsigned char *source, size_t sourceSize,
                           unsigned char *destination,
                           size_t destinationSize, size_t *writtenSize);
}

#define RATE 22050
#define SPU_RATE 44100
#define SPU_SIZE 0x80000

typedef std::vector<unsigned char> Bytes;

static std::string g_data;
static std::string g_bank;

static void Fail(const std::string &text)
{
    fprintf(stderr, "sound_test: %s\n", text.c_str());
    exit(1);
}

static Bytes ReadFile(const std::string &path)
{
    FILE *stream = fopen(path.c_str(), "rb");
    Bytes bytes;
    unsigned char buffer[65536];
    size_t count;

    if (stream == 0)
        Fail("cannot read " + path);
    while ((count = fread(buffer, 1, sizeof(buffer), stream)) != 0)
        bytes.insert(bytes.end(), buffer, buffer + count);
    fclose(stream);
    return bytes;
}

/* The game, as far as the driver sees it. */
short nMusicTrackComplete = 1;
int nFuneralSequenceActive;
int nMusicVolumeSetting = 20;
int nSfxVolumeSetting = 20;
int anVolumeLevels[11] = {
    0, 40000, 50000, 55000, 60000, 61000, 61500, 62000, 63000, 63500, 64000
};
int bAfterburnerSfxEnabled;
short aiSoundEffectSourceActiveArray[SPACE_OBJECT_COUNT];
FixedVector aShipPositionsArray[SPACE_OBJECT_COUNT];
FixedVector aShipRightVector[SPACE_OBJECT_COUNT];

int SdlUsingDosData(void) { return 1; }
int GetVideoMode(void) { return MODE_NTSC; }
void ComputeVectorDelta(const FixedVector *, const FixedVector *,
                        FixedVector *delta)
{
    delta->x = delta->y = delta->z = 0;
}
long Vector_magnitude(const FixedVector *) { return 0; }
void NormalizeFixedVector(FixedVector *) {}
long dot_product(const FixedVector *, const FixedVector *) { return 0; }

unsigned char *Ps1LoadFile(const char *path, int *size)
{
    std::string name = path;
    Bytes bytes = ReadFile(name == "/SOUND.BNK"
        ? g_bank : g_data + name.substr(name.rfind('/')));
    unsigned char *copy = (unsigned char *)malloc(bytes.size() + 1);

    memcpy(copy, bytes.data(), bytes.size());
    *size = (int)bytes.size();
    return copy;
}

/* The game's packets: LZW with 9 to 12 bit codes. */
int SdlDecompressOriginLzw(const unsigned char *source, size_t sourceSize,
                           unsigned char *destination,
                           size_t destinationSize, size_t *writtenSize)
{
    std::vector<int> prefix(4096);
    std::vector<unsigned char> value(4096);
    std::vector<unsigned char> text;
    size_t written = 0;
    size_t bit = 0;
    int width = 9;
    int count = 258;
    int previous = -1;

    for (;;) {
        int code = 0;
        int entry;
        unsigned char first;

        for (int index = 0; index < width; index++, bit++) {
            if ((bit >> 3) >= sourceSize)
                return 0;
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
            return 0;
        entry = code == count ? previous : code;
        text.clear();
        while (entry >= 258) {
            text.push_back(value[entry]);
            entry = prefix[entry];
        }
        text.push_back((unsigned char)entry);
        first = text.back();
        if (code == count)
            text.insert(text.begin(), first);
        if (written + text.size() > destinationSize)
            return 0;
        for (size_t index = text.size(); index-- != 0;)
            destination[written++] = text[index];
        if (previous >= 0 && count < 4096) {
            prefix[count] = previous;
            value[count] = first;
            count++;
            if (count == (1 << width) && width < 12)
                width++;
        }
        previous = code;
    }
    *writtenSize = written;
    return written == destinationSize;
}

/* The MT-32 the game's driver can also play to: not here. */
extern "C" {
void SdlMt32MusicEvent(SdlMt32Synth *, unsigned int, unsigned int,
                       unsigned int) {}
void SdlMt32Controller(SdlMt32Synth *, unsigned int, unsigned int,
                       unsigned int) {}
void SdlMt32RewindSong(SdlMt32Synth *) {}
void SdlMt32StopSong(SdlMt32Synth *) {}
}

/* The sound chip: 24 voices of ADPCM samples, each with a rate, two
 * volumes and an envelope that the driver only ever lets go. */
unsigned short g_awHostSpuVoice[24][8];
unsigned short g_awHostSpuKeys[4];
unsigned short g_awHostSpuMaster[2];
static unsigned char g_abSpuMemory[SPU_SIZE];
static unsigned int g_nSpuTransfer;

struct ChipVoice {
    int on;
    int attacking;
    int attackCount;
    int releasing;
    unsigned int position;
    unsigned int loop;
    unsigned int counter;
    int index;
    int level;
    int releaseCount;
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

size_t SpuRead(uint32_t *data, size_t size)
{
    if (g_nSpuTransfer + size > SPU_SIZE)
        Fail("a read past the sound memory");
    memcpy(data, g_abSpuMemory + g_nSpuTransfer, size);
    return size;
}

static void DecodeBlock(ChipVoice *voice)
{
    static const int filters[5][2] = {
        { 0, 0 }, { 60, 0 }, { 115, -52 }, { 98, -55 }, { 122, -60 }
    };
    const unsigned char *block = g_abSpuMemory + (voice->position & (SPU_SIZE - 16));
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

        if (!voice->on)
            continue;
        current = voice->block[voice->index];
        sample = voice->previous + (int)(((long long)(current - voice->previous) *
                                          (int)voice->counter) >> 12);
        sample = sample * voice->level >> 15;
        *left += sample * (short)(registers[0] << 1) >> 15;
        *right += sample * (short)(registers[1] << 1) >> 15;

        if (voice->attacking && !voice->releasing) {
            int shift = (registers[4] >> 10) & 31;
            int step = 7 - ((registers[4] >> 8) & 3);

            if (shift < 11)
                step <<= 11 - shift;
            if (++voice->attackCount >= (1 << std::max(0, shift - 11))) {
                voice->attackCount = 0;
                voice->level += step;
                if (voice->level >= 0x7fff) {
                    voice->level = 0x7fff;
                    voice->attacking = 0;
                }
            }
        }
        if (voice->releasing) {
            int shift = registers[5] & 31;
            int step = -8;

            if (shift < 11)
                step <<= 11 - shift;
            if (registers[5] & 0x20)
                step = step * voice->level >> 15;
            if (++voice->releaseCount >= (1 << std::max(0, shift - 11))) {
                voice->releaseCount = 0;
                voice->level += step;
                if (voice->level <= 0) {
                    voice->level = 0;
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

/* What the console plays in SECONDS: the driver's tick sixty times a
 * second, and the chip in between. Mono, at RATE. */
static std::vector<float> PlayConsole(double seconds)
{
    std::vector<float> output;
    int fields = (int)(seconds * 60);

    for (int field = 0; field < fields; field++) {
        Ps1ServiceSound();
        Ps1SoundTick();
        ChipKeys();
        for (int sample = 0; sample < SPU_RATE / 60 / 2; sample++) {
            int left;
            int right;
            int sum = 0;

            for (int half = 0; half < 2; half++) {
                ChipSample(&left, &right);
                sum += left + right;
            }
            output.push_back(sum / 4.0f);
        }
    }
    return output;
}

static std::vector<Bytes> Sections(const Bytes &archive)
{
    std::vector<Bytes> sections;
    auto little = [&](size_t at) {
        return archive[at] | (archive[at + 1] << 8) | (archive[at + 2] << 16) |
            ((unsigned int)archive[at + 3] << 24);
    };
    unsigned int total = little(0);
    unsigned int count = (little(4) & 0xffffff) / 4 - 1;

    for (unsigned int index = 0; index < count; index++) {
        unsigned int entry = little(4 + index * 4);
        unsigned int offset = entry & 0xffffff;
        unsigned int end = index + 1 == count
            ? total : little(8 + index * 4) & 0xffffff;

        if (end <= offset) {
            sections.push_back(Bytes());
        } else if ((entry >> 24) == 1) {
            Bytes section(little(offset));
            size_t written;

            if (!SdlDecompressOriginLzw(&archive[offset + 4], end - offset - 4,
                                        section.data(), section.size(),
                                        &written))
                Fail("a packet is damaged");
            sections.push_back(section);
        } else {
            sections.push_back(Bytes(archive.begin() + offset,
                                     archive.begin() + end));
        }
    }
    return sections;
}

static std::vector<float> Mono(const std::vector<short> &stereo)
{
    std::vector<float> mono(stereo.size() / 2);

    for (size_t index = 0; index < mono.size(); index++)
        mono[index] = (stereo[index * 2] + stereo[index * 2 + 1]) / 2.0f;
    return mono;
}

static void WriteWave(const std::string &path, const std::vector<float> &wave)
{
    FILE *stream = fopen(path.c_str(), "wb");
    std::vector<short> samples(wave.size());
    unsigned int header[11] = {
        0x46464952, (unsigned int)(36 + wave.size() * 2), 0x45564157,
        0x20746d66, 16, 0x00010001, RATE, RATE * 2, 0x00100002, 0x61746164,
        (unsigned int)(wave.size() * 2)
    };

    if (stream == 0)
        return;
    for (size_t index = 0; index < wave.size(); index++)
        samples[index] = (short)std::max(-32768.0f, std::min(32767.0f, wave[index]));
    fwrite(header, 4, 11, stream);
    fwrite(samples.data(), 2, samples.size(), stream);
    fclose(stream);
}

/* A tenth of a second at a time: how loud, and how much of each of the
 * twelve notes of the scale over five octaves. */
struct Frame {
    double energy;
    double chroma[12];
};

static std::vector<Frame> Analyze(const std::vector<float> &wave)
{
    const int size = 2048;
    const int hop = 1024;
    std::vector<Frame> frames;

    for (size_t start = 0; start + size <= wave.size(); start += hop) {
        Frame frame;

        memset(&frame, 0, sizeof(frame));
        for (int index = 0; index < size; index++)
            frame.energy += (double)wave[start + index] * wave[start + index];
        frame.energy /= size;
        for (int note = 36; note < 96; note++) {
            double frequency = 440.0 * pow(2.0, (note - 69) / 12.0);
            double coefficient = 2 * cos(2 * M_PI * frequency / RATE);
            double first = 0;
            double second = 0;

            for (int index = 0; index < size; index++) {
                double window = 0.5 - 0.5 * cos(2 * M_PI * index / size);
                double next = wave[start + index] * window +
                    coefficient * first - second;

                second = first;
                first = next;
            }
            frame.chroma[note % 12] +=
                first * first + second * second - coefficient * first * second;
        }
        frames.push_back(frame);
    }
    return frames;
}

int main(int argumentCount, char **arguments)
{
    int song = -1;
    int effect = -1;
    double seconds = 30;
    double least = 0;
    std::string wave;
    std::vector<float> reference;
    std::vector<float> console;
    std::vector<Frame> referenceFrames;
    std::vector<Frame> consoleFrames;
    Bytes timbres;
    double loudA = 0, loudB = 0, loudAA = 0, loudBB = 0, loudAB = 0;
    double chroma = 0;
    double referencePower = 0, consolePower = 0;
    int loudCount = 0;
    int chromaCount = 0;

    for (int argument = 1; argument + 1 < argumentCount; argument += 2) {
        std::string option = arguments[argument];
        const char *value = arguments[argument + 1];

        if (option == "--data")
            g_data = value;
        else if (option == "--bank")
            g_bank = value;
        else if (option == "--song")
            song = atoi(value);
        else if (option == "--effect")
            effect = atoi(value);
        else if (option == "--seconds")
            seconds = atof(value);
        else if (option == "--wav")
            wave = value;
        else if (option == "--least")
            least = atof(value);
        else
            Fail("unknown option " + option);
    }
    if (g_data.empty() || g_bank.empty() || (song < 0) == (effect < 0))
        Fail("usage: sound_test --data GAMEDAT --bank SOUND.BNK "
             "(--song N | --effect N) [--seconds S] [--wav PREFIX] "
             "[--least LIKENESS]");

    timbres = Sections(ReadFile(g_data + "/WINGLDR.TIM")).at(1);
    Ps1InitializeSound();
    {
        std::vector<short> stereo((size_t)(seconds * RATE) * 2);
        SdlOriginFxPlayer *player;

        if (song >= 0) {
            Bytes midi = Sections(ReadFile(g_data + "/MUSIC.MID")).at(song);

            player = SdlCreateOriginFxPlayer(midi.data(), midi.size(),
                                             timbres.data(), timbres.size());
            if (player == 0)
                Fail("the game's driver cannot play that score");
            SdlMixOriginFxPlayer(player, stereo.data(), stereo.size() / 2,
                                 0x7fff);
            if (!SdlOriginFxMusicCommand(song, 0))
                Fail("the console's driver cannot play that score");
        } else {
            player = SdlCreateOriginFxSoundPlayer(timbres.data(),
                                                  timbres.size());
            if (player == 0 ||
                !SdlPlayOriginFxSoundEffect(player, effect, 127, 64, 1, 0))
                Fail("the game's driver cannot play that effect");
            SdlMixOriginFxSoundEffects(player, stereo.data(),
                                       stereo.size() / 2, 0x7fff);
            if (!SdlPlayDosSoundEffect(effect, 127, 64, 1, 0))
                Fail("the console's driver cannot play that effect");
        }
        reference = Mono(stereo);
        SdlDestroyOriginFxPlayer(player);
    }
    console = PlayConsole(seconds);
    if (!wave.empty()) {
        WriteWave(wave + "-adlib.wav", reference);
        WriteWave(wave + "-console.wav", console);
    }

    referenceFrames = Analyze(reference);
    consoleFrames = Analyze(console);
    for (size_t index = 0;
         index < std::min(referenceFrames.size(), consoleFrames.size());
         index++) {
        const Frame &a = referenceFrames[index];
        const Frame &b = consoleFrames[index];
        double la = 10 * log10(a.energy + 1);
        double lb = 10 * log10(b.energy + 1);
        double dot = 0, aa = 0, bb = 0;

        referencePower += a.energy;
        consolePower += b.energy;
        loudA += la;
        loudB += lb;
        loudAA += la * la;
        loudBB += lb * lb;
        loudAB += la * lb;
        loudCount++;
        if (a.energy < 100 || b.energy < 100)
            continue;
        for (int note = 0; note < 12; note++) {
            dot += sqrt(a.chroma[note]) * sqrt(b.chroma[note]);
            aa += a.chroma[note];
            bb += b.chroma[note];
        }
        chroma += dot / sqrt(aa * bb);
        chromaCount++;
    }
    {
        double covariance = loudAB - loudA * loudB / loudCount;
        double spread = sqrt((loudAA - loudA * loudA / loudCount) *
                             (loudBB - loudB * loudB / loudCount));
        double loudness = spread > 0 ? covariance / spread : 0;
        double notes = chromaCount > 0 ? chroma / chromaCount : 0;
        double level = 10 * log10((consolePower + 1) / (referencePower + 1));

        printf("%s %2d: loudness follows %.2f, notes alike %.2f over %d of "
               "%d frames, console %+.1f dB\n", song >= 0 ? "score" : "effect",
               song >= 0 ? song : effect, loudness, notes, chromaCount,
               loudCount, level);
        if (least > 0 && (notes < least || chromaCount == 0 ||
                          level < -6 || level > 14)) {
            printf("  that is not alike enough\n");
            return 1;
        }
    }
    return 0;
}
