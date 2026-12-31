/* A flight's picture, the console's way. The game draws every pixel of
 * every frame into a band of rows and moves the band to the screen: a
 * quarter of a megabyte a frame, three frames in ten of which the console
 * has no time for. Nearly all of it is the same as the frame before, or
 * black. So in flight the picture is two layers, and only what changes
 * of each goes to video memory:
 *
 *   the cockpit, kept as a texture and on the display with its pixels'
 *   mask bits set. The game says which rows of it changed; those are
 *   drawn by the game without the world behind, a few a frame, and of
 *   them only the tiles (32 by 8 pixels) that differ from what is shown
 *   are sent;
 *
 *   the world seen through it. The game draws it over an empty band, and
 *   the blocks of the band that have anything in them, or had in the
 *   frame before, are sent and drawn where the mask bit is clear: under
 *   the cockpit. The stars are dots of the GPU's own.
 *
 * The band is left empty again each time. */
#include <psxgpu.h>

#include <stdio.h>
#include <string.h>

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

#define RV_TILE_WIDTH 32
#define RV_TILE_ROWS 8
#define RV_TILES_ACROSS (RV_SCREEN_WIDTH / RV_TILE_WIDTH)
#define RV_TILES_DOWN (RV_SCREEN_HEIGHT / RV_TILE_ROWS)
#define RV_TILE_WORDS (RV_TILE_WIDTH / 4)
#define RV_ROW_WORDS (RV_SCREEN_WIDTH / 4)

/* What waits for the GPU: the pixels on their way to video memory and
 * the drawing that follows them. Both are read by the GPU's queue after
 * the calls return, so neither is used again before the queue is empty. */
#define RV_STAGE_BYTES 24576
#define RV_LIST_WORDS 3072
#define RV_MOST_STARS 400
#define RV_STAR_WORDS (RV_MOST_STARS * 2 * 2 + 4)

#define RV_E6_PLAIN 0xe6000000u
#define RV_E6_SET 0xe6000001u       /* the cockpit: its pixels marked */
#define RV_E6_CHECK 0xe6000002u     /* the world: where none is marked */

static uint32_t g_adwRvStage[RV_STAGE_BYTES / 4];
static unsigned int g_nRvStaged;
static uint32_t g_adwRvList[RV_LIST_WORDS];
static unsigned int g_nRvListed;
static unsigned int g_nRvListSent;
static uint32_t g_adwRvStarList[RV_STAR_WORDS];
static unsigned int g_nRvStarListed;
static unsigned int g_nRvPage;      /* the texture page the list has set */

static int g_bRvSparse;
static int g_bRvRepaint[2];
static int g_abRvStale[2];   /* nothing of the cockpit is on the screen yet */
/* Each view's cockpit as shown: a tile's pixels and which of them are
 * clear, as sums. */
static uint32_t g_adwRvTile[2][RV_TILES_DOWN * RV_TILES_ACROSS];
static uint32_t g_adwRvClear[2][RV_TILES_DOWN * RV_TILES_ACROSS];
/* The cockpit's rows the game has changed and the port not yet drawn,
 * a tile's rows each. */
static unsigned char g_abRvPending[2][RV_TILES_DOWN];
static int g_anRvCursor[2];
/* The world as shown: a bit a block of each row. */
static uint32_t g_adwRvShown[2][RV_SCREEN_HEIGHT];
/* Rows the game drew outside the opening too (the cockpit's sparks). */
static unsigned char g_abRvWide[RV_SCREEN_HEIGHT];
/* Where the game has drawn since the band was last empty: a first and an
 * end column for each row (RvSparseTouch). The console's memory is slow
 * to read, and looking through a whole band for what is in it costs more
 * than drawing it did; the game's lowest drawing calls say where they
 * write (interpose.c), and only that is looked through. */
static uint16_t g_awRvFrom[RV_SCREEN_HEIGHT];
static uint16_t g_awRvTo[RV_SCREEN_HEIGHT];
static unsigned int g_nRvPictures;
/* The stars: the frame's, and those on the display. */
typedef struct {
    short x, y;
    unsigned char colour;
} RvStar;
static RvStar g_astRvStar[RV_MOST_STARS];
static int g_nRvStarsOwn;     /* the frame's own stars among them: the first */
static int g_nRvStars;
static RvStar g_astRvStarShown[2][RV_MOST_STARS];
static int g_anRvStarsShown[2];
static int g_bRvStarsMoved;
/* The opening, for the world's bands. */
static const short *g_pnRvExtents;
static int g_nRvExtentTop, g_nRvExtentRows;

unsigned int g_nRvSparseBytes, g_nRvSparseLoads, g_nRvSparseTiles;

/* rvps1.h's views. */
extern int g_nRvViews, g_nRvView;
extern uint16_t g_awRvClut[256];
extern int g_bRvClutChanged;

/* (The SDK's DrawBuffer hands its queue the wrong arguments; this is
 * what it means.) */
static void RvDrawBuffer(const uint32_t *words, unsigned int count)
{
    /* (the queue holds sixteen and turns the seventeenth away) */
    while (EnqueueDrawOp((void (*)())DrawBuffer2, (uint32_t)words, count,
                         0) < 0)
        ;
}

/* The GPU's mask mode holds for pixels sent to video memory too: a list
 * starts with the mode its drawing wants and ends with none, so what is
 * sent between lists arrives as it is. */
static uint32_t g_dwRvMode;

static void RvSendList(void)
{
    if (g_nRvListed > g_nRvListSent) {
        g_adwRvList[g_nRvListed++] = RV_E6_PLAIN;
        RvDrawBuffer(g_adwRvList + g_nRvListSent, g_nRvListed - g_nRvListSent);
        g_nRvListSent = g_nRvListed;
    }
}

/* Everything queued, done; the room is all free again. */
static void RvSettle(void)
{
    RvSendList();
#ifdef PS1_BOT
    {
        unsigned int before = RvScanLines();
        int left = DrawSync(0);
        unsigned int took = RvScanLines() - before;

        if (took > 100)
            printf("RV: sparse: DrawSync %d took %u lines, %u staged, %u "
                   "listed\n", left, took, g_nRvStaged, g_nRvListed);
    }
#else
    DrawSync(0);
#endif
    g_nRvStaged = 0;
    g_nRvListed = g_nRvListSent = 0;
}

