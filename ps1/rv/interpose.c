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
                RvTimesReport();
                if (frames % 512 == 0)
                    RvProfileReport();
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
    unsigned int before = RvScanLines();
    int pass = g_nRvPassNow == 2 ? 1 : g_nRvPassNow == 1 ? 2 : 0;
#endif

    g_wRvGetBlock = block;
    g_dwRvGetOffset = offset;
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
unsigned int g_anRvGets[3][3];
void scene_draw(void);
/* A test build's times, in scan lines: the passes whole, and the bands'
 * part of each. */
#ifdef PS1_BOT
enum { RV_T_MARKS, RV_T_COCKPIT, RV_T_COCKPIT_BAND, RV_T_WORLD,
       RV_T_WORLD_BAND, RV_T_PICTURE, RV_T_WAIT, RV_T_STARS, RV_T_BEGIN,
       RV_T_BASE, RV_T_SPRITES, RV_T_PANEL, RV_T_MFD, RV_T_FRAME,
       RV_T_LOGIC, RV_T_COUNT };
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
    g_pstRvState = state;
    cockpit_dirty(state);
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
void RvFlip(void)
{
    int y0, y1;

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

                if (top < end)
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

static void RvDrawRects(void)
{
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
    RV_TIME(RV_T_COCKPIT, scene_draw());
}

static void RvRefreshRects(void)
{
    const RvCockpit *cockpit = cockpit_record();
    int view = g_nRvView;
    unsigned int picture = g_anRvPictures[view]++;

    if (cockpit == 0 || cockpit_is_external()) {
        g_abRvRadarDue[view] = g_abRvScreensDue[view] = 0;
        g_anRvQueued[view] = 0;
        return;
    }
    g_stRvRects.queued = 0;
    if (g_abRvRadarDue[view] && (picture & 1)) {
        g_abRvRadarDue[view] = 0;
        g_stRvRects.count = 1;
        g_stRvRects.mfds = 0;
        g_stRvRects.slot[0] = RV_SLOT_RADAR;
        g_stRvRects.rect[0].x = cockpit->radar_x - cockpit->radar_r;
        g_stRvRects.rect[0].y = cockpit->radar_y - cockpit->radar_r;
        g_stRvRects.rect[0].w = 2 * cockpit->radar_r + 1;
        g_stRvRects.rect[0].h = 2 * cockpit->radar_r + 1;
        RvDrawRects();
    }
    if (g_abRvScreensDue[view] && picture % 3 == 0) {
        int index;

        g_stRvRects.count = 0;
        g_stRvRects.mfds = 1;
        for (index = 0; index < 2; index++)
            if (g_abRvScreensDue[view] >> index & 1) {
                g_stRvRects.slot[g_stRvRects.count] = RV_SLOT_SCREEN + index;
                g_stRvRects.rect[g_stRvRects.count++] = cockpit->mfd[index];
            }
        g_abRvScreensDue[view] = 0;
        RvDrawRects();
    }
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
            return;
        }
        g_stRvRects.queued = 1;
        RvDrawRects();
        if (g_stRvRects.queued) {
            /* (not drawn after all: back in the queue as they were) */
            int at = 0;

            for (index = 0; index < g_anRvQueued[view]; index++)
                if (queue[index].w == 0)
                    queue[index] = g_stRvRects.rect[at++];
            g_stRvRects.queued = 0;
        }
    }
}

static void RvSparsePicture(void)
{
    const short *extents = 0;
    int top = 0, rows = SCR_H;
    int y0, y1;
    int left = RV_COCKPIT_ROWS;

    g_nRvShipFrame++;
    RvArenaIdle();
    RV_TIME(RV_T_BEGIN, RvSparseBegin());
    /* Rows the game's other units have marked (the pointer's, a
     * message's): the cockpit's to draw, like those its own units mark. */
    g_nRvPass = RV_PASS_MARKS;
    RV_TIME(RV_T_MARKS, scene_draw());
    RvRefreshRects();
    g_nRvPass = RV_PASS_COCKPIT;
    /* (a view begins: all of the cockpit at once, waiting for what of
     * it is on the disc) */
    if (RvSparseCockpitPending() >= RV_COCKPIT_ALL) {
        left = SCR_H;
        g_bRvCockpitWaits = 1;
    }
    /* (a run of whole tiles within one of the game's bands) */
    while (left > 0 && RvSparseCockpitRows(&y0, &y1, left < 96 ? left : 96)) {
        left -= y1 - y0;
        vid_dirty(y0, y1);
        RV_TIME(RV_T_COCKPIT, scene_draw());
    }
    g_bRvCockpitWaits = 0;
    if (cockpit_record() != 0)
        extents = cockpit_extents(&top, &rows);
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
        RV_TIME(RV_T_PICTURE, RvSparsePicture());
    else
        scene_draw();
}

/* The game steps its world once a frame, thirty frames a second on the
 * PC it was made for. Here a frame's picture can take longer than a
 * thirtieth, so a step whose time is already past goes without one: the
 * world keeps its pace and the picture comes as often as it can. */
#define RV_STEP_LINES (RV_LINES_A_SECOND / 30)
#define RV_MOST_SKIPPED 8

void RvFlightPicture(void)
{
    static unsigned int due;
    static int skipped;
    unsigned int now = RvScanLines();

    /* The second player's picture goes with the first's. */
    if (RvSplitSecondPass()) {
        RvPicture();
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

        g_anRvTime[RV_T_FRAME] += now - last;
        last = now;
    }
#endif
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
    RV_TIME(RV_T_WAIT,
            while ((int)(RvScanLines() - due) < 0)
                RvPump());
    due += RV_STEP_LINES;
    g_bRvFramePictured = 1;
    RvPicture();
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
    RV_TIMED(14, logic_frame());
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
