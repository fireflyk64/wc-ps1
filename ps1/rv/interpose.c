/* What the port puts in the place of RetroVega's own, at the link. */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rv.h"
#include "rvhooks.h"
#include "cockpit.h"

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

#ifdef PS1_BOT
static void RvTimesReport(void);
#endif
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
#ifdef PS1_BOT
        {
            extern unsigned int g_anRvTime[];
            unsigned int before = RvScanLines();

            RvPresent();
            g_anRvTime[18] += RvScanLines() - before;
        }
#else
        RvPresent();
#endif
#ifdef PS1_BOT
        {
            static unsigned int frames, fields;

            if (++frames % 64 == 0) {
                extern int g_bRvReported;

                g_bRvReported = 1;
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
                RvTimesReport();
                {
                    extern unsigned int g_nRvSparseBytes, g_nRvSparseLoads,
                        g_nRvSparseTiles, g_nRvSparseStray;

                    printf("RV: sparse: %u bytes a frame in %u loads, %u "
                           "cockpit tiles, %u stray\n",
                           g_nRvSparseBytes / 64, g_nRvSparseLoads / 64,
                           g_nRvSparseTiles / 64, g_nRvSparseStray);
                    g_nRvSparseBytes = g_nRvSparseLoads = 0;
                    g_nRvSparseTiles = 0;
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
    /* (No way out of the program on a console: the bunk's QUIT ended
     * it, and the screen after that was "The game ended" drawn as
     * gibberish, for good. The game's own switch for a machine that
     * cannot quit, /noquit.) */
    {
        extern int g_can_quit;

        g_can_quit = 0;
    }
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
    {
        unsigned handle;
        unsigned long offset = 0;

        if (block != 0)
            xms_where(block, &handle, &offset);
        printf("RV: block %u of %lu bytes at level %d from %x, memory %lu KB\n",
               block, bytes, level,
               (unsigned int)__builtin_return_address(0), offset >> 10);
    }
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

/* The game's read of a block. Its own goes through the extended memory
 * driver's move, as on DOS (xms.c, then hle.c's answer to the driver):
 * some hundreds of instructions before a byte moves, and the game finds
 * an asset by a dozen such reads of its directory. The block's place is
 * known here, and the bytes are taken from the paged memory as they
 * lie. */
int __wrap_xms_get(unsigned short block, unsigned long offset, void *to,
                   unsigned long count)
{
    unsigned handle;
    unsigned long place;
#ifdef PS1_BOT
    extern unsigned int g_anRvGets[3][3];
    extern int g_nRvPassNow;
int g_nRvProfilePasses = 1 << 0;
int RvStepSkipped(void);  /* (a test build's profile: the cockpit's passes) */
    unsigned int before = RvScanLines();
    int pass = g_nRvPassNow == 2 ? 1 : g_nRvPassNow == 1 ? 2 : 0;
#endif

    g_wRvGetBlock = block;
    g_dwRvGetOffset = offset;
#ifdef PS1_BOT
    {
        extern void *g_pRvGetCaller;

        g_pRvGetCaller = __builtin_return_address(0);
    }
#endif
    xms_where(block, &handle, &place);
    RvArenaRead((unsigned int)(place + offset), to, (unsigned int)count);
#ifdef PS1_BOT
    g_anRvGets[pass][0]++;
    g_anRvGets[pass][1] += (unsigned int)count;
    g_anRvGets[pass][2] += RvScanLines() - before;
    {
        unsigned int from = (unsigned int)__builtin_return_address(0);
        int index;

        for (index = 0; index < RV_GETTERS - 1; index++)
            if (g_astRvGetters[index].from == from ||
                g_astRvGetters[index].from == 0)
                break;
        g_astRvGetters[index].from = from;
        g_astRvGetters[index].bytes += (unsigned int)count;
        g_astRvGetters[index].calls++;
    }
#endif
    return 1;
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
#ifdef PS1_BOT
extern unsigned int g_anRvTime[];
#define RV_TIMED(what, code) do { unsigned int t_ = RvScanLines(); code; \
    g_anRvTime[what] += RvScanLines() - t_; } while (0)
#else
#define RV_TIMED(what, code) do { code; } while (0)
#endif

/* While one or two of the cockpit's instruments are drawn alone
 * (RvRefreshRects): where they are. Of the picture under them only their
 * columns are fetched, and of the cockpit's other things only those
 * that reach into them are drawn. */
extern int g_nRvPassNow;
#define RV_PASS_RECTS 4
#define RV_RECTS 4
static struct {
    int count;
    RvRect rect[RV_RECTS];
    int slot[RV_RECTS];     /* whose sum says it has not changed; -1 none */
    int mfds;               /* the screens' pictures are drawn */
    int queued;             /* they are the queue's (RvDirty) */
} g_stRvRects;

/* Where an asset's picture goes, kept: the game looks it up in its
 * directory each time. */
#define RV_BOXES 64
static struct {
    unsigned short asset;
    short x, y, w, h;
} g_astRvBox[RV_BOXES];

static void RvAssetBox(unsigned asset, int *x, int *y, int *w, int *h)
{
    unsigned int at = asset % RV_BOXES;

    if (g_astRvBox[at].asset != asset + 1) {
        const RvAsset __far *as = dat_asset(asset);

        g_astRvBox[at].asset = (unsigned short)(asset + 1);
        g_astRvBox[at].x = as->x;
        g_astRvBox[at].y = as->y;
        g_astRvBox[at].w = (short)as->w;
        g_astRvBox[at].h = (short)as->h;
    }
    *x = g_astRvBox[at].x;
    *y = g_astRvBox[at].y;
    *w = g_astRvBox[at].w;
    *h = g_astRvBox[at].h;
}

static int RvInRects(int x, int y, int w, int h)
{
    int index;

    for (index = 0; index < g_stRvRects.count; index++) {
        const RvRect *rect = &g_stRvRects.rect[index];

        if (x < rect->x + rect->w && x + w > rect->x &&
            y < rect->y + rect->h && y + h > rect->y)
            return 1;
    }
    return 0;
}

void RvCockpitImage(unsigned asset, int x, int y, int y0, int y1)
{
    if (g_nRvPassNow == RV_PASS_RECTS) {
        int index;

        for (index = 0; index < g_stRvRects.count; index++) {
            const RvRect *rect = &g_stRvRects.rect[index];

            RvFastImagePart(asset, rect->x & ~3,
                            (rect->x + rect->w + 3) & ~3,
                            y0 > rect->y ? y0 : rect->y,
                            y1 < rect->y + rect->h ? y1 : rect->y + rect->h);
        }
        return;
    }
    RV_TIMED(9, RvFastImage(asset, x, y, y0, y1));
}

void RvCockpitSprite(unsigned asset, int x, int y, int y0, int y1)
{
    if (g_nRvPassNow != 0) {
        int ax, ay, aw, ah;

        /* (none of it in these rows, or in the instruments drawn) */
        RvAssetBox(asset, &ax, &ay, &aw, &ah);
        if (ay + y >= y1 || ay + y + ah <= y0)
            return;
        if (g_nRvPassNow == RV_PASS_RECTS &&
            !RvInRects(ax + x, ay + y, aw, ah))
            return;
    }
    RV_TIMED(10, gfx_sprite(asset, x, y, y0, y1));
}

void panel_draw(const CockpitState *st, int y0, int y1);

void RvPanelDraw(const CockpitState *st, int y0, int y1)
{
    /* (the radar and the screens are not the panel's) */
    if (g_nRvPassNow == RV_PASS_RECTS && !g_stRvRects.queued)
        return;
    RV_TIMED(11, panel_draw(st, y0, y1));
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

/* A flight's picture in two layers (sparse.c). The game draws a band of
 * rows at a time: the cockpit's picture, the world through it, the
 * cockpit's own things over that. Here it is asked for the two apart:
 * the world alone over an empty band, every frame, and the cockpit alone
 * for the rows the game says have changed, a few a frame. */
#define RV_PASS_NONE 0
#define RV_PASS_WORLD 1
#define RV_PASS_COCKPIT 2
#define RV_PASS_MARKS 3
/* The cockpit's rows drawn a frame, at most; all of them at once when
 * most are asked for (a view begins). */
#define RV_COCKPIT_ROWS 32
#define RV_COCKPIT_ALL 300
#define g_nRvPass g_nRvPassNow
int g_nRvPassNow;
int g_nRvProfilePasses = 1 << 0;
int RvStepSkipped(void);  /* (a test build's profile: the cockpit's passes) */
static int g_bRvRunMissed;

static void *g_pRvSoftOuter;
static int g_bRvCockpitWaits;
/* A flight's drawing does not wait for the disc (arena.c's RvArenaSoft).
 * CODE is a drawing call of the game's; if it reads a page that is not
 * in memory it is left there, MISSED is done in its place, and the page
 * comes in while the game runs on. Only in a flight's two-layer
 * picture. */
#define RV_SOFT(code, missed) do { \
    if (g_nRvPass == RV_PASS_NONE) { \
        code; \
    } else { \
        jmp_buf jump_; \
        void *outer_; \
        if (setjmp(jump_) == 0) { \
            outer_ = RvArenaSoft(&jump_); \
            g_pRvSoftOuter = outer_; \
            code; \
            (void)RvArenaSoft(outer_); \
        } else { \
            (void)RvArenaSoft(g_pRvSoftOuter); \
            missed; \
        } \
    } \
} while (0)
/* The same for the world's step in a flight: a call of the game's that
 * can be made again later (a comm's start, the music's next bars) is
 * left when it would wait for the disc. */
#define RV_SOFT_STEP(code, missed) do { \
    if (!RvSparseOn()) { \
        code; \
    } else { \
        jmp_buf jump_; \
        void *outer_; \
        if (setjmp(jump_) == 0) { \
            outer_ = RvArenaSoft(&jump_); \
            g_pRvSoftOuter = outer_; \
            code; \
            (void)RvArenaSoft(outer_); \
        } else { \
            (void)RvArenaSoft(g_pRvSoftOuter); \
            missed; \
        } \
    } \
} while (0)
unsigned int g_anRvGets[3][3];
void scene_draw(void);
/* A test build's times, in scan lines: the passes whole, and the bands'
 * part of each. */
#ifdef PS1_BOT
enum { RV_T_MARKS, RV_T_COCKPIT, RV_T_COCKPIT_BAND, RV_T_WORLD,
       RV_T_WORLD_BAND, RV_T_PICTURE, RV_T_WAIT, RV_T_STARS, RV_T_BEGIN,
       RV_T_BASE, RV_T_SPRITES, RV_T_PANEL, RV_T_MFD, RV_T_FRAME,
       RV_T_LOGIC, RV_T_PICTURE2, RV_T_DISC, RV_T_DISC_READS, RV_T_PRESENT,
       RV_T_SKIPS, RV_T_RADAR, RV_T_SCREENS, RV_T_BOXES, RV_T_ROWS,
       RV_T_NBOXES, RV_T_COUNT };
unsigned int g_anRvTime[RV_T_COUNT];
static void (*g_pfnRvMfd)(int which, const RvRect __far *r, int y0, int y1);

static void RvMfdTimed(int which, const RvRect __far *r, int y0, int y1)
{
    unsigned int before = RvScanLines();

    g_pfnRvMfd(which, r, y0, y1);
    g_anRvTime[RV_T_MFD] += RvScanLines() - before;
}
static unsigned int g_nRvSteps;
#define RV_TIME(what, code) do { unsigned int t_ = RvScanLines(); code; \
    g_anRvTime[what] += RvScanLines() - t_; } while (0)
#else
#define RV_TIME(what, code) do { code; } while (0)
enum { RV_T_RADAR, RV_T_SCREENS, RV_T_BOXES };   /* (names only) */
#endif

/* The instruments the game marks every frame whether they have changed
 * or not: the radar and the two screens. Each is drawn alone, as often
 * as the frames can afford: the radar when a contact has moved a pixel,
 * the screens every third picture. */
extern int g_nRvView;
static const CockpitState *g_pstRvState;
static unsigned char g_abRvRadarDue[2], g_abRvScreensDue[2];
static uint32_t g_adwRvRadarSign[2];
static unsigned int g_anRvPictures[2];
#define RV_SLOT_RADAR 0
#define RV_SLOT_SCREEN 1
#define RV_SLOT_SECOND_PART 4

void cockpit_dirty(const CockpitState *state);

void RvCockpitDirty(const CockpitState *state)
{
    RvLap(8);
    g_pstRvState = state;
    if (RvStepSkipped()) {
        RvLap(9);
        return;
    }
    cockpit_dirty(state);
    RvLap(9);
}

static uint32_t RvRadarSign(const RvCockpit *cockpit,
                            const CockpitState *state)
{
    uint32_t sign = state->radar_level ? (uint32_t)frameCounter + 1 : 0;
    int reach = cockpit->radar_r - 2;
    int index;

    sign = sign * 31 + (uint32_t)state->ncontacts;
    for (index = 0; index < state->ncontacts && index < CP_CONTACTS;
         index++) {
        int x = state->contact[index].x * reach / 256;
        int y = state->contact[index].y * reach / 256;

        sign = ((sign << 5) | (sign >> 27)) ^
            ((uint32_t)(x & 1023) | (uint32_t)(y & 1023) << 10 |
             (uint32_t)state->contact[index].colour << 20 |
             (uint32_t)state->contact[index].target << 28);
    }
    return sign;
}

/* The game marks rows; what changed in them is one instrument, a few
 * dozen pixels across. Which, by the rows: every thing of the cockpit
 * that the game marks is listed here with its rows as the game marks
 * them and its columns, from the cockpit's record and its panel's. A
 * mark that is one of these is drawn as that box alone (RvRefreshRects);
 * any other, as its rows. */
#include "rvasset.h"
#define RV_MARKS 112
static struct {
    short y0, y1, x0, x1;
    short slack;        /* rows a mark may be short of or past these */
} g_astRvMark[RV_MARKS];
static int g_nRvMarks;
static const RvCockpit *g_pstRvMarkCockpit;
static int g_nRvMarkShip = -1;
#define RV_QUEUE 12
static RvRect g_astRvQueue[2][RV_QUEUE];
static int g_anRvQueued[2];

static void RvAddMark(int y0, int y1, int x0, int x1, int slack)
{
    if (g_nRvMarks < RV_MARKS && y0 < y1 && x0 < x1) {
        g_astRvMark[g_nRvMarks].y0 = (short)y0;
        g_astRvMark[g_nRvMarks].y1 = (short)y1;
        g_astRvMark[g_nRvMarks].x0 = (short)x0;
        g_astRvMark[g_nRvMarks].x1 = (short)x1;
        g_astRvMark[g_nRvMarks].slack = (short)slack;
        g_nRvMarks++;
    }
}

static void RvAddRectMark(const RvRect *rect)
{
    if (rect->w != 0)
        RvAddMark(rect->y, rect->y + rect->h, rect->x, rect->x + rect->w, 0);
}

static void RvAddSpriteMark(unsigned asset, int slackX, int slackY)
{
    int x, y, w, h;

    if (asset == 0xffff)
        return;
    RvAssetBox(asset, &x, &y, &w, &h);
    RvAddMark(y, y + h, x - slackX, x + w + slackX, slackY);
}

static void RvBuildMarks(const RvCockpit *cockpit)
{
    static RvPanelControl controls[RV_PANEL];
    int index, count;
    int leanX = cockpit->throttle_dx < 0 ? -cockpit->throttle_dx :
        cockpit->throttle_dx;
    int leanY = cockpit->throttle_dy < 0 ? -cockpit->throttle_dy :
        cockpit->throttle_dy;

    g_nRvMarks = 0;
    g_pstRvMarkCockpit = cockpit;
    g_nRvMarkShip = cockpit->ship_type;
    memset(g_astRvBox, 0, sizeof g_astRvBox);
    RvAddRectMark(&cockpit->survival);
    RvAddRectMark(&cockpit->speed);
    RvAddRectMark(&cockpit->fuel);
    if (cockpit->stick != 0xffff)
        for (index = 0; index < 9; index++)
            RvAddSpriteMark(cockpit->stick + index, 0, 0);
    else
        RvAddSpriteMark(cockpit->joystick.sprite, 8, 6);
    RvAddSpriteMark(cockpit->throttle.sprite, leanX + 2, leanY + 2);
    for (index = 0; index < RV_CP_LAYERS; index++)
        if (cockpit->layer[index].sprite != 0xffff &&
            cockpit->layer[index].attach != RV_ATTACH_GLASS)
            RvAddSpriteMark(cockpit->layer[index].sprite,
                            cockpit->layer[index].attach ? leanX + 8 : 0, 0);
    if (cockpit->panel != 0xffff && cockpit->npanel != 0) {
        const RvAsset __far *asset = dat_asset(cockpit->panel);
        unsigned long at = asset->at;

        count = cockpit->npanel < RV_PANEL ? cockpit->npanel : RV_PANEL;
        dat_read(at, controls, (unsigned long)count * sizeof controls[0]);
        for (index = 0; index < count; index++) {
            const RvPanelControl *control = &controls[index];

            if (control->kind == RV_PK_NEEDLE)
                RvAddMark(control->y / 2 - control->w - 2,
                          control->y / 2 + control->w + 3,
                          control->x / 2 - control->w - 2,
                          control->x / 2 + control->w + 3, 0);
            else
                RvAddMark(control->y - 2, control->y + control->h + 2,
                          control->x - 2, control->x + control->w + 2, 0);
        }
    }
#ifdef PS1_BOT
    printf("RV: the cockpit's %d things that change\n", g_nRvMarks);
#endif
}

/* The box of the thing the rows Y0 to Y1 are marked for: 0 none. */
static int RvMarkBox(int y0, int y1, RvRect *box)
{
    int index, x0 = SCR_W, x1 = 0;

    for (index = 0; index < g_nRvMarks; index++) {
        int slack = g_astRvMark[index].slack;

        if (slack == 0 ? (y0 == g_astRvMark[index].y0 &&
                          y1 == g_astRvMark[index].y1) :
            (y0 >= g_astRvMark[index].y0 - slack &&
             y1 <= g_astRvMark[index].y1 + slack &&
             y1 - y0 >= g_astRvMark[index].y1 - g_astRvMark[index].y0)) {
            if (g_astRvMark[index].x0 < x0)
                x0 = g_astRvMark[index].x0;
            if (g_astRvMark[index].x1 > x1)
                x1 = g_astRvMark[index].x1;
        }
    }
    if (x0 >= x1)
        return 0;
    if (x0 < 0)
        x0 = 0;
    if (x1 > SCR_W)
        x1 = SCR_W;
    if (y0 < 0)
        y0 = 0;
    if (y1 > SCR_H)
        y1 = SCR_H;
    box->x = (short)x0;
    box->y = (short)y0;
    box->w = (short)(x1 - x0);
    box->h = (short)(y1 - y0);
    return y0 < y1;
}

/* A box to draw, in its turn: 0 when the queue is full. */
static int RvQueueBox(const RvRect *box)
{
    RvRect *queue = g_astRvQueue[g_nRvView];
    int index;

    /* (two players: what is outside the view's middle is not shown) */
    if (RvSparseSide() && (box->x + box->w <= 160 || box->x >= 480))
        return 1;
    for (index = 0; index < g_anRvQueued[g_nRvView]; index++)
        if (queue[index].y == box->y && queue[index].h == box->h) {
            /* (the same rows: one box of both) */
            int x0 = queue[index].x < box->x ? queue[index].x : box->x;
            int x1 = queue[index].x + queue[index].w > box->x + box->w ?
                queue[index].x + queue[index].w : box->x + box->w;

            queue[index].x = (short)x0;
            queue[index].w = (short)(x1 - x0);
            return 1;
        }
    if (g_anRvQueued[g_nRvView] >= RV_QUEUE)
        return 0;
    queue[g_anRvQueued[g_nRvView]++] = *box;
    return 1;
}

/* The game's marks of rows changed, from the cockpit's units: the
 * opening's are the world's, drawn every frame as it is. */
void RvDirty(int y0, int y1)
{
    const RvCockpit *cockpit;

    if (!RvSparseOn()) {
        vid_dirty(y0, y1);
        return;
    }
    cockpit = cockpit_record();
    if (cockpit != 0) {
        int index, screens = 0;

        if (y0 == cockpit->open_y0 && y1 == cockpit->open_y1)
            return;
        if (g_pstRvState != 0 && y0 == cockpit->radar_y - cockpit->radar_r &&
            y1 == cockpit->radar_y + cockpit->radar_r + 1) {
            uint32_t sign = RvRadarSign(cockpit, g_pstRvState);

            if (sign != g_adwRvRadarSign[g_nRvView]) {
                g_adwRvRadarSign[g_nRvView] = sign;
                g_abRvRadarDue[g_nRvView] = 1;
            }
            return;
        }
        for (index = 0; index < 2; index++)
            if (cockpit->mfd[index].w != 0 && y0 == cockpit->mfd[index].y &&
                y1 == cockpit->mfd[index].y + cockpit->mfd[index].h)
                screens |= 1 << index;
        if (screens != 0) {
            g_abRvScreensDue[g_nRvView] |= (unsigned char)screens;
            return;
        }
        if (!cockpit_is_external()) {
            RvRect box;

            if (cockpit != g_pstRvMarkCockpit ||
                cockpit->ship_type != g_nRvMarkShip)
                RvBuildMarks(cockpit);
            if (RvMarkBox(y0, y1, &box) && RvQueueBox(&box))
                return;
        }
    }
#ifdef PS1_BOT
    {
        /* (who marks what: a test build's tally of the biggest) */
        extern unsigned int g_anRvMarks[8][3];
        unsigned int from = (unsigned int)__builtin_return_address(0);
        int index;

        for (index = 0; index < 7; index++)
            if (g_anRvMarks[index][0] == from || g_anRvMarks[index][0] == 0)
                break;
        g_anRvMarks[index][0] = from;
        g_anRvMarks[index][1] += (unsigned int)(y1 - y0);
        g_anRvMarks[index][2]++;
    }
#endif
    RvSparseDirty(y0, y1);
}

#ifdef PS1_BOT
unsigned int g_anRvMarks[8][3];
#endif

/* The cockpit's sparks and smoke move every frame, anywhere on the
 * screen. They are the world's here: drawn with it and seen through the
 * opening, where a spark's rows are looked through whole; the cockpit's
 * own picture is not drawn again for them. */
void RvFxDirty(int y0, int y1)
{
    if (!RvSparseOn()) {
        vid_dirty(y0, y1);
        return;
    }
    RvSparseWide(y0, y1);
}

void fx_cockpit_draw(int y0, int y1);

void RvFxCockpitDraw(int y0, int y1)
{
    if (g_nRvPass == RV_PASS_NONE || g_nRvPass == RV_PASS_WORLD)
        fx_cockpit_draw(y0, y1);
}

void RvCockpitDraw(int y0, int y1, const CockpitState *state,
                   void (*world)(int y0, int y1))
{
    if (g_nRvPass == RV_PASS_MARKS)
        return;
    if (g_nRvPass == RV_PASS_WORLD) {
        if (world != 0)
            world(y0, y1);
        return;
    }
    if (g_nRvPass == RV_PASS_RECTS) {
        CockpitState part = *state;

        if (!g_stRvRects.mfds) {
            part.mfd_draw = 0;
            part.mfd_text[0][0] = part.mfd_text[1][0] = 0;
        }
        RV_SOFT(cockpit_draw(y0, y1, &part, 0), g_bRvRunMissed = 1);
        return;
    }
    if (g_nRvPass == RV_PASS_COCKPIT) {
        /* (no cockpit, or a view from outside: nothing over the world) */
        if (cockpit_record() != 0 && !cockpit_is_external()) {
#ifdef PS1_BOT
            CockpitState timed = *state;

            g_pfnRvMfd = state->mfd_draw;
            if (timed.mfd_draw != 0)
                timed.mfd_draw = RvMfdTimed;
            if (g_bRvCockpitWaits)
                cockpit_draw(y0, y1, &timed, 0);
            else
                RV_SOFT(cockpit_draw(y0, y1, &timed, 0), g_bRvRunMissed = 1);
#else
            if (g_bRvCockpitWaits)
                cockpit_draw(y0, y1, state, 0);
            else
                RV_SOFT(cockpit_draw(y0, y1, state, 0), g_bRvRunMissed = 1);
#endif
        }
        return;
    }
    cockpit_draw(y0, y1, state, world);
}

/* The band drawn goes to the screen. */
static void RvRoomBandEnd(void);

void RvFlip(void)
{
    int y0, y1;

    RvRoomBandEnd();

    if (g_bRvRunMissed && vid_run(&y0, &y1)) {
        /* The cockpit's rows could not all be drawn: another frame. */
        g_bRvRunMissed = 0;
        if (g_nRvPass == RV_PASS_COCKPIT)
            RvSparseDirty(y0, y1);
        else if (g_nRvPass == RV_PASS_RECTS && !g_stRvRects.queued) {
            int index;

            for (index = 0; index < g_stRvRects.count; index++)
                if (g_stRvRects.slot[index] == RV_SLOT_RADAR)
                    g_abRvRadarDue[g_nRvView] = 1;
                else
                    g_abRvScreensDue[g_nRvView] |= (unsigned char)
                        (1 << (g_stRvRects.slot[index] - RV_SLOT_SCREEN));
        }
        /* (the cockpit's picture is fetched rows at a time: all of it) */
        memset(vid_band_buffer(), 0, (unsigned int)(y1 - y0) * SCR_W);
        RvSparseClearTouched(y0, y1, vid_band_buffer());
        vid_flip();
        return;
    }
    if (g_nRvPass != RV_PASS_NONE && vid_run(&y0, &y1)) {
        if (g_nRvPass == RV_PASS_MARKS) {
            RvSparseDirty(y0, y1);
            memset(vid_band_buffer(), 0, (unsigned int)(y1 - y0) * SCR_W);
        } else if (g_nRvPass == RV_PASS_RECTS) {
            int index;

            for (index = 0; index < g_stRvRects.count; index++) {
                const RvRect *rect = &g_stRvRects.rect[index];
                int top = rect->y > y0 ? rect->y : y0;
                int end = rect->y + rect->h < y1 ? rect->y + rect->h : y1;

                if (top < end && RvSparseSide() &&
                    g_stRvRects.slot[index] >= RV_SLOT_SCREEN &&
                    g_stRvRects.slot[index] < RV_SLOT_SCREEN + 2)
                    RvSparseOverlayRect(
                        g_stRvRects.slot[index] - RV_SLOT_SCREEN, rect->x,
                        top, rect->w, end - top, y0, vid_band_buffer(),
                        rect->y, rect->h);
                else if (top < end)
                    RV_TIME(RV_T_COCKPIT_BAND, RvSparseCockpitRect(
                        g_stRvRects.slot[index] < 0 ? -1 :
                        g_stRvRects.slot[index] +
                        (top != rect->y ? RV_SLOT_SECOND_PART : 0), rect->x,
                        top, rect->w, end - top, y0, vid_band_buffer()));
            }
            if (g_stRvRects.queued) {
                /* Drawn: out of the queue. */
                int view = g_nRvView;
                int kept = 0;

                for (index = 0; index < g_anRvQueued[view]; index++)
                    if (g_astRvQueue[view][index].w != 0)
                        g_astRvQueue[view][kept++] =
                            g_astRvQueue[view][index];
                g_anRvQueued[view] = kept;
                g_stRvRects.queued = 0;
            }
            RvSparseClearTouched(y0, y1, vid_band_buffer());
        } else if (g_nRvPass == RV_PASS_WORLD)
            RV_TIME(RV_T_WORLD_BAND,
                    RvSparseWorldBand(y0, y1, vid_band_buffer()));
        else
            RV_TIME(RV_T_COCKPIT_BAND,
                    RvSparseCockpitBand(y0, y1, vid_band_buffer()));
    }
    /* (the game's own: the rows are no longer marked; its move to the
     * screen is passed by, video.c) */
    vid_flip();
}


/* A ship. Its view changes as it turns, and the new one may not be in
 * memory: until it is, the ship is drawn as it last was (the view it
 * had, where it is now; failing that, where it was). */
#include "lightfield.h"
#include "ships.h"
#define RV_SHIPS_KEPT 12
static struct {
    int set;
    unsigned int frame;
    LfVec rel;
    LfBasis ship;
} g_astRvShipKept[RV_SHIPS_KEPT];
static unsigned int g_nRvShipFrame;

static int RvShipKept(int set, const LfVec *rel)
{
    int index, best = -1;
    long nearest = 0x7fffffffL;

    for (index = 0; index < RV_SHIPS_KEPT; index++) {
        long far;

        if (g_astRvShipKept[index].frame == 0 ||
            g_astRvShipKept[index].set != set ||
            g_nRvShipFrame - g_astRvShipKept[index].frame > 30)
            continue;
        far = labs(g_astRvShipKept[index].rel.x - rel->x) +
            labs(g_astRvShipKept[index].rel.y - rel->y) +
            labs(g_astRvShipKept[index].rel.z - rel->z);
        if (far < nearest) {
            nearest = far;
            best = index;
        }
    }
    return best;
}

/* The ships of the flight, in memory before it begins.
 *
 * A ship is drawn turned and scaled as it is drawn, from a picture of
 * the view it shows: the game keeps each of a ship's 37 views at
 * thirteen sizes, each 84% of the one before, and takes the smallest
 * that is still big enough (ships.c's block mode). A fighter's thirteen
 * are 180 KB, a mission's four kinds of ship 1.2 MB, in a console with
 * some 430 KB for all the game's blocks: they were paged from the disc
 * as ships came nearer and turned, and a ship whose picture the drive
 * had yet to bring was drawn as it had last been, or not at all, in
 * the middle of a fight.
 *
 * Turning and scaling at the draw makes most of those sizes needless:
 * a picture somewhat bigger than wanted is scaled down as well as one
 * just big enough. So the sets are cut here to four sizes of the
 * thirteen (RV_LADDER: 71%, 42%, 25% and 14% of the biggest; a fighter
 * 46 KB), before their pictures are brought in; the game then finds
 * only those. And each fighter's are read in and held until the flight
 * ends (arena.c RvArenaHold, a third of the memory at most), so that
 * no ship's picture is fetched in a fight. A capital ship's are four
 * times a fighter's and are left to the disc: what shows of one
 * changes slowly.
 *
 * (Smaller still, for a console build that must fit more kinds of ship:
 * a ladder that starts lower, as Wing Commander's own sprites do.) */
#ifndef RV_LADDER
#define RV_LADDER { 2, 5, 8, 11 }
#endif
unsigned long ships_load_blocks(unsigned long budget);
int RvArenaHold(unsigned int offset, unsigned int length);

static void RvShipLadder(ShipSet *set)
{
    static const unsigned char keep[] = RV_LADDER;
    unsigned short scale[16];
    int block;
    unsigned int step;

    /* (once: a set cut already has as many sizes as the ladder) */
    if (!set->rvs || set->nsizes <= sizeof keep)
        return;
    memset(scale, 0, sizeof scale);
    for (block = 0; block < set->nblocks; block++) {
        SetBlock *entry = &set->block[block];

        for (step = 0; step < sizeof keep; step++)
            if (entry->size == keep[step] && entry->roll == 0)
                break;
        if (step < sizeof keep) {
            scale[step] = set->scale[entry->size];
            entry->size = (unsigned char)step;
        } else
            entry->size = 255;      /* (no such size: never asked for) */
    }
    for (step = 0; step < sizeof keep; step++)
        if (scale[step] == 0)
            return;                 /* (not the file this was written for) */
    memcpy(set->scale, scale, sizeof scale);
    set->nsizes = sizeof keep;
}

unsigned long RvShipsLoadBlocks(unsigned long budget)
{
    unsigned long taken;
    unsigned type;

    for (type = 0; type < 0x40; type++) {
        int index = ships_find(type);

        if (index >= 0)
            RvShipLadder((ShipSet *)ships_set(index));
    }
    taken = ships_load_blocks(budget);
    /* Held: first every fighter's table of where its views are (a few
     * KB, read at every draw), then their pictures a size at a time,
     * the smallest first, so that if room runs out it is the biggest
     * size of each that is left to the disc and not one kind of ship
     * altogether. */
    {
        int step;

        for (step = -1; step < 16; step++) {
            for (type = 0; type < 0x40; type++) {
                int index = ships_find(type);
                const ShipSet *set = index >= 0 ? ships_set(index) : 0;
                unsigned handle;
                unsigned long place;
                int block;
                int held = 1;

                if (set == 0 || !set->rvs || set->nblocks == 0 ||
                    set->blk == 0)
                    continue;
                /* (a capital ship's table too; its pictures not) */
                if (step >= 0 && set->factor == 4)
                    continue;
                if (step < 0) {
                    unsigned long table = 0;

                    for (block = 0; block < set->nblocks; block++)
                        table += 12 + 12UL * set->block[block].nv;
                    xms_where(set->blk, &handle, &place);
                    held = RvArenaHold((unsigned int)place,
                                       (unsigned int)table);
                } else {
                    int size = set->nsizes - 1 - step;

                    if (size < 0)
                        continue;
                    for (block = 0; block < set->nblocks; block++) {
                        const SetBlock *entry = &set->block[block];

                        if (entry->size != size || entry->blk == 0)
                            continue;
                        xms_where(entry->blk, &handle, &place);
                        held = RvArenaHold(
                            (unsigned int)(place + entry->xoff),
                            (unsigned int)entry->length) && held;
                    }
                }
#ifdef PS1_BOT
                if (!held)
                    printf("RV: ship type %02x: no room to hold its %s\n",
                           (unsigned)set->type,
                           step < 0 ? "table" : step == 0 ? "smallest size"
                           : "bigger sizes");
#endif
            }
        }
    }
    return taken;
}

int RvShipDraw(int set, int how, int detail, const LfVec *rel,
               const LfBasis *cam, const LfBasis *ship, int scale, int y0,
               int y1, int xa, int xb, const short *ext, int ext_y0,
               int ext_rows)
{
    volatile int path = 0;
    volatile int kept = -1;
    volatile int tries = 0;

    RV_SOFT(path = ships_draw_as(set, how, detail, rel, cam, ship, scale, y0,
                                 y1, xa, xb, ext, ext_y0, ext_rows),
            tries = 1);
    if (g_nRvPass == RV_PASS_NONE)
        return path;
    kept = RvShipKept(set, rel);
    if (tries == 0) {
        /* Drawn: how it was, for the next time it cannot be. */
        int index, oldest = 0;

        if (kept < 0) {
            for (index = 1; index < RV_SHIPS_KEPT; index++)
                if (g_astRvShipKept[index].frame <
                    g_astRvShipKept[oldest].frame)
                    oldest = index;
            kept = oldest;
        }
        g_astRvShipKept[kept].set = set;
        g_astRvShipKept[kept].frame = g_nRvShipFrame;
        g_astRvShipKept[kept].rel = *rel;
        g_astRvShipKept[kept].ship = *ship;
        return path;
    }
    if (kept < 0)
        return 0;
    RV_SOFT(path = ships_draw_as(set, how, detail, rel, cam,
                                 &g_astRvShipKept[kept].ship, scale, y0, y1,
                                 xa, xb, ext, ext_y0, ext_rows),
            tries = 2);
    if (tries == 2)
        RV_SOFT(path = ships_draw_as(set, how, detail,
                                     &g_astRvShipKept[kept].rel, cam,
                                     &g_astRvShipKept[kept].ship, scale, y0,
                                     y1, xa, xb, ext, ext_y0, ext_rows),
                path = 0);
    return path;
}

/* The explosions, the rocks, the shots, the missiles: one that cannot
 * be drawn yet is left out of this frame. */
#include "explode.h"
#include "rocks.h"
#include "shots.h"
#include "missiles.h"

void RvExplodeDrawTo(int32_t depth, int16_t y0, int16_t y1,
                     const int16_t *ext, int16_t ext_y0, int16_t ext_rows)
{
    RV_SOFT(explode_draw_to(depth, y0, y1, ext, ext_y0, ext_rows), (void)0);
}

void RvExplodeDrawRest(int16_t y0, int16_t y1, const int16_t *ext,
                       int16_t ext_y0, int16_t ext_rows)
{
    RV_SOFT(explode_draw_rest(y0, y1, ext, ext_y0, ext_rows), (void)0);
}

void RvRocksDrawSmall(int y0, int y1, const short *ext, int ext_y0,
                      int ext_rows)
{
    RV_SOFT(rocks_draw_small(y0, y1, ext, ext_y0, ext_rows), (void)0);
}

void RvRocksDrawTo(long depth, int y0, int y1, const short *ext, int ext_y0,
                   int ext_rows)
{
    RV_SOFT(rocks_draw_to(depth, y0, y1, ext, ext_y0, ext_rows), (void)0);
}

void RvRocksDrawRest(int y0, int y1, const short *ext, int ext_y0,
                     int ext_rows)
{
    RV_SOFT(rocks_draw_rest(y0, y1, ext, ext_y0, ext_rows), (void)0);
}

void RvShotsDrawFar(int16_t y0, int16_t y1, const int16_t *ext,
                    int16_t ext_y0, int16_t ext_rows)
{
    RV_SOFT(shots_draw_far(y0, y1, ext, ext_y0, ext_rows), (void)0);
}

void RvShotsDrawNear(int16_t y0, int16_t y1, const int16_t *ext,
                     int16_t ext_y0, int16_t ext_rows)
{
    RV_SOFT(shots_draw_near(y0, y1, ext, ext_y0, ext_rows), (void)0);
}

void RvMissilesDraw(int y0, int y1, const short *ext, int ext_y0,
                    int ext_rows)
{
    RV_SOFT(missiles_draw(y0, y1, ext, ext_y0, ext_rows), (void)0);
}

/* Where the game draws in its band (sparse.c's RvSparseTouch): the row
 * it asks for, and for its calls that are given the band and draw down
 * it, the rows and columns of what they draw. */
#include "lasers.h"

unsigned char *__real_vid_row(int y);

unsigned char *__wrap_vid_row(int y)
{
    RvSparseTouch(y, 0, SCR_W);
    return __real_vid_row(y);
}

static void RvTouchAt(const unsigned char *row, int from, int to)
{
    unsigned int offset = (unsigned int)(row - vid_band_buffer());
    int y0, y1;

    if (offset < RV_SPARSE_BAND_ROWS * SCR_W && vid_run(&y0, &y1))
        RvSparseTouch(y0 + (int)(offset / SCR_W), from, to);
}

void __real_rv_blit_row(unsigned char *row, const unsigned char *spans,
                        int left, int xa, int xb);
void __real_rv_blit_row_rev(unsigned char *row, const unsigned char *spans,
                            int right, int xa, int xb);

void __wrap_rv_blit_row(unsigned char *row, const unsigned char *spans,
                        int left, int xa, int xb)
{
    RvTouchAt(row, xa, xb);
    __real_rv_blit_row(row, spans, left, xa, xb);
}

void __wrap_rv_blit_row_rev(unsigned char *row, const unsigned char *spans,
                            int right, int xa, int xb)
{
    RvTouchAt(row, xa, xb);
    __real_rv_blit_row_rev(row, spans, right, xa, xb);
}

void __real_rv_lines_draw(const LzLine *l, int n, int colour,
                          unsigned char *band, int band_y0, int y0, int y1,
                          const short *ext, int ext_y0);

void __wrap_rv_lines_draw(const LzLine *l, int n, int colour,
                          unsigned char *band, int band_y0, int y0, int y1,
                          const short *ext, int ext_y0)
{
    int index;

    for (index = 0; index < n; index++) {
        long left = l[index].ax < l[index].bx ? l[index].ax : l[index].bx;
        long right = l[index].ax < l[index].bx ? l[index].bx : l[index].ax;

        RvSparseTouchRows(l[index].y0 > y0 ? l[index].y0 : y0,
                          l[index].y1 < y1 ? l[index].y1 : y1,
                          (int)(left >> 16) - 2, (int)(right >> 16) + 3);
    }
    __real_rv_lines_draw(l, n, colour, band, band_y0, y0, y1, ext, ext_y0);
}

void __real_rv_pass_draw(const LzPass *p, unsigned char *band, int band_y0,
                         int y0, int y1, const short *ext, int ext_y0,
                         const unsigned char *roots);

void __wrap_rv_pass_draw(const LzPass *p, unsigned char *band, int band_y0,
                         int y0, int y1, const short *ext, int ext_y0,
                         const unsigned char *roots)
{
    int left = (p->ax < p->bx ? p->ax : p->bx) - p->r;
    int right = (p->ax < p->bx ? p->bx : p->ax) + p->r;

    RvSparseTouchRows(p->top > y0 ? p->top : y0, p->bot < y1 ? p->bot : y1,
                      left / 16 - 2, right / 16 + 3);
    __real_rv_pass_draw(p, band, band_y0, y0, y1, ext, ext_y0, roots);
}

void __real_rv_balls_draw(const LzBallOut *o, int n, unsigned char *band,
                          int band_y0, int y0, int y1, const short *ext,
                          int ext_y0);

void __wrap_rv_balls_draw(const LzBallOut *o, int n, unsigned char *band,
                          int band_y0, int y0, int y1, const short *ext,
                          int ext_y0)
{
    int index;

    for (index = 0; index < n; index++)
        RvSparseTouchRows(o[index].y > y0 ? o[index].y : y0,
                          o[index].y + o[index].d < y1 ?
                          o[index].y + o[index].d : y1,
                          o[index].x, o[index].x + o[index].d);
    __real_rv_balls_draw(o, n, band, band_y0, y0, y1, ext, ext_y0);
}

void __real_rv_rocks_xms(const unsigned char *hdr, int rows, int x, int y,
                         unsigned handle, unsigned long off,
                         unsigned char *band, int band_y0, int y0, int y1,
                         const short *ext, int ext_y0);
void __real_rv_rocks_copy(const unsigned char *hdr, int rows, int x, int y,
                          int k, const unsigned char *pix,
                          unsigned char *band, int band_y0, int y0, int y1,
                          const short *ext, int ext_y0);

void __wrap_rv_rocks_xms(const unsigned char *hdr, int rows, int x, int y,
                         unsigned handle, unsigned long off,
                         unsigned char *band, int band_y0, int y0, int y1,
                         const short *ext, int ext_y0)
{
    RvSparseTouchRows(y > y0 ? y : y0, y + rows < y1 ? y + rows : y1, x,
                      x + rows);
    __real_rv_rocks_xms(hdr, rows, x, y, handle, off, band, band_y0, y0, y1,
                        ext, ext_y0);
}

void __wrap_rv_rocks_copy(const unsigned char *hdr, int rows, int x, int y,
                          int k, const unsigned char *pix,
                          unsigned char *band, int band_y0, int y0, int y1,
                          const short *ext, int ext_y0)
{
    RvSparseTouchRows(y > y0 ? y : y0, y + rows * k < y1 ? y + rows * k : y1,
                      x, x + rows * k);
    __real_rv_rocks_copy(hdr, rows, x, y, k, pix, band, band_y0, y0, y1, ext,
                         ext_y0);
}

/* The missiles' parts are drawn down the band by their own unit, and a
 * cloaked ship's pixels by the ships': the whole of the rows. */
int RvRunWhole(int *y0, int *y1)
{
    int running = vid_run(y0, y1);

    if (running)
        RvSparseTouchRows(*y0, *y1, 0, SCR_W);
    return running;
}

void ships_stipple(int on);

void RvStipple(int on)
{
    int y0, y1;

    if (on && vid_run(&y0, &y1))
        RvSparseTouchRows(y0, y1, 0, SCR_W);
    ships_stipple(on);
}

/* The stars on screen this frame: the GPU's dots here, none for the
 * game to draw. */
int rv_stars_place(unsigned seed, const long *basis, int cx, int cy, int rows,
                   short *out, int most);

int RvStarsPlace(unsigned seed, const long *basis, int cx, int cy, int rows,
                 short *out, int most)
{
    int count;

    if (RvStepSkipped())
        return 0;
    RV_TIME(RV_T_STARS,
            count = RvStarsFast(seed, basis, cx, cy, rows, out, most));
#ifdef PS1_BOT
    {
        /* (now and then, against the game's own) */
        static short theirs[256 * 3];
        static unsigned int calls, wrong;

        if ((calls++ & 63) == 0 && most <= 256) {
            int own = rv_stars_place(seed, basis, cx, cy, rows, theirs, most);
            int index, off = 0;

            /* (a star at the screen's edge may be in one and not the
             * other: the rest are compared while the two keep step) */
            for (index = 0; index < own && index < count; index++) {
                int dx = theirs[3 * index] - out[3 * index];
                int dy = theirs[3 * index + 1] - out[3 * index + 1];

                if (dx < -2 || dx > 2 || dy < -2 || dy > 2) {
                    off = own == count;
                    break;
                }
            }
            if ((off || own - count > 3 || count - own > 3) && wrong++ < 5)
                printf("RV: the stars differ: %d, the game's %d, at %d\n",
                       count, own, index);
        }
    }
#endif
    if (!RvSparseOn())
        return count;
    RvSparseStars(out, count, UI_GREY4, UI_GREY6);
    return 0;
}

static void RvDrawRects(int what)
{
    (void)what;
    int index, first = SCR_H, end = 0;

    for (index = 0; index < g_stRvRects.count; index++) {
        const RvRect *rect = &g_stRvRects.rect[index];

        if (rect->y < first)
            first = rect->y;
        if (rect->y + rect->h > end)
            end = rect->y + rect->h;
    }
    if (first < 0)
        first = 0;
    if (end > SCR_H)
        end = SCR_H;
    if (first >= end)
        return;
    g_nRvPass = RV_PASS_RECTS;
    vid_dirty(first, end);
    RV_TIME(what, scene_draw());
}

static int RvItemRadar(const RvCockpit *cockpit, int view)
{
    int drew = 0;

    if (g_abRvRadarDue[view]) {
        g_abRvRadarDue[view] = 0;
        g_stRvRects.count = 1;
        g_stRvRects.mfds = 0;
        g_stRvRects.slot[0] = RV_SLOT_RADAR;
        g_stRvRects.rect[0].x = cockpit->radar_x - cockpit->radar_r;
        g_stRvRects.rect[0].y = cockpit->radar_y - cockpit->radar_r;
        g_stRvRects.rect[0].w = 2 * cockpit->radar_r + 1;
        g_stRvRects.rect[0].h = 2 * cockpit->radar_r + 1;
        RvDrawRects(RV_T_RADAR);
        drew = 1;
    }
    return drew;
}

static int RvItemScreens(const RvCockpit *cockpit, int view)
{
    int drew = 0;

    if (g_abRvScreensDue[view]) {
        int index;

        g_stRvRects.count = 0;
        g_stRvRects.mfds = 1;
        /* (two players: one screen a turn, the other the next) */
        static unsigned char last[2];
        int only = -1;

        if (RvSparseSide()) {
            only = !last[view];
            if (!(g_abRvScreensDue[view] >> only & 1))
                only = last[view];
            last[view] = (unsigned char)only;
        }
        for (index = 0; index < 2; index++)
            if ((g_abRvScreensDue[view] >> index & 1) &&
                (only < 0 || index == only)) {
                g_stRvRects.slot[g_stRvRects.count] = RV_SLOT_SCREEN + index;
                g_stRvRects.rect[g_stRvRects.count++] = cockpit->mfd[index];
                g_abRvScreensDue[view] &= (unsigned char)~(1 << index);
            }
        RvDrawRects(RV_T_SCREENS);
        drew = 1;
    }
    return drew;
}

static int RvItemBoxes(const RvCockpit *cockpit, int view)
{
    int drew = 0;

    /* The things that changed: those of the queue that lie within a
     * band's rows of the first. (A box taken is marked by no width till
     * it is drawn.) */
    if (g_anRvQueued[view] != 0) {
        RvRect *queue = g_astRvQueue[view];
        int index, first = SCR_H, end = 0;

        g_stRvRects.count = 0;
        g_stRvRects.mfds = 0;
        for (index = 0; index < g_anRvQueued[view] &&
             g_stRvRects.count < RV_RECTS; index++) {
            int top = queue[index].y < first ? queue[index].y : first;
            int bottom = queue[index].y + queue[index].h > end ?
                queue[index].y + queue[index].h : end;
            int screen;

            if (bottom - top > 96)
                continue;
            first = top;
            end = bottom;
            for (screen = 0; screen < 2; screen++)
                if (cockpit->mfd[screen].w != 0 &&
                    queue[index].x < cockpit->mfd[screen].x +
                        cockpit->mfd[screen].w &&
                    queue[index].x + queue[index].w > cockpit->mfd[screen].x &&
                    queue[index].y < cockpit->mfd[screen].y +
                        cockpit->mfd[screen].h &&
                    queue[index].y + queue[index].h > cockpit->mfd[screen].y)
                    g_stRvRects.mfds = 1;
            g_stRvRects.slot[g_stRvRects.count] = -1;
            g_stRvRects.rect[g_stRvRects.count++] = queue[index];
            queue[index].w = 0;
        }
        if (g_stRvRects.count == 0) {
            /* (taller than a band: as rows) */
            RvSparseDirty(queue[0].y, queue[0].y + queue[0].h);
            queue[0] = queue[--g_anRvQueued[view]];
            return 0;
        }
        g_stRvRects.queued = 1;
#ifdef PS1_BOT
        g_anRvTime[RV_T_NBOXES] += (unsigned int)g_stRvRects.count;
#endif
        RvDrawRects(RV_T_BOXES);
        drew = 1;
        if (g_stRvRects.queued) {
            /* (not drawn after all: back in the queue as they were) */
            int at = 0;

            for (index = 0; index < g_anRvQueued[view]; index++)
                if (queue[index].w == 0)
                    queue[index] = g_stRvRects.rect[at++];
            g_stRvRects.queued = 0;
        }
    }
    return drew;
}

/* The cockpit's work for one picture. Each of its things costs some
 * milliseconds to draw again (the radar, the two screens, the boxes of
 * dials and levers that changed, a run of rows), and when all are due
 * at once they are most of a frame. So they take turns: one a picture
 * with two players, and with one player as many as fit in
 * RV_COCKPIT_LINES of time; the next picture begins with the thing
 * after the last drawn. An instrument is then a few pictures behind at
 * the worst, and no picture waits for all of them. */
#define RV_COCKPIT_LINES 94     /* 6 ms */
/* With two players each sees the middle of the cockpit, and its two
 * screens are outside that (sparse.c). A player's held Select brings
 * them in over the dash, and they stay three seconds after it is let
 * go (Select with another button is how a screen's page is chosen: time
 * to read it); so does anybody talking on one. */
#include <psxpad.h>
#include "comms.h"
#include "room.h"
static unsigned char g_abRvScreensOn[2];
static unsigned char g_abRvHidden[2];
static const RvCockpit *g_apstRvCockpit[2];

/* The radar with them, since the screens cover the dash's: its contacts
 * as dots in the view's top right corner, in a ring, over the world. */
#define RV_DOT_RADIUS 30
static void RvRadarDots(int view)
{
    static short dots[3 * 220];
    const CockpitState *state = g_pstRvState;
    int count = 0, index;
    int cx = 480 - RV_DOT_RADIUS - 6, cy = RV_DOT_RADIUS + 6;
    int x = RV_DOT_RADIUS, y = 0, error = 1 - RV_DOT_RADIUS, step = 0;

    if (!g_abRvScreensOn[view] || state == 0)
        return;
#define RV_DOT(px, py, colour) do { if (count < 220) { \
    dots[3 * count] = (short)(px); dots[3 * count + 1] = (short)(py); \
    dots[3 * count + 2] = (short)(colour); count++; } } while (0)
    /* (the ring: every third point of a circle's eight parts) */
    while (x >= y) {
        if (step++ % 3 == 0) {
            RV_DOT(cx + x, cy + y, UI_GREY2);
            RV_DOT(cx - x, cy + y, UI_GREY2);
            RV_DOT(cx + x, cy - y, UI_GREY2);
            RV_DOT(cx - x, cy - y, UI_GREY2);
            RV_DOT(cx + y, cy + x, UI_GREY2);
            RV_DOT(cx - y, cy + x, UI_GREY2);
            RV_DOT(cx + y, cy - x, UI_GREY2);
            RV_DOT(cx - y, cy - x, UI_GREY2);
        }
        y++;
        if (error < 0)
            error += 2 * y + 1;
        else {
            x--;
            error += 2 * (y - x) + 1;
        }
    }
    RV_DOT(cx, cy, UI_GREY4);
    RV_DOT(cx - 2, cy, UI_GREY4);
    RV_DOT(cx + 2, cy, UI_GREY4);
    RV_DOT(cx, cy - 2, UI_GREY4);
    RV_DOT(cx, cy + 2, UI_GREY4);
    for (index = 0; index < state->ncontacts && index < CP_CONTACTS;
         index++) {
        int px = cx + (int)((long)state->contact[index].x *
                            (RV_DOT_RADIUS - 2) / 256);
        int py = cy + (int)((long)state->contact[index].y *
                            (RV_DOT_RADIUS - 2) / 256);
        int colour = state->contact[index].colour;

        RV_DOT(px, py, colour);
        RV_DOT(px + 1, py, colour);
        RV_DOT(px, py + 1, colour);
        RV_DOT(px + 1, py + 1, colour);
        if (state->contact[index].target) {
            /* (the chosen target: a cross) */
            RV_DOT(px - 2, py, colour);
            RV_DOT(px + 3, py, colour);
            RV_DOT(px, py - 2, colour);
            RV_DOT(px, py + 3, colour);
        }
    }
    RvSparseDots(dots, count);
}