static uint32_t *RvList(unsigned int words)
{
    uint32_t *list;

    if (g_nRvListed + words + 2 > RV_LIST_WORDS)
        RvSettle();
    if (g_nRvListed == g_nRvListSent)
        g_adwRvList[g_nRvListed++] = g_dwRvMode;
    list = g_adwRvList + g_nRvListed;
    g_nRvListed += words;
    return list;
}

static void RvListMode(uint32_t mode)
{
    RvSendList();
    g_dwRvMode = mode;
}

/* Rows as the display has them: one for one, or a view's every other
 * row. */
static void RvForgetRects(int view, int first, int end);

/* With two players each has the middle half of the picture, side by
 * side at its true size: columns RV_SIDE_LEFT to RV_SIDE_LEFT +
 * RV_SIDE_WIDTH of every row, at the left or the right of the screen.
 * What lies outside is not sent or shown. A view's cockpit is kept in
 * video memory beside the other's. */
#define RV_SIDE_LEFT 160
#define RV_SIDE_WIDTH 320
#define RV_SIDE_BLOCKS 0x00007fe0u     /* its 32-pixel blocks, 5 to 14 */

static int RvSide(void)
{
    return g_nRvViews == 2;
}

static int RvStep(void)
{
    return 1;
}

static int RvDisplayRow(int row)
{
    return RV_SPARSE_TOP + row;
}

static int RvCockpitRow(int row)
{
    return row;
}

static int RvScratchRow(void)
{
    return RV_SCREEN_HEIGHT;
}

/* X and WIDTH kept to what the view shows: 0 when nothing is left. */
static int RvClip(int *x, int *width)
{
    if (RvSide()) {
        if (*x < RV_SIDE_LEFT) {
            *width -= RV_SIDE_LEFT - *x;
            *x = RV_SIDE_LEFT;
        }
        if (*x + *width > RV_SIDE_LEFT + RV_SIDE_WIDTH)
            *width = RV_SIDE_LEFT + RV_SIDE_WIDTH - *x;
    }
    return *width > 0;
}

/* The picture's column X on the screen, and in a view's texture. */
static int RvShowX(int x)
{
    return RvSide() ? g_nRvView * RV_SIDE_WIDTH + x - RV_SIDE_LEFT : x;
}

/* A piece of a texture drawn one for one: X, WIDTH in pixels, the
 * texture's row VRAMROW; in pieces that stay within a texture page. */
static void RvListSpriteAt(int show, int texel, int base, int displayRow,
                           int width, int rows, int vramRow,
                           unsigned int clut)
{
    while (width > 0) {
        int page = texel >> 8;
        int count = ((page + 1) << 8) - texel;
        unsigned int tpage = getTPage(1, 0, base + page * 128,
                                      vramRow & 256);
        uint32_t *list;

        if (count > width)
            count = width;
        if (tpage != g_nRvPage) {
            list = RvList(1);
            /* (drawing on the field shown, no dither) */
            *list = 0xe1000400u | tpage;
            g_nRvPage = tpage;
        }
        list = RvList(4);
        list[0] = 0x65808080u;
        list[1] = ((uint32_t)(uint16_t)displayRow << 16) | (uint16_t)show;
        list[2] = (clut << 16) | ((uint32_t)(vramRow & 255) << 8) |
            (uint32_t)(texel & 255);
        list[3] = ((uint32_t)rows << 16) | (uint32_t)count;
        texel += count;
        show += count;
        width -= count;
    }
}

static void RvListSprite(int x, int displayRow, int width, int rows,
                         int vramRow, unsigned int clut)
{
    if (RvClip(&x, &width))
        RvListSpriteAt(RvShowX(x), RvShowX(x), RV_SPARSE_X, displayRow,
                       width, rows, vramRow, clut);
}

/* A black box on the screen, of the picture's columns. */
static void RvListBlack(int x, int displayRow, int width, int rows)
{
    if (RvClip(&x, &width)) {
        uint32_t *list = RvList(3);

        list[0] = 0x60000000u;
        list[1] = ((uint32_t)(uint16_t)displayRow << 16) |
            (uint16_t)RvShowX(x);
        list[2] = ((uint32_t)rows << 16) | (uint32_t)width;
    }
}

/* Pixels on their way: ROWS rows of WIDTH bytes from byte X of each of
 * the band's rows from FIRST, every STEPth, to video memory at the same
 * X of row VRAMROW. They go as the GPU's own command with its words
 * after it, through the queue (the SDK's LoadImage moves 16 words at a
 * time, and more than the picture has if its words are not so many).
 * Returns the pixels' sum when SUM is asked for, and sends nothing if it
 * is *SUM already. */
static int RvStageRows(const unsigned char *first, int x, int width,
                       int rows, int step, int vramRow, uint32_t *sum)
{
    unsigned int bytes = (unsigned int)(width * rows);
    uint32_t *stage;
    uint32_t total = 0;
    int row;

    if (rows <= 0 || !RvClip(&x, &width))
        return 0;
    bytes = (unsigned int)(width * rows);
    if (g_nRvStaged + bytes + 12 > RV_STAGE_BYTES)
        RvSettle();
    stage = g_adwRvStage + g_nRvStaged / 4;
    stage[0] = 0xa0000000u;
    stage[1] = ((uint32_t)vramRow << 16) |
        (uint32_t)(RV_SPARSE_X + RvShowX(x) / 2);
    stage[2] = ((uint32_t)rows << 16) | (uint32_t)(width / 2);
    if (sum == 0) {
        for (row = 0; row < rows; row++)
            memcpy((unsigned char *)(stage + 3) + row * width,
                   first + row * step * RV_SCREEN_WIDTH + x,
                   (unsigned int)width);
    } else {
        uint32_t *to = stage + 3;

        for (row = 0; row < rows; row++) {
            const uint32_t *from = (const uint32_t *)(const void *)
                (first + row * step * RV_SCREEN_WIDTH + x);
            int index;

            for (index = 0; index < width / 4; index++) {
                uint32_t word = from[index];

                total = ((total << 5) | (total >> 27)) + word;
                *to++ = word;
            }
        }
        if (total == 0xffffffffu)
            total = 0;
        if (total == *sum)
            return 0;
        *sum = total;
    }
    /* (every list sent has left the GPU's mask mode plain) */
    RvDrawBuffer(stage, 3 + bytes / 4);
    g_nRvStaged += bytes + 12;
    g_nRvSparseBytes += bytes;
    g_nRvSparseLoads++;
    return 1;
}

