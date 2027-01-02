/* The game's files: read from the disc, and kept in RAM once written, as
 * the console has no disk; the written ones are saved to the memory card
 * when the game closes them, and taken from it at the start. C streams
 * and the old descriptor calls share one table. */
#include <psxcd.h>
#include <psxgpu.h>

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ps1/ps1.h"

/* Nothing to do for a moment: a fifth of a millisecond, on divisions.
 *
 * The console cannot stop its processor until an interrupt, so every
 * wait is a loop; and to an emulator that interprets, as a browser's
 * does, what the loop is made of is most of what a frame costs. Such an
 * emulator takes a step for each instruction, and a dearer one for each
 * branch (it looks for interrupts after it) and for each read of the
 * machine's registers: a wait that asks the timer and the drive each
 * time round cost it 14 ms of a 16.7 ms frame in RetroVega's rooms,
 * where the game waits most of every frame, and it fell behind: its
 * sound broke up, its music dragged, the game crawled.
 *
 * A division is the one thing that takes the processor long (36 cycles
 * before its answer can be read) and an emulator one step, which then
 * moves its clock on by the 36. Two hundred of them are the same fifth
 * of a millisecond to a console and a fortieth of the work to the
 * emulator. Measured in a browser slowed 1.7 times, a flight in an
 * asteroid field: 32 frames a second of 60 before, 52 with this in the
 * waits (and 36 with a row of instructions that do nothing, which was
 * tried first; a count down in a register, all branches, was slower
 * than the loop it replaced). */
__asm__(
    ".text\n"
    ".align 2\n"
    ".globl Ps1Rest\n"
    ".type Ps1Rest, @function\n"
    "Ps1Rest:\n"
    ".set push\n"
    ".set noreorder\n"
    "li $t0, 1000003\n"
    "li $t1, 7\n"
    ".rept 200\n"
    "div $zero, $t0, $t1\n"
    "mflo $t2\n"
    ".endr\n"
    "jr $ra\n"
    "nop\n"
    ".set pop\n"
    ".size Ps1Rest, .-Ps1Rest\n");
void Ps1Rest(void);


#define PS1_SECTOR_SIZE 2048
#define PS1_STREAM_COUNT 12
#define PS1_RAM_FILE_COUNT 12
#define PS1_KNOWN_FILE_COUNT 128
#define PS1_PATH_SIZE 64
#define PS1_FIRST_DESCRIPTOR 3
/* The old runtime's open flags (fcntl.h of Visual C++ 4). */
#define PS1_OPEN_ACCESS 0x0003
#define PS1_OPEN_CREATE 0x0100
#define PS1_OPEN_TRUNCATE 0x0200

typedef struct Ps1RamFile {
    char path[PS1_PATH_SIZE];
    unsigned char *data;
    int size;
    int capacity;
} Ps1RamFile;

/* A file found on the disc, or (lba -1) looked for and missing. */
typedef struct Ps1KnownFile {
    char path[PS1_PATH_SIZE];
    int lba;
    int size;
} Ps1KnownFile;

struct Ps1Stream {
    int used;
    Ps1RamFile *ram; /* 0 for a file on the disc */
    int lba;
    int size;
    int position;
    int written;
    char path[PS1_PATH_SIZE];
};

static Ps1RamFile *Ps1CreateRamFile(const char *normalized);

static struct Ps1Stream g_aPs1Streams[PS1_STREAM_COUNT];
static Ps1RamFile g_aPs1RamFiles[PS1_RAM_FILE_COUNT];
static Ps1KnownFile g_aPs1KnownFiles[PS1_KNOWN_FILE_COUNT];
static int g_nPs1KnownFiles;
static char g_szPs1Directory[PS1_PATH_SIZE];
/* A folder whose every file is known (Ps1KnowFolder), "" for none. */
static char g_szPs1KnownFolder[PS1_PATH_SIZE];
/* A read of part of a sector goes through a buffer of the sectors from it
 * on, as many as PS1_READ_AHEAD: a game that reads its files a little at
 * a time then has the disc read in runs, not sector by sector, each of
 * which the drive would seek for. */
#ifndef PS1_READ_AHEAD
#define PS1_READ_AHEAD 1
#endif
static uint32_t g_adwPs1Sector[PS1_READ_AHEAD * PS1_SECTOR_SIZE / 4];
static int g_nPs1SectorLba = -1;
static int g_nPs1SectorCount;

/* The console's output stands in for both standard streams. */
static struct Ps1Stream g_stPs1Console;
FILE *const stdout = &g_stPs1Console;
FILE *const stderr = &g_stPs1Console;

/* The memory card's save: a count, then each written file's path, size
 * and bytes. */
#define PS1_SAVE_MAGIC 0x31534357 /* "WCS1" */

/* Whether the card keeps the written file at PATH. Wing Commander's
 * written files are its saved games; Wing Commander II also writes its
 * log and its working state, which a restart makes afresh, so its build
 * names the saved games' prefix (PS1_SAVED_FILES). */
static int Ps1FileIsSaved(const char *path)
{
#ifdef PS1_SAVED_FILES
    const char *name = strrchr(path, '/');

    name = name != 0 ? name + 1 : path;
    if (strncmp(name, PS1_SAVED_FILES, sizeof(PS1_SAVED_FILES) - 1) == 0)
        return 1;
#ifdef PS1_SAVED_FILES_TOO
    /* A second prefix: a game's settings beside its saved games. */
    if (strncmp(name, PS1_SAVED_FILES_TOO,
                sizeof(PS1_SAVED_FILES_TOO) - 1) == 0)
        return 1;
#endif
    return 0;
#else
    (void)path;
    return 1;
#endif
}