static int RvScreensWanted(int view)
{
#ifdef RV_NO_OVERLAY
    return 0;
#endif
    static unsigned int until[2];

    if ((Ps1PadButtons(view) & PAD_SELECT) != 0)
        until[view] = Ps1Fields() + 180;
    if (comms_on(0) || comms_on(1))
        return 1;
    return (int)(until[view] - Ps1Fields()) > 0;
}
static unsigned char g_abRvTurn[2];
extern int g_nRvViews;
int RvSparseCockpitStale(void);

static void RvCockpitWork(void)
{
    const RvCockpit *cockpit = cockpit_record();
    int view = g_nRvView;
    unsigned int began = RvScanLines();
    int item, count, done = 0;

    if (cockpit == 0 || cockpit_is_external()) {
        /* (a view from outside: the cockpit's texture kept for the
         * way back in) */
        if (!g_abRvHidden[view]) {
            g_abRvHidden[view] = 1;
            if (RvSparseSide())
                RvSparseOverlay(0);
            g_abRvScreensOn[view] = 0;
            RvSparseCockpitHide();
        }
        g_abRvRadarDue[view] = g_abRvScreensDue[view] = 0;
        g_anRvQueued[view] = 0;
        return;
    }
    if (g_abRvHidden[view]) {
        g_abRvHidden[view] = 0;
        if (cockpit != g_apstRvCockpit[view])
            RvSparseCockpitNew();
        else
            RvSparseCockpitShow();
    }
    g_apstRvCockpit[view] = cockpit;
    g_stRvRects.queued = 0;
    /* (a view begins, nothing of it on the screen yet: all of the
     * cockpit at once, waiting for what of it is on the disc) */
    if (RvSparseCockpitStale() &&
        RvSparseCockpitPending() >= RV_COCKPIT_ALL) {
        int y0, y1;

        g_nRvPass = RV_PASS_COCKPIT;
        g_bRvCockpitWaits = 1;
        while (RvSparseCockpitRows(&y0, &y1, 96)) {
            vid_dirty(y0, y1);
            RV_TIME(RV_T_COCKPIT, scene_draw());
        }
        g_bRvCockpitWaits = 0;
        return;
    }
    /* (two players: the screens only while they are brought in) */
    if (RvSparseSide()) {
        int wanted = RvScreensWanted(view);

        if (wanted && !g_abRvScreensOn[view])
            g_abRvScreensDue[view] = 3;
        else if (!wanted)
            g_abRvScreensDue[view] = 0;
        g_abRvScreensOn[view] = (unsigned char)wanted;
    }
    item = g_abRvTurn[view];
    /* (two players: one of them a frame has a thing of its cockpit
     * drawn, the other the next frame) */
    if (RvSparseSide()) {
        static unsigned int frames;

        if (view == 0)
            frames++;
        if ((int)(frames & 1) != view)
            done = 5;
    }
    for (count = 0; count < 4 && done < 5; count++, item = (item + 1) & 3) {
        int drew = 0;

        if (done != 0 && (g_nRvViews > 1 ||
                          RvScanLines() - began >= RV_COCKPIT_LINES))
            break;
        if (item == 3) {
            /* (a run of whole tiles within one of the game's bands:
             * more of them when most of the cockpit is to come, after
             * a view from outside) */
            int y0, y1;
            int most = RvSparseCockpitPending() >= RV_COCKPIT_ALL ? 96 :
                RV_COCKPIT_ROWS;

            g_nRvPass = RV_PASS_COCKPIT;
            if (RvSparseCockpitRows(&y0, &y1, most)) {
#ifdef PS1_BOT
                g_anRvTime[RV_T_ROWS] += (unsigned int)(y1 - y0);
#endif
                vid_dirty(y0, y1);
                RV_TIME(RV_T_COCKPIT, scene_draw());
                drew = 1;
            }
        } else if (cockpit != 0 && !cockpit_is_external()) {
            drew = item == 0 ? RvItemRadar(cockpit, view) :
                item == 1 ? RvItemScreens(cockpit, view) :
                RvItemBoxes(cockpit, view);
        }
        if (drew) {
            done++;
            g_abRvTurn[view] = (unsigned char)((item + 1) & 3);
        }
    }
    if (RvSparseSide())
        RvSparseOverlay(g_abRvScreensOn[view]);
}

