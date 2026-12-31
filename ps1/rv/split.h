/* RetroVega's split screen: its table of the game's state
 * (tools/rvsplit.py). */
#ifndef PS1_RV_SPLIT_H
#define PS1_RV_SPLIT_H

#define RV_SPLIT_TABLE_CAPACITY 400

enum {
    RV_SPLIT_PLAYER,    /* a player's own */
    RV_SPLIT_SHIP,      /* an entry for each slot */
    RV_SPLIT_INDEX,     /* slot numbers */
    RV_SPLIT_UNUSED,
    RV_SPLIT_TURN,      /* the slots' turns (logic.c's g_turn) */
    RV_SPLIT_MIND,      /* the slots' minds (its g_mind) */
    RV_SPLIT_SONGS = 7, /* not the split screen's: the music engine's table
                         * of songs (songs.c) */
    RV_SPLIT_HUD = 6    /* a player's own: the marks over the view (its
                           g_hud) */
};

typedef struct RvSplitEntry {
    unsigned int address;
    unsigned short size;
    unsigned char kind;
    unsigned char count;
} RvSplitEntry;

/* Ends at an entry with no address. */
extern const RvSplitEntry g_astRvSplitTable[RV_SPLIT_TABLE_CAPACITY];

#endif /* PS1_RV_SPLIT_H */
