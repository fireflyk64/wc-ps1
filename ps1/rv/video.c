/* RetroVega's screen on the PlayStation's GPU. The game draws 640x400
 * pictures of palette indices, a band of rows at a time, and moves each
 * band to its VESA card's memory; here that move is an upload to video
 * memory, where the picture is a texture with a colour table, and the
 * rows that came are drawn on a 640x480 interlaced display, one for one
 * between black bars. The picture is never in main memory. */
#include <psxgpu.h>

#include <stdio.h>
#include <string.h>

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

#define RV_DISPLAY_WIDTH 640
#define RV_DISPLAY_HEIGHT 480
#define RV_TOP ((RV_DISPLAY_HEIGHT - RV_SCREEN_HEIGHT) / 2)
/* Video memory right of the display: the picture, its colour table under
 * it, and the console font at the far edge. */
#define RV_TEXTURE_X 640
#define RV_CLUT_Y RV_SPARSE_CLUT_Y
#define RV_FONT_X 960
#define RV_FONT_Y 256
/* An 8-bit texture page spans 128 words of video memory and 256 rows. */
#define RV_PAGE_TEXELS 256
#define RV_PAGE_ROWS 256
#define RV_STRIPS 6

/* With two views each picture is kept at half its rows, one above the
 * other, and shown so: 640x200 each, one over the other on the display. */
#define RV_VIEW_PITCH 256
#define RV_HALF_ROWS (RV_SCREEN_HEIGHT / 2)
#define RV_BAND_ROWS 100

int g_nRvViews = 1;
int g_nRvView;
static uint32_t g_adwRvHalf[RV_BAND_ROWS / 2 * RV_SCREEN_WIDTH / 4];
static DISPENV g_stRvDisplay;
static DRAWENV g_stRvDraw;
uint16_t g_awRvClut[256];
int g_bRvClutChanged;
/* The rows uploaded and not drawn yet. */
static int g_anRvFirstRow[2] = { RV_SCREEN_HEIGHT, RV_SCREEN_HEIGHT };
static int g_anRvEndRow[2];
static int g_nRvTextStream = -1;
static uint32_t g_adwRvRow[RV_SCREEN_WIDTH / 4];

void RvInitializeVideo(void)
{
    static FILL all;

    ResetGraph(0);
    SetDefDispEnv(&g_stRvDisplay, 0, 0, RV_DISPLAY_WIDTH, RV_DISPLAY_HEIGHT);
    g_stRvDisplay.isinter = 1;
    SetDefDrawEnv(&g_stRvDraw, 0, 0, RV_DISPLAY_WIDTH, RV_DISPLAY_HEIGHT);
    g_stRvDraw.dfe = 1;
    g_stRvDraw.isbg = 0;
    /* The colours as they are. */
    g_stRvDraw.dtd = 0;
    PutDispEnv(&g_stRvDisplay);
    PutDrawEnv(&g_stRvDraw);
    setFill(&all);
    setRGB0(&all, 0, 0, 0);
    setXY0(&all, 0, 0);
    setWH(&all, 1023, 511);
    DrawPrim((const uint32_t *)&all);
    DrawSync(0);
    FntLoad(RV_FONT_X, RV_FONT_Y);
    g_nRvTextStream = FntOpen(16, 16, RV_DISPLAY_WIDTH - 32,
                              RV_DISPLAY_HEIGHT - 32, 0, 256);
    SetDispMask(1);
}

void RvSetColour(int index, int red, int green, int blue)
{
    /* Black takes the mask bit: a colour of all zeroes is transparent in
     * a texture. */
    unsigned int colour = (red >> 1) | ((green >> 1) << 5) |
        ((blue >> 1) << 10);

    if (colour == 0)
        colour = 0x8000;
    if (g_awRvClut[index] != colour) {
        g_awRvClut[index] = (uint16_t)colour;
        g_bRvClutChanged = 1;
    }
}

static void RvNoteRows(int first, int end)
{
    if (first < g_anRvFirstRow[g_nRvView])
        g_anRvFirstRow[g_nRvView] = first;
    if (end > g_anRvEndRow[g_nRvView])
        g_anRvEndRow[g_nRvView] = end;
}

static void RvClearDisplay(void)
{
    static FILL all;

    DrawSync(0);
    setFill(&all);
    setRGB0(&all, 0, 0, 0);
    setXY0(&all, 0, 0);
    setWH(&all, RV_DISPLAY_WIDTH, RV_DISPLAY_HEIGHT);
    DrawPrim((const uint32_t *)&all);
    DrawSync(0);
}