static void RvSparsePicture(void)
{
    const short *extents = 0;
    int top = 0, rows = SCR_H;
    g_nRvShipFrame++;
    RvArenaIdle();
    RV_TIME(RV_T_BEGIN, RvSparseBegin());
    /* Rows the game's other units have marked (the pointer's, a
     * message's): the cockpit's to draw, like those its own units mark. */
    g_nRvPass = RV_PASS_MARKS;
    RV_TIME(RV_T_MARKS, scene_draw());
    RvCockpitWork();
    g_nRvPass = RV_PASS_COCKPIT;
    if (cockpit_record() != 0)
        extents = cockpit_extents(&top, &rows);
    if (RvSparseSide())
        RvRadarDots(g_nRvView);
    RvSparseWorldBegin(extents, top, rows);
    g_nRvPass = RV_PASS_WORLD;
    vid_dirty(top, top + rows);
    RV_TIME(RV_T_WORLD, scene_draw());
    RvSparseWorldEnd();
    g_nRvPass = RV_PASS_NONE;
}

static void RvPicture(void)
{
    if (RvSparseOn())
        RV_TIME(RvSplitSecondPass() ? RV_T_PICTURE2 : RV_T_PICTURE,
                RvSparsePicture());
    else
        scene_draw();
}

/* The game steps its world once a frame, thirty frames a second on the
 * PC it was made for. Here a frame's picture can take longer than a
 * thirtieth, so a step whose time is already past goes without one: the
 * world keeps its pace and the picture comes as often as it can. */