static void Ps1SaveFiles(void)
{
    unsigned char *save;
    unsigned char *cursor;
    int size = 8;
    int count = 0;
    int index;

    for (index = 0; index < PS1_RAM_FILE_COUNT; index++) {
        if (g_aPs1RamFiles[index].path[0] != '\0' &&
            Ps1FileIsSaved(g_aPs1RamFiles[index].path)) {
            size += PS1_PATH_SIZE + 4 + g_aPs1RamFiles[index].size;
            count++;
        }
    }
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
    for (index = 0; index < PS1_RAM_FILE_COUNT; index++) {
        if (g_aPs1RamFiles[index].path[0] != '\0' &&
            Ps1FileIsSaved(g_aPs1RamFiles[index].path))
            printf("WC1: to the card: %s, %d bytes\n",
                   g_aPs1RamFiles[index].path, g_aPs1RamFiles[index].size);
    }
#endif
    save = malloc(size);
    if (save == 0)
        return;
    index = PS1_SAVE_MAGIC;
    memcpy(save, &index, 4);
    memcpy(save + 4, &count, 4);
    cursor = save + 8;
    for (index = 0; index < PS1_RAM_FILE_COUNT; index++) {
        const Ps1RamFile *file = &g_aPs1RamFiles[index];

        if (file->path[0] == '\0' || !Ps1FileIsSaved(file->path))
            continue;
        memcpy(cursor, file->path, PS1_PATH_SIZE);
        memcpy(cursor + PS1_PATH_SIZE, &file->size, 4);
        memcpy(cursor + PS1_PATH_SIZE + 4, file->data, file->size);
        cursor += PS1_PATH_SIZE + 4 + file->size;
    }
    if (!Ps1WriteCard(save, size))
        printf("WC1: no memory card took the save\n");
    free(save);
}

static void Ps1LoadSavedFiles(void)
{
    unsigned char *save;
    unsigned char *cursor;
    Ps1RamFile *file;
    int size;
    int count;
    int length;

    save = Ps1ReadCard(&size);
    if (save == 0)
        return;
    memcpy(&count, save, 4);
    if (count == PS1_SAVE_MAGIC) {
        memcpy(&count, save + 4, 4);
        cursor = save + 8;
        while (count-- > 0 && cursor + PS1_PATH_SIZE + 4 <= save + size) {
            memcpy(&length, cursor + PS1_PATH_SIZE, 4);
            if (length < 0 ||
                cursor + PS1_PATH_SIZE + 4 + length > save + size ||
                cursor[PS1_PATH_SIZE - 1] != '\0')
                break;
            if (!Ps1FileIsSaved((const char *)cursor)) {
                cursor += PS1_PATH_SIZE + 4 + length;
                continue;
            }
            file = Ps1CreateRamFile((const char *)cursor);
            if (file == 0)
                break;
            file->data = malloc(length != 0 ? length : 1);
            if (file->data == 0) {
                file->path[0] = '\0';
                break;
            }
            memcpy(file->data, cursor + PS1_PATH_SIZE + 4, length);
            file->size = length;
            file->capacity = length;
            cursor += PS1_PATH_SIZE + 4 + length;
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
            printf("WC1: %s from the memory card, %d bytes\n", file->path,
                   length);
#endif
        }
    }
    free(save);
}

void Ps1InitializeFiles(void)
{
    CdInit();
    Ps1LoadSavedFiles();
}

/* PATH from the current directory, as the disc spells it: upper case,
 * with / between the directories and none in front. */
static int Ps1NormalizePath(const char *path, char *normalized)
{
    char joined[PS1_PATH_SIZE * 2];
    const char *cursor;
    char *end;
    size_t length;

    if (path == 0)
        return 0;
    if (path[0] != '\0' && path[1] == ':')
        path += 2;
    if (path[0] == '/' || path[0] == '\\' || g_szPs1Directory[0] == '\0')
        joined[0] = '\0';
    else
        sprintf(joined, "%s/", g_szPs1Directory);
    if (strlen(joined) + strlen(path) >= sizeof(joined))
        return 0;
    strcat(joined, path);

    end = normalized;
    cursor = joined;
    while (*cursor != '\0') {
        const char *component = cursor;

        while (*cursor != '\0' && *cursor != '/' && *cursor != '\\')
            cursor++;
        length = (size_t)(cursor - component);
        while (*cursor == '/' || *cursor == '\\')
            cursor++;
        if (length == 0 || (length == 1 && component[0] == '.'))
            continue;
        if (length == 2 && component[0] == '.' && component[1] == '.') {
            while (end > normalized && *--end != '/')
                ;
            continue;
        }
        if ((size_t)(end - normalized) + length + 2 > PS1_PATH_SIZE)
            return 0;
        if (end != normalized)
            *end++ = '/';
        while (length-- != 0)
            *end++ = toupper((unsigned char)*component++);
    }
    *end = '\0';
    return 1;
}

int SdlResolvePath(const char *path, char *resolved,
                   unsigned long resolvedSize)
{
    char normalized[PS1_PATH_SIZE];

    if (resolved == 0 || !Ps1NormalizePath(path, normalized) ||
        strlen(normalized) + 2 > resolvedSize)
        return 0;
    /* Rooted, so that it means the same from any directory. */
    sprintf(resolved, "/%s", normalized);
    return 1;
}

int SdlChangeDirectory(const char *path)
{
    char normalized[PS1_PATH_SIZE];

    if (!Ps1NormalizePath(path, normalized))
        return -1;
    strcpy(g_szPs1Directory, normalized);
    return 0;
}

int SdlSetCurrentDirectoryA(const char *path)
{
    return SdlChangeDirectory(path) == 0;
}

unsigned int SdlGetCurrentDirectoryA(unsigned int size, char *path)
{
    if (path == 0 || strlen(g_szPs1Directory) + 2 > size)
        return 0;
    sprintf(path, "/%s", g_szPs1Directory);
    return strlen(path);
}

char *Ps1GetCwd(char *path, size_t size)
{
    return SdlGetCurrentDirectoryA(size, path) != 0 ? path : 0;
}

static Ps1RamFile *Ps1FindRamFile(const char *normalized)
{
    int index;

    for (index = 0; index < PS1_RAM_FILE_COUNT; index++) {
        if (g_aPs1RamFiles[index].path[0] != '\0' &&
            strcmp(g_aPs1RamFiles[index].path, normalized) == 0)
            return &g_aPs1RamFiles[index];
    }
    return 0;
}

