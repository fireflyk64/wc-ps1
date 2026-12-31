/* RetroVega's songs as the console's disc carries them.
 *
 * The game reads its MIDI files when it starts, turns each into a list
 * of timed events and keeps the lists in extended memory, with a table
 * of the songs: ten seconds of the console's start, and a megabyte and
 * a half that it does not have. This is the game's own music.c reading
 * the same files on the build machine, with a memory driver that keeps
 * what it is given; the disc carries the lists and the table, and on
 * the console the game's table is filled from them and its memory told
 * that the lists are the disc's (ps1/rv/songs.c).
 *
 *   rvsongs OUTPUT     (run in the folder with the .MID files)
 *
 * The file: "RVSG", the block count, the song count, a song record's
 * size; each block's size; at byte 512 the game's table of songs, a
 * record's first field the number of its block here; then from the
 * third sector the blocks, each begun on a sector. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

/* The game's unit itself: its table is its own. */
#include "music.c"

#define SECTOR 2048U
#define BLOCKS 128

static unsigned char *g_apBlock[BLOCKS];
static unsigned long g_anSize[BLOCKS];
static unsigned g_nBlocks;
unsigned char rv_filebuf[1024];
volatile unsigned g_freeze_ticks;
volatile unsigned char g_freeze_hold;
unsigned long opl_steals;
int opl_peak;

XmsBlock xms_alloc(unsigned long bytes, int level)
{
    (void)level;
    if (g_nBlocks == BLOCKS)
        exit(2);
    g_anSize[g_nBlocks] = bytes;
    g_apBlock[g_nBlocks] = calloc(1, bytes + SECTOR);
    return (XmsBlock)(++g_nBlocks);
}

int xms_put(XmsBlock block, unsigned long offset, const void __far *from,
            unsigned long bytes)
{
    memcpy(g_apBlock[block - 1] + offset, from, bytes);
    return 1;
}

int xms_get(XmsBlock block, unsigned long offset, void __far *to,
            unsigned long bytes)
{
    memcpy(to, g_apBlock[block - 1] + offset, bytes);
    return 1;
}

void __far *gfx_boot_take(unsigned long bytes) { return malloc(bytes); }
void gfx_boot_give(void __far *p) { free(p); }
void gfx_boot_reset(void) {}
void gfx_boot_done(void) {}
void mem_short(const char __far *what) { (void)what; }
void freeze_tick(unsigned cs, unsigned ip, const void __far *frame)
{
    (void)cs; (void)ip; (void)frame;
}
void rv_logf(const char __far *format, ...) { (void)format; }
void rv_notef(const char __far *format, ...) { (void)format; }
#undef fopen
FILE *rv_host_fopen(const char *name, const char *mode)
{
    return fopen(name, mode);
}
unsigned inp(unsigned port) { (void)port; return 0xff; }
unsigned outp(unsigned port, unsigned value) { (void)port; return value; }
void _disable(void) {}
void _enable(void) {}
hle_isr _dos_getvect(int n) { (void)n; return 0; }
void _dos_setvect(int n, hle_isr isr) { (void)n; (void)isr; }
void _chain_intr(hle_isr isr) { (void)isr; }
unsigned long ticks(void) { return 0; }
void __far *mem_take(void __far *p, unsigned long bytes, unsigned long want,
                     const char __far *name)
{
    (void)bytes; (void)want; (void)name;
    return p;
}
void mem_give(void __far *p) { (void)p; }
int opl_bank(const unsigned char *data, unsigned long size)
{
    (void)data; (void)size;
    return 1;
}
void opl_init(void) {}
void opl_event(unsigned char st, unsigned char d1, unsigned char d2)
{
    (void)st; (void)d1; (void)d2;
}
void opl_fade(int level) { (void)level; }
void opl_silence(void) {}
void opl_uncache(void) {}
void opl_tick(void) {}

int main(int argc, char **argv)
{
    FILE *out;
    unsigned index;
    static unsigned char head[2 * SECTOR];
    static const unsigned char zero[SECTOR];

    if (argc != 2)
        return 1;
    music_device(MUSIC_OFF);
    printf("rvsongs: %d songs\n", music_init());
    if (512 + sizeof g_song > sizeof head || g_nBlocks > 64)
        return 2;
    memcpy(head, "RVSG", 4);
    head[4] = (unsigned char)g_nBlocks;
    head[5] = MAX_SONGS;
    head[6] = (unsigned char)sizeof(Song);
    head[7] = (unsigned char)(sizeof(Song) >> 8);
    for (index = 0; index < g_nBlocks; index++) {
        head[8 + index * 4] = (unsigned char)g_anSize[index];
        head[9 + index * 4] = (unsigned char)(g_anSize[index] >> 8);
        head[10 + index * 4] = (unsigned char)(g_anSize[index] >> 16);
    }
    memcpy(head + 512, g_song, sizeof g_song);
    if ((out = fopen(argv[1], "wb")) == 0)
        return 1;
    fwrite(head, 1, sizeof head, out);
    for (index = 0; index < g_nBlocks; index++) {
        unsigned long size = g_anSize[index];

        fwrite(g_apBlock[index], 1, size, out);
        if (size % SECTOR)
            fwrite(zero, 1, SECTOR - size % SECTOR, out);
    }
    fclose(out);
    return 0;
}
