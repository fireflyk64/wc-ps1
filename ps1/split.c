/* The split screen: two players in one flight. The game flies one ship,
 * object 0, from one cockpit; here the second player flies the wingman's.
 * The world is simulated once, as the first player's game; around the
 * second player's controls and view, their ship and the first player's
 * change places among the objects, and each player's own state (the
 * controls, the view, the cockpit and the screen it is drawn on) is put
 * where the game keeps it, so the game's code flies and draws for them
 * unchanged. split_state.txt says which state is which. */
#include "wc1.h"
#include "ps1/ps1.h"
#include "ps1/split.h"
#include "net/net.h"

#include <stdlib.h>
#include <string.h>

#define PS1_SCREEN_WIDTH 320
#define PS1_SCREEN_HEIGHT 200
/* The rows of the screen that are each player's own: the dashboard, whose
 * displays are drawn as they change. Above it the view is drawn afresh
 * every frame, and the canopy around the view is the same for both. The
 * console's memory is slow, so no more is exchanged than must be. */
#define PS1_DASHBOARD_TOP 100
#define PS1_DASHBOARD_SIZE \
    ((PS1_SCREEN_HEIGHT - PS1_DASHBOARD_TOP) * PS1_SCREEN_WIDTH)
#define PS1_OBJECT_COUNT 64
/* In an array of all the objects, a player's own: the stars and dust
 * around them, and the eye with its two scratch frames. */
#define PS1_STAR_FIRST 34
#define PS1_STAR_COUNT 15
#define PS1_EYE_FIRST 61
#define PS1_EYE_COUNT 3
#define PS1_BUFFER_CAPACITY 8

/* The other player's copy of an allocation the game keeps one of. */
typedef struct Ps1SplitBuffer {
    unsigned char *copy;
    int size;
} Ps1SplitBuffer;

static int g_bPs1Split;
static int g_nPs1Player;     /* whose state the game's variables hold */
static int g_nPs1SecondShip; /* the second player's object, for the first */
static unsigned char *g_pPs1Shadow; /* the other player's own state */
static unsigned char *g_pPs1ShadowScreen;
static Ps1SplitBuffer g_aPs1Buffers[PS1_BUFFER_CAPACITY] = {
    {0, -1}, {0, -1}, {0, -1}, {0, -1}, {0, -1}, {0, -1}, {0, -1}, {0, -1}
};

int Ps1SplitActive(void)
{
    return g_bPs1Split;
}

/* Whether a player, not the game, flies OBJ. */
int Ps1SplitFlies(short obj)
{
    return g_bPs1Split && obj == g_nPs1SecondShip;
}

static unsigned int Ps1ShadowSize(const Ps1SplitEntry *entry)
{
    if (entry->kind == PS1_SPLIT_PLAYER)
        return entry->size;
    if (entry->kind == PS1_SPLIT_SHIP && entry->count == PS1_OBJECT_COUNT)
        return (entry->size / entry->count) *
            (PS1_STAR_COUNT + PS1_EYE_COUNT);
    return 0;
}

/* Where an entry's state starts in the shadow that is at OFFSET so far:
 * on the same byte of a word as the state itself, so that the two are
 * exchanged a word at a time. */
static unsigned int Ps1ShadowStart(unsigned int offset, unsigned int address)
{
    return offset + ((address - offset) & 3);
}

