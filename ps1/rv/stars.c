/* The stars on screen, placed by the console's geometry unit.
 *
 * The game's sky is some 1,370 stars on the six faces of a cube round
 * the camera, each made from the star system's seed by a few
 * multiplications; every frame the game makes them again and turns each
 * by the camera's basis (its c_stars_place, twins.c: three sums of
 * products a star and two divisions). The console multiplies slowly, but
 * it has a unit made for exactly those sums. So the stars are made once
 * a system and kept, and a frame is the GTE's turn-and-project for the
 * stars of the cells in view, three at a time, division and all; when
 * the camera has not turned since the last frame, nothing. The same
 * stars in the same order as the game's own, each within two pixels of
 * where the game's arithmetic puts it. */
#include <stdint.h>

#include "ps1/rv/rvps1.h"

#define STARS_MIDDLE 49
#define STARS_EDGE 28
#define STARS_CORNER 17
#define STAR_FOCAL 320
#define STAR_CELL 683
#define STAR_FACE 1024
#define STAR_DEPTH INT32_C(140000)
#define STAR_THROW INT32_C(124000)
#define STARS (6 * (STARS_MIDDLE + 4 * STARS_EDGE + 4 * STARS_CORNER))

#include <string.h>

/* A star as the GTE takes a vector: across its face, up it, the face's
 * distance; its colour's choice in the spare word. */
typedef struct {
    int16_t u, v, face;
    uint16_t colour;
} RvSkyStar;
static RvSkyStar g_astRvSky[STARS + 2];
static uint16_t g_awRvCellStart[6 * 9 + 1];
static unsigned int g_nRvSkySeed = 0xffffffffu;

static void RvMakeSky(unsigned int seed)
{
    int f, j, i, at = 0;

    for (f = 0; f < 6; f++)
        for (j = 0; j < 3; j++)
            for (i = 0; i < 3; i++) {
                uint16_t h = (uint16_t)((uint16_t)(f + 1) * 40503u +
                                        (uint16_t)(i + 1) * 25173u +
                                        (uint16_t)(j + 1) * 13849u +
                                        (uint16_t)seed);
                int16_t ou = (int16_t)(i * STAR_CELL - STAR_FACE);
                int16_t ov = (int16_t)(j * STAR_CELL - STAR_FACE);
                int n = (i == 1) + (j == 1) == 2 ? STARS_MIDDLE :
                    (i == 1) + (j == 1) == 1 ? STARS_EDGE : STARS_CORNER;

                g_awRvCellStart[f * 9 + j * 3 + i] = (uint16_t)at;
                for (; n > 0; n--, h = (uint16_t)(h + 52711u)) {
                    uint16_t t = (uint16_t)((uint32_t)h * 25173u + 13849u);
                    uint16_t wa, wb;

                    t ^= (uint16_t)(t >> 7);
                    wa = (uint16_t)((uint32_t)t * 40503u + 1u);
                    wa ^= (uint16_t)(wa >> 6);
                    wb = (uint16_t)((uint32_t)wa * 25173u + 13849u);
                    wb ^= (uint16_t)(wb >> 5);
                    g_astRvSky[at].u = (int16_t)
                        (ou + (int16_t)(((uint32_t)wa * STAR_CELL) >> 16));
                    g_astRvSky[at].v = (int16_t)
                        (ov + (int16_t)(((uint32_t)wb * STAR_CELL) >> 16));
                    g_astRvSky[at].face = STAR_FACE;
                    t = (uint16_t)((uint32_t)wb * 40503u + 1u);
                    t ^= (uint16_t)(t >> 6);
                    g_astRvSky[at].colour = t;
                    at++;
                }
            }
    g_awRvCellStart[6 * 9] = (uint16_t)at;
    /* (two more for the last three's sake: behind every camera) */
    memset(&g_astRvSky[at], 0, 2 * sizeof g_astRvSky[0]);
    g_nRvSkySeed = seed;
}

/* The geometry unit, switched on (the status register's bit for the
 * second coprocessor). */