#define RV_STEP_LINES (RV_LINES_A_SECOND / 30)
#define RV_MOST_SKIPPED 8

#ifdef PS1_BOT
/* The worst frames of each 512: every one's time and what it went to,
 * the eight longest kept and said; and how many frames took how long. */
#define RV_WORST 8
static unsigned int g_anRvWorst[RV_WORST][RV_T_COUNT + 2 + 32];
extern unsigned int g_anRvLap[32];
static unsigned int g_anRvFrameAt[RV_T_COUNT];
static unsigned short g_awRvSpread[16];     /* (by 8.3 ms: half fields) */
static unsigned int g_nRvFrameNumber;
int g_bRvReported;      /* (a report was printed in this picture's time) */

static void RvWorstFrame(unsigned int lines)
{
    unsigned int delta[RV_T_COUNT + 2 + 32];
    int index, at;

    memcpy(delta + RV_T_COUNT + 2, g_anRvLap, sizeof g_anRvLap);
    memset(g_anRvLap, 0, sizeof g_anRvLap);

    for (index = 0; index < RV_T_COUNT; index++) {
        delta[index] = g_anRvTime[index] >= g_anRvFrameAt[index] ?
            g_anRvTime[index] - g_anRvFrameAt[index] : g_anRvTime[index];
        g_anRvFrameAt[index] = g_anRvTime[index];
    }
    if (g_bRvReported) {    /* (the printing's time is not the game's) */
        g_bRvReported = 0;
        return;
    }
    g_nRvFrameNumber++;
    delta[RV_T_COUNT] = lines;
    delta[RV_T_COUNT + 1] = frameCounter;
    index = (int)(lines / 131);
    g_awRvSpread[index > 15 ? 15 : index]++;
    for (at = 0; at < RV_WORST; at++)
        if (lines > g_anRvWorst[at][RV_T_COUNT])
            break;
    if (at < RV_WORST) {
        memmove(g_anRvWorst[at + 1], g_anRvWorst[at],
                (RV_WORST - 1 - at) * sizeof g_anRvWorst[0]);
        memcpy(g_anRvWorst[at], delta, sizeof delta);
    }
    if (g_nRvFrameNumber % 256 == 0) {
        g_bRvReported = 1;
        printf("RV: spread:");
        for (index = 0; index < 16; index++)
            printf(" %u", g_awRvSpread[index]);
        printf(" (frames by 8.3 ms)\n");
        memset(g_awRvSpread, 0, sizeof g_awRvSpread);
        for (at = 0; at < RV_WORST; at++) {
            const unsigned int *w = g_anRvWorst[at];
#define MS(x) ((x) * 636 / 1000)
            printf("RV: worst: #%u %u = wait %u + pic1 %u + pic2 %u "
                   "[marks %u cockpit %u rects %u world %u send %u begin "
                   "%u stars %u] + logic %u + present %u; disc %u in %u; "
                   "skips %u (tenths of ms)\n", w[RV_T_COUNT + 1],
                   MS(w[RV_T_COUNT]), MS(w[RV_T_WAIT]), MS(w[RV_T_PICTURE]),
                   MS(w[RV_T_PICTURE2]), MS(w[RV_T_MARKS]),
                   MS(w[RV_T_COCKPIT] + w[RV_T_RADAR] + w[RV_T_SCREENS] +
                      w[RV_T_BOXES]),
                   MS(w[RV_T_COCKPIT_BAND]),
                   MS(w[RV_T_WORLD] - w[RV_T_WORLD_BAND]),
                   MS(w[RV_T_WORLD_BAND]), MS(w[RV_T_BEGIN]),
                   MS(w[RV_T_STARS]), MS(w[RV_T_LOGIC]), MS(w[RV_T_PRESENT]),
                   MS(w[RV_T_DISC]), w[RV_T_DISC_READS], w[RV_T_SKIPS]);
            printf("RV: cockpit: %u rows in %u, radar %u, screens %u, %u "
                   "boxes in %u\n", w[RV_T_ROWS], MS(w[RV_T_COCKPIT]),
                   MS(w[RV_T_RADAR]), MS(w[RV_T_SCREENS]), w[RV_T_NBOXES],
                   MS(w[RV_T_BOXES]));
            {
                void Ps1PrintOddAccesses(void);

                Ps1PrintOddAccesses();
            }
            printf("RV: laps:");
            for (index = 0; index < 32; index++)
                printf(index == 16 ? " | %u" : " %u",
                       MS(w[RV_T_COUNT + 2 + index]));
            printf("\n");
        }
        memset(g_anRvWorst, 0, sizeof g_anRvWorst);
        RvProfileReport();
    }
}
void *g_pRvGetCaller;
static int g_nRvLapNow;
void RvLapSet(int part)
{
    g_nRvLapNow = part;
}
extern unsigned int g_nRvPageLines, g_nRvPageReads;
void RvDiscTook(unsigned int lines)
{
    g_nRvPageLines += lines;
    g_nRvPageReads++;
    if (lines > 150)
        printf("RV: disc: %u ms after lap %d (pass %d), step %u, for %p "
               "block %x+%lx\n", lines * 636 / 10000, g_nRvLapNow,
               RvSplitSecondPass(), frameCounter, g_pRvGetCaller,
               g_wRvGetBlock, g_dwRvGetOffset);
    g_anRvTime[RV_T_DISC] += lines;
    g_anRvTime[RV_T_DISC_READS]++;
}
#endif

