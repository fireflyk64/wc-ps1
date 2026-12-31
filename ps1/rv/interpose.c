/* What the port puts in the place of RetroVega's own, at the link. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rvhooks.h"

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

/* Whether the flight's frame now ending had a picture (RvFlightPicture). */
static int g_bRvFramePictured = 1;

/* The hook sites' calls go through thunks (thunks.c, the game's own
 * tool's), which say when each is entered and left: the multiplayer
 * layer's place in DOS, and the split screen's here. */
void host_thunk_enter(uint16_t function, const char *name, int16_t count,
                      const uint16_t *arguments)
{
    /* A flight's frame is drawn: shown. */
    if (function == RV_FN_rvFrameDone &&
        (g_bRvFramePictured || RvSplitSecondPass())) {
        RvPresent();
#ifdef PS1_BOT
        {
            static unsigned int frames, fields;

            if (++frames % 64 == 0) {
                printf("RV: %u ms a frame\n",
                       (Ps1Fields() - fields) * 1000 / 60 / 64);
                fields = Ps1Fields();
                RvSoundReport();
                {
                    extern unsigned int g_nRvUploaded, g_nRvUploads;

                    printf("RV: %u KB a frame to the screen in %u moves\n",
                           g_nRvUploaded / 64 >> 10, g_nRvUploads / 64);
                    g_nRvUploaded = g_nRvUploads = 0;
                }
            }
        }
#endif
    }
    if (function == RV_FN_missionEnded)
        rvNetRole = 0;
#ifdef PS1_BOT
    if (function == RV_FN_missionEnded) {
        RvProfileReport();
        RvGettersReport();
    }
    if (function == RV_FN_missionStarting) {
        RvProfileReport();
        RvGettersReport();
    }
#endif
    (void)name;
    (void)count;
    (void)arguments;
}

void host_thunk_leave(uint16_t function, const char *name, int16_t count,
                      const uint16_t *arguments, uint16_t result)
{
    /* The game's AI has thought for a ship: the second player's takes
     * its player's word. */
    if (function == RV_FN_aiFighterThink)
        RvSplitThought(arguments[0]);
    (void)name;
    (void)count;
    (void)arguments;
    (void)result;
}

/* The game asks for 32 MB of extended memory and takes all there is; here
 * it has what the console leaves. */
int xms_init(unsigned long minimum, unsigned long maximum);

int RvStartMemory(unsigned long minimum, unsigned long maximum)
{
    (void)minimum;
    return xms_init(256, maximum);
}

/* The game's blocks are handed out in order from the arena's start, a
 * level's all given back at once: where a new block is, the free part
 * began. Each is made whole pages long, so that no page is two blocks'
 * (arena.c), and what a block gives back is rounded the same way. */
#define RV_PAGE 2048UL
void RvProfileReport(void);
unsigned short __real_xms_alloc(unsigned long bytes, int level);
void __real_xms_shrink(unsigned short block, unsigned long bytes);
void __real_xms_free_level(int level);
void xms_where(unsigned short block, unsigned *handle, unsigned long *offset);
unsigned long xms_free_kb(void);

unsigned short __wrap_xms_alloc(unsigned long bytes, int level)
{
    unsigned short block =
        __real_xms_alloc((bytes + RV_PAGE - 1) & ~(RV_PAGE - 1), level);

    if (block != 0) {
        unsigned handle;
        unsigned long offset;

        xms_where(block, &handle, &offset);
        RvArenaDiscard((unsigned int)offset);
    }
#ifdef PS1_BOT
    printf("RV: block %u of %lu bytes at level %d from %x\n", block, bytes,
           level, (unsigned int)__builtin_return_address(0));
#endif
    return block;
}

/* A test build's count of what the game takes out of its blocks, by who
 * asks. */
int __real_xms_get(unsigned short block, unsigned long offset, void *to,
                   unsigned long count);
#ifdef PS1_BOT
#define RV_GETTERS 48
static struct {
    unsigned int from;
    unsigned int bytes;
    unsigned int calls;
} g_astRvGetters[RV_GETTERS];

void RvGettersReport(void)
{
    int index;

    for (index = 0; index < RV_GETTERS; index++) {
        if (g_astRvGetters[index].calls != 0)
            printf("RV: gets %x %u %u\n", g_astRvGetters[index].from,
                   g_astRvGetters[index].bytes, g_astRvGetters[index].calls);
        g_astRvGetters[index].from = 0;
        g_astRvGetters[index].bytes = 0;
        g_astRvGetters[index].calls = 0;
    }
}
#endif