/* One view or two; the game then draws every row again. */
void RvSetViews(int count)
{
    g_nRvViews = count;
    g_nRvView = 0;
    if (RvSparseOn()) {
        RvSparseViews();
        return;
    }
    g_anRvFirstRow[0] = g_anRvFirstRow[1] = RV_SCREEN_HEIGHT;
    g_anRvEndRow[0] = g_anRvEndRow[1] = 0;
    RvClearDisplay();
}

void RvSelectView(int view)
{
    g_nRvView = view < g_nRvViews ? view : 0;
}

/* Two views: the even rows of what the game moves to its screen go to the
 * view's half picture, gathered and sent a run of rows at a time. A move
 * may end part way through a row (the game moves within its card's 64 KB
 * banks); the next one has the row's rest. */
static unsigned int g_nRvHalfStart;
static unsigned int g_nRvHalfRows;
static unsigned char g_abRvPartRow[RV_SCREEN_WIDTH];

static void RvFlushHalfRows(void)
{
    RECT rectangle;

    if (g_nRvHalfRows == 0)
        return;
    setRECT(&rectangle, RV_TEXTURE_X,
            g_nRvView * RV_VIEW_PITCH + g_nRvHalfStart, RV_SCREEN_WIDTH / 2,
            g_nRvHalfRows);
    LoadImage(&rectangle, g_adwRvHalf);
    DrawSync(0);
    RvNoteRows(g_nRvHalfStart, g_nRvHalfStart + g_nRvHalfRows);
    g_nRvHalfRows = 0;
}

static void RvAddHalfRow(unsigned int row, const unsigned char *pixels)
{
    if (row & 1)
        return;
    row /= 2;
    if (g_nRvHalfRows != 0 && (row != g_nRvHalfStart + g_nRvHalfRows ||
                               g_nRvHalfRows == RV_BAND_ROWS / 2))
        RvFlushHalfRows();
    if (g_nRvHalfRows == 0)
        g_nRvHalfStart = row;
    memcpy((unsigned char *)g_adwRvHalf + g_nRvHalfRows * RV_SCREEN_WIDTH,
           pixels, RV_SCREEN_WIDTH);
    g_nRvHalfRows++;
}

static void RvWriteHalf(unsigned int offset, const unsigned char *pixels,
                        unsigned int length)
{
    while (length != 0) {
        unsigned int row = offset / RV_SCREEN_WIDTH;
        unsigned int column = offset % RV_SCREEN_WIDTH;
        unsigned int count = RV_SCREEN_WIDTH - column;

        if (count > length)
            count = length;
        if (count == RV_SCREEN_WIDTH)
            RvAddHalfRow(row, pixels);
        else {
            memcpy(g_abRvPartRow + column, pixels, count);
            if (column + count == RV_SCREEN_WIDTH)
                RvAddHalfRow(row, g_abRvPartRow);
        }
        offset += count;
        pixels += count;
        length -= count;
    }
    RvFlushHalfRows();
}

unsigned int g_nRvUploaded;
unsigned int g_nRvUploads;

void RvScreenWrite(unsigned int offset, const unsigned char *pixels,
                   unsigned int length)
{
    RECT rectangle;

    /* A flight's bands go their own way (sparse.c). */
    if (RvSparseOn())
        return;
    g_nRvUploaded += length;
    g_nRvUploads++;

    if (offset + length > RV_SCREEN_WIDTH * RV_SCREEN_HEIGHT)
        Ps1Fatal("A move past the screen.");
    if (g_nRvViews == 2) {
        RvWriteHalf(offset, pixels, length);
        return;
    }
    while (length != 0) {
        unsigned int row = offset / RV_SCREEN_WIDTH;
        unsigned int column = offset % RV_SCREEN_WIDTH;
        unsigned int count;

        if (column == 0 && length >= RV_SCREEN_WIDTH &&
            ((unsigned int)pixels & 3) == 0) {
            /* Whole rows, as they lie. */
            count = length / RV_SCREEN_WIDTH;
            setRECT(&rectangle, RV_TEXTURE_X, row, RV_SCREEN_WIDTH / 2,
                    count);
            LoadImage(&rectangle, (const uint32_t *)pixels);
            DrawSync(0);
            RvNoteRows(row, row + count);
            count *= RV_SCREEN_WIDTH;
        } else {
            /* Part of a row, or rows at an odd address: through a row of
             * our own, whose other pixels are read back first. */
            count = RV_SCREEN_WIDTH - column;
            if (count > length)
                count = length;
            setRECT(&rectangle, RV_TEXTURE_X, row, RV_SCREEN_WIDTH / 2, 1);
            if (count != RV_SCREEN_WIDTH) {
                StoreImage(&rectangle, g_adwRvRow);
                DrawSync(0);
            }
            memcpy((unsigned char *)g_adwRvRow + column, pixels, count);
            LoadImage(&rectangle, g_adwRvRow);
            DrawSync(0);
            RvNoteRows(row, row + 1);
        }
        offset += count;
        pixels += count;
        length -= count;
    }
}