static unsigned int g_nRvDue;
static int g_nRvSkipped;
static int g_bRvWillSkip;

/* A step begins: whether it will have a picture. Said now so that what
 * the game makes ready for a picture (the stars' places, the ships' in
 * order, the shots through the camera) is not made for none. */
static void RvStepDecide(void)
{
    unsigned int now = RvScanLines();

    if ((int)(now - g_nRvDue) > (int)(8 * RV_STEP_LINES))
        g_nRvDue = now - RV_STEP_LINES;     /* (a pause, a load: no catching up) */
    g_bRvWillSkip = (int)(now - g_nRvDue) >= (int)RV_STEP_LINES &&
        g_nRvSkipped < RV_MOST_SKIPPED;
}

/* (the same asked before the step's own decision is made: the comms
 * tick comes first in a frame) */
int RvStepWillSkip(void)
{
    return RvSparseOn() && !RvSplitSecondPass() &&
        (int)(RvScanLines() - g_nRvDue) >= (int)RV_STEP_LINES &&
        g_nRvSkipped < RV_MOST_SKIPPED;
}

int RvStepSkipped(void)
{
    return g_bRvWillSkip && RvSparseOn() && !RvSplitSecondPass();
}

void RvFlightPicture(void)
{
    /* The second player's picture goes with the first's. */
    if (RvSplitSecondPass()) {
        RvLap(10);
        RvPicture();
        RvLap(11);
        return;
    }
    /* The game holds its own frames to thirty a second, each from its
     * start, unless a flight is shared and paced from outside: as this
     * one is, from here. */
    rvNetRole = 1;
#ifdef PS1_BOT
    g_nRvSteps++;
    {
        static unsigned int last;
        unsigned int now = RvScanLines();

        g_anRvTime[RV_T_FRAME] += now - last;
        last = now;
    }
#endif
    if (g_bRvWillSkip) {
        g_nRvSkipped++;
        g_nRvDue += RV_STEP_LINES;
        g_bRvFramePictured = 0;
        g_bRvWillSkip = 0;
        RvLap(10);
#ifdef PS1_BOT
        g_anRvTime[RV_T_SKIPS]++;
#endif
        return;
    }
    g_nRvSkipped = 0;
    /* Ahead of the step's time: wait for it. */
    RV_TIME(RV_T_WAIT,
            while ((int)(RvScanLines() - g_nRvDue) < 0) {
                extern void Ps1Rest(void);

                Ps1Rest();
                RvPump();
            });
    g_nRvDue += RV_STEP_LINES;
    g_bRvFramePictured = 1;
    RvLap(10);
#ifdef PS1_BOT
    {
        static unsigned int shown;

        RvWorstFrame(RvScanLines() - shown);
        shown = RvScanLines();
    }
#endif
    RvPicture();
    RvLap(11);
}

#ifdef PS1_BOT
static void RvTimesReport(void)
{
    /* (tenths of a millisecond a picture: a line is 63.6 us) */
    printf("RV: times: marks %u, cockpit %u (bands %u), world %u (bands "
           "%u), stars %u, begin %u, picture %u, wait %u; %u steps\n",
           g_anRvTime[RV_T_MARKS] * 636 / 64000,
           g_anRvTime[RV_T_COCKPIT] * 636 / 64000,
           g_anRvTime[RV_T_COCKPIT_BAND] * 636 / 64000,
           g_anRvTime[RV_T_WORLD] * 636 / 64000,
           g_anRvTime[RV_T_WORLD_BAND] * 636 / 64000,
           g_anRvTime[RV_T_STARS] * 636 / 64000,
           g_anRvTime[RV_T_BEGIN] * 636 / 64000,
           g_anRvTime[RV_T_PICTURE] * 636 / 64000,
           g_anRvTime[RV_T_WAIT] * 636 / 64000, g_nRvSteps);
    {
        /* The frame's time in tenths of a millisecond a picture: the
         * world's step is what is left of it. */
        extern unsigned int g_nRvBlankLines;
        unsigned int frame = g_anRvTime[RV_T_FRAME] * 636 / 64000;
        unsigned int picture = g_anRvTime[RV_T_PICTURE] * 636 / 64000;
        unsigned int wait = g_anRvTime[RV_T_WAIT] * 636 / 64000;
        unsigned int stars = g_anRvTime[RV_T_STARS] * 636 / 64000;
        unsigned int blank = g_nRvBlankLines * 636 / 64000;

        printf("RV: bench: frame %u = picture %u (cockpit %u, world's "
               "drawing %u, world's sending %u) + wait %u + stars %u + "
               "steps %u (%u of them, the game's logic %u); of it all, "
               "the blanks' work %u\n",
               frame, picture, g_anRvTime[RV_T_COCKPIT] * 636 / 64000,
               (g_anRvTime[RV_T_WORLD] - g_anRvTime[RV_T_WORLD_BAND]) *
               636 / 64000, g_anRvTime[RV_T_WORLD_BAND] * 636 / 64000,
               wait, stars, frame - picture - wait - stars, g_nRvSteps,
               g_anRvTime[RV_T_LOGIC] * 636 / 64000, blank);
        g_nRvBlankLines = 0;
    }
    printf("RV: cockpit times: base %u, sprites %u, panel %u, mfd %u\n",
           g_anRvTime[RV_T_BASE] * 636 / 64000,
           g_anRvTime[RV_T_SPRITES] * 636 / 64000,
           g_anRvTime[RV_T_PANEL] * 636 / 64000,
           g_anRvTime[RV_T_MFD] * 636 / 64000);
    printf("RV: gets: cockpit %u of %u bytes in %u, world %u of %u bytes in "
           "%u, other %u of %u bytes in %u\n", g_anRvGets[1][0] / 64,
           g_anRvGets[1][1] / 64, g_anRvGets[1][2] * 636 / 64000,
           g_anRvGets[2][0] / 64, g_anRvGets[2][1] / 64,
           g_anRvGets[2][2] * 636 / 64000, g_anRvGets[0][0] / 64,
           g_anRvGets[0][1] / 64, g_anRvGets[0][2] * 636 / 64000);
    memset(g_anRvGets, 0, sizeof g_anRvGets);
    {
        int index;

        for (index = 0; index < 8; index++)
            if (g_anRvMarks[index][2] != 0)
                printf("RV: marks from %x: %u rows in %u\n",
                       g_anRvMarks[index][0], g_anRvMarks[index][1],
                       g_anRvMarks[index][2]);
        memset(g_anRvMarks, 0, sizeof g_anRvMarks);
    }
    {
        void RvSparseTimes(void);

        RvSparseTimes();
    }
    memset(g_anRvTime, 0, sizeof g_anRvTime);
    memset(g_anRvFrameAt, 0, sizeof g_anRvFrameAt);
    g_nRvSteps = 0;
}
#endif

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
    RvLap(1);
    RvStepDecide();
    RV_TIMED(14, logic_frame());
    RvLap(2);
}

void RvExplodeFrame(void)
{
    if (!RvSplitSecondPass())
        explode_frame();
    RvLap(3);
}

#include "planet.h"
void RvRocksFrame(const LfBasis *cam, int cx, int cy, int focal, int y0,
                  int y1)
{
    RvLap(4);
    rocks_frame(cam, cx, cy, focal, y0, y1);
    RvLap(5);
}

void RvPlanetFrame(const LfVec *eye, const LfBasis *b, int cx, int cy,
                   int focal)
{
    planet_frame(eye, b, cx, cy, focal);
    RvLap(6);
}

void RvShotsPlace(const LfVec *eye, const LfBasis *cam, int16_t cx,
                  int16_t cy, int16_t focal, int16_t y0, int16_t y1)
{
    RvLap(7);
    if (!RvStepSkipped())
        shots_place(eye, cam, cx, cy, focal, y0, y1);
}

#ifdef PS1_BOT
unsigned int g_anRvLap[32];
extern unsigned int g_nRvFileLines, g_nRvFileReads;
void *g_pRvFileCaller;
unsigned int g_nRvPageLines, g_nRvPageReads;
void RvLapSet(int part);
void RvLap(int part)
{
    static unsigned int last;
    unsigned int now = RvScanLines();

    g_anRvLap[part + (RvSplitSecondPass() ? 16 : 0)] += now - last;
    {
        extern unsigned int g_anRvStall[16][2], g_nRvStalls;
        static unsigned int stalls;

        if (now - last > 470 && part != 11) {
            unsigned int at = g_nRvStalls - stalls > 8 ? g_nRvStalls - 8 :
                stalls;

            printf("RV: lap %d (pass %d) took %u ms, step %u (file %u "
                   "ms in %u for %p, pages %u ms in %u):", part,
                   RvSplitSecondPass(), (now - last) * 636 / 10000,
                   frameCounter, g_nRvFileLines * 636 / 10000,
                   g_nRvFileReads, g_pRvFileCaller,
                   g_nRvPageLines * 636 / 10000,
                   g_nRvPageReads);
            for (; at != g_nRvStalls; at++)
                printf(" %x<%x", g_anRvStall[at & 15][0],
                       g_anRvStall[at & 15][1]);
            printf("\n");
            {
                extern unsigned int g_anRvStack[8];

                printf("RV: stack: %x %x %x %x %x %x %x %x\n",
                       g_anRvStack[0], g_anRvStack[1], g_anRvStack[2],
                       g_anRvStack[3], g_anRvStack[4], g_anRvStack[5],
                       g_anRvStack[6], g_anRvStack[7]);
            }
        }
        stalls = g_nRvStalls;
        g_nRvFileLines = g_nRvFileReads = 0;
        g_nRvPageLines = g_nRvPageReads = 0;
    }
    RvLapSet(part);
    last = now;
}
#endif

void RvFxFrame(void)
{
    if (!RvSplitSecondPass())
        fx_frame();
}

/* A script's lines (the test rigs' keys): all of the file read when its
 * first line is asked for. Read a line at a time, each line sent the
 * drive away from the flight's pictures and cost an eighth of a second:
 * a hitch the rig made, measured as the game's. */
char *RvScriptLine(char *text, int size, FILE *stream)
{
    static FILE *whose;
    static char *lines;
    static int length, at;
    int count = 0;

    if (stream != whose) {
        static char held[8192];

        whose = stream;
        lines = held;
        length = (int)fread(held, 1, sizeof held, stream);
        at = 0;
    }
    while (count < size - 1 && at < length) {
        text[count] = lines[at++];
        if (text[count++] == '\n')
            break;
    }
    text[count] = '\0';
    return count != 0 ? text : 0;
}

#ifdef PS1_BOT
unsigned int g_nRvFileLines, g_nRvFileReads;
void *g_pRvFileCaller;
int __real_Ps1Read(int file, void *buffer, unsigned int size);
int __wrap_Ps1Read(int file, void *buffer, unsigned int size)
{
    unsigned int before = RvScanLines();
    int got = __real_Ps1Read(file, buffer, size);

    g_nRvFileLines += RvScanLines() - before;
    g_nRvFileReads++;
    return got;
}
/* (a test build: a file's read that took a field's time or more, and
 * who asked) */
