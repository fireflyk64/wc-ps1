/* RetroVega's split screen: two players in one flight. The game flies one
 * ship, slot 0, from one cockpit; here the second player flies the
 * wingman's.
 *
 * The world is stepped once, as the first player's game. In it the
 * wingman's ship stays the game's own (an AI's), and the second player is
 * its mind: after the game's AI has thought for it (the aiFighterThink
 * hook, which a shared flight's layer watches in DOS), the turn, the
 * trigger, the throttle and the afterburner are put to what the second
 * controller asks.
 *
 * For the second player's picture the two ships change places in every
 * table of the slots, and each player's own state (the controls, the
 * view, the cockpit and its displays) is put where the game keeps it:
 * then the game's own code reads the second controller and draws the
 * second cockpit, with the world's step and what follows it left out.
 * split_state.txt says which state is which. */
#include <stdint.h>
#include <psxpad.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rv.h"
#include "rvhooks.h"
#include "world.h"
#include "logic.h"
#include "campaign.h"

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"
#include "ps1/rv/split.h"

void flight_startup(void);
unsigned short flight_keys(void);
void flight_frame(void);
void flight_music(void);
void flight_autopilot(void);
void autoAnimation_c(unsigned short type, unsigned short mode,
                     unsigned short duration);

/* The fixed block's tables with an entry a slot, and those of them (and
 * of its other bytes) that hold slot numbers: generated from the game's
 * own header. */
static const struct {
    unsigned short offset;
    unsigned short size;
} g_astRvSlotTables[] = {
#include "rvslots.h"
};
#define RV_SLOT_TABLES (sizeof g_astRvSlotTables / sizeof g_astRvSlotTables[0])

/* Where a mind keeps what step_fire does for it, and its afterburner
 * (logic.c's Mind). */
#define RV_MIND_TARGET 4
#define RV_MIND_BURN 7
#define RV_MIND_FIRE 8
#define RV_MIND_LAUNCHER 9
#define RV_FIRE_GUNS 1
#define RV_FIRE_MISSILE 2

static int g_bRvSplit;
static int g_nRvPlayer;         /* whose state the game's variables hold */
static int g_nRvSecond;         /* the second player's slot, for the first */
static int g_bRvSecondPass;     /* the second player's picture is made */
static int g_bRvFirstSecond;               /* ... for the first time this flight */
static unsigned char *g_pbRvShadow;     /* the other player's own state */
static PilotInput g_stRvSecondPilot;
/* A missile asked for and not yet away; the ship the second player has
 * picked as their target (0xff none). */
static int g_bRvSecondMissile;
static unsigned char g_bRvSecondTarget = 0xff;
static unsigned long g_dwRvSecondSpeed;
static unsigned char g_bRvSecondBurner;
static signed char *g_pcRvTurns;
static unsigned char *g_pbRvMinds;
static unsigned int g_nRvMindSize;

int RvSplitActive(void)
{
    return g_bRvSplit;
}

int RvSplitSecondPass(void)
{
    return g_bRvSecondPass;
}

static void RvExchange(unsigned char *left, unsigned char *right,
                       unsigned int size)
{
    unsigned char value;

    if ((((unsigned int)left | (unsigned int)right) & 3) == 0) {
        unsigned int *leftWord = (unsigned int *)left;
        unsigned int *rightWord = (unsigned int *)right;
        unsigned int word;

        for (; size >= 4; size -= 4) {
            word = *leftWord;
            *leftWord++ = *rightWord;
            *rightWord++ = word;
        }
        left = (unsigned char *)leftWord;
        right = (unsigned char *)rightWord;
    }
    while (size-- != 0) {
        value = *left;
        *left++ = *right;
        *right++ = value;
    }
}

/* The players' own state, with the fixed block's part of it. */
static const struct {
    unsigned short offset;
    unsigned short size;
} g_astRvPlayerBlock[] = {
#include "rvplayer.h"
};
#define RV_PLAYER_BLOCKS \
    (sizeof g_astRvPlayerBlock / sizeof g_astRvPlayerBlock[0])

static int RvIsPlayers(const RvSplitEntry *entry)
{
    return entry->kind == RV_SPLIT_PLAYER || entry->kind == RV_SPLIT_HUD;
}

