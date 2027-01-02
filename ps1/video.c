/* Frame presentation on the PlayStation's GPU. The game draws 320x200
 * frames of palette indices; each view's frame is a texture with a colour
 * table, drawn on the display. One view has a 320x240 display, with two
 * buffers; the split screen's two share a 640x480 interlaced one, which
 * has room for a single buffer. A view is as many lines high as its frame
 * or twice that, between black bars: stretched to 240 lines, every fifth
 * line of the frame would be shown twice, and so would the parts of the
 * letters on it. */
#include <psxgpu.h>

#include <stdio.h>
#include <string.h>

#include "ps1/ps1.h"

#define PS1_SPLIT_WIDTH 640
#define PS1_SPLIT_HEIGHT 480
#define PS1_SINGLE_WIDTH 320
#define PS1_SINGLE_HEIGHT 240
#define PS1_FRAME_WIDTH 320
#define PS1_FRAME_HEIGHT 200
/* Video memory right of the display: a view's frame every 256 lines, its
 * colour table under it, and the console font at the far edge. */
#define PS1_TEXTURE_X 640
#define PS1_TEXTURE_PITCH 256
#define PS1_CLUT_Y 224
#define PS1_FONT_X 960
/* An 8-bit texture page spans 128 words of video memory, so a frame's 160
 * words are drawn as strips of at most 128 texels, each from the page
 * that starts at it. */
#define PS1_STRIP_TEXELS 128
#define PS1_STRIP_COUNT 3

enum {
    PS1_LAYOUT_SIDE_BY_SIDE, /* two 320x200 views, at their own shape */
    PS1_LAYOUT_SIDE_BY_SIDE_TALL, /* two 320x400 views */
    PS1_LAYOUT_STACKED_WIDE, /* two 640x200 views */
    PS1_LAYOUT_STACKED,      /* two 320x200 views, one above the other */
    PS1_LAYOUT_COUNT
};

static DISPENV g_stPs1Display;
static DRAWENV g_stPs1Draw;
static int g_nPs1ViewCount = 1;
static int g_nPs1View;
static int g_nPs1Layout = PS1_LAYOUT_SIDE_BY_SIDE;
static int g_nPs1ClearFrames;
static int g_nPs1BackBuffer;
static int g_abPs1ViewLoaded[PS1_VIEW_COUNT];
static uint16_t g_awPs1Clut[PS1_VIEW_COUNT][256];
static int g_nPs1TextStream = -1;

static int Ps1ScreenWidth(void)
{
    return g_nPs1ViewCount == 1 ? PS1_SINGLE_WIDTH : PS1_SPLIT_WIDTH;
}

static int Ps1ScreenHeight(void)
{
    return g_nPs1ViewCount == 1 ? PS1_SINGLE_HEIGHT : PS1_SPLIT_HEIGHT;
}

/* The display for the views there are. With one, the buffer not shown is
 * drawn; with two, the one buffer is both drawn and shown. */
static void Ps1SetDisplay(void)
{
    int single = g_nPs1ViewCount == 1;
    int shown = single && g_nPs1BackBuffer == 0 ? PS1_SINGLE_HEIGHT : 0;
    int drawn = single ? g_nPs1BackBuffer * PS1_SINGLE_HEIGHT : 0;

    SetDefDispEnv(&g_stPs1Display, 0, shown, Ps1ScreenWidth(),
                  Ps1ScreenHeight());
    g_stPs1Display.isinter = !single;
    SetDefDrawEnv(&g_stPs1Draw, 0, drawn, Ps1ScreenWidth(),
                  Ps1ScreenHeight());
    g_stPs1Draw.dfe = !single;
    g_stPs1Draw.isbg = 0;
    PutDispEnv(&g_stPs1Display);
    PutDrawEnv(&g_stPs1Draw);
}

void Ps1InitializeVideo(void)
{
    ResetGraph(0);
    g_nPs1ClearFrames = 2;
    Ps1SetDisplay();
    FntLoad(PS1_FONT_X, 0);
    g_nPs1TextStream = FntOpen(8, 8, PS1_SINGLE_WIDTH - 16,
                               PS1_SINGLE_HEIGHT - 16, 0, 256);
    SetDispMask(1);
}