static void RvListFill(int x, int row, int width, int rows)
{
    uint32_t *list;

    if (!RvClip(&x, &width))
        return;
    list = RvList(3);
    list[0] = 0x02000000u;
    list[1] = ((uint32_t)row << 16) | (uint32_t)RvShowX(x);
    list[2] = ((uint32_t)rows << 16) | (uint32_t)width;
}

/* --- the colours --- */

/* Three tables: the game's as it is (the rooms'), the cockpit's with
 * colour 0 clear, the world's with no mask bit. */
static void RvSendColours(void)
{
    static uint16_t tables[3][256];
    RECT rectangle;
    int index;

    for (index = 0; index < 256; index++) {
        uint16_t colour = g_awRvClut[index];
        uint16_t bare = (uint16_t)(colour & 0x7fff);

        tables[0][index] = colour;
        tables[1][index] = index == 0 ? 0 : colour;
        /* (black is no pixel: the world's pieces are drawn over black) */
        tables[2][index] = bare;
    }
    DrawSync(0);
    setRECT(&rectangle, RV_SPARSE_X, RV_SPARSE_CLUT_Y, 256, 3);
    LoadImage(&rectangle, (const uint32_t *)(void *)tables);
    DrawSync(0);
}

#define RV_CLUT_COCKPIT getClut(RV_SPARSE_X, RV_SPARSE_CLUT_Y + 1)
#define RV_CLUT_WORLD getClut(RV_SPARSE_X, RV_SPARSE_CLUT_Y + 2)

/* --- the mode --- */

int RvSparseOn(void)
{
    return g_bRvSparse;
}

static uint32_t RvSumWord(uint32_t sum, uint32_t word)
{
    sum ^= word;
    sum += sum << 10;
    sum ^= sum >> 6;
    return sum;
}

/* (the screens brought to the middle: below) */
#define RV_OVER_X 960
#define RV_OVER_WIDTH 128
#define RV_OVER_ROWS 112
#define RV_OVER_GAP 8
static struct {
    short width, rows;      /* what is kept of it; 0 nothing yet */
    short shown;            /* on the screen now */
} g_astRvOver[2][2];
static unsigned char g_abRvOverOn[2];


static void RvForget(void)
{
    int view, index;
    uint32_t sum = 0, gaps = 0;

    /* Every tile empty, as the sums have that (RvSparseCockpitBand). */
    for (index = 0; index < RV_TILE_WORDS * RV_TILE_ROWS / RvStep();
         index++) {
        sum = RvSumWord(sum, 0);
        gaps = ((gaps << 3) | (gaps >> 29)) ^ 0x80808080u;
    }
    if (gaps == 0)
        gaps = 1;
    for (view = 0; view < 2; view++) {
        for (index = 0; index < RV_TILES_DOWN * RV_TILES_ACROSS; index++) {
            g_adwRvTile[view][index] = sum;
            g_adwRvClear[view][index] = gaps;
        }
        memset(g_abRvPending[view], 1, RV_TILES_DOWN);
        memset(g_adwRvShown[view], 0, sizeof g_adwRvShown[view]);
        g_anRvStarsShown[view] = 0;
        RvForgetRects(view, 0, RV_SCREEN_HEIGHT);
        g_anRvCursor[view] = 0;
        g_bRvRepaint[view] = 0;
        g_abRvStale[view] = 1;
        memset(g_astRvOver[view], 0, sizeof g_astRvOver[view]);
        g_abRvOverOn[view] = 0;
    }
    memset(g_abRvWide, 0, sizeof g_abRvWide);
}

/* A flight starts (BAND the game's band of rows, emptied) or ends. The
 * display and the cockpits' textures start black and clear. */
void RvSparse(int on, unsigned char *band)
{
    static uint32_t list[8];

    DrawSync(0);
    g_nRvStaged = 0;
    g_nRvListed = g_nRvListSent = 0;
    g_bRvSparse = on;
    if (on) {
        if (((unsigned int)band & 3) != 0)
            Ps1Fatal("The band is at an odd address.");
        memset(band, 0, RV_SPARSE_BAND_ROWS * RV_SCREEN_WIDTH);
        RvForget();
        RvSendColours();
        g_bRvClutChanged = 0;
        list[0] = RV_E6_PLAIN;
        list[1] = 0x02000000u;
        list[2] = 0;
        list[3] = (480u << 16) | 640u;
        list[4] = 0x02000000u;
        list[5] = RV_SPARSE_X;
        list[6] = ((uint32_t)RV_SPARSE_CLUT_Y << 16) | 320u;
        RvDrawBuffer(list, 7);
    } else {
        list[0] = RV_E6_PLAIN;
        list[1] = 0x02000000u;
        list[2] = 0;
        list[3] = (480u << 16) | 640u;
        RvDrawBuffer(list, 4);
        /* The rooms' colour table, as video.c keeps it. */
        g_bRvClutChanged = 1;
    }
    DrawSync(0);
}

/* The views change (the split screen starts or ends): all over again. */
void RvSparseViews(void)
{
    static uint32_t list[8];

    if (!g_bRvSparse)
        return;
    RvSettle();
    RvForget();
    list[0] = RV_E6_PLAIN;
    list[1] = 0x02000000u;
    list[2] = 0;
    list[3] = (480u << 16) | 640u;
    list[4] = 0x02000000u;
    list[5] = RV_SPARSE_X;
    list[6] = ((uint32_t)RV_SPARSE_CLUT_Y << 16) | 320u;
    RvDrawBuffer(list, 7);
    DrawSync(0);
}

/* The game marks rows of its screen changed. */
void RvSparseDirty(int first, int end)
{
    int row;

    if (first < 0)
        first = 0;
    if (end > RV_SCREEN_HEIGHT)
        end = RV_SCREEN_HEIGHT;
    if (first >= end)
        return;
    for (row = first / RV_TILE_ROWS; row <= (end - 1) / RV_TILE_ROWS; row++)
        g_abRvPending[g_nRvView][row] = 1;
    if (end - first < 64)
        memset(g_abRvWide + first, 1, (unsigned int)(end - first));
}

