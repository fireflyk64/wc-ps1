/* RetroVega's test pilots (a test build, with bot=N in the disc's line
 * of arguments): they fly the player's ship in a flight by pressing
 * the controller's buttons, so what they do goes through the pad's
 * bindings as a person's does. Three, for tests that must end three
 * ways, as ps1/bot.c's for Wing Commander:
 *   0  fights what is hostile, keeps clear of rocks, takes the
 *      autopilot from nav point to nav point and flies home: lands;
 *   1  fights the same, then goes on the afterburner at the nearest
 *      rock: dies on it;
 *   2  turns to face what is hostile and never fires: is shot down.
 * The TTY says how each flight went. */
#include <psxpad.h>
#include <stdio.h>

#include "rv.h"
#include "world.h"

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

#ifdef PS1_BOT

extern int g_nPs1BotKind;
extern int g_bPs1BotAsked;

#define RV_BOT_GUN_KM 2500
#define RV_BOT_SEEN_KM 40000
#define RV_BOT_BOLT_KM 70       /* a bolt's way in a step, about */

static struct {
    unsigned int frames;
    int kills;              /* hostile ships seen dying */
    unsigned int dying;     /* which, a bit a slot */
} g_stRvBot;

/* TARGET as the ship sees it, in km: across, up, ahead. */
static void RvBotLocal(const RvVec3 *target, int *across, int *up, int *ahead)
{
    int x = (target->x - gPositionVector[0].x) >> 8;
    int y = (target->y - gPositionVector[0].y) >> 8;
    int z = (target->z - gPositionVector[0].z) >> 8;

    *across = (x * gOrientationRightVector[0].x +
               y * gOrientationRightVector[0].y +
               z * gOrientationRightVector[0].z) >> 8;
    *up = (x * gOrientationUpVector[0].x + y * gOrientationUpVector[0].y +
           z * gOrientationUpVector[0].z) >> 8;
    *ahead = (x * gOrientationFrontVector[0].x +
              y * gOrientationFrontVector[0].y +
              z * gOrientationFrontVector[0].z) >> 8;
}

static int RvBotRange(int across, int up, int ahead)
{
    unsigned int a = (unsigned int)(across < 0 ? -across : across);
    unsigned int b = (unsigned int)(up < 0 ? -up : up);
    unsigned int c = (unsigned int)(ahead < 0 ? -ahead : ahead);
    unsigned int most = a > b ? (a > c ? a : c) : (b > c ? b : c);

    /* (near enough: the longest side and a third of the others) */
    return (int)(most + (a + b + c - most) / 3);
}

/* The direction buttons that turn the nose to a point: held while it
 * is well off, tapped as it nears the middle. */
static unsigned int RvBotSteer(int across, int up, int ahead)
{
    unsigned int buttons = 0;
    int reach = ahead > 0 ? ahead : 0;
    int fine = g_stRvBot.frames % 3 != 0;

    if (ahead <= 0 && across == 0)
        across = 1;
    if (across > reach / 12 || (across > reach / 50 + 4 && fine))
        buttons |= PAD_RIGHT;
    else if (across < -reach / 12 || (across < -reach / 50 - 4 && fine))
        buttons |= PAD_LEFT;
    if (up > reach / 12 || (up > reach / 50 + 4 && fine))
        buttons |= PAD_UP;
    else if (up < -reach / 12 || (up < -reach / 50 - 4 && fine))
        buttons |= PAD_DOWN;
    return buttons;
}

/* (Fighters: a capital ship is not to be brought down with guns, and a
 * pilot that tried stayed at it for good.) */
static int RvBotHostile(int slot)
{
    return maybeEntityType[slot] == ET_SHIP &&
        commAnimInfo[slot] != SIDE_TERRAN;
}

/* The nearest hostile ship still flying, or -1. */
static int RvBotEnemy(int *range)
{
    int best = -1, slot, across, up, ahead, distance;

    *range = RV_BOT_SEEN_KM;
    for (slot = 1; slot <= RV_MAX_SHIP_SLOT; slot++) {
        if (!RvBotHostile(slot))
            continue;
        if (shipAiState[slot] == 9) {
            if (!(g_stRvBot.dying >> slot & 1)) {
                g_stRvBot.dying |= 1u << slot;
                g_stRvBot.kills++;
            }
            continue;
        }
        g_stRvBot.dying &= ~(1u << slot);
        RvBotLocal(&gPositionVector[slot], &across, &up, &ahead);
        distance = RvBotRange(across, up, ahead);
        if (distance < *range) {
            *range = distance;
            best = slot;
        }
    }
    return best;
}

/* The nearest rock, or -1. */
static int RvBotRock(int *range)
{
    int best = -1, slot, across, up, ahead, distance;

    *range = 0x7fffffff;
    for (slot = 1; slot < RV_SLOTS; slot++) {
        if (maybeEntityType[slot] != ET_ASTEROID)
            continue;
        RvBotLocal(&gPositionVector[slot], &across, &up, &ahead);
        distance = RvBotRange(across, up, ahead);
        if (distance < *range) {
            *range = distance;
            best = slot;
        }
    }
    return best;
}

/* The buttons that turn away from the rock or ship the nose is headed
 * for, or 0 when the way is clear. */