static unsigned int RvShadowSize(void)
{
    const RvSplitEntry *entry;
    unsigned int size = 0;
    unsigned int index;

    for (entry = g_astRvSplitTable; entry->address != 0; entry++) {
        if (RvIsPlayers(entry))
            size += (entry->size + 3U) & ~3U;
    }
    for (index = 0; index < RV_PLAYER_BLOCKS; index++)
        size += (g_astRvPlayerBlock[index].size + 3U) & ~3U;
    return size;
}

/* Copied to the shadow when the second player's is made, exchanged with
 * it when the players change. */
static void RvVisitPlayerState(int copy)
{
    const RvSplitEntry *entry;
    unsigned char *shadow = g_pbRvShadow;
    unsigned int index;

    for (entry = g_astRvSplitTable; entry->address != 0; entry++) {
        if (!RvIsPlayers(entry))
            continue;
        if (copy == 2) {
            /* The gunsight, from the other player's. */
            if (entry->kind == RV_SPLIT_HUD)
                memcpy((void *)entry->address, shadow, entry->size);
        } else if (copy)
            memcpy(shadow, (const void *)entry->address, entry->size);
        else
            RvExchange(shadow, (unsigned char *)entry->address, entry->size);
        shadow += (entry->size + 3U) & ~3U;
    }
    for (index = 0; index < RV_PLAYER_BLOCKS; index++) {
        unsigned char *state = rv_dgroup + g_astRvPlayerBlock[index].offset;
        unsigned int size = g_astRvPlayerBlock[index].size;

        if (copy == 2)
            continue;
        if (copy)
            memcpy(shadow, state, size);
        else
            RvExchange(shadow, state, size);
        shadow += (size + 3U) & ~3U;
    }
}

/* A table of slot numbers, a byte each (0xff none): the two ships' follow
 * them as they change places. */
static void RvRenumber(unsigned char *slots, unsigned int count)
{
    unsigned int index;

    for (index = 0; index < count; index++) {
        if (slots[index] == 0)
            slots[index] = (unsigned char)g_nRvSecond;
        else if (slots[index] == g_nRvSecond)
            slots[index] = 0;
    }
}

/* The two players' ships change places: their entries in every table of
 * the slots, and the slot numbers that name either. */
static void RvExchangeShips(void)
{
    const RvSplitEntry *entry;
    unsigned int index;
    int other = g_nRvSecond;

    for (entry = g_astRvSplitTable; entry->address != 0; entry++) {
        unsigned char *state = (unsigned char *)entry->address;
        unsigned int element;

        if (RvIsPlayers(entry) || entry->count <= other)
            continue;
        element = entry->size / entry->count;
        RvExchange(state, state + other * element, element);
    }
    for (index = 0; index < RV_SLOT_TABLES; index++) {
        unsigned char *state = rv_dgroup + g_astRvSlotTables[index].offset;
        unsigned int element = g_astRvSlotTables[index].size;

        RvExchange(state, state + other * element, element);
    }
    RvRenumber(rvTarget, RV_SLOTS);
    RvRenumber(missileTarget, RV_SLOTS);
    RvRenumber(parentShipForShip, RV_SLOTS);
}

static void RvChangePlayer(void)
{
    RvExchangeShips();
    RvVisitPlayerState(0);
    g_nRvPlayer ^= 1;
    RvSelectPlayer(g_nRvPlayer);
}

/* The slot the second player flies: the first friendly fighter the game
 * itself flies, in one piece. */
static int RvFindSecondShip(void)
{
    int slot;

    for (slot = 1; slot <= RV_MAX_SHIP_SLOT; slot++) {
        if (slot_is_ship((int16_t)slot) && maybeEntityType[slot] == ET_SHIP &&
            rvController[slot] == CTL_AI && shipAiState[slot] != 9 &&
            commAnimInfo[slot] == commAnimInfo[0])
            return slot;
    }
    return -1;
}

static void RvSplitEnd(void)
{
    if (!g_bRvSplit)
        return;
    if (g_nRvPlayer != 0)
        RvChangePlayer();
    if (slot_is_ship((int16_t)g_nRvSecond))
        rvFlags[g_nRvSecond] &= (uint16_t)~RV_FLAG_HUMAN;
    free(g_pbRvShadow);
    g_pbRvShadow = 0;
    g_bRvSplit = 0;
    RvSetViews(1);
    vid_dirty(0, SCR_H);
}