/* Rows the game draws in outside the opening. */
void RvSparseWide(int first, int end)
{
    if (first < 0)
        first = 0;
    if (end > RV_SCREEN_HEIGHT)
        end = RV_SCREEN_HEIGHT;
    if (first < end)
        memset(g_abRvWide + first, 1, (unsigned int)(end - first));
}

/* A frame's picture starts. New colours: the cockpit drawn again from
 * its texture (the world is drawn again every frame as it is). */
void RvSparseBegin(void)
{
    RvSettle();
    g_nRvPage = 0xffffffffu;
    if (g_bRvClutChanged) {
        g_bRvClutChanged = 0;
        RvSendColours();
        g_bRvRepaint[0] = g_bRvRepaint[1] = 1;
    }
    if (g_bRvRepaint[g_nRvView]) {
        int rows = RV_SCREEN_HEIGHT / RvStep();
        int row, count;

        g_bRvRepaint[g_nRvView] = 0;
        RvListMode(RV_E6_SET);
        for (row = 0; row < rows; row += count) {
            int vramRow = RvCockpitRow(0) + row;

            count = 256 - (vramRow & 255);
            if (count > rows - row)
                count = rows - row;
            RvListSprite(0, RvDisplayRow(0) + row, RV_SCREEN_WIDTH, count,
                         vramRow, RV_CLUT_COCKPIT);
        }
        RvSendList();
    }
}

/* The next rows of the cockpit to draw, at most MOST of them: 0 none. */
int RvSparseCockpitRows(int *first, int *end, int most)
{
    unsigned char *pending = g_abRvPending[g_nRvView];
    int start = g_anRvCursor[g_nRvView];
    int count, row;

    for (count = 0; count < RV_TILES_DOWN; count++) {
        row = (start + count) % RV_TILES_DOWN;
        if (pending[row])
            break;
    }
    if (count == RV_TILES_DOWN) {
        g_abRvStale[g_nRvView] = 0;
        return 0;
    }
    for (count = 0; row + count < RV_TILES_DOWN && pending[row + count] &&
         (count + 1) * RV_TILE_ROWS <= most; count++)
        pending[row + count] = 0;
    if (count == 0)
        return 0;
    g_anRvCursor[g_nRvView] = (row + count) % RV_TILES_DOWN;
    *first = row * RV_TILE_ROWS;
    *end = (row + count) * RV_TILE_ROWS;
    return 1;
}

int RvSparseCockpitStale(void)
{
    return g_abRvStale[g_nRvView];
}

int RvSparseCockpitPending(void)
{
    int row, count = 0;

    for (row = 0; row < RV_TILES_DOWN; row++)
        count += g_abRvPending[g_nRvView][row];
    return count * RV_TILE_ROWS;
}

/* The cockpit's rows FIRST to END, drawn by the game in BAND with
 * nothing behind: the tiles that differ from the ones shown go to the
 * texture and the display. Where a tile's clear pixels are other than
 * they were, the display is emptied under it first and the world there
 * is drawn again. The band is left empty. */
void RvSparseCockpitBand(int first, int end, unsigned char *band)
{
    int step = RvStep();
    int view = g_nRvView;
    int tileRow;

    RvListMode(RV_E6_SET);
    for (tileRow = first / RV_TILE_ROWS; tileRow < end / RV_TILE_ROWS;
         tileRow++) {
        const uint32_t *rows = (const uint32_t *)(void *)
            (band + (tileRow * RV_TILE_ROWS - first) * RV_SCREEN_WIDTH);
        uint32_t *shown = g_adwRvTile[view] + tileRow * RV_TILES_ACROSS;
        uint32_t *clear = g_adwRvClear[view] + tileRow * RV_TILES_ACROSS;
        uint32_t changed = 0, emptied = 0;
        int tile;

        for (tile = 0; tile < RV_TILES_ACROSS; tile++) {
            const uint32_t *word = rows + tile * RV_TILE_WORDS;
            uint32_t sum = 0, gaps = 0, any = 0;
            int row;

            for (row = 0; row < RV_TILE_ROWS; row += step) {
                sum = RvSumWord(sum, word[0]);
                sum = RvSumWord(sum, word[1]);
                sum = RvSumWord(sum, word[2]);
                sum = RvSumWord(sum, word[3]);
                sum = RvSumWord(sum, word[4]);
                sum = RvSumWord(sum, word[5]);
                sum = RvSumWord(sum, word[6]);
                sum = RvSumWord(sum, word[7]);
                word += RV_ROW_WORDS * step;
            }
            if (sum == 0xffffffffu)
                sum = 0;
            if (sum == shown[tile])
                continue;
            /* Changed: which of its pixels are clear. */
            word = rows + tile * RV_TILE_WORDS;
            for (row = 0; row < RV_TILE_ROWS; row += step) {
                int index;

                for (index = 0; index < RV_TILE_WORDS; index++) {
                    uint32_t value = word[index];
                    uint32_t gap = (value - 0x01010101u) & ~value &
                        0x80808080u;

                    gaps = ((gaps << 3) | (gaps >> 29)) ^ gap;
                    any |= gap;
                }
                word += RV_ROW_WORDS * step;
            }
            if (any == 0)
                gaps = 0;
            else if (gaps == 0)
                gaps = 1;
            changed |= 1u << tile;
            if (gaps != clear[tile] && gaps != 0)
                emptied |= 1u << tile;
            shown[tile] = sum;
            clear[tile] = gaps;
        }
        if (changed == 0)
            continue;
        for (tile = 0; tile < RV_TILES_ACROSS;) {
            int run, x, displayRow = RvDisplayRow(tileRow * RV_TILE_ROWS);
            int vramRow = RvCockpitRow(tileRow * RV_TILE_ROWS);

            if (!(changed >> tile & 1)) {
                tile++;
                continue;
            }
            for (run = 1; tile + run < RV_TILES_ACROSS &&
                 (changed >> (tile + run) & 1); run++)
                ;
            x = tile * RV_TILE_WIDTH;
            RvStageRows((const unsigned char *)rows, x, run * RV_TILE_WIDTH,
                        RV_TILE_ROWS / step, step, vramRow, 0);
            RvForgetRects(view, tileRow * RV_TILE_ROWS,
                          (tileRow + 1) * RV_TILE_ROWS);
            g_nRvSparseTiles += (unsigned int)run;
            for (; run > 0; run--, tile++)
                if (emptied >> tile & 1) {
                    int row;

                    RvListFill(tile * RV_TILE_WIDTH, displayRow,
                               RV_TILE_WIDTH, RV_TILE_ROWS / step);
                    for (row = 0; row < RV_TILE_ROWS; row++)
                        g_adwRvShown[view][tileRow * RV_TILE_ROWS + row] |=
                            1u << tile;
                }
            RvListSprite(x, displayRow, tile * RV_TILE_WIDTH - x,
                         RV_TILE_ROWS / step, vramRow, RV_CLUT_COCKPIT);
        }
    }
    RvSendList();
    memset(band, 0, (unsigned int)(end - first) * RV_SCREEN_WIDTH);
}