static unsigned int RvBotAvoid(int except)
{
    unsigned int buttons = 0;
    int nearest = 1500, slot, across, up, ahead, clearance;

    for (slot = 1; slot < RV_SLOTS; slot++) {
        if (slot == except ||
            (maybeEntityType[slot] != ET_ASTEROID &&
             maybeEntityType[slot] != ET_SHIP &&
             maybeEntityType[slot] != ET_CAPSHIP))
            continue;
        RvBotLocal(&gPositionVector[slot], &across, &up, &ahead);
        clearance = (int)gMaybeShipRadius[slot] + (int)gMaybeShipRadius[0] +
            150;
        if (ahead <= -clearance || ahead >= nearest || across > clearance ||
            across < -clearance || up > clearance || up < -clearance)
            continue;
        nearest = ahead;
        buttons = (across >= 0 ? PAD_LEFT : PAD_RIGHT) |
            (up >= 0 ? PAD_DOWN : PAD_UP);
    }
    return buttons;
}

static int RvBotTap(unsigned int period)
{
    return g_stRvBot.frames % period == 0;
}

static unsigned int RvBotFight(int enemy, int range)
{
    RvVec3 aim = gPositionVector[enemy];
    unsigned int buttons;
    int across, up, ahead;
    int steps = range / RV_BOT_BOLT_KM;

    /* Where it will be when a bolt fired now gets there. */
    if (steps > 40)
        steps = 40;
    aim.x += (gVelocityVector[enemy].x - gVelocityVector[0].x) * steps;
    aim.y += (gVelocityVector[enemy].y - gVelocityVector[0].y) * steps;
    aim.z += (gVelocityVector[enemy].z - gVelocityVector[0].z) * steps;
    RvBotLocal(&aim, &across, &up, &ahead);
    buttons = RvBotAvoid(enemy);
    if (buttons != 0)
        return buttons;
    buttons = RvBotSteer(across, up, ahead);
    if (ahead > 0 && range < RV_BOT_GUN_KM && across < ahead / 14 + 25 &&
        across > -ahead / 14 - 25 && up < ahead / 14 + 25 &&
        up > -ahead / 14 - 25)
        buttons |= PAD_CROSS;
    /* (the afterburner to close the distance) */
    if (range > 6000)
        buttons |= PAD_L2;
    return buttons;
}

/* On to the next nav point: the autopilot asked for now and then; home
 * (the friendly carrier) flown to when there is nothing else. */
static unsigned int RvBotTravel(void)
{
    int slot, across, up, ahead;
    unsigned int buttons;

    if (RvBotTap(45))
        return PAD_SELECT | PAD_UP;
    if (g_stRvBot.frames % 45 == 1)
        return PAD_SELECT;
    for (slot = 1; slot <= RV_MAX_SHIP_SLOT; slot++)
        if (maybeEntityType[slot] == ET_CAPSHIP &&
            commAnimInfo[slot] == SIDE_TERRAN)
            break;
    if (slot > RV_MAX_SHIP_SLOT)
        return 0;
    RvBotLocal(&gPositionVector[slot], &across, &up, &ahead);
    buttons = RvBotAvoid(slot);
    if (buttons == 0)
        buttons = RvBotSteer(across, up, ahead);
    return buttons;
}

/* The buttons the pilot holds this frame of the flight. */
unsigned int RvBotButtons(void)
{
    int enemy, range, rock, across, up, ahead;

    g_stRvBot.frames++;
    /* Full throttle to start with. */
    if (g_stRvBot.frames < 12)
        return PAD_R2 | PAD_RIGHT;
    if (shipAiState[0] == 9)
        return 0;
    enemy = RvBotEnemy(&range);
    if (g_stRvBot.frames % 1500 == 0)
    {
        int rocks;

        (void)RvBotRock(&rocks);
        printf("RV BOT: frame %u nav %u enemy %d at %d km, rock at %d km, "
               "shields %u %u damage %u, kills %d\n", g_stRvBot.frames,
               (unsigned int)currentNavPoint, enemy, range,
               rocks == 0x7fffffff ? -1 : rocks,
               (unsigned int)SHIELD(0, 0), (unsigned int)SHIELD(0, 1),
               (unsigned int)damagePoints[0], g_stRvBot.kills);
    }
    if (g_nPs1BotKind == 2) {
        /* (nose on the enemy, guns cold) */
        if (enemy < 0)
            return RvBotTap(45) ? PAD_SELECT | PAD_UP : 0;
        RvBotLocal(&gPositionVector[enemy], &across, &up, &ahead);
        return RvBotSteer(across, up, ahead);
    }
    if (enemy >= 0)
        return RvBotFight(enemy, range);
    if (g_nPs1BotKind == 1 && g_stRvBot.kills != 0) {
        /* (the fight had: now the nearest rock, when the way on has
         * brought some near) */
        rock = RvBotRock(&range);
        if (rock >= 0 && range < 6000) {
            RvBotLocal(&gPositionVector[rock], &across, &up, &ahead);
            return RvBotSteer(across, up, ahead) | PAD_L2;
        }
    }
    return RvBotTravel();
}

void RvBotFlightStarted(void)
{
    g_stRvBot.frames = 0;
    g_stRvBot.kills = 0;
    g_stRvBot.dying = 0;
    printf("RV BOT: pilot %d: flight started\n", g_nPs1BotKind);
}

void RvBotFlightEnded(int status)
{
    static const char *const endings[] = {
        "flying", "landed", "ejected", "on the carrier", "dead", "quit",
        "carrier lost"
    };

    printf("RV BOT: pilot %d: flight ended %s (status %d) after %u frames: "
           "%d kills seen, mission %s\n", g_nPs1BotKind,
           status >= 0 && status <= 6 ? endings[status] : "?", status,
           g_stRvBot.frames, g_stRvBot.kills,
           victoryPoints != 0 ? "won" : "not won");
}

#endif /* PS1_BOT */