int Ps1ViewCount(void)
{
    return g_nPs1ViewCount;
}

void Ps1SetViewCount(int count)
{
    if (count < 1 || count > PS1_VIEW_COUNT || count == g_nPs1ViewCount)
        return;
    DrawSync(0);
    g_nPs1ViewCount = count;
    g_nPs1View = 0;
    g_abPs1ViewLoaded[1] = 0;
    g_nPs1BackBuffer = 0;
    g_nPs1ClearFrames = 2;
    Ps1SetDisplay();
}

void Ps1SelectView(int view)
{
    if (view >= 0 && view < g_nPs1ViewCount)
        g_nPs1View = view;
}

void Ps1CycleSplitLayout(void)
{
    g_nPs1Layout = (g_nPs1Layout + 1) % PS1_LAYOUT_COUNT;
    g_nPs1ClearFrames = 2;
}

/* Where VIEW is on the screen: LINES lines of it, in the middle of the
 * part of the screen that is the view's. */
static void Ps1ViewRectangle(int view, RECT *rectangle)
{
    int lines = PS1_FRAME_HEIGHT;

    if (g_nPs1ViewCount == 1) {
        setRECT(rectangle, 0, (PS1_SINGLE_HEIGHT - lines) / 2,
                PS1_SINGLE_WIDTH, lines);
        return;
    }
    switch (g_nPs1Layout) {
    case PS1_LAYOUT_SIDE_BY_SIDE_TALL:
        lines = 2 * PS1_FRAME_HEIGHT;
        setRECT(rectangle, view * 320, (PS1_SPLIT_HEIGHT - lines) / 2,
                320, lines);
        break;
    case PS1_LAYOUT_STACKED_WIDE:
        setRECT(rectangle, 0, view * 240 + (240 - lines) / 2, 640, lines);
        break;
    case PS1_LAYOUT_STACKED:
        setRECT(rectangle, 160, view * 240 + (240 - lines) / 2, 320,
                lines);
        break;
    default:
        setRECT(rectangle, view * 320, (PS1_SPLIT_HEIGHT - lines) / 2,
                320, lines);
        break;
    }
}

/* Draws the views whose bits are set in VIEWS, and the background when
 * the layout has changed. */
static void Ps1DrawViews(int views)
{
    static POLY_FT4 strips[PS1_VIEW_COUNT * PS1_STRIP_COUNT];
    static TILE background;
    static uint32_t table[1];
    POLY_FT4 *strip = strips;
    RECT rectangle;
    int view;
    int index;

    /* The last frame's primitives are these same ones. */
    DrawSync(0);
    if (g_nPs1ClearFrames > 0)
        views = (1 << PS1_VIEW_COUNT) - 1;
    /* Primitives join the table at its head: the last one added is drawn
     * first. */
    ClearOTagR(table, 1);
    for (view = 0; view < g_nPs1ViewCount; view++) {
        if (!g_abPs1ViewLoaded[view] || (views & (1 << view)) == 0)
            continue;
        Ps1ViewRectangle(view, &rectangle);
        for (index = 0; index < PS1_STRIP_COUNT; index++) {
            int texel = index * PS1_STRIP_TEXELS;
            int texels = PS1_FRAME_WIDTH - texel;
            int left;
            int right;

            if (texels > PS1_STRIP_TEXELS)
                texels = PS1_STRIP_TEXELS;
            left = rectangle.x + texel * rectangle.w / PS1_FRAME_WIDTH;
            right = rectangle.x +
                (texel + texels) * rectangle.w / PS1_FRAME_WIDTH;
            setPolyFT4(strip);
            /* The colours as they are: shaded, even by nothing, they
             * would be dithered. */
            setShadeTex(strip, 1);
            setXYWH(strip, left, rectangle.y, right - left, rectangle.h);
            setUVWH(strip, 0, 0, texels, PS1_FRAME_HEIGHT);
            strip->tpage = getTPage(
                1, 0, PS1_TEXTURE_X + texel / 2, view * PS1_TEXTURE_PITCH);
            strip->clut = getClut(
                PS1_TEXTURE_X, view * PS1_TEXTURE_PITCH + PS1_CLUT_Y);
            addPrim(table, strip);
            strip++;
        }
    }
    if (g_nPs1ClearFrames > 0) {
        g_nPs1ClearFrames--;
        setTile(&background);
        setRGB0(&background, 0, 0, 0);
        setXY0(&background, 0, 0);
        setWH(&background, Ps1ScreenWidth(), Ps1ScreenHeight());
        addPrim(table, &background);
    }
    DrawOTag(table);
    {
        void Ps1SteadyFrame(void);

        Ps1SteadyFrame();
    }
    if (g_nPs1ViewCount == 1) {
        /* Show what was drawn, and draw the other buffer next. The split
         * screen's one buffer is drawn while the game goes on. */
        DrawSync(0);
        VSync(0);
        g_nPs1BackBuffer ^= 1;
        Ps1SetDisplay();
    }
}