static Ps1RamFile *Ps1CreateRamFile(const char *normalized)
{
    Ps1RamFile *file = Ps1FindRamFile(normalized);
    int index;

    if (file != 0)
        return file;
    for (index = 0; index < PS1_RAM_FILE_COUNT; index++) {
        file = &g_aPs1RamFiles[index];
        if (file->path[0] == '\0') {
            strcpy(file->path, normalized);
            file->data = 0;
            file->size = 0;
            file->capacity = 0;
            return file;
        }
    }
    return 0;
}

/* A game that wants to know what was read from the disc, and where to:
 * the disc's byte the first one is. */
void (*g_pfnPs1ReadNote)(unsigned int address, const void *buffer, int size);

static int Ps1ReadSectors(int lba, int count, void *destination);

int Ps1ReadDiscSectors(int lba, int count, void *destination)
{
    return Ps1ReadSectors(lba, count, destination);
}

#ifdef PS1_READ_STREAM
/* The disc read as a stream. A read that the drive starts costs a tenth
 * of a second before its first sector, and a game that loads a megabyte
 * a few kilobytes at a time pays that hundreds of times over. So the
 * drive is left reading on from where it was asked: its sectors go into
 * a ring of PS1_READ_STREAM as they come, in the drive's interrupt, and
 * a read of what follows the last finds its sectors there or on their
 * way. When the ring is full the drive pauses; a read of anything else
 * starts it again there.
 *
 * The ring's two ends are sectors of the disc: the interrupt moves the
 * tail on, the reader the head, and neither touches the other's. */
static uint32_t g_adwPs1Ring[PS1_READ_STREAM][PS1_SECTOR_SIZE / 4];
static volatile int g_nPs1RingHead;
static volatile int g_nPs1RingTail;
static volatile int g_bPs1Streaming;
static volatile int g_bPs1StreamError;
static int g_bPs1DriveReading;
int g_nPs1RingKeep;     /* sectors kept behind the one last read */

/* The drive's commands are sent by the program alone, one at a time and
 * each when the last is done; the interrupt sends none. (It used to
 * pause the drive itself when the ring was full. A command sent while
 * another is on its way is lost by PCSX-ReARMed: the drive then showed
 * busy for ever, or the pause's end never came and a room stood
 * unloaded.) A full ring only stops the taking of sectors: the drive
 * reads on until the program next sends it somewhere. */
static int g_nPs1Strays;    /* sectors come that were not the one awaited */
static volatile int g_bPs1Paused;   /* the pause sent is done (Ps1DrivePump) */

static void Ps1StreamSector(CdlIntrResult result, uint8_t *bytes)
{
    (void)bytes;
    if (!g_bPs1Streaming)
        return;
    if (result == CdlDataReady) {
        /* Each sector comes with its header (the mode asks for whole
         * sectors): only the one awaited is kept. One the drive was
         * still bringing from where it was before it was sent here came
         * as this place's, and a picture was drawn from another's bytes. */
        uint32_t header[3];
        const uint8_t *at = (const uint8_t *)header;
        int sector;

        CdGetSector(header, 3);
        sector = ((at[0] >> 4) * 10 + (at[0] & 15)) * 60 * 75 +
            ((at[1] >> 4) * 10 + (at[1] & 15)) * 75 +
            (at[2] >> 4) * 10 + (at[2] & 15) - 150;
        if (sector != g_nPs1RingTail) {
            /* (One or two from where the drive was before are let by.
             * Past the one awaited, or still elsewhere after those: it
             * is not coming, and whoever wants it sends the drive
             * again. Left to read on, the reader waited four seconds
             * for a sector the drive had never been sent to.) */
            if (++g_nPs1Strays > 3 ||
                (sector > g_nPs1RingTail &&
                 sector < g_nPs1RingTail + 2 * PS1_READ_STREAM)) {
                g_nPs1Strays = 0;
                g_bPs1StreamError = 1;
                g_bPs1Streaming = 0;
            }
            return;
        }
        g_nPs1Strays = 0;
        if (g_nPs1RingTail - g_nPs1RingHead < PS1_READ_STREAM) {
            CdGetSector(g_adwPs1Ring[g_nPs1RingTail % PS1_READ_STREAM],
                        PS1_SECTOR_SIZE / 4);
            g_nPs1RingTail++;
        }
        if (g_nPs1RingTail - g_nPs1RingHead < PS1_READ_STREAM)
            return;
    } else if (result == CdlDiskError) {
        g_bPs1StreamError = 1;
        g_bPs1Paused = 1;
    }
    else
        return;
    g_bPs1Streaming = 0;
}

/* --- who has the drive ---
 *
 * One thing sends the drive its commands: Ps1DrivePump, a command at a
 * time, each when the last is done. Two want it sent somewhere:
 *
 *   the program, waiting for a sector (Ps1StreamRead): the one in
 *   front;
 *   what would like a sector brought without being waited for
 *   (Ps1DiscSeek: the paged memory's wanted pages, a field's worth at a
 *   time, which that memory keeps in the disc's order): behind.
 *
 * The one behind is served only in a field in which the program has
 * read nothing of its own. (Each used to send the drive itself. A
 * launch's loading and the pages still wanted from the room before
 * then sent it away from each other every field; before that, a pause
 * sent by the interrupt was lost under a command of the program's.) */
enum { PS1_DRIVE_IDLE, PS1_DRIVE_PAUSE, PS1_DRIVE_MODE, PS1_DRIVE_SETLOC,
       PS1_DRIVE_READ };
static int g_nPs1Drive;         /* the command on its way */
static int g_nPs1DriveTo;       /* where the drive is being sent */
static int g_nPs1Front = -1;    /* the sector the program waits for */
static int g_nPs1Behind = -1;   /* the sector wanted without waiting */
static int g_bPs1ProgramRead;   /* the program has read since the last field */
static int g_bPs1ModeSet;
static int g_bPs1Taking;        /* a read of what has come, for the one behind */

#ifdef PS1_BOT
unsigned int g_nPs1Moves;
/* A test build says when the drive is sent to and fro between two
 * places: what two owners of it did. */