/* A piece of the cockpit drawn alone (an instrument that changes every
 * frame, when the rows it is in do not): columns X to X + WIDTH of rows
 * TOP to TOP + ROWS as BAND has them, whose first row is FIRST. Sent and
 * shown if it differs from what SLOT last sent. */
#define RV_RECT_SLOTS 8
static uint32_t g_adwRvRectSum[2][RV_RECT_SLOTS];
static short g_anRvRectTop[2][RV_RECT_SLOTS];
static short g_anRvRectEnd[2][RV_RECT_SLOTS];

static void RvForgetRects(int view, int first, int end)
{
    int slot;

    for (slot = 0; slot < RV_RECT_SLOTS; slot++)
        if (g_anRvRectTop[view][slot] < end &&
            g_anRvRectEnd[view][slot] > first)
            g_adwRvRectSum[view][slot] = 0xffffffffu;
}

void RvSparseCockpitRect(int slot, int x, int top, int width, int rows,
                         int first, const unsigned char *band)
{
    int step = RvStep();
    int view = g_nRvView;
    int end = top + rows;
    int vramRow, displayRow, count, done, tile, tileRow;

    /* Whole words, and the rows the display has. */
    width += x & 3;
    x &= ~3;
    width = (width + 3) & ~3;
    if (x + width > RV_SCREEN_WIDTH)
        width = RV_SCREEN_WIDTH - x;
    top = (top + step - 1) & ~(step - 1);
    count = (end - top + step - 1) / step;
    if (count <= 0 || !RvClip(&x, &width))
        return;
    vramRow = RvCockpitRow(top);
    displayRow = RvDisplayRow(top);
    if (slot >= 0) {
        g_anRvRectTop[view][slot] = (short)top;
        g_anRvRectEnd[view][slot] = (short)end;
    }
    if (!RvStageRows(band + (top - first) * RV_SCREEN_WIDTH, x, width, count,
                     step, vramRow,
                     slot >= 0 ? &g_adwRvRectSum[view][slot] : 0))
        return;
    /* (the instruments it lies over are no longer as their sums say) */
    if (slot < 0)
        RvForgetRects(view, top, end);
    g_nRvSparseTiles++;
    RvListMode(RV_E6_SET);
    /* Its black is black: nothing of the world is behind it. */
    RvListBlack(x, displayRow, width, count);
    for (done = 0; done < count;) {
        int some = 256 - ((vramRow + done) & 255);

        if (some > count - done)
            some = count - done;
        RvListSprite(x, displayRow + done, width, some, vramRow + done,
                     RV_CLUT_COCKPIT);
        done += some;
    }
    RvSendList();
    /* The tiles it is in are no longer as their sums have them. */
    for (tileRow = top / RV_TILE_ROWS; tileRow <= (end - 1) / RV_TILE_ROWS;
         tileRow++)
        for (tile = x / RV_TILE_WIDTH;
             tile <= (x + width - 1) / RV_TILE_WIDTH; tile++)
            g_adwRvTile[view][tileRow * RV_TILES_ACROSS + tile] =
                0xffffffffu;
}

/* --- the two screens brought to the middle ---
 *
 * With two players the cockpit's two screens (the VDUs) lie outside
 * what a view shows. Held Select brings them in: each is drawn as the
 * game draws it, kept in video memory of its own (to the right of the
 * cockpits', RV_OVER_X), and shown over the dash at the bottom of the
 * view, side by side. Let go, the dash is shown again from the
 * cockpit's texture. */
static void RvOverPlace(int view, int which, int *x, int *row)
{
    /* (each in its own place whether or not the other is drawn yet:
     * the two are of a size) */
    int width = g_astRvOver[view][which].width;
    int left = (RV_SIDE_WIDTH - (2 * width + RV_OVER_GAP)) / 2;

    if (which == 1)
        left += width + RV_OVER_GAP;
    *x = view * RV_SIDE_WIDTH + left;
    *row = RV_SPARSE_TOP + RV_SCREEN_HEIGHT - 4 -
        g_astRvOver[view][which].rows;
}

/* A screen as the game has drawn it in BAND (whose first row is FIRST):
 * columns X to X + WIDTH of rows TOP to TOP + ROWS, of a screen whose
 * first row is SCREENTOP and which has SCREENROWS rows. */
void RvSparseOverlayRect(int which, int x, int top, int width, int rows,
                         int first, const unsigned char *band,
                         int screenTop, int screenRows)
{
    int view = g_nRvView;
    unsigned int bytes;
    uint32_t *stage;
    int row;

    x &= ~3;
    width = (width + 3) & ~3;
    if (width > RV_OVER_WIDTH)
        width = RV_OVER_WIDTH;
    if (screenRows > RV_OVER_ROWS)
        screenRows = RV_OVER_ROWS;
    if (top - screenTop + rows > screenRows)
        rows = screenRows - (top - screenTop);
    if (rows <= 0 || width <= 0 || x + width > RV_SCREEN_WIDTH)
        return;
    bytes = (unsigned int)(width * rows);
    if (g_nRvStaged + bytes + 12 > RV_STAGE_BYTES)
        RvSettle();
    stage = g_adwRvStage + g_nRvStaged / 4;
    stage[0] = 0xa0000000u;
    stage[1] = ((uint32_t)((view * 2 + which) * RV_OVER_ROWS + top -
                           screenTop) << 16) | RV_OVER_X;
    stage[2] = ((uint32_t)rows << 16) | (uint32_t)(width / 2);
    for (row = 0; row < rows; row++)
        memcpy((unsigned char *)(stage + 3) + row * width,
               band + (top - first + row) * RV_SCREEN_WIDTH + x,
               (unsigned int)width);
    RvDrawBuffer(stage, 3 + bytes / 4);
    g_nRvStaged += bytes + 12;
    g_nRvSparseBytes += bytes;
    g_nRvSparseLoads++;
    g_astRvOver[view][which].width = (short)width;
    g_astRvOver[view][which].rows = (short)screenRows;
#ifdef PS1_BOT
    {
        static int said;

        if (said < 6) {
            said++;
            printf("RV: overlay %d of view %d: %d by %d from column %d, "
                   "rows %d to %d of a screen of %d from %d\n", which, view,
                   width, screenRows, x, top, top + rows, screenRows,
                   screenTop);
        }
    }
#endif
}