static void RvGeometryOn(void)
{
    unsigned int status;

    /* (each time: a BIOS, or an emulator's stand-in for one, may hand
     * the status register back without the bit, and the unit's
     * instructions then do nothing and the stars are wherever the last
     * results were) */
    __asm__ volatile("mfc0 %0, $12; nop" : "=r"(status));
    if ((status & 0x40000000u) != 0)
        return;
    status |= 0x40000000u;
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(status));
}

static void RvControl(int which, unsigned int word)
{
    switch (which) {
    case 0: __asm__ volatile("ctc2 %0, $0" : : "r"(word)); break;
    case 1: __asm__ volatile("ctc2 %0, $1" : : "r"(word)); break;
    case 2: __asm__ volatile("ctc2 %0, $2" : : "r"(word)); break;
    case 3: __asm__ volatile("ctc2 %0, $3" : : "r"(word)); break;
    case 4: __asm__ volatile("ctc2 %0, $4" : : "r"(word)); break;
    case 5: __asm__ volatile("ctc2 %0, $5" : : "r"(word)); break;
    case 6: __asm__ volatile("ctc2 %0, $6" : : "r"(word)); break;
    case 7: __asm__ volatile("ctc2 %0, $7" : : "r"(word)); break;
    case 24: __asm__ volatile("ctc2 %0, $24" : : "r"(word)); break;
    case 25: __asm__ volatile("ctc2 %0, $25" : : "r"(word)); break;
    case 26: __asm__ volatile("ctc2 %0, $26" : : "r"(word)); break;
    }
}

/* The matrix, three rows of three: the unit's ones are 4096, the
 * game's 256. */
static void RvGeometryMatrix(int a, int b, int c, int d, int e, int f,
                             int g, int h, int i)
{
    RvControl(0, ((unsigned int)(b * 16) << 16) |
              ((unsigned int)(a * 16) & 0xffffu));
    RvControl(1, ((unsigned int)(d * 16) << 16) |
              ((unsigned int)(c * 16) & 0xffffu));
    RvControl(2, ((unsigned int)(f * 16) << 16) |
              ((unsigned int)(e * 16) & 0xffffu));
    RvControl(3, ((unsigned int)(h * 16) << 16) |
              ((unsigned int)(g * 16) & 0xffffu));
    RvControl(4, (unsigned int)(i * 16));
}

/* The last frame's, for a camera that has not turned. */
static struct {
    unsigned int seed;
    long basis[9];
    int cx, cy, rows, most, count;
    short stars[256 * 3];
} g_stRvLast = { 0xffffffffu, { 0 }, 0, 0, 0, 0, 0, { 0 } };