static void Ps1NoteMove(int to)
{
    static int places[6];
    static unsigned int fields[6];
    static unsigned int said;
    int index, turns = 0;

    for (index = 0; index < 5; index++) {
        places[index] = places[index + 1];
        fields[index] = fields[index + 1];
    }
    places[5] = to;
    fields[5] = Ps1Fields();
    for (index = 2; index < 6; index++) {
        int back = places[index] - places[index - 2];
        int away = places[index] - places[index - 1];

        if (back > -64 && back < 64 && (away > 256 || away < -256))
            turns++;
    }
    if (turns == 4 && fields[5] - fields[0] < 180 &&
        Ps1Fields() - said > 120) {
        said = Ps1Fields();
        printf("PS1 DISC: to and fro between %d and %d\n", places[4],
               places[5]);
    }
}
#endif

static unsigned int g_nPs1PauseAt;
static unsigned int g_nPs1SentAt = 0xffffffffu;    /* the field the last command was sent in */

/* The drive's word that a command that takes time is done, or failed. */
static void Ps1DriveDone(CdlIntrResult result, uint8_t *bytes)
{
    (void)result;
    (void)bytes;
    g_bPs1Paused = 1;
}

/* The next command, if the last is done and there is somewhere to send
 * the drive. */
void Ps1Rest(void);

static void Ps1DrivePump(void)
{
    CdlLOC location;
    uint8_t mode = CdlModeSpeed | CdlModeSize;

    if (g_nPs1Drive == PS1_DRIVE_IDLE) {
        int to = g_nPs1Front >= 0 ? g_nPs1Front : g_nPs1Behind;
        int tail = g_nPs1RingTail;

        if (to < 0)
            return;
        /* (Kept, and the drive reading on: what follows it is coming.
         * Kept with the drive stopped, the ring full: whoever asks
         * wants what follows, which nothing would bring.) */
        if (g_bPs1Streaming && !g_bPs1StreamError &&
            to >= g_nPs1RingHead && to < tail + PS1_READ_STREAM)
            return;
        if (g_nPs1Front < 0)
            g_nPs1Behind = -1;
        g_nPs1DriveTo = to;
#ifdef PS1_BOT
        Ps1NoteMove(to);
        g_nPs1Moves++;
#endif
        g_bPs1Streaming = 0;
        g_bPs1Paused = 1;
        if (g_bPs1DriveReading) {
            /* (its end is told by the drive: Ps1DriveDone. The
             * library's CdSync does not wait for a pause sent so, and
             * the next command went out under it.) */
            g_bPs1Paused = 0;
            g_nPs1PauseAt = Ps1Fields();
            CdSyncCallback(Ps1DriveDone);
            CdControlF(CdlPause, 0);
            g_nPs1SentAt = Ps1Fields();
            g_nPs1Drive = PS1_DRIVE_PAUSE;
            return;
        }
        g_nPs1Drive = PS1_DRIVE_PAUSE;
    }
    if (g_nPs1Drive == PS1_DRIVE_PAUSE && !g_bPs1Paused &&
        Ps1Fields() - g_nPs1PauseAt < 120)
        return;
    /* (A command is taken by the drive some milliseconds after it is
     * sent, and one sent meanwhile takes its place: the next goes out
     * in a later field. Sent at once, the place to read from was lost
     * under the order to read, and the drive read on from where it
     * was.) */
    if (Ps1Fields() == g_nPs1SentAt)
        return;
    switch (g_nPs1Drive) {
    case PS1_DRIVE_PAUSE:
        g_bPs1DriveReading = 0;
        g_nPs1RingHead = g_nPs1DriveTo;
        g_nPs1RingTail = g_nPs1DriveTo;
        g_bPs1StreamError = 0;
        g_nPs1Strays = 0;
        CdReadyCallback(Ps1StreamSector);
        if (!g_bPs1ModeSet) {
            /* (once, and waited for: the first command of all) */
            g_bPs1ModeSet = 1;
            (void)CdControl(CdlSetmode, &mode, 0);
        }
        /* fall through */
    case PS1_DRIVE_MODE:
        CdIntToPos(g_nPs1DriveTo, &location);
        CdControlF(CdlSetloc, &location);
        g_nPs1SentAt = Ps1Fields();
        g_nPs1Drive = PS1_DRIVE_SETLOC;
        break;
    case PS1_DRIVE_SETLOC:
        g_bPs1Streaming = 1;
        g_bPs1DriveReading = 1;
        CdControlF(CdlReadN, 0);
        g_nPs1SentAt = Ps1Fields();
        g_nPs1Drive = PS1_DRIVE_READ;
        break;
    default:
        g_nPs1Drive = PS1_DRIVE_IDLE;
        break;
    }
}

/* The drive at rest, its last command done: before anything else is
 * asked of it (the disc's folders, by the library's own calls). */
static void Ps1StopStream(void)
{
    unsigned int since = Ps1Fields();

    g_nPs1Front = -1;
    g_nPs1Behind = -1;
    while (g_nPs1Drive != PS1_DRIVE_IDLE && Ps1Fields() - since < 240) {
        Ps1DrivePump();
        Ps1Rest();
    }
    g_nPs1Drive = PS1_DRIVE_IDLE;
    if (g_bPs1DriveReading) {
        g_bPs1Streaming = 0;
        CdControlB(CdlPause, 0, 0);
        g_bPs1DriveReading = 0;
    }
    /* (the library's own reads set the drive's mode to theirs: ours
     * again before the next sector is asked for) */
    g_bPs1ModeSet = 0;
}

