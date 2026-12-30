/* The port's units that serve both games say "wc1.h" for the game's
 * headers; in a Wing Commander II build they find this. It gives them
 * that game's headers, and its names for the few of the game's own
 * things those units use. */
#ifndef PS1_WC2_GAME_H
#define PS1_WC2_GAME_H

#include "game.h"

#define PS1_WC2 1

/* platform.c: the debug heap's counters. */
#define nGuardedAllocationBytes g_dwGuardedAllocationBytes
#define nGuardedAllocationTotalBytes g_dwGuardedAllocationTotalBytes
#define nGuardedAllocationPeakBytes g_dwGuardedAllocationPeakBytes
/* raster.c */
#define abRasterPaletteTranslation g_abRasterPaletteTranslation

#endif /* PS1_WC2_GAME_H */
