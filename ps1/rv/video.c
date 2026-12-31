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
    int first = g_anRvFirstRow[view];
    int end = g_anRvEndRow[view];
    int row;

    if (RvSparseOn())
        return;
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
    if (first >= end)
        return;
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