void RvScreenRead(unsigned int offset, unsigned char *pixels,
                  unsigned int length)
{
    RECT rectangle;

    while (length != 0 && offset < RV_SCREEN_WIDTH * RV_SCREEN_HEIGHT) {
        unsigned int row = offset / RV_SCREEN_WIDTH;
        unsigned int column = offset % RV_SCREEN_WIDTH;
        unsigned int count = RV_SCREEN_WIDTH - column;

        if (count > length)
            count = length;
        setRECT(&rectangle, RV_TEXTURE_X, row, RV_SCREEN_WIDTH / 2, 1);
        StoreImage(&rectangle, g_adwRvRow);
        DrawSync(0);
        memcpy(pixels, (unsigned char *)g_adwRvRow + column, count);
        offset += count;
        pixels += count;
        length -= count;
    }
}

/* --- the pointer, over the picture ---
 *
 * The game draws its pointer into the picture and, when it moves, draws
 * again every row it was on and is on: backdrop, people and all. Aboard
 * ship those rows' art may have gone back to the disc, and the rows
 * under a moving pointer went blurred until it came. So the pointer is
 * kept out of the picture (interpose.c gives its image and its place)
 * and drawn over the display from a small texture of its own: moving it
 * draws the rows it was on again from the picture's texture, which
 * asks nothing of the game or the disc. */
#define RV_POINTER_X 960
#define RV_POINTER_Y 486
#define RV_POINTER_W 32
#define RV_POINTER_H 22
static struct {
    unsigned char mask[2][RV_POINTER_H][RV_POINTER_W];
    int which, x, y, on;
    int shown, shownY;
    int changed;
} g_stRvPointer;

void RvPointerImage(int which, const unsigned char *pixels,
                    const unsigned char *mask)
{
    static uint32_t texels[RV_POINTER_H * RV_POINTER_W / 4];
    RECT rectangle;

    memcpy(texels, pixels, sizeof texels);
    memcpy(g_stRvPointer.mask[which], mask, sizeof g_stRvPointer.mask[0]);
    setRECT(&rectangle, RV_POINTER_X + which * (RV_POINTER_W / 2),
            RV_POINTER_Y, RV_POINTER_W / 2, RV_POINTER_H);
    LoadImage(&rectangle, texels);
    DrawSync(0);
    g_stRvPointer.changed = 1;
}

void RvPresent(void);

void RvPointerAt(int which, int x, int y, int on)
{
    if (RvSparseOn()) {
        g_stRvPointer.shown = 0;
        g_stRvPointer.on = 0;
        return;
    }
    if (on == g_stRvPointer.on &&
        (!on || (which == g_stRvPointer.which && x == g_stRvPointer.x &&
                 y == g_stRvPointer.y)))
        return;
    g_stRvPointer.which = which;
    g_stRvPointer.x = x;
    g_stRvPointer.y = y;
    g_stRvPointer.on = on;
    g_stRvPointer.changed = 1;
    RvPresent();
}

/* The pointer's opaque runs, a row at a time, over the rows just drawn. */
static void RvDrawPointer(void)
{
    static POLY_FT4 runs[RV_POINTER_H * 4];
    static uint32_t table[1];
    POLY_FT4 *run = runs;
    const unsigned char (*mask)[RV_POINTER_W] =
        g_stRvPointer.mask[g_stRvPointer.which];
    int row;

    ClearOTagR(table, 1);
    for (row = 0; row < RV_POINTER_H; row++) {
        int y = g_stRvPointer.y + row;
        int at = 0;

        if (y < 0 || y >= RV_SCREEN_HEIGHT)
            continue;
        while (at < RV_POINTER_W && run < runs + RV_POINTER_H * 4) {
            int from, x, u, v;

            while (at < RV_POINTER_W && !mask[row][at])
                at++;
            from = at;
            while (at < RV_POINTER_W && mask[row][at])
                at++;
            if (at == from)
                break;
            x = g_stRvPointer.x + from;
            u = g_stRvPointer.which * RV_POINTER_W + from;
            v = RV_POINTER_Y - 256 + row;
            setPolyFT4(run);
            setShadeTex(run, 1);
            setXYWH(run, x, RV_TOP + y, at - from, 1);
            run->u0 = run->u2 = (uint8_t)u;
            run->u1 = run->u3 = (uint8_t)(u + at - from);
            run->v0 = run->v1 = (uint8_t)v;
            run->v2 = run->v3 = (uint8_t)(v + 1);
            run->tpage = getTPage(1, 0, RV_POINTER_X, 256);
            run->clut = getClut(RV_TEXTURE_X, RV_CLUT_Y);
            addPrim(table, run);
            run++;
        }
    }
    DrawOTag(table);
    DrawSync(0);
}