/* The view's screens over its dash, if they are asked for (ON) and
 * drawn; or, no longer asked for, the dash again where they were. Once
 * a picture, after the cockpit's own drawing. */
void RvSparseOverlay(int on)
{
    int view = g_nRvView;
    int which;

    if (!RvSide())
        return;
    if (!on && g_abRvOverOn[view]) {
        for (which = 0; which < 2; which++) {
            int x, row, width = g_astRvOver[view][which].width;
            int rows = g_astRvOver[view][which].rows;
            int line;

            if (!g_astRvOver[view][which].shown)
                continue;
            RvOverPlace(view, which, &x, &row);
            /* (the GPU empties whole sixteens of columns) */
            width = ((x + width + 15) & ~15) - (x & ~15);
            x &= ~15;
            /* Emptied, then the cockpit's own there; where that is
             * clear the world is drawn again. */
            RvListMode(RV_E6_PLAIN);
            {
                uint32_t *list = RvList(3);

                list[0] = 0x02000000u;
                list[1] = ((uint32_t)row << 16) | (uint32_t)x;
                list[2] = ((uint32_t)rows << 16) | (uint32_t)width;
            }
            RvListMode(RV_E6_SET);
            RvListSpriteAt(x, x, RV_SPARSE_X, row, width, rows,
                           row - RV_SPARSE_TOP, RV_CLUT_COCKPIT);
            for (line = row - RV_SPARSE_TOP;
                 line < row - RV_SPARSE_TOP + rows; line++)
                if (line >= 0 && line < RV_SCREEN_HEIGHT)
                    g_adwRvShown[view][line] |= RV_SIDE_BLOCKS;
            g_astRvOver[view][which].shown = 0;
            g_astRvOver[view][which].width = 0;
        }
        RvSendList();
    }
    g_abRvOverOn[view] = (unsigned char)on;
    if (!on)
        return;
    RvListMode(RV_E6_SET);
    for (which = 0; which < 2; which++) {
        int x, row, width = g_astRvOver[view][which].width;
        int rows = g_astRvOver[view][which].rows;
        int vramRow = (view * 2 + which) * RV_OVER_ROWS, done;
        uint32_t *list;

        if (width == 0)
            continue;
        RvOverPlace(view, which, &x, &row);
        list = RvList(3);
        list[0] = 0x60000000u;
        list[1] = ((uint32_t)(uint16_t)row << 16) | (uint16_t)x;
        list[2] = ((uint32_t)rows << 16) | (uint32_t)width;
        for (done = 0; done < rows;) {
            int some = 256 - ((vramRow + done) & 255);

            if (some > rows - done)
                some = rows - done;
            RvListSpriteAt(x, 0, RV_OVER_X, row + done, width, some,
                           vramRow + done, RV_CLUT_COCKPIT);
            done += some;
        }
        g_astRvOver[view][which].shown = 1;
    }
    RvSendList();
}

int RvSparseSide(void)
{
    return RvSide();
}

/* --- the world --- */

void RvSparseTouch(int row, int from, int to)
{
    if ((unsigned int)row >= RV_SCREEN_HEIGHT)
        return;
    if (from < 0)
        from = 0;
    if (to > RV_SCREEN_WIDTH)
        to = RV_SCREEN_WIDTH;
    if (from >= to)
        return;
    if (from < g_awRvFrom[row])
        g_awRvFrom[row] = (uint16_t)from;
    if (to > g_awRvTo[row])
        g_awRvTo[row] = (uint16_t)to;
}

void RvSparseTouchRows(int first, int end, int from, int to)
{
    if (first < 0)
        first = 0;
    if (end > RV_SCREEN_HEIGHT)
        end = RV_SCREEN_HEIGHT;
    for (; first < end; first++)
        RvSparseTouch(first, from, to);
}

static void RvUntouch(int first, int end)
{
    for (; first < end; first++) {
        g_awRvFrom[first] = RV_SCREEN_WIDTH;
        g_awRvTo[first] = 0;
    }
}

/* The band's rows FIRST to END empty again, where the game drew. */
void RvSparseClearTouched(int first, int end, unsigned char *band)
{
    int row;

    for (row = first; row < end; row++)
        if (g_awRvTo[row] > g_awRvFrom[row]) {
            int from = g_awRvFrom[row] & ~3;
            int to = (g_awRvTo[row] + 3) & ~3;

            memset(band + (row - first) * RV_SCREEN_WIDTH + from, 0,
                   (unsigned int)(to - from));
        }
    RvUntouch(first, end);
}

/* The frame's stars, for the view the game is drawing. */
void RvSparseStars(const short *stars, int count,
                   unsigned char dim, unsigned char bright)
{
    int index;

    if (count > RV_MOST_STARS)
        count = RV_MOST_STARS;
    for (index = 0; index < count; index++) {
        g_astRvStar[index].x = stars[3 * index];
        g_astRvStar[index].y = stars[3 * index + 1];
        g_astRvStar[index].colour = (stars[3 * index + 2] & 3) ? dim : bright;
    }
    g_nRvStars = g_nRvStarsOwn = count;
}

/* Dots more over the world, after the frame's stars and drawn as they
 * are (the radar brought to a view's corner): COUNT of column, row and
 * colour. */