static void Ps1Exchange(unsigned char *left, unsigned char *right,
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

/* Each player's own state: copied to the shadow when the second player's
 * is made, exchanged with it when the players change. */
static void Ps1VisitPlayerState(int copy)
{
    const Ps1SplitEntry *entry;
    unsigned char *shadow;
    unsigned char *state;
    unsigned int offset = 0;
    unsigned int element;
    unsigned int size;

    for (entry = g_aPs1SplitTable; entry->address != 0; entry++) {
        state = (unsigned char *)entry->address;
        size = Ps1ShadowSize(entry);
        if (size == 0)
            continue;
        if (entry->kind == PS1_SPLIT_SHIP) {
            element = entry->size / entry->count;
            state += PS1_STAR_FIRST * element;
            offset = Ps1ShadowStart(offset, (unsigned int)state);
            shadow = g_pPs1Shadow + offset;
            if (copy) {
                memcpy(shadow, state, PS1_STAR_COUNT * element);
                memcpy(shadow + PS1_STAR_COUNT * element,
                       state + (PS1_EYE_FIRST - PS1_STAR_FIRST) * element,
                       PS1_EYE_COUNT * element);
            } else {
                Ps1Exchange(shadow, state, PS1_STAR_COUNT * element);
                Ps1Exchange(shadow + PS1_STAR_COUNT * element,
                            state + (PS1_EYE_FIRST - PS1_STAR_FIRST) * element,
                            PS1_EYE_COUNT * element);
            }
        } else {
            offset = Ps1ShadowStart(offset, (unsigned int)state);
            shadow = g_pPs1Shadow + offset;
            if (copy)
                memcpy(shadow, state, size);
            else
                Ps1Exchange(shadow, state, size);
        }
        offset += size;
    }
}

/* The two players' ships change places: their entries in each array of
 * the objects, and every object number that names either. */
static void Ps1ExchangeShips(void)
{
    const Ps1SplitEntry *entry;
    unsigned char *state;
    unsigned int element;
    int other = g_nPs1SecondShip;
    int index;
    int value;

    for (entry = g_aPs1SplitTable; entry->address != 0; entry++) {
        state = (unsigned char *)entry->address;
        element = entry->size / entry->count;
        if (entry->kind == PS1_SPLIT_SHIP) {
            Ps1Exchange(state, state + other * element, element);
        } else if (entry->kind == PS1_SPLIT_INDEX) {
            for (index = 0; index < entry->count; index++) {
                switch (element) {
                case 1:
                    value = ((signed char *)state)[index];
                    break;
                case 2:
                    value = ((short *)state)[index];
                    break;
                default:
                    value = ((int *)state)[index];
                    break;
                }
                if (value == 0)
                    value = other;
                else if (value == other)
                    value = 0;
                else
                    continue;
                switch (element) {
                case 1:
                    ((signed char *)state)[index] = value;
                    break;
                case 2:
                    ((short *)state)[index] = value;
                    break;
                default:
                    ((int *)state)[index] = value;
                    break;
                }
            }
        }
    }
}

/* The allocations whose contents are each player's own: the game has
 * one, and the other player's contents wait in a copy. An allocation the
 * game has made anew since (a cockpit loaded again) starts the other
 * player's from what it holds. */
static void Ps1ExchangeBuffers(void)
{
    const Ps1SplitEntry *entry;
    Ps1SplitBuffer *buffer = g_aPs1Buffers;
    unsigned char *block;
    int size;

    for (entry = g_aPs1SplitTable; entry->address != 0; entry++) {
        if (entry->kind != PS1_SPLIT_BUFFER)
            continue;
        if (buffer == &g_aPs1Buffers[PS1_BUFFER_CAPACITY])
            break;
        block = *(unsigned char **)entry->address;
        size = block != 0 ? Ps1MemorySize(block) : -1;
        if (size != buffer->size) {
            free(buffer->copy);
            buffer->copy = size > 0 ? malloc(size) : 0;
            buffer->size = buffer->copy != 0 ? size : -1;
            if (buffer->copy != 0)
                memcpy(buffer->copy, block, size);
        } else if (size > 0) {
            Ps1Exchange(block, buffer->copy, size);
        }
        buffer++;
    }
}

static void Ps1FreeBuffers(void)
{
    int index;

    for (index = 0; index < PS1_BUFFER_CAPACITY; index++) {
        free(g_aPs1Buffers[index].copy);
        g_aPs1Buffers[index].copy = 0;
        g_aPs1Buffers[index].size = -1;
    }
}

/* The other player's turn: their state where the game keeps it, their
 * ship as object 0, their controller and their part of the screen. */
/* The game keeps the 37 views of each capital ship it has loaded, and
 * shows one by pointing the ship at it. When it lets go of a ship's
 * shape it lets go of that view for good: from then on the view is read
 * from the disc each time the ship turns to it, and the one before is
 * left allocated. A player sees that seldom, two players who see the
 * ship from two sides at each change of player. So a view read that way
 * goes back among the kept ones, which the game frees with the rest. */
extern void *aapPacketReferences[4][0x25];
extern short asCapitalShipViewFramesTable[16];

void Ps1KeepCapitalShipViews(void)
{
    int obj;

    if (bCurrentExpandedMemoryAvail == 0)
        return;
    for (obj = 1; obj < 10; obj++) {
        int frame = asCapitalShipViewFramesTable[obj];
        int slot;

        if (aeObjectClass[obj] != OBJECT_CLASS_CAPITAL_SHIP ||
            apObjShapeArray[obj] == 0 || frame < 0 || frame >= 0x25)
            continue;
        for (slot = 1; slot < 3; slot++) {
            if (aObjectResourceSlotsArray[slot].type ==
                (signed char)aeObjectTypeList[obj])
                break;
        }
        if (slot < 3 && aapPacketReferences[slot][frame] == 0)
            aapPacketReferences[slot][frame] = apObjShapeArray[obj];
    }
}

static void Ps1ChangePlayer(void)
{
    Ps1KeepCapitalShipViews();
    Ps1ExchangeShips();
    Ps1VisitPlayerState(0);
    Ps1ExchangeBuffers();
    Ps1Exchange(GetDIBPixelBuffer() + PS1_DASHBOARD_TOP * PS1_SCREEN_WIDTH,
                g_pPs1ShadowScreen, PS1_DASHBOARD_SIZE);
    g_nPs1Player ^= 1;
    Ps1SelectPad(g_nPs1Player);
    Ps1SelectView(g_nPs1Player);
}

/* The object the second player flies: the first player's wingman, while
 * it is a ship in one piece. */
static int Ps1FindSecondShip(void)
{
    int ship = nYourWingman;

    if (ship < 1 || ship > 9 || aeObjectClass[ship] != OBJECT_CLASS_SHIP ||
        aeShipSide[ship] != aeShipSide[0] ||
        aeSpecialManeuvers[ship] == SPECIAL_MANEUVER_BLOWING_UP ||
        aeSpecialManeuvers[0] == SPECIAL_MANEUVER_BLOWING_UP)
        return -1;
    return ship;
}

static void Ps1SplitEnd(void)
{
    if (!g_bPs1Split)
        return;
    if (g_nPs1Player != 0)
        Ps1ChangePlayer();
    Ps1FreeBuffers();
    free(g_pPs1Shadow);
    free(g_pPs1ShadowScreen);
    g_pPs1Shadow = 0;
    g_pPs1ShadowScreen = 0;
    g_bPs1Split = 0;
    Ps1SetViewCount(1);
}

/* RunSpaceFlight, its cockpit drawn and the flight about to start: the
 * second player joins when a second controller is in and the mission
 * gives the first a wingman. Their state starts as a copy of the first
 * player's, the cockpit on the screen with it. */
void Ps1SplitBegin(void)
{
    const Ps1SplitEntry *entry;
    unsigned int size = 0;

    Ps1SplitEnd();
#ifdef PS1_BOT
    Ps1BotFlightStarted();
#endif
    if (!Ps1PadConnected(1) || nTrainSimActive != 0 ||
        bCockpitlessView != 0 || Ps1FindSecondShip() < 0)
        return;
    /* Room for each entry to start on its state's byte of a word. */
    for (entry = g_aPs1SplitTable; entry->address != 0; entry++)
        size += Ps1ShadowSize(entry) + 3;
    if (size == 0)
        return;
    g_pPs1Shadow = malloc(size);
    g_pPs1ShadowScreen = malloc(PS1_DASHBOARD_SIZE);
    if (g_pPs1Shadow == 0 || g_pPs1ShadowScreen == 0) {
        free(g_pPs1Shadow);
        free(g_pPs1ShadowScreen);
        g_pPs1Shadow = 0;
        g_pPs1ShadowScreen = 0;
        return;
    }
    g_nPs1SecondShip = Ps1FindSecondShip();
    g_nPs1Player = 0;
    Ps1VisitPlayerState(1);
    Ps1FreeBuffers();
    memcpy(g_pPs1ShadowScreen,
           GetDIBPixelBuffer() + PS1_DASHBOARD_TOP * PS1_SCREEN_WIDTH,
           PS1_DASHBOARD_SIZE);
    g_bPs1Split = 1;
    Ps1SetViewCount(2);
}

void Ps1SplitFinish(void)
{
#ifdef PS1_BOT
    Ps1BotFlightEnded();
#endif
    Ps1SplitEnd();
}

/* The wingman can change its object between two frames (a new nav point
 * makes the objects again) or be lost; the second player follows it, or
 * leaves the flight. */
static int Ps1SplitContinues(void)
{
    int ship;

    if (!g_bPs1Split)
        return 0;
    ship = Ps1FindSecondShip();
    if (ship < 0) {
        Ps1SplitEnd();
        return 0;
    }
    g_nPs1SecondShip = ship;
    return 1;
}

/* After the first player's frame is shown: the second player's view of
 * the same moment, then their controls, which the next frame's flight
 * takes up as it does the first player's. One change of players a frame
 * does for both. */
void Ps1SplitView(void)
{
    if (!Ps1SplitContinues())
        return;
    if ((Ps1TakePadPresses(0) | Ps1TakePadPresses(1)) & PS1_PAD_LAYOUT)
        Ps1CycleSplitLayout();
    Ps1ChangePlayer();
    RenderSpaceViewFrame();
    update_cockpit();
    DIBslam();
    DIBslamReal();
    HandleSpaceFlightControls();
    Ps1ChangePlayer();
}

void Ps1InitializeSplit(void)
{
}

/* Co-op over the network, which the console has none of; the split
 * screen answers the few calls that keep the game's hands off a ship a
 * player flies. */
int SdlNetSessionRunning(void)
{
    return 0;
}

int SdlNetDirectMission(int *series, int *mission)
{
    (void)series;
    (void)mission;
    return 0;
}

int SdlNetFlyDirectMission(int campaign)
{
    (void)campaign;
    return 0;
}

int SdlNetBarracks(void)
{
    return 0;
}

void SdlNetMissionStarting(void)
{
}

/* RunSpaceFlight tells the SDL2 port where it is, and the split screen
 * goes by that: the flight is announced, its loop begins a frame, a
 * frame is shown, the loop comes round, the flight is over. */
static unsigned char g_bPs1FlightAnnounced;
static unsigned char g_bPs1FlightBegun;
static unsigned char g_bPs1FrameShown;

void SdlBeginHiResHudFlight(void)
{
    g_bPs1FlightAnnounced = 1;
}

void SdlNetFrameTop(void)
{
    if (g_bPs1FlightAnnounced && !g_bPs1FlightBegun) {
        g_bPs1FlightBegun = 1;
        g_bPs1FrameShown = 0;
        Ps1SplitBegin();
    }
}

void SdlDeferFlightFrame(int flightLoop)
{
    if (flightLoop && g_bPs1FlightBegun)
        g_bPs1FrameShown = 1;
}

void SdlNetStatusCheck(void)
{
    Ps1KeepCapitalShipViews();
    if (!g_bPs1FrameShown)
        return;
    g_bPs1FrameShown = 0;
    if (nArcadeState == ARCADE_STATE_FLYING)
        Ps1SplitView();
}

void SdlEndHiResHudFlight(void)
{
    if (g_bPs1FlightBegun)
        Ps1SplitFinish();
    g_bPs1FlightAnnounced = 0;
    g_bPs1FlightBegun = 0;
    g_bPs1FrameShown = 0;
}

void SdlNetMissionEnded(void)
{
}

void SdlNetVictoryCalc(void)
{
}

long SdlNetFrameInterval(long interval)
{
    return interval;
}

void SdlNetTick(void)
{
}

/* The two players' ships bumping each other do no harm, as in the co-op
 * game: flying side by side on one screen, they would wear each other
 * down. Their guns still do. */
int SdlNetDamage(short attacker, short victim, short *damage,
                 const struct FixedVector *direction, int *result)
{
    (void)damage;
    (void)direction;
    if (g_bPs1Split &&
        ((attacker == 0 && victim == g_nPs1SecondShip) ||
         (attacker == g_nPs1SecondShip && victim == 0))) {
        *result = 0;
        return 1;
    }
    return 0;
}

int SdlNetExplode(short attacker, short victim, int *result)
{
    (void)attacker;
    (void)victim;
    (void)result;
    return 0;
}

int SdlNetOutcomeDecided(void)
{
    return 0;
}

int SdlNetRemoveObject(short obj)
{
    (void)obj;
    return 0;
}

int SdlNetFireWeapon(short obj, short weapon, int *result)
{
    (void)obj;
    (void)weapon;
    (void)result;
    return 0;
}

int SdlNetInitShip(short missionShip, short navPoint, short *result)
{
    (void)missionShip;
    (void)navPoint;
    (void)result;
    return 0;
}

int SdlNetSkipSphereShapes(const struct MissionNavPoint *navPoint)
{
    (void)navPoint;
    return 0;
}

int SdlNetSkipIntelligence(short obj)
{
    return Ps1SplitFlies(obj);
}

int SdlNetSkipApproachSpeed(short ship)
{
    return Ps1SplitFlies(ship);
}

int SdlNetKeepFarShip(short obj)
{
    return Ps1SplitFlies(obj);
}

int SdlNetSkipCommMessage(short obj)
{
    (void)obj;
    return 0;
}

int SdlNetAutopilotAllowed(void)
{
    return 1;
}

void SdlNetAutopilotBegin(int view, int obj, short frames)
{
    (void)view;
    (void)obj;
    (void)frames;
}

void SdlNetAutopilotFinished(void)
{
}

int SdlNetLandingFacing(void)
{
    return 0;
}

short SdlNetWreckTime(int type, short time)
{
    (void)type;
    return time;
}
