/* The memory card: where the files the game writes are kept between
 * sessions, as one save in slot 1. */
#include <psxapi.h>
#include <sys/fcntl.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ps1/ps1.h"

/* The save's name in the console's card manager. */
#ifndef PS1_CARD_TITLE
#define PS1_CARD_TITLE "WING COMMANDER"
#endif

/* The game's own file: PS1_CARD_NAME is WC1 or WC2 (the Makefile). */
#ifndef PS1_CARD_NAME
#define PS1_CARD_NAME "WC1"
#endif
#define PS1_CARD_FILE "bu00:BASLUS-00000" PS1_CARD_NAME
#define PS1_CARD_BLOCK 8192
/* A save's most blocks of the card's fifteen. */
#ifndef PS1_CARD_MAXIMUM_BLOCKS
#define PS1_CARD_MAXIMUM_BLOCKS 4
#endif
/* The save's header: the card manager's title and icon. */
#define PS1_CARD_HEADER 512

static int g_bPs1CardStarted;

void Ps1InitializeCard(void)
{
    /* Before the pads are started: the two share the console's port. */
    InitCARD(1);
    StartCARD();
    _bu_init();
    g_bPs1CardStarted = 1;
}

/* Before the card's files are asked for. A card the console has not
 * read since it was started (or since the card was put in) answers its
 * first request with "a new card", which the console's file calls give
 * up on: the card's list of files is read first, and that answer waved
 * through. */
static void Ps1CardReady(void)
{
    _new_card();
    _card_load(0);
    _card_wait(0);
    _new_card();
}

/* The save's contents after its header, 0 when the card has none. The
 * caller frees them. */
unsigned char *Ps1ReadCard(int *size)
{
    unsigned char *block;
    unsigned char *contents = 0;
    int blocks;
    int file;

    if (!g_bPs1CardStarted)
        return 0;
    Ps1HoldSound(1);
    Ps1CardReady();
    file = open(PS1_CARD_FILE, FREAD);
    if (file < 0) {
        Ps1HoldSound(0);
        return 0;
    }
    block = malloc(PS1_CARD_BLOCK * PS1_CARD_MAXIMUM_BLOCKS);
    if (block != 0 && read(file, block, PS1_CARD_BLOCK) == PS1_CARD_BLOCK &&
        block[0] == 'S' && block[1] == 'C') {
        blocks = block[3];
        if (blocks >= 1 && blocks <= PS1_CARD_MAXIMUM_BLOCKS &&
            (blocks == 1 ||
             read(file, block + PS1_CARD_BLOCK,
                  (blocks - 1) * PS1_CARD_BLOCK) ==
                 (blocks - 1) * PS1_CARD_BLOCK)) {
            *size = blocks * PS1_CARD_BLOCK - PS1_CARD_HEADER;
            contents = malloc(*size);
            if (contents != 0)
                memcpy(contents, block + PS1_CARD_HEADER, *size);
        }
    }
    close(file);
    Ps1HoldSound(0);
    free(block);
    return contents;
}

/* The title, in the two-byte letters the card manager shows. */
static void Ps1CardTitle(unsigned char *title, const char *text)
{
    for (; *text != '\0'; text++) {
        if (*text >= 'A' && *text <= 'Z') {
            *title++ = 0x82;
            *title++ = 0x60 + (*text - 'A');
        } else {
            *title++ = 0x81;
            *title++ = 0x40;
        }
    }
}

/* Writes CONTENTS as the save, making it anew when its size in blocks
 * changes. 0 when there is no card to take it. */
int Ps1WriteCard(const unsigned char *contents, int size)
{
    unsigned char *block;
    int blocks = (PS1_CARD_HEADER + size + PS1_CARD_BLOCK - 1) /
        PS1_CARD_BLOCK;
    int written = 0;
    int index;
    int file;

#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
    printf("WC1: card: %d bytes, %d blocks of at most %d\n", size, blocks,
           PS1_CARD_MAXIMUM_BLOCKS);
#endif
    if (!g_bPs1CardStarted || blocks > PS1_CARD_MAXIMUM_BLOCKS)
        return 0;
    block = malloc(blocks * PS1_CARD_BLOCK);
    if (block == 0)
        return 0;
    memset(block, 0, blocks * PS1_CARD_BLOCK);
    block[0] = 'S';
    block[1] = 'C';
    block[2] = 0x11; /* one icon frame */
    block[3] = blocks;
    Ps1CardTitle(block + 4, PS1_CARD_TITLE);
    /* The icon: a 16-colour table, then 16 rows of 16 pixels. A gold
     * star on blue. */
    block[0x60] = 0x00;
    block[0x61] = 0x28;
    block[0x62] = 0x7f;
    block[0x63] = 0x02;
    for (index = 0; index < 16; index++) {
        int inset = index < 8 ? 7 - index : index - 8;
        int column;

        for (column = inset; column < 16 - inset; column++)
            block[0x80 + index * 8 + column / 2] |=
                (column & 1) != 0 ? 0x10 : 0x01;
    }
    memcpy(block + PS1_CARD_HEADER, contents, size);

    Ps1HoldSound(1);
    Ps1CardReady();
    file = open(PS1_CARD_FILE, FREAD);
    if (file >= 0) {
        unsigned char header[128];
        int existing = read(file, header, sizeof(header)) ==
            (int)sizeof(header) ? header[3] : 0;

        close(file);
        if (existing != blocks)
            erase(PS1_CARD_FILE);
        else
            written = -1; /* the save is there to write over */
    }
    if (written == 0) {
        file = open(PS1_CARD_FILE, FCREATE | FNBLOCKS(blocks));
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
        printf("WC1: card: created %d\n", file);
#endif
        if (file >= 0)
            close(file);
    }
    file = open(PS1_CARD_FILE, FWRITE);
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
    printf("WC1: card: opened %d\n", file);
#endif
    written = 0;
    if (file >= 0) {
        written = write(file, block, blocks * PS1_CARD_BLOCK) ==
            blocks * PS1_CARD_BLOCK;
        close(file);
    }
    Ps1HoldSound(0);
    free(block);
    return written;
}