int RvStarsFast(unsigned int seed, const long *basis, int cx, int cy,
                int rows, short *out, int most)
{
    int32_t b[9];
    int32_t tx, tu, td;
    short *first = out;
    int on = 0, f, k;

    if (most <= 0)
        return 0;
    if (seed == g_stRvLast.seed && cx == g_stRvLast.cx &&
        cy == g_stRvLast.cy && rows == g_stRvLast.rows &&
        most == g_stRvLast.most &&
        memcmp(basis, g_stRvLast.basis, sizeof g_stRvLast.basis) == 0) {
        memcpy(out, g_stRvLast.stars, (unsigned int)g_stRvLast.count * 6);
        return g_stRvLast.count;
    }
    if (seed != g_nRvSkySeed)
        RvMakeSky(seed);
    RvGeometryOn();
    for (k = 0; k < 9; k++)
        b[k] = (int32_t)basis[k];
    /* The screen's four sides as slopes, as the game has them. */
    tx = cx >= 640 - cx ? cx : 640 - cx;
    tx = (int32_t)((uint32_t)tx * 256u) / STAR_FOCAL + 1;
    tu = (int32_t)((uint32_t)cy * 256u) / STAR_FOCAL + 1;
    td = (int32_t)((uint32_t)(rows - cy) * 256u) / STAR_FOCAL + 1;
    /* No translation; the screen's middle and the focal length. */
    RvControl(5, 0);
    RvControl(6, 0);
    RvControl(7, 0);
    RvControl(24, (unsigned int)cx << 16);
    RvControl(25, (unsigned int)cy << 16);
    RvControl(26, STAR_FOCAL);
    for (f = 0; f < 6 && on < most; f++) {
        int a = f >> 1, bb = (a + 1) % 3, c = (a + 2) % 3;
        int sign = f & 1 ? -1 : 1;
        int32_t fu = b[a], fv = b[bb], fw = b[c] * STAR_FACE * sign;
        int32_t ru = b[3 + a], rv = b[3 + bb];
        int32_t rw = b[3 + c] * STAR_FACE * sign;
        int32_t uu = b[6 + a], uv = b[6 + bb];
        int32_t uw = b[6 + c] * STAR_FACE * sign;
        int cell;

        /* Across the screen, down it, into it. */
        RvGeometryMatrix(ru, rv, b[3 + c] * sign, -uu, -uv, -b[6 + c] * sign,
                         fu, fv, b[c] * sign);
        for (cell = 0; cell < 9 && on < most; cell++) {
            int i = cell % 3, j = cell / 3;
            int32_t mu = (i - 1) * STAR_CELL, mv = (j - 1) * STAR_CELL;
            int32_t deep = mu * fu + mv * fv + fw + STAR_THROW;
            int32_t across, up;
            int star, end;

            if (deep < STAR_DEPTH)
                continue;
            across = mu * ru + mv * rv + rw;
            if (across < 0)
                across = -across;
            up = (int32_t)((uint32_t)(mu * uu + mv * uv + uw) << 8);
            if ((int32_t)((uint32_t)across << 8) >
                (int32_t)((uint32_t)deep * (uint32_t)tx +
                          (uint32_t)STAR_THROW * 256u) ||
                up > (int32_t)((uint32_t)deep * (uint32_t)tu +
                               (uint32_t)STAR_THROW * 256u) ||
                (int32_t)(0u - (uint32_t)up) >
                (int32_t)((uint32_t)deep * (uint32_t)td +
                          (uint32_t)STAR_THROW * 256u))
                continue;
            star = g_awRvCellStart[f * 9 + cell];
            end = g_awRvCellStart[f * 9 + cell + 1];
            for (; star < end; star += 3) {
                const RvSkyStar *three = &g_astRvSky[star];
                uint32_t place[3];
                uint32_t depth[3];
                int which;

                __asm__ volatile(
                    "lwc2 $0, 0(%0); lwc2 $1, 4(%0); "
                    "lwc2 $2, 8(%0); lwc2 $3, 12(%0); "
                    "lwc2 $4, 16(%0); lwc2 $5, 20(%0); "
                    "nop; nop; cop2 0x0280030; "
                    "swc2 $12, 0(%1); swc2 $13, 4(%1); swc2 $14, 8(%1); "
                    "swc2 $17, 0(%2); swc2 $18, 4(%2); swc2 $19, 8(%2)"
                    : : "r"(three), "r"(place), "r"(depth) : "memory");
                for (which = 0; which < 3 && star + which < end; which++) {
                    int sx = (int16_t)place[which];
                    int sy = (int16_t)(place[which] >> 16);

                    if (depth[which] < (uint32_t)(STAR_DEPTH >> 8) ||
                        sx < 0 || sx >= 640 || sy < 0 || sy >= rows)
                        continue;
                    out[0] = (short)sx;
                    out[1] = (short)sy;
                    out[2] = (short)three[which].colour;
                    out += 3;
                    if (++on >= most)
                        break;
                }
                if (on >= most)
                    break;
            }
        }
    }
    g_stRvLast.seed = seed;
    memcpy(g_stRvLast.basis, basis, sizeof g_stRvLast.basis);
    g_stRvLast.cx = cx;
    g_stRvLast.cy = cy;
    g_stRvLast.rows = rows;
    g_stRvLast.most = most;
    g_stRvLast.count = on;
    if (on <= 256)
        memcpy(g_stRvLast.stars, first, (unsigned int)on * 6);
    else
        g_stRvLast.seed = 0xffffffffu;
    return on;
}