/* The rows that came since the last time, drawn on the display: strips
 * of at most a texture page's texels and rows. */
void RvPresent(void)
{
    static POLY_FT4 strips[RV_STRIPS];
    static uint32_t table[1];
    POLY_FT4 *strip = strips;
    RECT rectangle;
    int view = g_nRvView;
    int rowsShown = g_nRvViews == 2 ? RV_HALF_ROWS : RV_SCREEN_HEIGHT;
    int top = g_nRvViews == 2 ? RV_TOP + view * RV_HALF_ROWS : RV_TOP;

#ifdef PS1_BOT
    if (view == 0) {
        void RvSteadyFrame(void);

        RvSteadyFrame();
    }
#endif
    int first, end;
    int row;

    if (RvSparseOn())
        return;
    /* (the pointer gone from where it was: those rows again) */
    if (g_nRvViews == 1 && g_stRvPointer.changed && g_stRvPointer.shown) {
        int from = g_stRvPointer.shownY < 0 ? 0 : g_stRvPointer.shownY;
        int to = g_stRvPointer.shownY + RV_POINTER_H;

        if (to > RV_SCREEN_HEIGHT)
            to = RV_SCREEN_HEIGHT;
        if (from < to)
            RvNoteRows(from, to);
        g_stRvPointer.shown = 0;
    }
    first = g_anRvFirstRow[view];
    end = g_anRvEndRow[view];
    if (g_bRvClutChanged) {
        g_bRvClutChanged = 0;
        setRECT(&rectangle, RV_TEXTURE_X, RV_CLUT_Y, 256, 1);
        LoadImage(&rectangle, (const uint32_t *)g_awRvClut);
        DrawSync(0);
        /* Every row shows the new colours. */
        first = 0;
        end = rowsShown;
        if (g_nRvViews == 2) {
            g_anRvFirstRow[view ^ 1] = 0;
            g_anRvEndRow[view ^ 1] = rowsShown;
        }
    }
    if (first >= end) {
        if (g_nRvViews == 1 && g_stRvPointer.on && g_stRvPointer.changed) {
            RvDrawPointer();
            g_stRvPointer.shown = 1;
            g_stRvPointer.shownY = g_stRvPointer.y;
        }
        g_stRvPointer.changed = 0;
        return;
    }
    g_anRvFirstRow[view] = RV_SCREEN_HEIGHT;
    g_anRvEndRow[view] = 0;
    ClearOTagR(table, 1);
    for (row = first; row < end;) {
        int page = row / RV_PAGE_ROWS;
        int rows = (page + 1) * RV_PAGE_ROWS - row;
        int texel;

        if (rows > end - row)
            rows = end - row;
        for (texel = 0; texel < RV_SCREEN_WIDTH; texel += RV_PAGE_TEXELS) {
            int texels = RV_SCREEN_WIDTH - texel;

            if (texels > RV_PAGE_TEXELS)
                texels = RV_PAGE_TEXELS;
            setPolyFT4(strip);
            setShadeTex(strip, 1);
            setXYWH(strip, texel, top + row, texels, rows);
            setUVWH(strip, 0, row - page * RV_PAGE_ROWS, texels - 1,
                    rows - 1);
            /* The last texel and row of a page are 255: a strip that
             * ends on them is drawn a texel short by the GPU's rule and
             * made up by the size. */
            strip->u1 = strip->u3 = (uint8_t)(texels - 1);
            strip->tpage = getTPage(1, 0, RV_TEXTURE_X + texel / 2,
                                    g_nRvViews == 2 ? view * RV_VIEW_PITCH
                                                    : page * RV_PAGE_ROWS);
            strip->clut = getClut(RV_TEXTURE_X, RV_CLUT_Y);
            addPrim(table, strip);
            strip++;
        }
        row += rows;
    }
    DrawOTag(table);
    DrawSync(0);
    if (g_nRvViews == 1 && g_stRvPointer.on &&
        (g_stRvPointer.changed ||
         (first < g_stRvPointer.y + RV_POINTER_H && end > g_stRvPointer.y))) {
        RvDrawPointer();
        g_stRvPointer.shown = 1;
        g_stRvPointer.shownY = g_stRvPointer.y;
    }
    g_stRvPointer.changed = 0;
}

void Ps1ShowText(const char *text)
{
    if (g_nRvTextStream < 0)
        return;
    DrawSync(0);
    FntPrint(g_nRvTextStream, "%s", text);
    FntFlush(g_nRvTextStream);
    DrawSync(0);
}

void Ps1ClearScreen(void)
{
}
