/* The split screen's table of the game's state (split_table.py). */
#ifndef PS1_SPLIT_H
#define PS1_SPLIT_H

#define PS1_SPLIT_TABLE_CAPACITY 320

enum {
    PS1_SPLIT_PLAYER, /* a player's own */
    PS1_SPLIT_SHIP,   /* an entry for each object */
    PS1_SPLIT_INDEX,  /* object numbers */
    PS1_SPLIT_BUFFER  /* a pointer to an allocation that is a player's own */
};

typedef struct Ps1SplitEntry {
    unsigned int address;
    unsigned short size;
    unsigned char kind;
    unsigned char count;
} Ps1SplitEntry;

/* Ends at an entry with no address. */
extern const Ps1SplitEntry g_aPs1SplitTable[PS1_SPLIT_TABLE_CAPACITY];

#endif /* PS1_SPLIT_H */