static int Ps1StreamRead(int lba, void *destination)
{
    int attempt = 0;
    unsigned int since = Ps1Fields();

    if (!g_bPs1Taking)
        g_bPs1ProgramRead = 1;
    for (;;) {
        int tail = g_nPs1RingTail;

        if (lba >= g_nPs1RingHead && lba < tail) {
            memcpy(destination, g_adwPs1Ring[lba % PS1_READ_STREAM],
                   PS1_SECTOR_SIZE);
            /* This sector stays (a page across two is read with its
             * second, which the next page begins with); those before
             * it make room, but for the last g_nPs1RingKeep of them
             * where a game reads a little back and forth. */
            if (lba - g_nPs1RingKeep > g_nPs1RingHead)
                g_nPs1RingHead = lba - g_nPs1RingKeep;
            g_nPs1Front = -1;
            return 1;
        }
        /* On its way, or to be sent for: in front of all else. Nothing
         * kept is wanted before it. */
        g_nPs1Front = lba;
        if (g_nPs1Drive == PS1_DRIVE_IDLE && g_bPs1Streaming &&
            !g_bPs1StreamError && lba >= tail &&
            lba < tail + PS1_READ_STREAM &&
            lba - g_nPs1RingHead >= PS1_READ_STREAM - 1)
            g_nPs1RingHead = tail;
        Ps1DrivePump();
        Ps1Rest();
        if (Ps1Fields() - since >= 240) {
            /* (four seconds and it has not come: the drive again, as
             * if it were nowhere) */
            since = Ps1Fields();
            g_bPs1StreamError = 1;
            if (++attempt > 8) {
                g_nPs1Front = -1;
                return 0;
            }
        }
    }
}

/* Whether COUNT sectors from LBA have come from the drive already: a
 * read of them would not wait. */
int Ps1DiscSectorsReady(int lba, int count)
{
    return lba >= g_nPs1RingHead && lba + count <= g_nPs1RingTail;
}

/* The sector the drive's reading has come to (the next it brings). */
int Ps1DiscTail(void)
{
    return g_nPs1Drive != PS1_DRIVE_IDLE ? g_nPs1DriveTo : g_nPs1RingTail;
}

/* LBA would be liked, without waiting: the drive is sent on to it when
 * the program wants nothing of its own, unless what it has read or is
 * reading brings that sector. Called once a field; not in a field in
 * which the program read. */
void Ps1DiscSeek(int lba)
{
#ifdef PS1_BOT
    static unsigned int calls, skips, last;
    extern unsigned int g_nPs1Moves;

    calls++;
    if (g_bPs1ProgramRead)
        skips++;
    if (Ps1Fields() - last >= 120) {
        last = Ps1Fields();
        printf("PS1 DISC: %u asked behind, %u put off, %u moves, ring %d..%d, streaming %d, state %d\n",
               calls, skips, g_nPs1Moves, g_nPs1RingHead, g_nPs1RingTail, g_bPs1Streaming, g_nPs1Drive);
        calls = skips = 0;
        g_nPs1Moves = 0;
    }
#endif
    if (g_bPs1ProgramRead) {
        g_bPs1ProgramRead = 0;
        g_nPs1Behind = -1;
    } else
        g_nPs1Behind = lba;
    Ps1DrivePump();
}

/* Sectors that have come (Ps1DiscSectorsReady), for the one behind:
 * not a read of the program's own. */
int Ps1ReadDiscSectors(int lba, int count, void *destination);

int Ps1TakeDiscSectors(int lba, int count, void *destination)
{
    int read;

    g_bPs1Taking = 1;
    read = Ps1ReadDiscSectors(lba, count, destination);
    g_bPs1Taking = 0;
    return read;
}

static int Ps1ReadSectors(int lba, int count, void *destination)
{
    int index;
#ifdef PS1_DISC_TRACE
    unsigned int before = Ps1Fields();
#endif

    for (index = 0; index < count; index++) {
        if (!Ps1StreamRead(lba + index, (unsigned char *)destination +
                           index * PS1_SECTOR_SIZE))
            return 0;
    }
#ifdef PS1_DISC_TRACE
    printf("WC1: disc %d+%d %u\n", lba, count, Ps1Fields() - before);
#endif
    return 1;
}
#else
static void Ps1StopStream(void)
{
}

int Ps1DiscSectorsReady(int lba, int count)
{
    (void)lba;
    (void)count;
    return 0;
}

void Ps1DiscSeek(int lba)
{
    (void)lba;
}

int Ps1DiscTail(void)
{
    return 0;
}

int Ps1ReadDiscSectors(int lba, int count, void *destination);

int Ps1TakeDiscSectors(int lba, int count, void *destination)
{
    return Ps1ReadDiscSectors(lba, count, destination);
}

static int Ps1ReadSectors(int lba, int count, void *destination)
{
    CdlLOC location;
    int attempt;

    for (attempt = 0; attempt < 8; attempt++) {
#ifdef PS1_DISC_TRACE
        unsigned int before = Ps1Fields();
#endif
        CdIntToPos(lba, &location);
        if (CdControl(CdlSetloc, (const uint8_t *)&location, 0) &&
            CdRead(count, destination, CdlModeSpeed) &&
            CdReadSync(0, 0) == 0) {
#ifdef PS1_DISC_TRACE
            printf("WC1: disc %d+%d %u\n", lba, count,
                   Ps1Fields() - before);
#endif
            return 1;
        }
    }
    return 0;
}

#endif

/* Where NORMALIZED is on the disc; each file is looked for once. */
static const Ps1KnownFile *Ps1FindDiscFile(const char *normalized)
{
    char discPath[PS1_PATH_SIZE + 4];
    Ps1KnownFile *known;
    CdlFILE file;
    char *cursor;
    int index;

    for (index = 0; index < g_nPs1KnownFiles; index++) {
        if (strcmp(g_aPs1KnownFiles[index].path, normalized) == 0)
            return &g_aPs1KnownFiles[index];
    }
    /* In a folder read whole there is nothing more to find. */
    index = (int)strlen(g_szPs1KnownFolder);
    if (index != 0 && strncmp(normalized, g_szPs1KnownFolder, index) == 0 &&
        normalized[index] == '/' && strchr(normalized + index + 1, '/') == 0)
        return 0;
    sprintf(discPath, "\\%s;1", normalized);
    for (cursor = discPath; *cursor != '\0'; cursor++) {
        if (*cursor == '/')
            *cursor = '\\';
    }
    if (g_nPs1KnownFiles == PS1_KNOWN_FILE_COUNT)
        g_nPs1KnownFiles = 0;
    known = &g_aPs1KnownFiles[g_nPs1KnownFiles++];
    strcpy(known->path, normalized);
    Ps1StopStream();
    if (CdSearchFile(&file, discPath) != 0) {
        known->lba = CdPosToInt(&file.pos);
        known->size = file.size;
    } else {
        known->lba = -1;
        known->size = 0;
    }
    return known;
}