size_t __real_fread(void *buffer, size_t size, size_t count, FILE *stream);
size_t __wrap_fread(void *buffer, size_t size, size_t count, FILE *stream)
{
    unsigned int before = RvScanLines();
    size_t got = __real_fread(buffer, size, count, stream);

    g_nRvFileLines += RvScanLines() - before;
    g_nRvFileReads++;
    g_pRvFileCaller = __builtin_return_address(0);

    if (RvScanLines() - before > 150)
        printf("RV: file: %u ms for %u bytes, for %p, step %u\n",
               (RvScanLines() - before) * 636 / 10000,
               (unsigned int)(size * count), __builtin_return_address(0),
               frameCounter);
    return got;
}
#endif

/* A comm that does not stop the flight. Its face is made from pictures
 * on the disc, a third of a second's reading when they are not in
 * memory: the comm is then kept and begun when they are, a moment late,
 * and the flight goes on meanwhile. The latest asked for is the one
 * kept. */
#include "comms.h"
static struct {
    int waiting;
    int voice, vdu, own;
    char text[RV_TALK + 4];
} g_stRvComm;
unsigned int g_nRvLateComms;
static int g_nRvCommSkips;
int RvStepWillSkip(void);

/* A room's window on space has flights of fighters going by, and their
 * pictures are 400 KB read from the disc each time a room is entered:
 * two or three seconds in which the pointer stands still. The only
 * place flight.c asks whether a ship type's pictures are on the disc is
 * that window, so here they are said not to be: the window keeps its
 * stars, its sky and its rocks, and a room comes that much sooner. */
int RvWindowShips(int type)
{
    (void)type;
    return 0;
}

/* The game puts a comm's face together a few rows a frame itself
 * (comms.c: the first rows in comms_say, eight more each comms_tick),
 * so nothing here spreads that work. What is left for the port is the
 * disc: should the face's pictures not be in memory, the call is given
 * up (the arena fetches them meanwhile), the comm is held, and it is
 * begun again at the next step that is seen. */
static int RvCommBegin(void)
{
    int said = 1, missed = 0;

    RV_SOFT_STEP(said = comms_say(g_stRvComm.voice, g_stRvComm.vdu,
                                  g_stRvComm.own ? 0 : g_stRvComm.text),
                 missed = 1);
    if (missed) {
        comms_stop();
        if (!g_stRvComm.waiting)
            g_nRvLateComms++;
        g_stRvComm.waiting = 1;
        return 1;
    }
    g_stRvComm.waiting = 0;
#ifdef PS1_BOT
    {
        static int told;

        if (told < 40) {
            told++;
            printf("RV: face: begun (said %d)\n", said);
        }
    }
#endif
    return said;
}

/* (Should the game ask for another while one is held, the new one
 * takes its place: as on the PC, where a comm cuts off the one before.) */
int RvCommsSay(int voice, int vdu, const char __far *text)
{
    if (!RvSparseOn())
        return comms_say(voice, vdu, text);
    g_stRvComm.waiting = 0;
    g_stRvComm.voice = voice;
    g_stRvComm.vdu = vdu;
    g_stRvComm.own = text == 0;
    if (text != 0) {
        strncpy(g_stRvComm.text, text, sizeof g_stRvComm.text - 1);
        g_stRvComm.text[sizeof g_stRvComm.text - 1] = '\0';
    }
    return RvCommBegin();
}

void RvCommsTick(void)
{
    if (RvSplitSecondPass())
        return;
    if (g_stRvComm.waiting) {
        /* (a part of it for each step that is seen) */
        if (RvStepWillSkip())
            return;
        (void)RvCommBegin();
        return;
    }
    /* (the face's lips and eyes go by the clock, and making the face
     * again is some milliseconds: only for a step that is seen) */
    if (g_nRvCommSkips < 4 && RvStepWillSkip()) {
        g_nRvCommSkips++;
        return;
    }
    g_nRvCommSkips = 0;
    RV_SOFT_STEP(comms_tick(), (void)0);
}

/* The music's next song, begun late rather than waited for: a song's
 * first bars may be on the disc. The game's score asks; here the ask is
 * kept when it cannot be done without the drive, and done on a later
 * frame. The latest ask is the one kept. */
#include "music.h"
static struct {
    int what;       /* 0 none, 1 at, 2 body, 3 a sting */
    int cue, fade, at;
} g_stRvCue;

static int g_nRvSong = -1;
static int g_bRvStung;      /* a sting was asked for since a song was */

static void RvCueTry(void)
{
    int missed = 0;

    if (g_stRvCue.what == 1)
        RV_SOFT_STEP(music_cue_at(g_stRvCue.cue, g_stRvCue.fade,
                                  g_stRvCue.at), missed = 1);
    else if (g_stRvCue.what == 2)
        RV_SOFT_STEP(music_cue_body(g_stRvCue.cue, g_stRvCue.fade,
                                    g_stRvCue.at), missed = 1);
    else if (g_stRvCue.what == 3)
        RV_SOFT_STEP(music_sting(g_stRvCue.cue), missed = 1);
    if (!missed)
        g_stRvCue.what = 0;
}

void RvMusicCueAt(int cue, int fade, int at)
{
    g_nRvSong = cue;
    g_bRvStung = 0;
    g_stRvCue.what = 1;
    g_stRvCue.cue = cue;
    g_stRvCue.fade = fade;
    g_stRvCue.at = at;
    RvCueTry();
}

void RvMusicCueBody(int cue, int fade, int at)
{
    g_nRvSong = cue;
    g_bRvStung = 0;
    g_stRvCue.what = 2;
    g_stRvCue.cue = cue;
    g_stRvCue.fade = fade;
    g_stRvCue.at = at;
    RvCueTry();
}

void RvMusicSting(int cue)
{
    g_bRvStung = 1;
    g_stRvCue.what = 3;
    g_stRvCue.cue = cue;
    RvCueTry();
}

/* The song that should be sounding: the last one the score asked for.
 * When a sting (a victory's) is over, the music engine's poll goes back
 * to the song the sting cut short, and forgets which song that was
 * before it has begun it. On the console the song's next bars may be on
 * the disc: the poll is then left half done, to be tried again, and the
 * next try has nothing to go back to. The music was off from a pilot's
 * first victory until the flight's end. So a poll that had to be left
 * is followed by asking for that song again, past its opening. */

void music_poll(void);
void RvMusicPoll(void)
{
    int missed = 0;

    if (g_stRvCue.what != 0)
        RvCueTry();
    RV_SOFT_STEP(music_poll(), missed = 1);
    /* (only after a sting, and only when nothing sounds: a poll is
     * also left when a song's follow-on is still on the disc, which
     * mends itself) */
    if (missed && g_bRvStung && g_stRvCue.what == 0 && g_nRvSong >= 0 &&
        music_playing() < 0) {
        g_bRvStung = 0;
        g_stRvCue.what = 2;
        g_stRvCue.cue = g_nRvSong;
        g_stRvCue.fade = 0;
        g_stRvCue.at = 0;
    }
}

/* A shot's or a blast's ball of light: its picture at a new size may be
 * on the disc. Not placed this frame then. */
#include "balls.h"
void RvBallsPlace(long px, long py, long pz, const LfBasis *cam, int cx,
                  int cy, int focal, int y0, int y1, unsigned anim)
{
    RV_SOFT_STEP(balls_place(px, py, pz, cam, cx, cy, focal, y0, y1, anim),
                 (void)0);
}

/* The mission's lines for the radio, read before the flight: the game
 * looks through them all when the wing launches. */
#include "campaign.h"
static const RvMission __far *g_pstRvLinesOf;
static RvTalk *g_pstRvLines;
static int g_nRvLines;

const RvTalk __far *RvCampLine(const RvMission __far *m, int16_t k)
{
    if (m == g_pstRvLinesOf && g_pstRvLines != 0 && k >= 0 &&
        k < g_nRvLines)
        return &g_pstRvLines[k];
    return camp_line(m, k);
}

int flight_fly(const RvMission __far *m);
#ifdef PS1_BOT
static int g_bRvBotFlying;
void RvBotFlightStarted(void);
void RvBotFlightEnded(int status);

int RvBotFlying(void)
{
    return g_bRvBotFlying;
}
#endif

int RvFlightFly(const RvMission __far *m)
{
    int status, index;

    g_pstRvLinesOf = 0;
    g_nRvLines = m->ntalk;
    g_pstRvLines = g_nRvLines != 0 ?
        malloc((size_t)g_nRvLines * sizeof(RvTalk)) : 0;
    if (g_pstRvLines != 0) {
        for (index = 0; index < g_nRvLines; index++)
            g_pstRvLines[index] = *camp_line(m, (int16_t)index);
        g_pstRvLinesOf = m;
    }
#ifdef PS1_BOT
    g_bRvBotFlying = 1;
    RvBotFlightStarted();
#endif
    status = flight_fly(m);
#ifdef PS1_BOT
    g_bRvBotFlying = 0;
    RvBotFlightEnded((int)missionStatus);
#endif
    g_pstRvLinesOf = 0;
    free(g_pstRvLines);
    g_pstRvLines = 0;
    return status;
}

/* The art's directory stays in memory once read (arena.c). */
int RvDatGet(unsigned short block, unsigned long offset, void *to,
             unsigned long count)
{
    static unsigned short directory;
    extern unsigned int g_nRvFlights;
    /* In a flight the directory does not change, and the game asks it
     * the same things over and over through the paged memory: an
     * asset's place in the file (looked up by halves a dozen times for
     * every read of an asset's bytes) and the assets' records (the game
     * keeps two, and a cockpit's or a face's drawing goes round four or
     * more). The last answers are kept, for the flight they were given
     * in. */
    static struct {
        unsigned int flight;
        unsigned short block;
        unsigned long offset, value;
    } places[256];
    static struct {
        unsigned int flight;
        unsigned short block;
        unsigned long offset;
        int got;
        RvAsset record;
    } records[32];

    if (RvArenaFlightOn() && count == 4) {
        unsigned int at = (unsigned int)(offset / sizeof(RvAsset)) & 255;

        if (places[at].flight == g_nRvFlights && places[at].block == block &&
            places[at].offset == offset) {
            memcpy(to, &places[at].value, 4);
            return 1;
        }
        if (block == directory) {
            int got = xms_get(block, offset, to, count);

            places[at].flight = g_nRvFlights;
            places[at].block = block;
            places[at].offset = offset;
            memcpy(&places[at].value, to, 4);
            return got;
        }
    }
    if (count == sizeof(RvAsset) && offset % sizeof(RvAsset) == 0) {
        unsigned int at = (unsigned int)(offset / sizeof(RvAsset)) & 31;
        unsigned handle;
        unsigned long place;
        int got;

        if (RvArenaFlightOn() && records[at].flight == g_nRvFlights &&
            records[at].block == block && records[at].offset == offset) {
            memcpy(to, &records[at].record, sizeof(RvAsset));
            return records[at].got;
        }
        directory = block;
        got = xms_get(block, offset, to, count);
        xms_where(block, &handle, &place);
        RvArenaStick((unsigned int)(place + offset), (unsigned int)count);
        if (RvArenaFlightOn()) {
            records[at].flight = g_nRvFlights;
            records[at].block = block;
            records[at].offset = offset;
            records[at].got = got;
            memcpy(&records[at].record, to, sizeof(RvAsset));
        }
        return got;
    }
    if (block == directory && directory != 0) {
        unsigned handle;
        unsigned long place;
        int got = xms_get(block, offset, to, count);

        xms_where(block, &handle, &place);
        RvArenaStick((unsigned int)(place + offset), (unsigned int)count);
        return got;
    }
    return xms_get(block, offset, to, count);
}

/* The art the game brings into its memory in a flight (a comm's face, a
 * cockpit's piece first shown): read, then moved to its block, a buffer
 * at a time, as a ship's views are at a mission's start. In a flight
 * the read reads nothing here too: whole pages become the disc's, and
 * the parts of pages at an asset's two ends are noted to come later
 * (arena.c), so that bringing an asset in never waits for the drive.
 * Bytes the game takes from the buffer itself are read then. */
extern unsigned char rv_filebuf[1024];
int Ps1Read(int file, void *buffer, unsigned int size);
int Ps1DescriptorSkip(int file, int count, unsigned int *discByte);

static int g_bRvAboard;
int g_nRvRoom = -1;

/* --- a room at once, and sharper as the disc brings it ---
 *
 * A room's backdrop is a quarter megabyte and its people's pictures as
 * much again: seconds from the disc, in which the screen stood black
 * and the pointer still. Now nothing of a room's picture waits for the
 * drive. A row of the backdrop that is not in memory is drawn from a
 * small copy of the room (ROOMPRE.DAT, a quarter of its width and
 * height, 16 KB read as the room is entered), a person or a thing whose
 * picture is not there is left out of the rows it lacks, and such rows
 * are noted; the drive brings the pages meanwhile (arena.c's wants),
 * and some of the noted rows are drawn again each field until none is
 * left. The game's own loop runs all the while: the pointer moves, a
 * door can be clicked.
 *
 * The order things are asked of the disc in matters, a room's art being
 * more than the paged memory holds: what is brought first may be gone
 * by the time the rest is there. The people's and the things' pictures
 * come first (they are over many rows, and stay in use), over the small
 * copy; then the backdrop, whose rows are each drawn for good as they
 * come, with the people over them. (The other way round a row was
 * sharp, then the small copy again when the people over it came and
 * its page had gone.) */
#define RV_PREVIEW_STEP 4
#define RV_PREVIEW_W (SCR_W / RV_PREVIEW_STEP)
#define RV_PREVIEW_H (SCR_H / RV_PREVIEW_STEP)
#define RV_ROOM_AGAIN 40        /* rows drawn again in a field, at most */
#define RV_THINGS_FIRST 240     /* fields the backdrop waits for them, at most */
/* (the room's, and the one behind a face up close) */
static unsigned char g_abRvPreview[2][RV_PREVIEW_W * RV_PREVIEW_H];
static int g_bRvCloseBand;      /* the band being drawn is a close-up's */
static int g_bRvSoftBand;       /* the band being drawn is drawn without waiting */
static int g_bRvCloseMode;      /* the last band drawn was */
void RvArenaForgetWants(void);
void RvArenaAhead(int on);
static int g_nRvPreviewOf = -1;
/* A row's bits: drawn short of something (to be drawn again), its
 * backdrop the small copy's, a thing over it missing. */
#define RV_ROW_SHORT 1
#define RV_ROW_BACK 2
#define RV_ROW_THING 4
#define RV_ROW_WHOLE 8          /* the screen has it whole */
static unsigned char g_abRvRoomRow[SCR_H];
static int g_nRvRoomShort, g_nRvBackShort, g_nRvThingShort;
static int g_nRvRoomAt;
static int g_nRvRoomFirst = -1, g_nRvRoomEnd, g_nRvRoomTries;
static unsigned int g_nRvRoomSince;     /* the field the room was entered */

#define RV_SOFT_ROOM(code, missed) do { \
    jmp_buf jump_; \
    void *outer_; \
    if (setjmp(jump_) == 0) { \
        outer_ = RvArenaSoft(&jump_); \
        g_pRvSoftOuter = outer_; \
        code; \
        (void)RvArenaSoft(outer_); \
    } else { \
        (void)RvArenaSoft(g_pRvSoftOuter); \
        missed; \
    } \
} while (0)

