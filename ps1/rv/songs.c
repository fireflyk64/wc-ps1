/* RetroVega's songs, read from the disc as they are played.
 *
 * The DOS game reads its fifty MIDI files when it starts, turns each into
 * a list of timed events and keeps the lists in extended memory, a
 * megabyte of them, with a table of where each song begins and loops.
 * On the console that would be ten seconds of the start and more memory
 * than there is. So the disc has the lists and the table as the game
 * makes them (RVSONGS.DAT: the game's own music.c run on the build
 * machine, tools/rvsongs.c), and here:
 *
 *   - the game finds no MIDI file to read (RvSongOpen), and starts
 *     without a song;
 *   - then its table is filled from the disc's, and each song is given
 *     a block of the game's memory that is said to be the disc's bytes
 *     (arena.c): nothing of it is read until the song is played, and
 *     then only the part being played.
 *
 * The table is a static of music.c; the linked program's map says where
 * it is (tools/rvsplit.py, with the split screen's). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"
#include "ps1/rv/split.h"

#define RV_SONG_BLOCKS 64
#define RV_SECTOR 2048U
#define RV_SONGS_HEAD (2 * RV_SECTOR)
#define RV_SONG_TABLE_AT 512

unsigned short xms_alloc(unsigned long bytes, int level);
void xms_where(unsigned short block, unsigned *handle,
               unsigned long *offset);

static uint32_t g_adwRvSongsHead[RV_SONGS_HEAD / 4];
static int g_nRvSongsSector = -1;

static unsigned int RvLittle32(const unsigned char *bytes)
{
    return bytes[0] | bytes[1] << 8 | bytes[2] << 16 |
        (unsigned int)bytes[3] << 24;
}

/* Whether the disc has the songs ready-made. */
static int RvSongsOnDisc(void)
{
    static int looked;
    const unsigned char *head = (const unsigned char *)g_adwRvSongsHead;
    FILE *file;

    if (looked)
        return g_nRvSongsSector >= 0;
    looked = 1;
    file = fopen("RVSONGS.DAT", "rb");
    if (file == 0)
        return 0;
    if (fread(g_adwRvSongsHead, 1, RV_SONGS_HEAD, file) == RV_SONGS_HEAD &&
        memcmp(head, "RVSG", 4) == 0 && head[4] <= RV_SONG_BLOCKS)
        g_nRvSongsSector = Ps1FileSector("RVSONGS.DAT");
    fclose(file);
    return g_nRvSongsSector >= 0;
}

/* The music engine opens a file: not a song's, when the disc has the
 * songs as the engine would make them. */
int RvSongFileWanted(const char *name)
{
    size_t length = strlen(name);

    return !(length > 4 && strcmp(name + length - 4, ".MID") == 0 &&
             RvSongsOnDisc());
}

/* After the engine has started: its table of songs, from the disc. */
void RvSongsReady(void)
{
    const unsigned char *head = (const unsigned char *)g_adwRvSongsHead;
    const RvSplitEntry *entry;
    unsigned int songs;
    unsigned int songSize;
    unsigned int at[RV_SONG_BLOCKS];
    unsigned int index;
    unsigned int place = RV_SONGS_HEAD;
    unsigned int ready = 0;
    unsigned char *table = 0;

    if (!RvSongsOnDisc())
        return;
    songs = head[5];
    songSize = head[6] | head[7] << 8;
    for (entry = g_astRvSplitTable; entry->address != 0; entry++) {
        if (entry->kind == RV_SPLIT_SONGS &&
            entry->size == songs * songSize)
            table = (unsigned char *)entry->address;
    }
    if (table == 0 || RV_SONG_TABLE_AT + songs * songSize > RV_SONGS_HEAD) {
        printf("RV: RVSONGS.DAT is not this program's: no music\n");
        return;
    }
    for (index = 0; index < head[4]; index++) {
        at[index] = place;
        place += (RvLittle32(head + 8 + index * 4) + RV_SECTOR - 1) &
            ~(RV_SECTOR - 1);
    }
    memcpy(table, head + RV_SONG_TABLE_AT, songs * songSize);
    for (index = 0; index < songs; index++) {
        /* A song's record begins with its block, here the number of its
         * list in the file; the count of its events follows. */
        unsigned char *song = table + index * songSize;
        unsigned int number = song[0] | song[1] << 8;
        unsigned short block = 0;

        if (number != 0 && number <= head[4]) {
            unsigned int size = RvLittle32(head + 8 + (number - 1) * 4);

            block = xms_alloc(size, 0);
            if (block != 0) {
                unsigned handle;
                unsigned long offset;

                xms_where(block, &handle, &offset);
                RvArenaBack((unsigned int)offset, size,
                            (unsigned int)g_nRvSongsSector * RV_SECTOR +
                            at[number - 1], (int)(index % 250) + 1);
                ready++;
            }
        }
        song[0] = (unsigned char)block;
        song[1] = (unsigned char)(block >> 8);
        if (block == 0)
            memset(song + 4, 0, 4);
    }
    printf("RV: %u songs, read as they are played\n", ready);
}