/* Whether a second player has asked to fly: Start on the second
 * controller, aboard ship, and again to stand down. A controller merely
 * being in does not say so: an emulator shows two whatever is plugged
 * in, and a desk can have a stick nobody is holding; the screen was
 * split for a wingman nobody flew, and a stray input turned it. */
int g_bRvSecondAsked;

void RvSecondPoll(void)
{
    static unsigned int before;
    unsigned int buttons = Ps1PadConnected(1) ? Ps1PadButtons(1) : 0;

    if ((buttons & ~before & PAD_START) != 0) {
        g_bRvSecondAsked = !g_bRvSecondAsked;
        /* (the deck's camera says who flies: its rows again) */
        vid_dirty(0, 64);
    }
    before = buttons;
}

/* The flight about to start: the second player joins when they have
 * asked to (above), their controller is in and the mission gives the
 * first a wingman. Their state starts as a copy of the first player's. */
static void RvSplitBegin(void)
{
    const RvSplitEntry *entry;
    int slot;

    RvSplitEnd();
    slot = RvFindSecondShip();
#ifdef PS1_BOT
    {
        int index;

        printf("RV: the second controller %s, a wingman in slot %d\n",
               Ps1PadConnected(1) ? "is in" : "is not in", slot);
        for (index = 0; index < 8; index++)
            printf("RV: slot %d: ship %d, type %d, controller %d, state %d, "
                   "side %d\n", index, slot_is_ship((int16_t)index),
                   maybeEntityType[index], rvController[index],
                   shipAiState[index], commAnimInfo[index]);
    }
#endif
    if (!g_bRvSecondAsked || !Ps1PadConnected(1) || slot < 0)
        return;
    g_pcRvTurns = 0;
    g_pbRvMinds = 0;
    for (entry = g_astRvSplitTable; entry->address != 0; entry++) {
        if (entry->kind == RV_SPLIT_TURN)
            g_pcRvTurns = (signed char *)entry->address;
        if (entry->kind == RV_SPLIT_MIND) {
            g_pbRvMinds = (unsigned char *)entry->address;
            g_nRvMindSize = entry->size / entry->count;
        }
    }
    if (g_pcRvTurns == 0 || g_pbRvMinds == 0 ||
        g_nRvMindSize <= RV_MIND_FIRE)
        return;
    g_pbRvShadow = malloc(RvShadowSize());
    if (g_pbRvShadow == 0)
        return;
    RvVisitPlayerState(1);
    g_nRvSecond = slot;
    g_nRvPlayer = 0;
    g_bRvSplit = 1;
    g_bRvFirstSecond = 1;
    memset(&g_stRvSecondPilot, 0, sizeof g_stRvSecondPilot);
    g_bRvSecondMissile = 0;
    g_bRvSecondTarget = 0xff;
    g_dwRvSecondSpeed = setSpeed[slot];
    g_bRvSecondBurner = 0;
    rvFlags[slot] |= RV_FLAG_HUMAN;
    RvSetViews(2);
    vid_dirty(0, SCR_H);
#ifdef PS1_BOT
    printf("RV: split screen, the second player in slot %d, %u bytes "
           "of each player's own\n", slot, RvShadowSize());
#endif
}

/* After the game's AI has thought for a ship: the second player's does
 * what its player asks. */