/* Where the game last read from: how fast.c finds an asset's bytes. */
unsigned short g_wRvGetBlock;
unsigned long g_dwRvGetOffset;

int __wrap_xms_get(unsigned short block, unsigned long offset, void *to,
                   unsigned long count)
{
    g_wRvGetBlock = block;
    g_dwRvGetOffset = offset;
#ifdef PS1_BOT
    unsigned int from = (unsigned int)__builtin_return_address(0);
    int index;

    for (index = 0; index < RV_GETTERS - 1; index++) {
        if (g_astRvGetters[index].from == from ||
            g_astRvGetters[index].from == 0)
            break;
    }
    g_astRvGetters[index].from = from;
    g_astRvGetters[index].bytes += (unsigned int)count;
    g_astRvGetters[index].calls++;
#endif
    return __real_xms_get(block, offset, to, count);
}

void __wrap_xms_shrink(unsigned short block, unsigned long bytes)
{
    __real_xms_shrink(block, (bytes + RV_PAGE - 1) & ~(RV_PAGE - 1));
}

void __wrap_xms_free_level(int level)
{
    __real_xms_free_level(level);
    /* Free from here up, to a KB. */
    RvArenaDiscard(RV_ARENA_BYTES - (unsigned int)xms_free_kb() * 1024);
#ifdef PS1_BOT
    RvArenaReport();
#endif
}

/* Blocks the game fills by its own work, megabytes on a PC, that the
 * console has no room for; the game goes on without each, as it does on a
 * PC short of memory: the engines' flames drawn ahead of time. */
unsigned short RvRefuseBlock(unsigned long bytes, int level)
{
    (void)bytes;
    (void)level;
    return 0;
}

/* The cockpit's picture, drawn under every frame (fast.c). */
void RvCockpitImage(unsigned asset, int x, int y, int y0, int y1)
{
    RvFastImage(asset, x, y, y0, y1);
}

/* A ship type's views are megabytes that the game reads into its memory
 * when a mission starts, a buffer at a time: read, then moved to the
 * block. The paged memory would keep little of it, and the reading is
 * most of a mission's wait. So the read here reads nothing and says
 * where on the disc the bytes are, and the move that follows makes the
 * block's pages the disc's there (arena.c): a view is read when it is
 * first drawn. A move that cannot be put off has its bytes read then. */
unsigned _dos_read(int fd, void *buffer, unsigned count, unsigned *got);
int xms_put(unsigned short block, unsigned long offset, const void *source,
            unsigned long count);
void xms_where(unsigned short block, unsigned *handle,
               unsigned long *offset);
long lseek(int file, long offset, int whence);
static struct {
    const void *buffer;
    unsigned int count;
    unsigned int discByte;
    int file;
} g_stRvUnread;

unsigned RvShipRead(int fd, void *buffer, unsigned count, unsigned *got)
{
    unsigned int discByte;
    int skipped = Ps1DescriptorSkip(fd, (int)count, &discByte);

    if (skipped < 0)
        return _dos_read(fd, buffer, count, got);
    g_stRvUnread.buffer = buffer;
    g_stRvUnread.count = (unsigned int)skipped;
    g_stRvUnread.discByte = discByte;
    g_stRvUnread.file = fd;
    *got = (unsigned)skipped;
    return 0;
}

int RvShipPut(unsigned short block, unsigned long offset,
              const void *source, unsigned long count)
{
    if (g_stRvUnread.buffer != 0 && g_stRvUnread.buffer == source &&
        block != 0) {
        unsigned int unread = g_stRvUnread.count;
        unsigned int done;
        unsigned handle;
        unsigned long place;

        g_stRvUnread.buffer = 0;
        if (count > unread)
            count = unread;
        xms_where(block, &handle, &place);
        done = RvArenaBackBytes((unsigned int)(place + offset),
                                (unsigned int)count,
                                g_stRvUnread.discByte);
        if (done == count)
            return 1;
        /* The rest after all. */
        lseek(g_stRvUnread.file, -(long)(unread - done), 1);
        {
            unsigned got;

            if (_dos_read(g_stRvUnread.file, (char *)source + done,
                          unread - done, &got) != 0 || got != unread - done)
                return 0;
        }
        return xms_put(block, offset + done, (const char *)source + done,
                       count - done);
    }
    g_stRvUnread.buffer = 0;
    return xms_put(block, offset, source, count);
}