/* The game's palette is 256 [blue, green, red, pad] entries. Black takes
 * the mask bit, as a colour of all zeroes is transparent in a texture. */
static void Ps1LoadPalette(int view, const unsigned char *palette)
{
    uint16_t *clut = g_awPs1Clut[view];
    RECT rectangle;
    int index;

    for (index = 0; index < 256; index++) {
        unsigned int colour = (palette[2] >> 3) |
            ((palette[1] >> 3) << 5) | ((palette[0] >> 3) << 10);

        clut[index] = colour != 0 ? colour : 0x8000;
        palette += 4;
    }
    setRECT(&rectangle, PS1_TEXTURE_X,
            view * PS1_TEXTURE_PITCH + PS1_CLUT_Y, 256, 1);
    /* The upload is queued with the rectangle's address: finish it. */
    LoadImage(&rectangle, (const uint32_t *)clut);
    DrawSync(0);
}

int SdlPresentIndexedFrame(const unsigned char *pixels,
                           const unsigned char *palette)
{
    RECT rectangle;

    if (pixels == 0 || palette == 0 || ((unsigned int)pixels & 3) != 0)
        return 0;
    DrawSync(0);
    Ps1LoadPalette(g_nPs1View, palette);
    setRECT(&rectangle, PS1_TEXTURE_X, g_nPs1View * PS1_TEXTURE_PITCH,
            PS1_FRAME_WIDTH / 2, PS1_FRAME_HEIGHT);
    LoadImage(&rectangle, (const uint32_t *)pixels);
    DrawSync(0);
    g_abPs1ViewLoaded[g_nPs1View] = 1;
    Ps1DrawViews(1 << g_nPs1View);
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
    Ps1NoteFrame();
#endif
    return 1;
}

void SdlWaitForVerticalBlank(void)
{
    VSync(0);
}

int SdlInitializeVideo(void *window)
{
    (void)window;
    return 1;
}

void SdlShutdownVideo(void)
{
}

/* Both buffers black. */
void Ps1ClearScreen(void)
{
    static FILL all;

    DrawSync(0);
    setFill(&all);
    setRGB0(&all, 0, 0, 0);
    setXY0(&all, 0, 0);
    setWH(&all, PS1_SPLIT_WIDTH, 511);
    DrawPrim((const uint32_t *)&all);
    DrawSync(0);
}

/* A message over whatever is on screen, for errors with no way back. */
void Ps1ShowText(const char *text)
{
    if (g_nPs1TextStream < 0)
        return;
    DrawSync(0);
    FntPrint(g_nPs1TextStream, "%s", text);
    FntFlush(g_nPs1TextStream);
    DrawSync(0);
    /* It went to the buffer that is not shown: show that one. */
    if (g_nPs1ViewCount == 1) {
        g_nPs1BackBuffer ^= 1;
        Ps1SetDisplay();
    }
    /* The text may reach the bars, which a view's frame does not cover. */
    g_nPs1ClearFrames = 2;
}
