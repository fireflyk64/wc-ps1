/* What RetroVega's native build has from its host's C library and from
 * its planets' ground, and the console does not. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

long labs(long value)
{
    return value < 0 ? -value : value;
}

/* The native build's switches from the environment: none are set. */
char *getenv(const char *name)
{
    (void)name;
    return 0;
}

/* The game never ends here. */
int atexit(void (*function)(void))
{
    (void)function;
    return 0;
}

unsigned long strtoul(const char *text, char **end, int base)
{
    return (unsigned long)strtol(text, end, base);
}

/* A wreck's debris (debris.c there, the DOS build's sprite card's code)
 * keeps 387 KB of pictures and makes them in floating point: left out, as
 * on a DOS machine without the card. */
void rv_debris_prepare(void)
{
}

uint32_t rv_debris_draw(const void *debris, uint8_t *frame, int frameRow,
                        int stride, int first, int end, int left, int right,
                        const short *extents, int extentRow, int extentRows)
{
    (void)debris;
    (void)frame;
    (void)frameRow;
    (void)stride;
    (void)first;
    (void)end;
    (void)left;
    (void)right;
    (void)extents;
    (void)extentRow;
    (void)extentRows;
    return 0;
}

/* A planet's ground (terrain.c there) takes megabytes and floating point
 * by the frame: it is left out, and a planet mission is flown over
 * nothing, as on a DOS machine whose making of the ground failed. */
void *tr_begin(const void *description, const void *stamps,
               const uint8_t *palette)
{
    (void)description;
    (void)stamps;
    (void)palette;
    return 0;
}

int tr_build(void *planet) { (void)planet; return -1; }
int tr_ready(const void *planet) { (void)planet; return 0; }
void tr_palette(void *planet, const uint8_t *palette) { (void)planet; (void)palette; }
void tr_free(void *planet) { (void)planet; }
int tr_same(const void *planet, const void *description, const void *stamps)
{
    (void)planet;
    (void)description;
    (void)stamps;
    return 0;
}
void tr_column(const void *planet, int32_t x, int32_t y, int32_t z, void *out)
{
    (void)planet;
    (void)x;
    (void)y;
    (void)z;
    (void)out;
}
int tr_from_km(const void *mission, void *description, void *stamps)
{
    (void)mission;
    (void)description;
    (void)stamps;
    return 0;
}
void tr_from_records(const void *planet, const void *navs, int count,
                     void *out)
{
    (void)planet;
    (void)navs;
    (void)count;
    (void)out;
}
void tr_view(void *planet, const void *camera) { (void)planet; (void)camera; }
uint32_t tr_blit(void *planet, uint8_t *frame, int frameRow, int stride,
                 int first, int end, int left, int right,
                 const int16_t *extents, int extentRow, int extentRows)
{
    (void)planet;
    (void)frame;
    (void)frameRow;
    (void)stride;
    (void)first;
    (void)end;
    (void)left;
    (void)right;
    (void)extents;
    (void)extentRow;
    (void)extentRows;
    return 0;
}
int tr_seen(const void *planet, const double eye[3], const double point[3])
{
    (void)planet;
    (void)eye;
    (void)point;
    return 1;
}