static void RvRoomRows(int y0, int y1, int bit, int is)
{
    int row;

    for (row = y0 < 0 ? 0 : y0; row < y1 && row < SCR_H; row++)
        if (((g_abRvRoomRow[row] & bit) != 0) != (is != 0)) {
            int by = is ? 1 : -1;

            g_abRvRoomRow[row] ^= (unsigned char)bit;
            if (bit == RV_ROW_SHORT)
                g_nRvRoomShort += by;
            else if (bit == RV_ROW_BACK)
                g_nRvBackShort += by;
            else
                g_nRvThingShort += by;
        }
}

/* The game's word that a room has been entered (its hook for the
 * multiplayer layer, which this port has not). */
/* (the deck before a launch, below) */
static int g_nRvDeckShip = -1;      /* whose pictures the small copies are */
static int g_nRvDeckEyes;

void roomEntered_impl(uint16_t room)
{
    FILE *file;

    g_bRvAboard = 1;
    g_nRvRoom = room;
    memset(g_abRvRoomRow, 0, sizeof g_abRvRoomRow);
    g_nRvRoomShort = g_nRvBackShort = g_nRvThingShort = 0;
    g_nRvRoomSince = Ps1Fields();
    g_bRvCloseMode = 0;
    RvArenaForgetWants();
    RvArenaAhead(0);
    if (g_nRvPreviewOf == room && g_nRvDeckShip < 0)
        return;
    g_nRvDeckShip = -1;
    g_nRvDeckEyes = 0;
    g_nRvPreviewOf = -1;
    /* (the deck's pictures come with its fighter's: RvDeckLoad) */
    if (room == RV_R_DECK)
        return;
    file = fopen("ROOMPRE.DAT", "rb");
    if (file == 0)
        return;
    if (fseek(file, (long)room * (long)sizeof g_abRvPreview, SEEK_SET) == 0 &&
        fread(g_abRvPreview, 1, sizeof g_abRvPreview, file) ==
            sizeof g_abRvPreview)
        g_nRvPreviewOf = room;
    fclose(file);
}

/* The deck before a launch: the fighter, Kit in front of it, and her
 * eyes open or shut. Three pictures a megabyte and a half apart on the
 * disc, every band of the screen drawn from all three, and under them
 * the room's own backdrop that none of it shows: the drive went to and
 * fro for a minute, the launch music held on one chord meanwhile (its
 * next bars never had their turn at the drive). The disc has the three
 * put together, small (tools/rvdisc.py deck_previews, after the rooms
 * in ROOMPRE.DAT): read at once, and nothing else is read for the deck
 * at all. */

static int RvDeckPlate(unsigned asset)
{
    const RvDeck *deck;
    int ship;

    if (!g_bRvAboard || g_nRvRoom != RV_R_DECK || RvArenaFlightOn())
        return -1;
    deck = &dat_room(RV_R_DECK)->deck;
    for (ship = 0; ship < deck->nships && ship < RV_DECK_SHIPS; ship++)
        if (deck->ship[ship].plate == asset)
            return ship;
    return -1;
}

static int RvDeckLoad(int ship)
{
    FILE *file;

    if (g_nRvDeckShip == ship)
        return 1;
    g_nRvDeckShip = -1;
    g_nRvPreviewOf = -1;
    file = fopen("ROOMPRE.DAT", "rb");
    if (file == 0)
        return 0;
    if (fseek(file, (long)(dat_header()->nrooms + ship) *
                  (long)sizeof g_abRvPreview, SEEK_SET) == 0 &&
        fread(g_abRvPreview, 1, sizeof g_abRvPreview, file) ==
            sizeof g_abRvPreview)
        g_nRvDeckShip = ship;
    fclose(file);
    return g_nRvDeckShip == ship;
}

static int RvDeckOn(void)
{
    return g_bRvAboard && g_nRvRoom == RV_R_DECK && g_nRvDeckShip >= 0 &&
        !RvArenaFlightOn();
}

static void RvPreviewRow(int which, int row);

/* The deck's rows from its small picture, as a camera on the hangar
 * wall would show it (the user: "maybe you're viewing this from a
 * security camera"): lines lit and dark by turns, and the camera's name. A
 * picture this coarse is then what it is meant to be. */
static void RvDeckRows(int eyes, int y0, int y1)
{
    extern uint16_t g_awRvClut[256];
    unsigned int darkest = 0;
    unsigned int least = ~0U;
    unsigned int index;
    int row;

    for (index = 0; index < 256; index++) {
        unsigned int colour = g_awRvClut[index];
        unsigned int light = (colour & 31) + (colour >> 5 & 31) +
            (colour >> 10 & 31);

        if (light < least) {
            least = light;
            darkest = index;
        }
    }
    for (row = y0 < 0 ? 0 : y0; row < y1 && row < SCR_H; row++) {
        /* (two lines lit and two dark, a line of the small picture
         * each: one line and one would be a whole field of the
         * interlaced screen dark, and the picture would flicker) */
        if (row & 2)
            memset(vid_row(row), (int)darkest, SCR_W);
        else
            RvPreviewRow(eyes, row);
    }
    {
        extern int g_bRvSecondAsked;

        gfx_text(FONT_BODY, 14, 30,
                 g_bRvSecondAsked ? "DECK CAM 2  //  TWO PILOTS"
                 : Ps1PadConnected(1)
                 ? "DECK CAM 2  //  2ND PAD: START TO FLY THE WINGMAN"
                 : "DECK CAM 2",
                 RV_TEXT_GREY, y0, y1);
    }
    gfx_text(FONT_BODY, SCR_W - 14 - gfx_text_width(FONT_BODY, "REC"), 30,
             "REC", RV_TEXT_AMBER, y0, y1);
}

static int RvRoomSoft(void)
{
    return g_bRvAboard && !RvArenaFlightOn() && g_nRvPreviewOf == g_nRvRoom &&
        g_nRvRoom >= 0;
}

/* The pointer is not drawn into the picture but over the display
 * (video.c). Its image is taken from the game's own drawing of it, a
 * row at a time as the rows are drawn: on two grounds, and what is the
 * same on both is the pointer's. Until an image is whole the game
 * draws the pointer as it always did. */
#define RV_POINTER_W 32
#define RV_POINTER_H 22
void RvPointerImage(int which, const unsigned char *pixels,
                    const unsigned char *mask);
void RvPointerAt(int which, int x, int y, int on);
static struct {
    unsigned char pixels[RV_POINTER_H * RV_POINTER_W];
    unsigned char mask[RV_POINTER_H * RV_POINTER_W];
    unsigned int rows;      /* those taken */
    int have, dx, dy, high;
} g_astRvPointer[2];

static int RvPointerWhich(unsigned asset)
{
    const RvDatHeader __far *header = dat_header();

    return asset == header->ptr_arrow ? 0 : asset == header->ptr_door ? 1 : -1;
}

static void RvPointerSprite(int which, unsigned asset, int dx, int dy, int y0,
                            int y1)
{
    const RvAsset __far *record = dat_asset(asset);
    int wide = record->w, high = record->h;
    int x = record->x + dx, y = record->y + dy;
    int row;

    if (g_astRvPointer[which].have)
        return;
    gfx_sprite(asset, dx, dy, y0, y1);
    if (wide > RV_POINTER_W)
        wide = RV_POINTER_W;
    if (high > RV_POINTER_H)
        high = RV_POINTER_H;
    /* (only where all of it is on the screen) */
    if (x < 0 || x + wide > SCR_W || y < 0 || y + high > SCR_H)
        return;
    g_astRvPointer[which].dx = record->x;
    g_astRvPointer[which].dy = record->y;
    g_astRvPointer[which].high = high;
    for (row = y0 > y ? y0 : y; row < y1 && row < y + high; row++) {
        unsigned char kept[RV_POINTER_W], first[RV_POINTER_W];
        unsigned char *at = vid_row(row) + x;
        unsigned char *pixels =
            g_astRvPointer[which].pixels + (row - y) * RV_POINTER_W;
        unsigned char *mask =
            g_astRvPointer[which].mask + (row - y) * RV_POINTER_W;
        int column;

        memcpy(kept, at, (size_t)wide);
        memset(at, 0x00, (size_t)wide);
        gfx_sprite(asset, dx, dy, row, row + 1);
        memcpy(first, at, (size_t)wide);
        memset(at, 0xff, (size_t)wide);
        gfx_sprite(asset, dx, dy, row, row + 1);
        memset(pixels, 0, RV_POINTER_W);
        memset(mask, 0, RV_POINTER_W);
        for (column = 0; column < wide; column++)
            if (first[column] == at[column]) {
                pixels[column] = first[column];
                mask[column] = 1;
            }
        memcpy(at, kept, (size_t)wide);
        /* (as it was: with the pointer, until the image is whole) */
        gfx_sprite(asset, dx, dy, row, row + 1);
        g_astRvPointer[which].rows |= 1u << (row - y);
    }
    if (g_astRvPointer[which].rows == (1u << high) - 1u) {
        g_astRvPointer[which].have = 1;
        RvPointerImage(which, g_astRvPointer[which].pixels,
                       g_astRvPointer[which].mask);
        /* (once more without it) */
        vid_dirty(y, y + high);
    }
}

/* Where the pointer is, each time the game looks for rows to draw. */
static void RvPointerPlace(void)
{
    int which = g_scene.pointer ? 1 : 0;

    RvPointerAt(which, g_scene.px + g_astRvPointer[which].dx,
                g_scene.py + g_astRvPointer[which].dy,
                g_astRvPointer[which].have && !g_scene.hide_pointer &&
                !RvArenaFlightOn());
}

/* room.c marks the pointer's rows for drawing when it moves: not needed
 * once the pointer is over the display. */
void RvRoomDirty(int y0, int y1)
{
    if (g_astRvPointer[g_scene.pointer ? 1 : 0].have &&
        !g_scene.hide_pointer && y0 == g_scene.py - 2 &&
        y1 == g_scene.py + 20)
        return;
    vid_dirty(y0, y1);
}

/* One of the room's pictures over the rows: whole if it is there; else
 * a row at a time, so that the rows that are there are drawn and each
 * of the others asks for its own page (left at the first, one page
 * came for every time the rows were drawn). */
enum { RV_THING_IMAGE, RV_THING_IMAGE_DITHER, RV_THING_SPRITE,
       RV_THING_SPRITE_DITHER };

static void RvRoomThingRows(int kind, unsigned asset, int x, int y, int y0,
                            int y1, int which)
{
    switch (kind) {
    case RV_THING_IMAGE: gfx_image(asset, x, y, y0, y1); break;
    case RV_THING_IMAGE_DITHER:
        gfx_image_dither(asset, x, y, y0, y1, which);
        break;
    case RV_THING_SPRITE: gfx_sprite(asset, x, y, y0, y1); break;
    default: gfx_sprite_dither(asset, x, y, y0, y1, which); break;
    }
}

static void RvRoomThing(int kind, unsigned asset, int x, int y, int y0,
                        int y1, int which)
{
    volatile int row;
    volatile int missed = 0;

    if (!RvRoomSoft()) {
        RvRoomThingRows(kind, asset, x, y, y0, y1, which);
        return;
    }
    RV_SOFT_ROOM(RvRoomThingRows(kind, asset, x, y, y0, y1, which),
                 missed = 1);
    if (!missed)
        return;
    for (row = y0; row < y1; row++) {
        missed = 0;
        RV_SOFT_ROOM(RvRoomThingRows(kind, asset, x, y, row, row + 1, which),
                     missed = 1);
        if (missed) {
            RvRoomRows(row, row + 1, RV_ROW_SHORT, 1);
            RvRoomRows(row, row + 1, RV_ROW_THING, 1);
        }
    }
    /* (gfx.c draws a stippled sprite by a switch it sets and clears
     * round the drawing: left in the middle, the switch stayed set and
     * every sprite after was stippled. A stippled drawing of no rows
     * clears it.) */
    if (kind == RV_THING_SPRITE_DITHER)
        gfx_sprite_dither(asset, x, y, 0, 0, 0);
}

static void RvPreviewRow(int which, int row)
{
    const unsigned char *from =
        g_abRvPreview[which] + (row / RV_PREVIEW_STEP) * RV_PREVIEW_W;
    unsigned char *to = vid_row(row);
    int at;

    for (at = 0; at < RV_PREVIEW_W; at++) {
        unsigned char pixel = from[at];

        to[0] = pixel;
        to[1] = pixel;
        to[2] = pixel;
        to[3] = pixel;
        to += RV_PREVIEW_STEP;
    }
}

/* A face up close (game.c's talk_full): behind it a blurred picture of
 * the room, a quarter megabyte that took seconds to come before a word
 * was said. The small copy of it is drawn, which for a blurred picture
 * is all but the same, and the disc is not asked for it at all; the
 * face, its eyes and its mouth come as a room's people do. */
/* game.c's one block: the picture behind Kit after a flight, the
 * fighter's plate with its damage, kept whole so that it can slide into
 * place: 296 KB that is written to, so none of it can be left on the
 * disc, in a console with some 430 KB for all the game's blocks (a
 * test build, with less, was out of memory right after it landed).
 * Without the block the game draws the plate where it stands, as it
 * does on a machine with no memory to spare. */
XmsBlock RvGameAlloc(unsigned long bytes, int level)
{
    (void)bytes;
    (void)level;
    return 0;
}

void RvGameImage(unsigned asset, int x, int y, int y0, int y1)
{
    int row;
    int ship = RvDeckPlate(asset);


    if (ship >= 0 && x == 0 && y == 0 && RvDeckLoad(ship)) {
        RvDeckRows(g_nRvDeckEyes, y0, y1);
        return;
    }

    if (RvRoomSoft() && x == 0 && y == 0 &&
        asset == dat_room((unsigned)g_nRvRoom)->closeup_back) {
        for (row = y0 < 0 ? 0 : y0; row < y1 && row < SCR_H; row++)
            RvPreviewRow(1, row);
        g_bRvCloseBand = 1;
        g_bRvSoftBand = 1;
        RvRoomRows(y0, y1, RV_ROW_THING, 0);
        if (!g_bRvCloseMode) {
            /* (from the room to a face: the room's pages are not
             * wanted now) */
            g_bRvCloseMode = 1;
            RvArenaForgetWants();
            memset(g_abRvRoomRow, 0, sizeof g_abRvRoomRow);
            g_nRvRoomShort = g_nRvBackShort = g_nRvThingShort = 0;
        }
        return;
    }
    if (!g_bRvCloseBand) {
        gfx_image(asset, x, y, y0, y1);
        return;
    }
    /* (the eyes and the mouth: only over rows of the face that are
     * there, not by themselves on the backdrop) */
    for (row = y0 < 0 ? 0 : y0; row < y1 && row < SCR_H; row++)
        if ((g_abRvRoomRow[row] & RV_ROW_THING) == 0)
            RvRoomThing(RV_THING_IMAGE, asset, x, y, row, row + 1, 0);
}