void RvSparseDots(const short *dots, int count)
{
    int index;

    if (count > RV_MOST_STARS - g_nRvStarsOwn)
        count = RV_MOST_STARS - g_nRvStarsOwn;
    for (index = 0; index < count; index++) {
        RvStar *dot = &g_astRvStar[g_nRvStarsOwn + index];

        dot->x = dots[3 * index];
        dot->y = dots[3 * index + 1];
        dot->colour = (unsigned char)dots[3 * index + 2];
    }
    g_nRvStars = g_nRvStarsOwn + count;
}

/* The view goes outside its cockpit, or comes back in. The cockpit's
 * texture stays as it is meanwhile: out, the screen is emptied and the
 * world drawn over all of it; in again, the cockpit is put back from
 * the texture at once, and its rows are gone over in their turn for
 * what changed meanwhile. */
void RvSparseCockpitHide(void)
{
    int view = g_nRvView;
    int row;

    RvListMode(RV_E6_PLAIN);
    RvListFill(0, RvDisplayRow(0), RV_SCREEN_WIDTH, RV_SCREEN_HEIGHT);
    RvSendList();
    for (row = 0; row < RV_SCREEN_HEIGHT; row++)
        g_adwRvShown[view][row] = RvSide() ? RV_SIDE_BLOCKS : 0x000fffffu;
    g_anRvStarsShown[view] = 0;
}

void RvSparseCockpitShow(void)
{
    g_bRvRepaint[g_nRvView] = 1;
    memset(g_abRvPending[g_nRvView], 1, RV_TILES_DOWN);
}

/* The view's cockpit is another than the texture has. */
void RvSparseCockpitNew(void)
{
    RvSettle();
    RvForget();
}

/* The world's bands follow: the opening's rows (EXTENTS a first and an
 * end column for each of ROWS rows from TOP; 0 the whole width). */
void RvSparseWorldBegin(const short *extents, int top, int rows)
{
    int view = g_nRvView;

    g_pnRvExtents = extents;
    g_nRvExtentTop = top;
    g_nRvExtentRows = rows;
    g_nRvStarListed = 0;
    g_bRvStarsMoved = g_nRvStars != g_anRvStarsShown[view] ||
        memcmp(g_astRvStar, g_astRvStarShown[view],
               (unsigned int)g_nRvStars * sizeof(RvStar)) != 0;
    g_adwRvStarList[g_nRvStarListed++] = RV_E6_CHECK;
    /* (what the cockpit's bands touched is gone with them) */
    RvUntouch(0, RV_SCREEN_HEIGHT);
    g_nRvPictures++;
}

static uint32_t RvStarColour(int index)
{
    uint16_t colour = g_awRvClut[index];

    return ((uint32_t)(colour & 31) << 3) |
        ((uint32_t)(colour >> 5 & 31) << 11) |
        ((uint32_t)(colour >> 10 & 31) << 19);
}

static void RvListStars(const RvStar *stars, int count, int first, int end,
                        const unsigned char *band, int black)
{
    int step = RvStep();
    int index;

    for (index = 0; index < count; index++) {
        int row = stars[index].y, x = stars[index].x;

        if (row < first || row >= end || (unsigned int)x >= RV_SCREEN_WIDTH)
            continue;
        if (RvSide() && (x < RV_SIDE_LEFT ||
                         x >= RV_SIDE_LEFT + RV_SIDE_WIDTH))
            continue;
        /* (within the opening: the cockpit's own black is colour 0 too) */
        if (g_pnRvExtents != 0) {
            int at = row - g_nRvExtentTop;

            if (at < 0 || at >= g_nRvExtentRows ||
                x < g_pnRvExtents[2 * at] || x >= g_pnRvExtents[2 * at + 1])
                continue;
        }
        /* (a thing in front of it, as it will be shown) */
        if (band[((row & ~(step - 1)) - first) * RV_SCREEN_WIDTH + x] != 0)
            continue;
        g_adwRvStarList[g_nRvStarListed++] = 0x68000000u |
            (black ? 0 : RvStarColour(stars[index].colour));
        g_adwRvStarList[g_nRvStarListed++] =
            ((uint32_t)(uint16_t)RvDisplayRow(row) << 16) |
            (uint16_t)RvShowX(x);
    }
}

#ifdef PS1_BOT
unsigned int g_nRvSparseStray;
/* (a test build's times: what ran up to each mark) */
static unsigned int g_anRvT[4], g_nRvTLast;
#define RV_T(k) do { unsigned int n_ = RvScanLines(); \
    g_anRvT[k] += n_ - g_nRvTLast; g_nRvTLast = n_; } while (0)
#else
#define RV_T(k) do { } while (0)
#endif

/* The world's rows FIRST to END as the game drew them over the empty
 * BAND. */