/* Every file of FOLDER (of the disc's top), found at once: a game that
 * opens a hundred files then asks the disc for its folder once, not a
 * hundred times with a seek each. */
void Ps1KnowFolder(const char *folder)
{
    char path[PS1_PATH_SIZE];
    CdlDIR *directory;
    CdlFILE file;

    Ps1StopStream();
    sprintf(path, "\\%s", folder);
    directory = CdOpenDir(path);
    if (directory == 0)
        return;
    while (CdReadDir(directory, &file) &&
           g_nPs1KnownFiles < PS1_KNOWN_FILE_COUNT) {
        Ps1KnownFile *known;
        char *version = strchr(file.name, ';');

        if (version != 0)
            *version = '\0';
        if (file.name[0] == '\0' || file.name[0] == '.' ||
            strlen(folder) + strlen(file.name) + 2 > PS1_PATH_SIZE)
            continue;
        known = &g_aPs1KnownFiles[g_nPs1KnownFiles++];
        sprintf(known->path, "%s/%s", folder, file.name);
        known->lba = CdPosToInt(&file.pos);
        known->size = file.size;
    }
    CdCloseDir(directory);
    strcpy(g_szPs1KnownFolder, folder);
}

/* The disc's sector PATH's file starts at, -1 when it is not there. */
int Ps1FileSector(const char *path)
{
    char normalized[PS1_PATH_SIZE];
    const Ps1KnownFile *known;

    if (!Ps1NormalizePath(path, normalized) || normalized[0] == '\0')
        return -1;
    known = Ps1FindDiscFile(normalized);
    return known != 0 ? known->lba : -1;
}

static struct Ps1Stream *Ps1OpenStream(const char *path, int write,
                                       int create, int truncate)
{
    char normalized[PS1_PATH_SIZE];
    const Ps1KnownFile *known;
    struct Ps1Stream *stream;
    Ps1RamFile *ram;
    int index;

    if (!Ps1NormalizePath(path, normalized) || normalized[0] == '\0')
        return 0;
    stream = 0;
    for (index = 0; index < PS1_STREAM_COUNT; index++) {
        if (!g_aPs1Streams[index].used) {
            stream = &g_aPs1Streams[index];
            break;
        }
    }
    if (stream == 0) {
        printf("WC1: too many open files at %s\n", normalized);
        return 0;
    }

    ram = Ps1FindRamFile(normalized);
    known = ram == 0 && !truncate ? Ps1FindDiscFile(normalized) : 0;
    if (known != 0 && known->lba < 0)
        known = 0;
    /* A new file is kept in RAM; one on the disc moves there when it is
     * first written (Ps1WriteStream). */
    if (ram == 0 && known == 0 && write && create)
        ram = Ps1CreateRamFile(normalized);
    if (ram == 0 && known == 0) {
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
        printf("WC1: no file %s (%s)\n", normalized, path);
#endif
        return 0;
    }
    if (ram != 0 && truncate)
        ram->size = 0;

#ifdef PS1_DISC_TRACE
    printf("WC1: open %s\n", normalized);
#endif
    stream->used = 1;
    stream->ram = ram;
    stream->lba = known != 0 ? known->lba : 0;
    stream->size = ram != 0 ? ram->size : known->size;
    stream->position = 0;
    stream->written = 0;
    strcpy(stream->path, normalized);
    return stream;
}

/* The disc file of STREAM as a RAM file, to write to. */
static int Ps1MoveStreamToRam(struct Ps1Stream *stream)
{
    int sectors = (stream->size + PS1_SECTOR_SIZE - 1) / PS1_SECTOR_SIZE;
    Ps1RamFile *ram = Ps1CreateRamFile(stream->path);

    if (ram == 0)
        return 0;
    if (ram->data == 0 && sectors != 0) {
        ram->capacity = sectors * PS1_SECTOR_SIZE;
        ram->data = malloc(ram->capacity);
        if (ram->data == 0 ||
            !Ps1ReadSectors(stream->lba, sectors, ram->data)) {
            free(ram->data);
            ram->data = 0;
            ram->path[0] = '\0';
            return 0;
        }
        ram->size = stream->size;
    }
    stream->ram = ram;
    return 1;
}

static int Ps1ReadStream(struct Ps1Stream *stream, void *buffer, int size)
{
    unsigned char *destination = buffer;
    int total;

    if (stream->ram != 0)
        stream->size = stream->ram->size;
    if (size > stream->size - stream->position)
        size = stream->size - stream->position;
    if (size <= 0)
        return 0;
    total = size;
    if (stream->ram != 0) {
        memcpy(destination, stream->ram->data + stream->position, size);
        stream->position += size;
        return total;
    }
    if (g_pfnPs1ReadNote != 0)
        g_pfnPs1ReadNote((unsigned int)stream->lba * PS1_SECTOR_SIZE +
                         stream->position, buffer, size);
    while (size > 0) {
        int sector = stream->lba + stream->position / PS1_SECTOR_SIZE;
        int offset = stream->position % PS1_SECTOR_SIZE;
        int count;

        if (offset == 0 && size >= PS1_SECTOR_SIZE &&
            ((unsigned int)destination & 3) == 0) {
            count = size / PS1_SECTOR_SIZE;
            if (!Ps1ReadSectors(sector, count, destination))
                break;
            count *= PS1_SECTOR_SIZE;
        } else {
            if (sector < g_nPs1SectorLba ||
                sector >= g_nPs1SectorLba + g_nPs1SectorCount) {
                int ahead = (stream->size + PS1_SECTOR_SIZE - 1) /
                    PS1_SECTOR_SIZE - stream->position / PS1_SECTOR_SIZE;

                if (ahead > PS1_READ_AHEAD)
                    ahead = PS1_READ_AHEAD;
                g_nPs1SectorCount = 0;
                if (!Ps1ReadSectors(sector, ahead, g_adwPs1Sector))
                    break;
                g_nPs1SectorLba = sector;
                g_nPs1SectorCount = ahead;
            }
            count = PS1_SECTOR_SIZE - offset;
            if (count > size)
                count = size;
            memcpy(destination, (unsigned char *)g_adwPs1Sector +
                   (sector - g_nPs1SectorLba) * PS1_SECTOR_SIZE + offset,
                   count);
        }
        destination += count;
        stream->position += count;
        size -= count;
    }
    return total - size;
}

