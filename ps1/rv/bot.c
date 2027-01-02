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
    unsigned int fired;     /* frames the trigger was held */
    int nav;                /* the nav point the ship is bound for */
    unsigned int navAt;     /* the frame it became so */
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
    /* (the stick's way: down on the pad lifts the nose) */
    if (up > reach / 12 || (up > reach / 50 + 4 && fine))
        buttons |= PAD_DOWN;
    else if (up < -reach / 12 || (up < -reach / 50 - 4 && fine))
        buttons |= PAD_UP;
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

/* The buttons that turn away from the rock or ship that is coming
 * nearest, or 0 when nothing comes near: by where each will be when it
 * is closest, from its way and the ship's own (a rock drifts, and is
 * met at the two speeds together, so where the nose points says too
 * little). */
static unsigned int RvBotAvoid(int except)
{
    unsigned int buttons = 0;
    int soonest = 150, slot;

    for (slot = 1; slot < RV_SLOTS; slot++) {
        long long px, py, pz, vx, vy, vz, along, speed;
        int steps, mx, my, mz, miss, clearance, across, up;

        if (slot == except ||
            (maybeEntityType[slot] != ET_ASTEROID &&
             maybeEntityType[slot] != ET_SHIP &&
             maybeEntityType[slot] != ET_CAPSHIP))
            continue;
        px = gPositionVector[slot].x - gPositionVector[0].x;
        py = gPositionVector[slot].y - gPositionVector[0].y;
        pz = gPositionVector[slot].z - gPositionVector[0].z;
        vx = gVelocityVector[slot].x - gVelocityVector[0].x;
        vy = gVelocityVector[slot].y - gVelocityVector[0].y;
        vz = gVelocityVector[slot].z - gVelocityVector[0].z;
        speed = vx * vx + vy * vy + vz * vz;
        along = -(px * vx + py * vy + pz * vz);
        if (speed == 0 || along <= 0)
            continue;               /* (going apart) */
        steps = (int)(along / speed);
        if (steps >= soonest)
            continue;
        /* Where it is then, from the ship, in km. */
        mx = (int)((px + vx * steps) >> 8);
        my = (int)((py + vy * steps) >> 8);
        mz = (int)((pz + vz * steps) >> 8);
        miss = RvBotRange(mx, my, mz);
        clearance = (int)gMaybeShipRadius[slot] + (int)gMaybeShipRadius[0] +
            250;
        if (miss > clearance)
            continue;
        soonest = steps;
        across = (mx * gOrientationRightVector[0].x +
                  my * gOrientationRightVector[0].y +
                  mz * gOrientationRightVector[0].z) >> 8;
        up = (mx * gOrientationUpVector[0].x + my * gOrientationUpVector[0].y +
              mz * gOrientationUpVector[0].z) >> 8;
        /* (away from it; the stick's way, down on the pad lifts the
         * nose) */
        buttons = (across >= 0 ? PAD_LEFT : PAD_RIGHT) |
            (up >= 0 ? PAD_UP : PAD_DOWN);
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
    {
        buttons |= PAD_CROSS;
        g_stRvBot.fired++;
    }
    /* (the afterburner to close the distance) */
    if (range > 6000)
        buttons |= PAD_L2;
    return buttons;
}

/* Among rocks the ship goes slowly (they are met at the two speeds
 * together, and what a rock does grows fast with it); in the open, at
 * its full speed. The button for it, now and then, or 0. */
static unsigned int RvBotThrottle(void)
{
    int rocks;

    /* (and slowly between nav points too: the autopilot sets the ship
     * down among a field's rocks at the speed it had, and at its full
     * speed the first rock was its last) */
    (void)RvBotRock(&rocks);
    if (setSpeed[0] > (rocks < 5000 ? 120u : 200u))
        return RvBotTap(4) ? PAD_R2 | PAD_DOWN : 0;
    return 0;
}

/* On to where the enemy is: the autopilot asked for now and then, and
 * slowly, clear of what comes near. */
static unsigned int RvBotTravel(void)
{
    unsigned int buttons;

    if (setSpeed[0] > 200)
        return RvBotThrottle();
    if (RvBotTap(45))
        return PAD_SELECT | PAD_UP;
    if (g_stRvBot.frames % 45 == 1)
        return PAD_SELECT;
    buttons = RvBotAvoid(-1);
    return buttons != 0 ? buttons : RvBotThrottle();
}

/* Home, the fight had: straight for where the flight began (the
 * carrier is not in the world until the ship is near it), not by way of
 * the other nav points and their rocks; then the carrier made the
 * target, asked for clearance on the comm (Triangle held: right for
 * "the target", up for its first line), and flown onto. */
static unsigned int RvBotHome(void)
{
    static const RvVec3 origin = { 0, 0, 0 };
    unsigned int buttons, step = g_stRvBot.frames % 720;
    int carrier, across, up, ahead, range, rocks;

    for (carrier = 1; carrier <= RV_MAX_SHIP_SLOT; carrier++)
        if (maybeEntityType[carrier] == ET_CAPSHIP &&
            commAnimInfo[carrier] == SIDE_TERRAN)
            break;
    if (carrier > RV_MAX_SHIP_SLOT)
        carrier = -1;
    RvBotLocal(carrier >= 0 ? &gPositionVector[carrier] : &origin, &across,
               &up, &ahead);
    range = RvBotRange(across, up, ahead);
    if (carrier >= 0 && range < 20000) {
        if ((int)playerTarget != carrier) {
            if (RvBotTap(40))
                return PAD_SQUARE;
        } else if (step < 60) {
            /* (each held a while: the pad is read several times a step) */
            return step < 12 ? PAD_TRIANGLE
                : step < 24 ? PAD_TRIANGLE | PAD_RIGHT
                : step < 36 ? PAD_TRIANGLE
                : step < 48 ? PAD_TRIANGLE | PAD_UP : PAD_TRIANGLE;
        }
    }
    (void)RvBotRock(&rocks);
    /* (slowly at the last: a carrier is not landed on at speed, nor
     * with the afterburner lit) */
    if (range < 3000 && setSpeed[0] > 150)
        return RvBotTap(4) ? PAD_R2 | PAD_DOWN : 0;
    if (range >= 3000 && rocks > 8000 && setSpeed[0] < 400 && RvBotTap(30))
        return PAD_R2 | PAD_RIGHT;
    buttons = RvBotAvoid(carrier);
    if (buttons == 0)
        buttons = RvBotSteer(across, up, ahead);
    if (range > 8000 && rocks > 8000)
        buttons |= PAD_L2;
    return buttons;
}

/* The buttons the pilot holds this frame of the flight. */
static unsigned int RvBotChoose(void);

/* The pilot's buttons: chosen once a frame of the game's simulation and
 * the same until its next. The pad is read more than once a frame, how
 * often by how long the frame took; counted by readings, what the pilot
 * did depended on the build's speed. */
unsigned int RvBotButtons(void)
{
    static unsigned int last = ~0U;
    static unsigned int buttons;

    if (frameCounter != last) {
        last = frameCounter;
        buttons = RvBotChoose();
    }
    return buttons;
}

static unsigned int RvBotChoose(void)
{
    int enemy, range, rock, across, up, ahead;

    g_stRvBot.frames++;
    /* Full throttle to start with (the second pilot keeps it). */
    if (g_stRvBot.frames < 12)
        return PAD_R2 | PAD_RIGHT;
    if (shipAiState[0] == 9)
        return 0;
    enemy = RvBotEnemy(&range);
    if (g_stRvBot.frames % 300 == 0)
    {
        int rocks;

        (void)RvBotRock(&rocks);
        printf("RV BOT: frame %u nav %u enemy %d at %d km, rock at %d km, "
               "shields %u %u damage %u, kills %d\n", g_stRvBot.frames,
               (unsigned int)currentNavPoint, enemy, range,
               rocks == 0x7fffffff ? -1 : rocks,
               (unsigned int)SHIELD(0, 0), (unsigned int)SHIELD(0, 1),
               (unsigned int)damagePoints[0], g_stRvBot.kills);
        if (enemy >= 0) {
            int a, u, f;

            RvBotLocal(&gPositionVector[enemy], &a, &u, &f);
            printf("RV BOT:   it is %d across %d up %d ahead, type %u state "
                   "%u; gun energy %u, speed set %u, burner %u, fired %u\n",
                   a, u, f, (unsigned int)gInstanceShipTypes[enemy],
                   (unsigned int)shipAiState[enemy],
                   (unsigned int)gunEnergy[0], (unsigned int)setSpeed[0],
                   (unsigned int)rvAfterburner[0], g_stRvBot.fired);
        }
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
        /* (none near yet: the autopilot on to the next nav point, whose
         * field has them, at the speed it has) */
        return RvBotTap(45) ? PAD_SELECT | PAD_UP
            : g_stRvBot.frames % 45 == 1 ? PAD_SELECT : 0;
    }
    /* (the first pilot: on to the fight, and home after it) */
    return g_stRvBot.kills != 0 ? RvBotHome() : RvBotTravel();
}

void RvBotFlightStarted(void)
{
    g_stRvBot.frames = 0;
    g_stRvBot.kills = 0;
    g_stRvBot.dying = 0;
    g_stRvBot.fired = 0;
    g_stRvBot.nav = -1;
    g_stRvBot.navAt = 0;
    printf("RV BOT: pilot %d: flight started\n", g_nPs1BotKind);
}

void RvArenaMisses(void);

void RvBotFlightEnded(int status)
{
    static const char *const endings[] = {
        "flying", "landed", "ejected", "on the carrier", "dead", "quit",
        "carrier lost"
    };

    RvArenaMisses();
    printf("RV BOT: pilot %d: flight ended %s (status %d) after %u frames: "
           "%d kills seen, mission %s\n", g_nPs1BotKind,
           status >= 0 && status <= 6 ? endings[status] : "?", status,
           g_stRvBot.frames, g_stRvBot.kills,
           victoryPoints != 0 ? "won" : "not won");
}

#endif /* PS1_BOT */
