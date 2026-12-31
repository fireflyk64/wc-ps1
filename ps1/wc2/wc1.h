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
/* bot.c: the flight's state, which this game keeps as the first did. */
#define aShipPositionsArray g_aShipPosition
#define aShipRightVector g_aShipRightVector
#define aShipUpVector g_aShipUpVector
#define aShipFwdVec g_aShipForwardVector
#define aShipVelocity g_aShipVelocity
#define anShipSpeed g_anShipSpeed
#define aeObjectClass g_aeObjectClass
#define aeObjectTypeList g_asObjectType
#define aeShipSide g_asShipSide
#define aeSpecialManeuvers g_aeSpecialManeuver
#define asObjectCollisionRadius g_asObjectCollisionRadius
#define acObjOwnersTable g_acObjectOwner
#define acShipTargetTable g_acShipTarget
#define aasShipShield g_aasShipShield
#define aasShipArmor g_aasShipArmor
#define nCommMenuChoiceCount g_nCommMenuChoiceCount
#define abCommMenuChoiceCommands g_abCommMenuChoiceCommand
#define cCurrentObjective g_cCurrentObjective
#define cMissionObjectiveCountValue g_cMissionObjectiveCount
#define aMissionObjectivesArray g_aMissionObjectives
#define pActiveHazardField g_pActiveHazardField
#define nYourWingman g_nYourWingman
#define nArcadeState g_nArcadeState
#define nPlayerKillTotal g_36_cPilotKillCountValue
/* The home ship has cleared the player to land. */
#define bLandingAuthorized g_bLandingCommRequestPending

#endif /* PS1_WC2_GAME_H */
