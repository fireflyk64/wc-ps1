/* The game's work that the console does its own way: the same pixels,
 * by less of the console's slow memory. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rv.h"
#include "rvasset.h"

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

/* The cockpit's picture. The game draws a frame from the bottom up: the
 * cockpit's whole picture first, 256 KB out of its extended memory, then
 * the world in the opening, then the struts and the instruments over
 * both. Most of the picture is the opening, which is nothing: colour 0
 * from strut to strut. So each row's longest run of colour 0 is found
 * once, and from then on that run is cleared, not copied; the picture's
 * pages for it need not even be in memory, which leaves the ships' views
 * that much more. */
#define RV_LEAST_RUN 64

static unsigned int g_nRvBaseAsset = 0xffffffffU;
static uint16_t g_awRvRunStart[SCR_H];
static uint16_t g_awRvRunEnd[SCR_H];

static void RvFindRuns(const RvAsset __far *asset)
{
    static unsigned char row[SCR_W];
    unsigned int saved = 0;
    int r;

    for (r = 0; r < SCR_H; r++) {
        int best = 0;
        int bestAt = SCR_W;
        int column = 0;

        g_awRvRunStart[r] = g_awRvRunEnd[r] = SCR_W;
        if (r >= (int)asset->h)
            continue;
        dat_read(asset->at + (unsigned long)r * SCR_W, row, SCR_W);
        while (column < SCR_W) {
            int start;

            while (column < SCR_W && row[column] != 0)
                column++;
            start = column;
            while (column < SCR_W && row[column] == 0)
                column++;
            if (column - start > best) {
                best = column - start;
                bestAt = start;
            }
        }
        if (best >= RV_LEAST_RUN) {
            g_awRvRunStart[r] = (uint16_t)bestAt;
            g_awRvRunEnd[r] = (uint16_t)(bestAt + best);
            saved += (unsigned int)best;
        }
    }
#ifdef PS1_BOT
    printf("RV: the cockpit's picture: %u KB of it is the opening\n",
           saved >> 10);
#endif
}

unsigned char *__real_vid_row(int y);
extern unsigned short g_wRvGetBlock;
extern unsigned long g_dwRvGetOffset;

void RvFastImage(unsigned a, int x, int y, int y0, int y1)
{
    const RvAsset __far *asset = dat_asset(a);
    unsigned char two[2];
    unsigned handle;
    unsigned long place;
    unsigned int base;
    int r;

    if (x != 0 || y != 0 || asset->w != SCR_W || asset->kind != RV_KIND_IMG ||
        asset->size < (unsigned long)SCR_W * asset->h) {
        gfx_image(a, x, y, y0, y1);
        return;
    }
    if (g_nRvBaseAsset != a) {
        RvFindRuns(asset);
        g_nRvBaseAsset = a;
    }
    /* Where the picture is in the game's memory: a read of its first
     * bytes goes there (and brings it in, if it is not). The game's own
     * reads look an asset up each time, a dozen moves; from here on the
     * rows are taken straight from the paged memory. */
    g_wRvGetBlock = 0;
    dat_read(asset->at, two, 2);
    if (g_wRvGetBlock == 0) {
        gfx_image(a, x, y, y0, y1);
        return;
    }
    xms_where(g_wRvGetBlock, &handle, &place);
    base = (unsigned int)(place + g_dwRvGetOffset);
    if (y0 < 0)
        y0 = 0;
    if (y1 > (int)asset->h)
        y1 = asset->h;
    if (y1 > SCR_H)
        y1 = SCR_H;
    for (r = y0; r < y1;) {
        unsigned char __far *pixels = vid_row(r);
        unsigned int start = g_awRvRunStart[r];
        unsigned int end = g_awRvRunEnd[r];

        if (start == end) {
            /* Rows without an opening: as many as follow, in one move
             * (their rows lie one after the other). */
            int last = r + 1;

            while (last < y1 && g_awRvRunStart[last] == g_awRvRunEnd[last])
                last++;
            RvArenaRead(base + (unsigned int)r * SCR_W, pixels,
                        (unsigned int)(last - r) * SCR_W);
            r = last;
            continue;
        }
        if (start != 0)
            RvArenaRead(base + (unsigned int)r * SCR_W, pixels, start);
        memset(pixels + start, 0, end - start);
        if (end != SCR_W)
            RvArenaRead(base + (unsigned int)r * SCR_W + end, pixels + end,
                        SCR_W - end);
        r++;
    }
}

/* Columns X0 to X1 of the cockpit's picture, for rows Y0 to Y1: what is
 * under one instrument. */
void RvFastImagePart(unsigned a, int x0, int x1, int y0, int y1)
{
    const RvAsset __far *asset = dat_asset(a);
    unsigned char two[2];
    unsigned handle;
    unsigned long place;
    unsigned int base;
    int r;

    if (asset->w != SCR_W || asset->kind != RV_KIND_IMG ||
        asset->size < (unsigned long)SCR_W * asset->h) {
        gfx_image(a, 0, 0, y0, y1);
        return;
    }
    g_wRvGetBlock = 0;
    dat_read(asset->at, two, 2);
    if (g_wRvGetBlock == 0) {
        gfx_image(a, 0, 0, y0, y1);
        return;
    }
    xms_where(g_wRvGetBlock, &handle, &place);
    base = (unsigned int)(place + g_dwRvGetOffset);
    if (y0 < 0)
        y0 = 0;
    if (y1 > (int)asset->h)
        y1 = asset->h;
    if (y1 > SCR_H)
        y1 = SCR_H;
    if (x0 < 0)
        x0 = 0;
    if (x1 > SCR_W)
        x1 = SCR_W;
    for (r = y0; r < y1 && x0 < x1; r++) {
        /* (the row's part touched, not all of it as vid_row here has it) */
        RvSparseTouch(r, x0, x1);
        RvArenaRead(base + (unsigned int)r * SCR_W + (unsigned int)x0,
                    __real_vid_row(r) + x0, (unsigned int)(x1 - x0));
    }
}