void RvSparseWorldBand(int first, int end, unsigned char *band)
{
    int step = RvStep();
    int view = g_nRvView;
    int scratch = RvScratchRow();
    static uint32_t masks[RV_SPARSE_BAND_ROWS];
    int strip;

    RvListMode(RV_E6_CHECK);
#ifdef PS1_BOT
    g_nRvTLast = RvScanLines();
#endif
    for (strip = first; strip < end; strip += RV_TILE_ROWS) {
        uint32_t dirty = 0, drawn = 0;
        int stripEnd = strip + RV_TILE_ROWS < end ? strip + RV_TILE_ROWS :
            end;
        int row, firstRow = -1, lastRow = -1, block;

        RV_T(0);
        for (row = strip; row < stripEnd; row++) {
            const uint32_t *words = (const uint32_t *)(void *)
                (band + (row - first) * RV_SCREEN_WIDTH);
            uint32_t mask = 0;
            int from = 0, to = RV_TILES_ACROSS;

            /* (most rows: nothing drawn in them) */
            if (g_awRvTo[row] <= g_awRvFrom[row])
                from = to = 0;
            else if (g_pnRvExtents != 0 && !g_abRvWide[row]) {
                int index = row - g_nRvExtentTop;

                if (index < 0 || index >= g_nRvExtentRows)
                    from = to = 0;
                else {
                    from = g_pnRvExtents[2 * index] / RV_TILE_WIDTH;
                    to = (g_pnRvExtents[2 * index + 1] + RV_TILE_WIDTH - 1) /
                        RV_TILE_WIDTH;
                }
            }
            g_abRvWide[row] = 0;
            /* (of the opening, what the game says it touched) */
            if (from < g_awRvFrom[row] / RV_TILE_WIDTH)
                from = g_awRvFrom[row] / RV_TILE_WIDTH;
            if (to > (g_awRvTo[row] + RV_TILE_WIDTH - 1) / RV_TILE_WIDTH)
                to = (g_awRvTo[row] + RV_TILE_WIDTH - 1) / RV_TILE_WIDTH;
            if (from < 0)
                from = 0;
            if (to > RV_TILES_ACROSS)
                to = RV_TILES_ACROSS;
            if (RvSide()) {
                if (from < RV_SIDE_LEFT / RV_TILE_WIDTH)
                    from = RV_SIDE_LEFT / RV_TILE_WIDTH;
                if (to > (RV_SIDE_LEFT + RV_SIDE_WIDTH) / RV_TILE_WIDTH)
                    to = (RV_SIDE_LEFT + RV_SIDE_WIDTH) / RV_TILE_WIDTH;
            }
            for (block = from; block < to; block++) {
                const uint32_t *word = words + block * RV_TILE_WORDS;

                if ((word[0] | word[1] | word[2] | word[3] | word[4] |
                     word[5] | word[6] | word[7]) != 0)
                    mask |= 1u << block;
            }
#ifdef PS1_BOT
            /* (now and then, the whole row: nothing was missed) */
            if ((g_nRvPictures & 15) == 0)
                for (block = 0; block < RV_TILES_ACROSS; block++) {
                    const uint32_t *word = words + block * RV_TILE_WORDS;

                    if (!(mask >> block & 1) &&
                        (!RvSide() || (RV_SIDE_BLOCKS >> block & 1)) &&
                        (word[0] | word[1] | word[2] | word[3] | word[4] |
                         word[5] | word[6] | word[7]) != 0) {
                        if (g_nRvSparseStray++ < 8)
                            printf("RV: sparse: stray at row %d column %d, "
                                   "touched %d to %d\n", row,
                                   block * RV_TILE_WIDTH, g_awRvFrom[row],
                                   g_awRvTo[row]);
                        mask |= 1u << block;
                    }
                }
#endif
            masks[row - first] = mask;
            if ((row & (step - 1)) != 0)
                continue;
            if ((mask | g_adwRvShown[view][row]) != 0) {
                if (firstRow < 0)
                    firstRow = row;
                lastRow = row;
            }
            dirty |= mask | g_adwRvShown[view][row];
            drawn |= mask;
            g_adwRvShown[view][row] = mask;
        }
        RV_T(1);
        if (dirty != 0) {
            int rows = (lastRow - firstRow) / step + 1;
            int displayRow = RvDisplayRow(firstRow);
            const unsigned char *from = band +
                (firstRow - first) * RV_SCREEN_WIDTH;

            for (block = 0; block < RV_TILES_ACROSS;) {
                int run, x, width;
                uint32_t bits;

                if (!(dirty >> block & 1)) {
                    block++;
                    continue;
                }
                for (run = 1; block + run < RV_TILES_ACROSS &&
                     (dirty >> (block + run) & 1); run++)
                    ;
                x = block * RV_TILE_WIDTH;
                width = run * RV_TILE_WIDTH;
                bits = ((1u << run) - 1) << block;
                /* Black where the cockpit is not, and over it what is
                 * there now, if anything. */
                RvListBlack(x, displayRow, width, rows);
                if ((drawn & bits) != 0) {
                    int vramRow = scratch + (firstRow - first) / step;

                    RvStageRows(from, x, width, rows, step, vramRow, 0);
                    RvListSprite(x, displayRow, width, rows, vramRow,
                                 RV_CLUT_WORLD);
                }
                block += run;
            }
        }
    }
    RV_T(2);
    /* The stars of these rows: the old ones out if any has moved, the
     * new ones in (what was drawn over them is drawn first). */
    if (g_bRvStarsMoved)
        RvListStars(g_astRvStarShown[view], g_anRvStarsShown[view], first,
                    end, band, 1);
    RvListStars(g_astRvStar, g_nRvStars, first, end, band, 0);
    RvSendList();
    RV_T(3);
    /* The band empty again: all the game touched of it, found or not
     * (what it drew outside the opening is not looked for). */
    {
        int row;

        for (row = first; row < end; row++) {
            int from = g_awRvFrom[row] & ~3;
            int to = (g_awRvTo[row] + 3) & ~3;

            if (masks[row - first] != 0 && (from > 0 || to < RV_SCREEN_WIDTH)) {
                /* (and what the whole row's look found) */
                uint32_t mask = masks[row - first];
                int low, high;

                for (low = 0; !(mask >> low & 1); low++)
                    ;
                for (high = RV_TILES_ACROSS; !(mask >> (high - 1) & 1);
                     high--)
                    ;
                if (low * RV_TILE_WIDTH < from)
                    from = low * RV_TILE_WIDTH;
                if (high * RV_TILE_WIDTH > to)
                    to = high * RV_TILE_WIDTH;
            }
            if (to > from)
                memset(band + (row - first) * RV_SCREEN_WIDTH + from, 0,
                       (unsigned int)(to - from));
        }
    }
    RvUntouch(first, end);
    RV_T(0);
}

void RvSparseTimes(void)
{
#ifdef PS1_BOT
    printf("RV: sparse times: scan %u, send %u, stars %u, clear %u\n",
           g_anRvT[1] * 636 / 64000, g_anRvT[2] * 636 / 64000,
           g_anRvT[3] * 636 / 64000, g_anRvT[0] * 636 / 64000);
    memset(g_anRvT, 0, sizeof g_anRvT);
#endif
}

/* The world's bands are done: the stars. */
void RvSparseWorldEnd(void)
{
    int view = g_nRvView;

    if (g_nRvStarListed > 1) {
        g_adwRvStarList[g_nRvStarListed++] = RV_E6_PLAIN;
        RvDrawBuffer(g_adwRvStarList, g_nRvStarListed);
    }
    memcpy(g_astRvStarShown[view], g_astRvStar,
           (unsigned int)g_nRvStars * sizeof(RvStar));
    g_anRvStarsShown[view] = g_nRvStars;
}