/* A mission's files that are not there. The game was made to run in a
 * browser too, where a page fetches a mission's ship sets and its
 * planet's ground as they are wanted: the game writes the names it wants
 * (RVWANT.TXT) and waits, three minutes at most, for each to appear or
 * for the page to say it has none (RVNONE.TXT). A disc has what it has:
 * the port is the page, and answers at once that what is not on the disc
 * will not come. */
FILE *rv_host_fopen(const char *name, const char *mode);

FILE *RvShipOpen(const char *name, const char *mode)
{
    if (strcmp(name, "RVNONE.TXT") == 0 && mode[0] == 'r') {
        static char want[256];
        static char none[256];
        FILE *file = rv_host_fopen("RVWANT.TXT", "r");
        char *word;
        char *end;
        int words = 0;

        if (file == 0)
            return 0;
        word = fgets(want, sizeof want, file);
        fclose(file);
        if (word == 0)
            return 0;
        /* "want GENERATION NAME NAME ...": "none GENERATION" and the
         * names that cannot be opened. */
        strcpy(none, "none");
        for (;; word = end, words++) {
            while (*word == ' ')
                word++;
            for (end = word; *end != '\0' && *end != ' ' && *end != '\r' &&
                 *end != '\n'; end++)
                ;
            if (end == word)
                break;
            if (*end != '\0')
                *end++ = '\0';
            if (words == 0)
                continue;
            if (words > 1) {
                FILE *there = rv_host_fopen(word, "rb");

                if (there != 0) {
                    fclose(there);
                    continue;
                }
            }
            if (strlen(none) + strlen(word) + 3 < sizeof none) {
                strcat(none, " ");
                strcat(none, word);
            }
        }
        strcat(none, "\n");
        file = rv_host_fopen("RVNONE.TXT", "w");
        if (file == 0)
            return 0;
        fputs(none, file);
        fclose(file);
    }
    return rv_host_fopen(name, mode);
}

/* The music engine reads its songs' MIDI files when the game starts,
 * and keeps what it makes of them. The disc has that ready (songs.c):
 * the engine finds no such file, and is given its table once it has
 * started. */
FILE *rv_host_fopen(const char *name, const char *mode);
int music_init(void);

FILE *RvSongOpen(const char *name, const char *mode)
{
    return RvSongFileWanted(name) ? rv_host_fopen(name, mode) : 0;
}

int RvMusicInit(void)
{
    int loaded = music_init();

    RvSongsReady();
    return loaded;
}

/* The game steps its world once a frame, thirty frames a second on the
 * PC it was made for. Here a frame's picture takes longer than a
 * thirtieth, so a step whose time is already past goes without one: the
 * world keeps its pace and the picture comes as often as it can. */
#define RV_STEP_LINES (RV_LINES_A_SECOND / 30)
#define RV_MOST_SKIPPED 5
void scene_draw(void);

void RvFlightPicture(void)
{
    static unsigned int due;
    static int skipped;
    unsigned int now = RvScanLines();

    /* The second player's picture goes with the first's. */
    if (RvSplitSecondPass()) {
        scene_draw();
        return;
    }
    /* The game holds its own frames to thirty a second, each from its
     * start, unless a flight is shared and paced from outside: as this
     * one is, from here. */
    rvNetRole = 1;
    if ((int)(now - due) > (int)(8 * RV_STEP_LINES))
        due = now - RV_STEP_LINES;      /* (a pause, a load: no catching up) */
    if ((int)(now - due) >= (int)RV_STEP_LINES && skipped < RV_MOST_SKIPPED) {
        skipped++;
        due += RV_STEP_LINES;
        g_bRvFramePictured = 0;
        return;
    }
    skipped = 0;
    /* Ahead of the step's time: wait for it. */
    while ((int)(RvScanLines() - due) < 0)
        RvPump();
    due += RV_STEP_LINES;
    g_bRvFramePictured = 1;
    scene_draw();
}

int RvFramePictured(void)
{
    return g_bRvFramePictured;
}

void logic_frame(void);
void explode_frame(void);
void fx_frame(void);

/* The flight's calls the second player's turn leaves out: the world's
 * step and what follows from it. */
void RvLogicFrame(void)
{
    if (RvSplitSecondPass()) {
        frameCounter--;         /* (the step's count, taken back) */
        return;
    }
    logic_frame();
}

void RvExplodeFrame(void)
{
    if (!RvSplitSecondPass())
        explode_frame();
}

void RvFxFrame(void)
{
    if (!RvSplitSecondPass())
        fx_frame();
}