static int Ps1WriteStream(struct Ps1Stream *stream, const void *buffer,
                          int size)
{
    Ps1RamFile *ram;
    int end = stream->position + size;

    if (size < 0 || (stream->ram == 0 && !Ps1MoveStreamToRam(stream)))
        return -1;
    ram = stream->ram;
    if (end > ram->capacity) {
        int capacity = (end + 0x3ff) & ~0x3ff;
        unsigned char *data = realloc(ram->data, capacity);

        if (data == 0)
            return -1;
        ram->data = data;
        ram->capacity = capacity;
    }
    if (stream->position > ram->size)
        memset(ram->data + ram->size, 0, stream->position - ram->size);
    memcpy(ram->data + stream->position, buffer, size);
    stream->position = end;
    if (end > ram->size)
        ram->size = end;
    stream->size = ram->size;
    stream->written = 1;
    return size;
}

static void Ps1CloseStream(struct Ps1Stream *stream)
{
    stream->used = 0;
    if (stream->written && Ps1FileIsSaved(stream->path))
        Ps1SaveFiles();
}

static long Ps1SeekStream(struct Ps1Stream *stream, long offset, int origin)
{
    long position;

    if (stream->ram != 0)
        stream->size = stream->ram->size;
    switch (origin) {
    case SEEK_SET:
        position = offset;
        break;
    case SEEK_CUR:
        position = stream->position + offset;
        break;
    case SEEK_END:
        position = stream->size + offset;
        break;
    default:
        return -1;
    }
    if (position < 0)
        return -1;
    stream->position = position;
    return position;
}

unsigned char *Ps1LoadFile(const char *path, int *size)
{
    struct Ps1Stream *stream = Ps1OpenStream(path, 0, 0, 0);
    unsigned char *data;

    if (stream == 0)
        return 0;
    data = malloc(stream->size + 1);
    if (data != 0) {
        *size = Ps1ReadStream(stream, data, stream->size);
        data[*size] = '\0';
    }
    stream->used = 0;
    return data;
}

/* The descriptor calls. */
static struct Ps1Stream *Ps1DescriptorStream(int file)
{
    file -= PS1_FIRST_DESCRIPTOR;
    if (file < 0 || file >= PS1_STREAM_COUNT || !g_aPs1Streams[file].used)
        return 0;
    return &g_aPs1Streams[file];
}

/* COUNT bytes of an open file of the disc's passed over unread: where on
 * the disc they are, and how many there were; -1 for a file that is
 * not the disc's. */
int Ps1DescriptorSkip(int file, int count, unsigned int *discByte)
{
    struct Ps1Stream *stream = Ps1DescriptorStream(file);

    if (stream == 0 || stream->ram != 0)
        return -1;
    if (count > stream->size - stream->position)
        count = stream->size - stream->position;
    if (count < 0)
        count = 0;
    *discByte = (unsigned int)stream->lba * PS1_SECTOR_SIZE +
        (unsigned int)stream->position;
    stream->position += count;
    return count;
}

int SdlOpen(const char *path, int flags, ...)
{
    struct Ps1Stream *stream;

    stream = Ps1OpenStream(path, (flags & PS1_OPEN_ACCESS) != 0,
                           (flags & PS1_OPEN_CREATE) != 0,
                           (flags & PS1_OPEN_TRUNCATE) != 0);
    if (stream == 0)
        return -1;
    return (int)(stream - g_aPs1Streams) + PS1_FIRST_DESCRIPTOR;
}

int Ps1Close(int file)
{
    struct Ps1Stream *stream = Ps1DescriptorStream(file);

    if (stream == 0) {
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
        printf("WC1: close of %d\n", file);
#endif
        return -1;
    }
    Ps1CloseStream(stream);
    return 0;
}

int Ps1Read(int file, void *buffer, unsigned int size)
{
    struct Ps1Stream *stream = Ps1DescriptorStream(file);

    return stream != 0 ? Ps1ReadStream(stream, buffer, (int)size) : -1;
}

int Ps1Write(int file, const void *buffer, unsigned int size)
{
    struct Ps1Stream *stream = Ps1DescriptorStream(file);

    return stream != 0 ? Ps1WriteStream(stream, buffer, (int)size) : -1;
}

long Ps1Seek(int file, long offset, int origin)
{
    struct Ps1Stream *stream = Ps1DescriptorStream(file);

    return stream != 0 ? Ps1SeekStream(stream, offset, origin) : -1;
}

long SdlFileLength(int file)
{
    struct Ps1Stream *stream = Ps1DescriptorStream(file);

    if (stream == 0)
        return -1;
    return stream->ram != 0 ? stream->ram->size : stream->size;
}

int Ps1Unlink(const char *path)
{
    char normalized[PS1_PATH_SIZE];
    Ps1RamFile *ram;

    if (!Ps1NormalizePath(path, normalized))
        return -1;
    ram = Ps1FindRamFile(normalized);
    if (ram == 0)
        return -1;
    free(ram->data);
    ram->data = 0;
    ram->path[0] = '\0';
    return 0;
}

/* The C streams. */
FILE *fopen(const char *path, const char *mode)
{
    int write = strchr(mode, 'w') != 0 || strchr(mode, 'a') != 0 ||
        strchr(mode, '+') != 0;
    struct Ps1Stream *stream;

    stream = Ps1OpenStream(path, write, mode[0] != 'r', mode[0] == 'w');
    if (stream != 0 && mode[0] == 'a')
        stream->position = stream->size;
    return stream;
}

int fclose(FILE *stream)
{
    if (stream == 0 || stream == &g_stPs1Console)
        return EOF;
    Ps1CloseStream(stream);
    return 0;
}

size_t fread(void *buffer, size_t size, size_t count, FILE *stream)
{
    int bytes;

    if (size == 0 || count == 0 || stream == &g_stPs1Console)
        return 0;
    bytes = Ps1ReadStream(stream, buffer, (int)(size * count));
    return bytes > 0 ? (size_t)bytes / size : 0;
}