void RvSplitThought(int slot)
{
    if (!g_bRvSplit || g_nRvPlayer != 0 || slot != g_nRvSecond)
        return;
    g_pcRvTurns[4 * slot] = g_stRvSecondPilot.steer_x;
    g_pcRvTurns[4 * slot + 1] = g_stRvSecondPilot.steer_y;
    g_pcRvTurns[4 * slot + 2] = g_stRvSecondPilot.roll;
    g_pbRvMinds[slot * g_nRvMindSize + RV_MIND_FIRE] =
        g_stRvSecondPilot.guns ? RV_FIRE_GUNS : 0;
    g_pbRvMinds[slot * g_nRvMindSize + RV_MIND_BURN] = g_bRvSecondBurner;
    setSpeed[slot] = g_dwRvSecondSpeed;
    rvAfterburner[slot] = g_bRvSecondBurner;
    /* Their target is theirs, not the one the AI would fight. */
    if (g_bRvSecondTarget != 0xff && slot_is_ship(g_bRvSecondTarget) &&
        shipAiState[g_bRvSecondTarget] != 9) {
        rvTarget[slot] = g_bRvSecondTarget;
        g_pbRvMinds[slot * g_nRvMindSize + RV_MIND_TARGET] =
            g_bRvSecondTarget;
    } else
        g_bRvSecondTarget = 0xff;
    /* A missile: from the first launcher with a round left, as the
     * game fires an AI's (its step_fire). */
    if (g_bRvSecondMissile) {
        int gun;

        g_bRvSecondMissile = 0;
        for (gun = 0; gun < GUN_COUNT(slot); gun++) {
            const RvWeapon __far *kind = weapon(GUN_TYPE(slot, gun));

            if (kind != 0 &&
                (kind->kind == RV_WK_MISSILE || kind->kind == RV_WK_TORPEDO ||
                 kind->kind == RV_WK_ROCKET) &&
                !(GUN_STATE(slot, gun) & GUN_DESTROYED) &&
                (GUN_STATE(slot, gun) & 0x7f) != 0) {
                g_pbRvMinds[slot * g_nRvMindSize + RV_MIND_FIRE] |=
                    RV_FIRE_MISSILE;
                g_pbRvMinds[slot * g_nRvMindSize + RV_MIND_LAUNCHER] =
                    (unsigned char)gun;
#ifdef PS1_BOT
                printf("RV: the second player's missile from launcher %d at "
                       "target %d\n", gun, rvTarget[slot]);
#endif
                break;
            }
        }
    }
}

/* The second player's turn: their controller read and their picture
 * drawn by the game, as slot 0, with no step of the world. */
static void RvSecondView(void)
{
    if (!slot_is_ship((int16_t)g_nRvSecond) ||
        maybeEntityType[g_nRvSecond] != ET_SHIP) {
        RvSplitEnd();
        return;
    }
    RvChangePlayer();
    if (g_bRvFirstSecond) {
        /* The first player's step has made its gunsight by now: the
         * second's is the same, in the same cockpit. */
        g_bRvFirstSecond = 0;
        RvVisitPlayerState(2);
        vid_dirty(0, SCR_H);
    }
    RvLap(13);
    g_bRvSecondPass = 1;
    (void)flight_keys();
    RvLap(0);
    g_stRvSecondPilot = g_pilot;
    if (g_pilot.missile)
        g_bRvSecondMissile = 1;
    flight_frame();
    RvLap(12);
    g_dwRvSecondSpeed = setSpeed[0];
    g_bRvSecondBurner = rvAfterburner[0];
    g_bRvSecondPass = 0;
    RvChangePlayer();
    /* The target they chose (T, Y, L), in the slots as they now are. */
    {
        unsigned int target = rvTarget[g_nRvSecond];

        g_bRvSecondTarget = target < 32 ? (unsigned char)target : 0xff;
    }
}

/* The flight's loop (the game's rvflight.inc, as its host build has it in
 * flightloop.c), with the second player's turn after each frame of the
 * first's that had a picture. */
unsigned short rv_flight_run(void)
{
    flight_startup();
    /* The picture in two layers from here (sparse.c). */
    RvSparse(1, vid_band_buffer());
    RvArenaFlight(1);
    vid_dirty(0, SCR_H);
    RvSplitBegin();
    for (;;) {
        unsigned short status;

        RvLap(13);
        status = flight_keys();
        RvLap(0);
        if (status)
            missionStatus = status;
        if (missionStatus)
            break;
        flight_frame();
        RvLap(12);
        flight_music();
        if (missionStatus)
            break;
        if (g_bRvSplit && RvFramePictured())
            RvSecondView();
    }
    RvSplitEnd();
    RvArenaFlight(0);
    RvSparse(0, 0);
    RvSetViews(1);
    vid_dirty(0, SCR_H);
    return missionStatus;
}

unsigned short rv_hangar(void)
{
    return runHangarMission();
}

void rv_autopilot_key(void)
{
    if (!g_bRvSecondPass)
        flight_autopilot();
}

void rv_cockpit_pointer(void (*draw)(void))
{
    draw();
}

void autoAnimation_impl(uint16_t type, uint16_t mode, uint16_t duration)
{
    autoAnimation_c(type, mode, duration);
}