void RvGameSprite(unsigned asset, int dx, int dy, int y0, int y1)
{
    if (RvDeckOn()) {
        const RvDeck *deck = &dat_room(RV_R_DECK)->deck;

        /* (Kit is in the small pictures; her eyes say which of them) */
        if (asset == deck->front)
            return;
        if (asset == deck->clip_first[0] || asset == deck->clip_first[0] + 1U) {
            int eyes = asset != deck->clip_first[0];

            g_nRvDeckEyes = eyes;
            RvDeckRows(eyes, y0, y1);
            return;
        }
    }
    if (g_bRvCloseBand)
        RvRoomThing(RV_THING_SPRITE, asset, dx, dy, y0, y1, 0);
    else
        gfx_sprite(asset, dx, dy, y0, y1);
}

void RvRoomImage(unsigned asset, int x, int y, int y0, int y1)
{
    volatile int row;
    volatile int missed;
    int waits;

    /* (the deck's own backdrop: all of it is under the fighter's) */
    if (g_bRvAboard && g_nRvRoom == RV_R_DECK && !RvArenaFlightOn() &&
        asset == dat_room(RV_R_DECK)->back)
        return;
    if (!RvRoomSoft() || asset != dat_room((unsigned)g_nRvRoom)->back ||
        x != 0 || y != 0) {
        RvRoomThing(RV_THING_IMAGE, asset, x, y, y0, y1, 0);
        return;
    }
    /* The backdrop: a band's drawing begins with it, so its rows'
     * things are counted afresh. A row at a time: each that is there is
     * drawn, each that is not is the small copy's and (once the things
     * are in) asks for its page. */
    if (g_bRvCloseMode) {
        /* (back from a face to the room) */
        g_bRvCloseMode = 0;
        RvArenaForgetWants();
        memset(g_abRvRoomRow, 0, sizeof g_abRvRoomRow);
        g_nRvRoomShort = g_nRvBackShort = g_nRvThingShort = 0;
        g_nRvRoomSince = Ps1Fields();
    }
    waits = g_nRvThingShort != 0 &&
        Ps1Fields() - g_nRvRoomSince < RV_THINGS_FIRST;
    g_bRvSoftBand = 1;
    RvRoomRows(y0, y1, RV_ROW_THING, 0);
    for (row = y0; row < y1; row++) {
        missed = waits;
        if (!missed)
            RV_SOFT_ROOM(gfx_image(asset, 0, 0, row, row + 1), missed = 1);
        if (missed) {
            RvPreviewRow(0, row);
            RvRoomRows(row, row + 1, RV_ROW_SHORT, 1);
        }
        RvRoomRows(row, row + 1, RV_ROW_BACK, missed);
    }
}

void RvRoomImageDither(unsigned asset, int x, int y, int y0, int y1,
                       int which)
{
    RvRoomThing(RV_THING_IMAGE_DITHER, asset, x, y, y0, y1, which);
}

void RvRoomSprite(unsigned asset, int dx, int dy, int y0, int y1)
{
    int which = RvPointerWhich(asset);

    if (which >= 0) {
        RvPointerSprite(which, asset, dx, dy, y0, y1);
        return;
    }
    RvRoomThing(RV_THING_SPRITE, asset, dx, dy, y0, y1, 0);
}

void RvRoomSpriteDither(unsigned asset, int dx, int dy, int y0, int y1,
                        int which)
{
    RvRoomThing(RV_THING_SPRITE_DITHER, asset, dx, dy, y0, y1, which);
}

/* A band is drawn and about to go to the screen. A row that lacked
 * something this time, but is whole on the screen from the time before,
 * is left as the screen has it: the room's art is more than the memory
 * holds, so what a turning head or a changed label has drawn again may
 * have gone back to the disc, and the row went to the small copy, or
 * the pilot in the chair vanished, until it came. Now the change shows
 * when its pages are there, and nothing else happens meanwhile. (The
 * pointer is not in the picture, video.c, so what is read back is the
 * room as it was.) */
void RvScreenRead(unsigned int offset, unsigned char *pixels,
                  unsigned int length);

static void RvRoomBandEnd(void)
{
    int y0, y1, row, lacks;

    if (g_nRvPass != RV_PASS_NONE || !RvRoomSoft() || !vid_run(&y0, &y1))
        return;
    if (!g_bRvSoftBand) {
        /* (another picture, drawn the old way: the chalkboard, Kit's
         * plate. Its rows are what they are.) */
        RvArenaForgetWants();
        RvRoomRows(y0, y1, RV_ROW_SHORT, 0);
        RvRoomRows(y0, y1, RV_ROW_BACK, 0);
        RvRoomRows(y0, y1, RV_ROW_THING, 0);
        for (row = y0 < 0 ? 0 : y0; row < y1 && row < SCR_H; row++)
            g_abRvRoomRow[row] = 0;
        return;
    }
    /* (The band's rows together: a caption with some of its rows new
     * and some old is not to be read.) */
    lacks = 0;
    for (row = y0 < 0 ? 0 : y0; row < y1 && row < SCR_H; row++)
        if ((g_abRvRoomRow[row] & (RV_ROW_BACK | RV_ROW_THING)) != 0 &&
            (g_abRvRoomRow[row] & RV_ROW_WHOLE) != 0)
            lacks = 1;
    for (row = y0 < 0 ? 0 : y0; row < y1 && row < SCR_H; row++) {
        if ((g_abRvRoomRow[row] & RV_ROW_WHOLE) != 0) {
            if (lacks) {
                RvScreenRead((unsigned int)row * SCR_W, vid_row(row), SCR_W);
                RvRoomRows(row, row + 1, RV_ROW_SHORT, 1);
            }
        } else if ((g_abRvRoomRow[row] & (RV_ROW_BACK | RV_ROW_THING)) == 0)
            g_abRvRoomRow[row] |= RV_ROW_WHOLE;
    }
}

/* The game asks for the next rows to draw: when it has none left, some
 * of those drawn short, once a field. */
int RvRoomDirtyBand(int *y0, int *y1)
{
    static unsigned int field;
    int first, end;

    RvPointerPlace();
    g_bRvCloseBand = 0;
    g_bRvSoftBand = 0;
    if (vid_dirty_band(y0, y1))
        return 1;
    if (g_nRvRoomShort == 0 || RvArenaFlightOn() || Ps1Fields() == field)
        return 0;
    field = Ps1Fields();
    RvArenaIdle();
#ifdef PS1_BOT
    if (field % 30 == 0)
        printf("RV: room: %d rows short, %d the backdrop's, %d things'\n",
               g_nRvRoomShort, g_nRvBackShort, g_nRvThingShort);
#endif
    /* The same rows again until they are whole (or a second and a half
     * has gone): their pages are then the only ones asked for, and are
     * used as they come. Going round all the short rows in turn, each
     * band's pages put the last band's out before it was drawn again,
     * and on a slow drive a changed caption never showed. */
    first = g_nRvRoomAt;
    /* (Only rows the screen has whole, which are left as they are
     * meanwhile. A room coming in for the first time goes round all its
     * rows, whose pages then lie one after another on the disc: a band
     * at a time, the drive went to each of its pictures in turn, five
     * moves a second, and a room was three times as long coming.) */
    if ((g_abRvRoomRow[first] & RV_ROW_SHORT) != 0 &&
        (g_abRvRoomRow[first] & RV_ROW_WHOLE) != 0 &&
        first == g_nRvRoomFirst && g_nRvRoomTries < 90)
        g_nRvRoomTries++;
    else {
        if (first == g_nRvRoomFirst)
            first = g_nRvRoomEnd < SCR_H ? g_nRvRoomEnd : 0;
        while ((g_abRvRoomRow[first] & RV_ROW_SHORT) == 0)
            first = first + 1 < SCR_H ? first + 1 : 0;
        g_nRvRoomTries = 0;
    }
    for (end = first; end < SCR_H && end - first < RV_ROOM_AGAIN &&
         (g_abRvRoomRow[end] & RV_ROW_SHORT) != 0; end++)
        ;
    RvRoomRows(first, end, RV_ROW_SHORT, 0);
    g_nRvRoomAt = g_nRvRoomFirst = first;
    g_nRvRoomEnd = end;
    vid_dirty(first, end);
    return vid_dirty_band(y0, y1);
}

static void RvDatReal(void)
{
    if (g_stRvUnread.buffer != 0) {
        void *buffer = (void *)g_stRvUnread.buffer;

        g_stRvUnread.buffer = 0;
        lseek(g_stRvUnread.file, -(long)g_stRvUnread.count, 1);
        (void)Ps1Read(g_stRvUnread.file, buffer, g_stRvUnread.count);
    }
}

int RvDatRead(int fd, void *buffer, unsigned int count)
{
    unsigned int discByte;
    int skipped;

    RvDatReal();
    /* (aboard ship too, once the first room is entered: a room's
     * backdrop is a quarter megabyte, which was read into a buffer,
     * copied to the paged memory and, that memory being smaller than a
     * room's art, partly read again) */
    if ((!RvArenaFlightOn() && !g_bRvAboard) || buffer != rv_filebuf)
        return Ps1Read(fd, buffer, count);
    skipped = Ps1DescriptorSkip(fd, (int)count, &discByte);
    if (skipped < 0)
        return Ps1Read(fd, buffer, count);
    g_stRvUnread.buffer = buffer;
    g_stRvUnread.count = (unsigned int)skipped;
    g_stRvUnread.discByte = discByte;
    g_stRvUnread.file = fd;
    return skipped;
}

int RvDatPut(unsigned short block, unsigned long offset, const void *source,
             unsigned long count)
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
        if (done != count)
            RvArenaFillLater((unsigned int)(place + offset) + done,
                             (unsigned int)count - done,
                             g_stRvUnread.discByte + done);
        return 1;
    }
    RvDatReal();
    return xms_put(block, offset, source, count);
}

void *RvDatCopy(void *to, const void *from, size_t count)
{
    if (g_stRvUnread.buffer != 0 && from == g_stRvUnread.buffer)
        RvDatReal();
    return memcpy(to, from, count);
}

/* A ship's size on the screen, asked when the frame's ships are put in
 * order: it reads the record of the view the ship now shows, which may
 * be on the disc. Then the size and place it had the frame before
 * serve (the ship not drawn if it had none), and the record comes in
 * meanwhile. */
#define RV_SIZES 24
static struct {
    int set;
    long size;
    LfPlace place;
} g_astRvSize[RV_SIZES];

long RvShipSize(int set, const LfVec *rel, const LfBasis *cam,
                const LfBasis *ship, int scale256, LfPlace *p)
{
    long size = 0;
    int missed = 0;
    int at = (unsigned int)set % RV_SIZES;

    if (RvStepSkipped()) {
        memset(p, 0, sizeof *p);
        return 0;
    }

    RV_SOFT_STEP(size = ships_size_of(set, rel, cam, ship, scale256, p),
                 missed = 1);
    if (!missed) {
        g_astRvSize[at].set = set + 1;
        g_astRvSize[at].size = size;
        g_astRvSize[at].place = *p;
        return size;
    }
    if (g_astRvSize[at].set == set + 1) {
        *p = g_astRvSize[at].place;
        return g_astRvSize[at].size;
    }
    memset(p, 0, sizeof *p);
    return 0;
}

int RvShipDrawn(int set, int how, const LfVec *rel, const LfBasis *cam,
                const LfBasis *ship, int scale256, LfPlace *p, int *nb,
                int *nh)
{
    int drawn = 0;

    RV_SOFT_STEP(drawn = ships_drawn(set, how, rel, cam, ship, scale256, p,
                                     nb, nh),
                 drawn = 0);
    return drawn;
}

/* --- the game's sprintf ---
 *
 * The library's vsprintf takes a string's precision ("%.120s": at most
 * 120 characters) for a width and pads to it, so a pilot's line in a
 * room ("Kestrel: " and the words) came with a hundred blanks before
 * its words, wrapped over rows below the screen and was cut off after
 * the first few. The conversions are done here: a string with its width
 * and precision as C has them, the rest one at a time by the library. */
int __real_vsprintf(char *to, const char *format, va_list arguments);

#ifdef PS1_BOT
/* The steady clock of a test (seed=N on the disc's line; files.c): the
 * game's clock of 240 ticks a second moves by a frame's time at each
 * frame shown and by a little at each reading, so that a wait for a
 * time to come ends; none of it is the console's time. A flight is
 * then the same flight in a build that draws faster or slower. (The
 * music keeps the real clock: it only watches the game.) */
#define RV_STEADY_FRAME 10U     /* ticks: 24 frames a second, a flight's usual */
#define RV_STEADY_READINGS 256U /* readings a tick */
static unsigned long g_nRvSteadyTicks;
static unsigned int g_nRvSteadyReadings;

void RvSteadyFrame(void)
{
    g_nRvSteadyTicks += RV_STEADY_FRAME;
}

unsigned long __real_clock240(void);

unsigned long __wrap_clock240(void)
{
    extern int g_bPs1Seeded;

    if (!g_bPs1Seeded)
        return __real_clock240();
    if (++g_nRvSteadyReadings >= RV_STEADY_READINGS) {
        g_nRvSteadyReadings = 0;
        g_nRvSteadyTicks++;
    }
    return g_nRvSteadyTicks;
}
#endif

int __wrap_vsprintf(char *to, const char *format, va_list arguments)
{
    char *out = to;

    while (*format != '\0') {
        char spec[24];
        unsigned int length = 0;
        int left = 0, width = 0, precision = -1;
        const char *from;

        if (*format != '%') {
            *out++ = *format++;
            continue;
        }
        from = format++;
        if (*format == '%') {
            *out++ = *format++;
            continue;
        }
        while (*format == '-' || *format == '+' || *format == ' ' ||
               *format == '#' || *format == '0') {
            if (*format == '-')
                left = 1;
            format++;
        }
        if (*format == '*') {
            width = va_arg(arguments, int);
            format++;
        } else
            while (*format >= '0' && *format <= '9')
                width = width * 10 + (*format++ - '0');
        if (*format == '.') {
            format++;
            precision = 0;
            if (*format == '*') {
                precision = va_arg(arguments, int);
                format++;
            } else
                while (*format >= '0' && *format <= '9')
                    precision = precision * 10 + (*format++ - '0');
        }
        while (*format == 'l' || *format == 'h')
            format++;
        if (*format == '\0')
            break;
        if (*format == 's') {
            const char *text = va_arg(arguments, const char *);
            int count = 0, pad;

            if (text == 0)
                text = "(null)";
            while (text[count] != '\0' && (precision < 0 || count < precision))
                count++;
            pad = width > count ? width - count : 0;
            if (!left)
                while (pad-- > 0)
                    *out++ = ' ';
            memcpy(out, text, (size_t)count);
            out += count;
            if (left)
                while (pad-- > 0)
                    *out++ = ' ';
            format++;
            continue;
        }
        /* (any other: as written, by the library, its argument a word) */
        format++;
        length = (unsigned int)(format - from);
        if (length >= sizeof spec) {
            memcpy(out, from, length);
            out += length;
            continue;
        }
        memcpy(spec, from, length);
        spec[length] = '\0';
        {
            va_list one;
            unsigned int word = va_arg(arguments, unsigned int);
            int made;

            /* (a list of the one word: the library reads it from the
             * stack as it would the caller's) */
            one = (va_list)&word;
            made = __real_vsprintf(out, spec, one);
            if (made > 0)
                out += made;
        }
    }
    *out = '\0';
    return (int)(out - to);
}