size_t fwrite(const void *buffer, size_t size, size_t count, FILE *stream)
{
    int bytes;

    if (size == 0 || count == 0)
        return 0;
    if (stream == &g_stPs1Console) {
        const char *text = buffer;
        size_t index;

        for (index = 0; index < size * count; index++)
            putchar(text[index]);
        return count;
    }
    bytes = Ps1WriteStream(stream, buffer, (int)(size * count));
    return bytes > 0 ? (size_t)bytes / size : 0;
}

int fseek(FILE *stream, long offset, int origin)
{
    if (stream == &g_stPs1Console)
        return -1;
    return Ps1SeekStream(stream, offset, origin) < 0 ? -1 : 0;
}

long ftell(FILE *stream)
{
    return stream == &g_stPs1Console ? -1 : stream->position;
}

int fflush(FILE *stream)
{
    (void)stream;
    return 0;
}

int feof(FILE *stream)
{
    return stream == &g_stPs1Console || stream->position >= stream->size;
}

/* The descriptor of a stream, for the calls above. */
int fileno(FILE *stream)
{
    if (stream == &g_stPs1Console)
        return 1;
    return (int)(stream - g_aPs1Streams) + PS1_FIRST_DESCRIPTOR;
}

/* The character last read, given back. */
int ungetc(int character, FILE *stream)
{
    if (character == EOF || stream == &g_stPs1Console ||
        stream->position == 0)
        return EOF;
    stream->position--;
    return character;
}

int fgetc(FILE *stream)
{
    unsigned char character;

    if (stream == &g_stPs1Console ||
        Ps1ReadStream(stream, &character, 1) != 1)
        return EOF;
    return character;
}

char *fgets(char *text, int size, FILE *stream)
{
    int character = EOF;
    int length = 0;

    while (length < size - 1 && (character = fgetc(stream)) != EOF) {
        text[length++] = character;
        if (character == '\n')
            break;
    }
    if (length == 0)
        return 0;
    text[length] = '\0';
    return text;
}

int fputc(int character, FILE *stream)
{
    unsigned char byte = character;

    return fwrite(&byte, 1, 1, stream) == 1 ? byte : EOF;
}

int fputs(const char *text, FILE *stream)
{
    size_t length = strlen(text);

    return fwrite(text, 1, length, stream) == length ? 0 : EOF;
}

int vfprintf(FILE *stream, const char *format, va_list arguments)
{
    char text[256];
    int length;

    length = vsnprintf(text, sizeof(text), format, arguments);
    if (length >= (int)sizeof(text))
        length = sizeof(text) - 1;
    if (length > 0)
        fwrite(text, 1, length, stream);
    return length;
}

int fprintf(FILE *stream, const char *format, ...)
{
    va_list arguments;
    int length;

    va_start(arguments, format);
    length = vfprintf(stream, format, arguments);
    va_end(arguments);
    return length;
}

/* The game scans only words: each %s takes the next one. */
int fscanf(FILE *stream, const char *format, ...)
{
    va_list arguments;
    int character;
    int words = 0;
    char *word;

    va_start(arguments, format);
    while ((format = strstr(format, "%s")) != 0) {
        format += 2;
        word = va_arg(arguments, char *);
        do {
            character = fgetc(stream);
        } while (character != EOF && isspace(character));
        if (character == EOF)
            break;
        do {
            *word++ = character;
            character = fgetc(stream);
        } while (character != EOF && !isspace(character));
        *word = '\0';
        words++;
    }
    va_end(arguments);
    return words != 0 ? words : EOF;
}

int remove(const char *path)
{
    return Ps1Unlink(path);
}

int rename(const char *from, const char *to)
{
    char source[PS1_PATH_SIZE];
    char destination[PS1_PATH_SIZE];
    Ps1RamFile *ram;

    if (!Ps1NormalizePath(from, source) ||
        !Ps1NormalizePath(to, destination))
        return -1;
    ram = Ps1FindRamFile(source);
    if (ram == 0)
        return -1;
    Ps1Unlink(to);
    strcpy(ram->path, destination);
    return 0;
}

/* The words of ARGS.TXT at the disc's root, when it has one, are the
 * game's command line: "Origin l m0 s1" starts in the first mission.
 * LoadWingCmdrCfgFile takes them after a program name and leaves the last
 * one out of its count, so a spare one follows them. */
int g_nPs1BotKind;
int g_bPs1BotAsked;
int g_nPs1Seed;
int g_bPs1Seeded;
/* (seed=N also makes the games' clock a steady one: so much a frame
 * drawn, whatever the frame took. A flight is then the same flight in
 * a build that draws faster or slower, and on any emulator.) */

int Ps1ReadArguments(char **arguments, char *program)
{
    char *text;
    char *cursor;
    int count = 1;
    int size;

    arguments[0] = program;
    text = (char *)Ps1LoadFile("\\ARGS.TXT", &size);
    if (text != 0) {
        cursor = text;
        while (count <= PS1_MAXIMUM_ARGUMENTS && cursor < text + size) {
            while (cursor < text + size && isspace((unsigned char)*cursor))
                cursor++;
            if (cursor >= text + size)
                break;
            arguments[count++] = cursor;
            while (cursor < text + size && !isspace((unsigned char)*cursor))
                cursor++;
            if (cursor < text + size)
                *cursor++ = '\0';
            else
                text[size - 1] = '\0';
            /* (bot=N: which test pilot flies, ps1/bot.c; not a word of
             * the game's) */
            /* (seed=N: the clock's answer, which the games seed their
             * random numbers with, so a test flight is the same flight
             * every time) */
            if (strncmp(arguments[count - 1], "seed=", 5) == 0) {
                g_nPs1Seed = atoi(arguments[count - 1] + 5);
                g_bPs1Seeded = 1;
                count--;
            } else if (strncmp(arguments[count - 1], "bot=", 4) == 0) {
                g_bPs1BotAsked = 1;
                g_nPs1BotKind = arguments[count - 1][4] - '0';
                count--;
            }
        }
    }
    arguments[count++] = "-";
    return count - 1;
}
