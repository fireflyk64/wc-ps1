/* A pilot for testing (make ps1 PS1_BOT=1): it flies each player's ship
 * by pressing that player's buttons, so a mission flown by it goes
 * through the pad's bindings as a person's does. It hunts what is
 * hostile, takes the autopilot between nav points or flies to them when
 * the autopilot will not, and asks to land and lands when the flight
 * path is done. The second player's stays with the first's. The TTY
 * says how each flight ended. */
#include <psxpad.h>

#include "wc1.h"
#include "ps1/ps1.h"

#ifdef PS1_BOT

#define PS1_BOT_PLAYERS 2
/* Ranges, in the game's whole units. */
#define PS1_BOT_GUN_RANGE 3500
#define PS1_BOT_MISSILE_RANGE 6000
#define PS1_BOT_TOO_CLOSE 800     /* (at 350 the pilot was in a dying ship's blast) */
#define PS1_BOT_AFTERBURNER_RANGE 7000
#define PS1_BOT_ENEMY_RANGE 20000
#define PS1_BOT_APPROACH_RANGE 2500

typedef struct Ps1Bot {
    unsigned int frames;
    int autopilotTries;
    int lastObjective;
    int boltSpeed;       /* how far the ship's own bolts go in a frame */
    int fullSpeed;       /* the throttle's top setting */
    unsigned int fleeUntil;
    int landingWait;     /* frames spent asking to land */
    int asking;          /* frames left of asking, the pad the comm display's */
    int gameFrame;       /* the game's frame the buttons were chosen in */
    unsigned int buttons;
    int fieldFrames;     /* frames flown in a field of rocks or mines */
    int holdingOff;      /* flying out from the carrier, to come in again */
} Ps1Bot;

static Ps1Bot g_aPs1Bots[PS1_BOT_PLAYERS];

/* TARGET as the ship sees it: across, up and ahead, in whole units. */
static void Ps1BotLocal(const FixedVector *target, int *across, int *up,
                        int *ahead)
{
    int x = (target->x - aShipPositionsArray[0].x) >> 8;
    int y = (target->y - aShipPositionsArray[0].y) >> 8;
    int z = (target->z - aShipPositionsArray[0].z) >> 8;

    *across = (x * aShipRightVector[0].x + y * aShipRightVector[0].y +
               z * aShipRightVector[0].z) >> 8;
    *up = (x * aShipUpVector[0].x + y * aShipUpVector[0].y +
           z * aShipUpVector[0].z) >> 8;
    *ahead = (x * aShipFwdVec[0].x + y * aShipFwdVec[0].y +
              z * aShipFwdVec[0].z) >> 8;
}

static int Ps1BotRange(int across, int up, int ahead)
{
    FixedVector vector;

    vector.x = across;
    vector.y = up;
    vector.z = ahead;
    return (int)Vector_magnitude(&vector);
}

/* The direction buttons that turn the nose to a point seen at (across,
 * up, ahead): held while it is well off, tapped as it nears the middle,
 * since the turn builds up while a button is held. */
static unsigned int Ps1BotSteer(const Ps1Bot *bot, int across, int up,
                                int ahead)
{
    unsigned int buttons = 0;
    int reach = ahead > 0 ? ahead : 0;
    int fine = bot->frames % 3 != 0;

    if (ahead <= 0 && across == 0)
        across = 1;
    if (across > reach / 16 || (across > reach / 60 + 8 && fine))
        buttons |= PAD_RIGHT;
    else if (across < -reach / 16 || (across < -reach / 60 - 8 && fine))
        buttons |= PAD_LEFT;
    if (up > reach / 16 || (up > reach / 60 + 8 && fine))
        buttons |= PAD_UP;
    else if (up < -reach / 16 || (up < -reach / 60 - 8 && fine))
        buttons |= PAD_DOWN;
    return buttons;
}

/* The nearest hostile ship, or -1. */
static int Ps1BotFindEnemy(int *range)
{
    int best = -1;
    int obj;
    int across;
    int up;
    int ahead;
    int distance;

    *range = PS1_BOT_ENEMY_RANGE;
    for (obj = 1; obj < 10; obj++) {
        if (aeObjectClass[obj] < OBJECT_CLASS_SHIP ||
            aeShipSide[obj] != SIDE_KILRATHI ||
            aeSpecialManeuvers[obj] == SPECIAL_MANEUVER_BLOWING_UP)
            continue;
        Ps1BotLocal(&aShipPositionsArray[obj], &across, &up, &ahead);
        distance = Ps1BotRange(across, up, ahead);
        if (distance < *range) {
            *range = distance;
            best = obj;
        }
    }
    return best;
}

/* The ship to land on: the Tiger's Claw, or in Wing Commander II the
 * mission's home ship or base. */
static int Ps1BotFindCarrier(void)
{
    int obj;

    for (obj = 1; obj < 10; obj++) {
#ifdef PS1_WC2
        if (aeObjectClass[obj] >= OBJECT_CLASS_SHIP &&
            g_asShipMissionIndex[obj] == g_6_nHomeOperationShipIndexValue)
            return obj;
#else
        if (aeObjectClass[obj] >= OBJECT_CLASS_SHIP &&
            aeObjectTypeList[obj] == OBJECT_TYPE_TIGERS_CLAW)
            return obj;
#endif
    }
    return -1;
}

/* The buttons that turn away from the rock, mine or ship that is coming
 * nearest, or 0 when nothing comes near: by where each will be when it
 * is closest, from its way and the ship's own; and, for what is not
 * moving against the ship, by what the nose is headed for. (By the nose
 * alone, a rock that drifted across the ship's way was met with the
 * shields full: the first pilot dead in Wing Commander II's field.) */
static unsigned int Ps1BotAvoid(int except)
{
    unsigned int buttons = 0;
    int nearest = 3000;
    int soonest = 90;
    int obj;
    int across;
    int up;
    int ahead;
    int clearance;

    for (obj = 1; obj <= SPACE_LAST_MOVING_OBJECT; obj++) {
        long long px, py, pz, vx, vy, vz, along, speed;

        if (obj == except ||
            (aeObjectClass[obj] != OBJECT_CLASS_ASTEROID &&
             aeObjectClass[obj] != OBJECT_CLASS_MINE &&
             aeObjectClass[obj] < OBJECT_CLASS_SHIP))
            continue;
        clearance = asObjectCollisionRadius[obj] +
            asObjectCollisionRadius[0] + 320;
        px = aShipPositionsArray[obj].x - aShipPositionsArray[0].x;
        py = aShipPositionsArray[obj].y - aShipPositionsArray[0].y;
        pz = aShipPositionsArray[obj].z - aShipPositionsArray[0].z;
        vx = aShipVelocity[obj].x - aShipVelocity[0].x;
        vy = aShipVelocity[obj].y - aShipVelocity[0].y;
        vz = aShipVelocity[obj].z - aShipVelocity[0].z;
        speed = vx * vx + vy * vy + vz * vz;
        along = -(px * vx + py * vy + pz * vz);
        if (speed != 0 && along > 0 && along / speed < soonest) {
            int frames = (int)(along / speed);
            int mx = (int)((px + vx * frames) >> 8);
            int my = (int)((py + vy * frames) >> 8);
            int mz = (int)((pz + vz * frames) >> 8);
            FixedVector miss;

            miss.x = mx;
            miss.y = my;
            miss.z = mz;
            if ((int)Vector_magnitude(&miss) <= clearance) {
                soonest = frames;
                across = (mx * aShipRightVector[0].x +
                          my * aShipRightVector[0].y +
                          mz * aShipRightVector[0].z) >> 8;
                up = (mx * aShipUpVector[0].x + my * aShipUpVector[0].y +
                      mz * aShipUpVector[0].z) >> 8;
                buttons = (across >= 0 ? PAD_LEFT : PAD_RIGHT) |
                    (up >= 0 ? PAD_DOWN : PAD_UP);
                nearest = 0;
                continue;
            }
        }
        Ps1BotLocal(&aShipPositionsArray[obj], &across, &up, &ahead);
        if (ahead <= -clearance || ahead >= nearest ||
            across > clearance || across < -clearance ||
            up > clearance || up < -clearance)
            continue;
        nearest = ahead;
        buttons = (across >= 0 ? PAD_LEFT : PAD_RIGHT) |
            (up >= 0 ? PAD_DOWN : PAD_UP);
    }
    return buttons;
}

/* Half of every PERIOD frames: a button held long enough to be seen.
 * (The game takes one key a frame of its own, and the pad is read more
 * often than that where there is much to draw: in a field of rocks a
 * key struck for one reading of the pad was down and up again between
 * two of the game's frames, and the throttle never moved.) */
static int Ps1BotHold(const Ps1Bot *bot, unsigned int period)
{
    return bot->frames % period < period / 2;
}

/* Every PERIOD frames: a button struck. For two frames in Wing
 * Commander, which takes a frame's keys before the pad is read: a key
 * down for one frame was down and up in the same taking, and the game
 * saw nothing of it. */
static int Ps1BotTap(const Ps1Bot *bot, unsigned int period)
{
#ifndef PS1_WC2
    if (period > 2)
        return bot->frames % period < 2;
#endif
    return bot->frames % period == 0;
}

/* The speed of the ship's own bolts, from one in flight, for leading a
 * target. */
static void Ps1BotWatchBolts(Ps1Bot *bot)
{
    int obj;

    for (obj = 10; obj <= SPACE_LAST_MOVING_OBJECT; obj++) {
        if (aeObjectClass[obj] == OBJECT_CLASS_PROJECTILE &&
            acObjOwnersTable[obj] == 0) {
            bot->boltSpeed = (int)Vector_magnitude(&aShipVelocity[obj]) >> 8;
            return;
        }
    }
}

static int Ps1BotHull(void)
{
    return aasShipShield[0][0] + aasShipShield[0][1];
}

static unsigned int Ps1BotFight(Ps1Bot *bot, int enemy, int range,
                                int afterburner)
{
    FixedVector aim;
    unsigned int buttons;
    int across;
    int up;
    int ahead;
    int frames;

    /* Shields nearly gone: away on the afterburner until they are back. */
    if (Ps1BotHull() < 12 && bot->frames > bot->fleeUntil + 200)
        bot->fleeUntil = bot->frames + 140;
    if (bot->frames < bot->fleeUntil) {
        Ps1BotLocal(&aShipPositionsArray[enemy], &across, &up, &ahead);
        buttons = Ps1BotAvoid(enemy);
        if (buttons == 0)
            buttons = Ps1BotSteer(bot, -across, -up, -ahead);
        if (!afterburner && Ps1BotTap(bot, 8))
            buttons |= PAD_L2;
        return buttons;
    }
    /* Where the target will be when a bolt fired now gets there. */
    if (bot->boltSpeed == 0)
        Ps1BotWatchBolts(bot);
    aim = aShipPositionsArray[enemy];
    if (bot->boltSpeed > 0) {
        frames = range / bot->boltSpeed;
        if (frames > 40)
            frames = 40;
        aim.x += (aShipVelocity[enemy].x - aShipVelocity[0].x) * frames;
        aim.y += (aShipVelocity[enemy].y - aShipVelocity[0].y) * frames;
        aim.z += (aShipVelocity[enemy].z - aShipVelocity[0].z) * frames;
    }
    Ps1BotLocal(&aim, &across, &up, &ahead);
    if (range < PS1_BOT_TOO_CLOSE && ahead > 0)
        return PAD_UP | (afterburner ? PAD_L2 : 0);
    buttons = Ps1BotAvoid(enemy);
    if (buttons != 0)
        return buttons;
    buttons = Ps1BotSteer(bot, across, up, ahead);
    if (ahead > 0 && across < ahead / 12 + 40 && across > -ahead / 12 - 40 &&
        up < ahead / 12 + 40 && up > -ahead / 12 - 40) {
        if (range < PS1_BOT_GUN_RANGE)
            buttons |= PAD_CROSS;
        if (range < PS1_BOT_MISSILE_RANGE && Ps1BotTap(bot, 40))
            buttons |= PAD_CIRCLE;
    }
    if (acShipTargetTable[0] != enemy && Ps1BotTap(bot, 12))
        buttons |= PAD_SQUARE;
    /* The afterburner closes the distance and is let go to fight. */
    if ((range > PS1_BOT_AFTERBURNER_RANGE) != (afterburner != 0) &&
        Ps1BotTap(bot, 8))
        buttons |= PAD_L2;
    return buttons;
}

/* Asking the Tiger's Claw for clearance: target it, open the
 * communications menu, and take the line for it and then the request. */
static unsigned int Ps1BotRequestLanding(Ps1Bot *bot, int carrier)
{
    int choice;
    int wanted = -1;

    if (!Ps1BotTap(bot, 6))
        return 0;
    if (nCommMenuChoiceCount > 0 &&
        get_mode(VDU_RIGHT) == VDU_MODE_COMMUNICATIONS) {
        for (choice = 0; choice < nCommMenuChoiceCount; choice++) {
#ifdef PS1_WC2
            /* The home ship's line, and then the request to land: a big
             * ship's, a small one's, or a scene's. */
            int command = abCommMenuChoiceCommands[choice];

            if (command == 9 || command == 11 || command == 12 ||
                (wanted < 0 && (command == 3 ||
                                nCommMenuChoiceCount == 1)))
                wanted = choice;
#else
            if (abCommMenuChoiceCommands[choice] == 12 ||
                (abCommMenuChoiceCommands[choice] == 3 && wanted < 0))
                wanted = choice;
#endif
        }
        if (wanted < 0)
            return PAD_CIRCLE;
#ifndef PS1_WC2
        /* (The line is taken by the game's own call, not by the pad:
         * the pad strikes the line's digit down and up at one reading,
         * and a pilot who picks once a frame never had it taken. A
         * person's press is read many times a frame. This pilot tests
         * the flight, not the menu.) */
        Chosen_communicate_option((short)wanted);
        return 0;
#else
        return SdlGetCommunicationMenuSelection() == wanted
            ? PAD_CROSS : PAD_DOWN;
#endif
    }
    if (acShipTargetTable[0] != carrier)
        return PAD_SQUARE;
    return PAD_TRIANGLE;
}

/* Into the Tiger's Claw's bay: from ahead of her bow, straight at her, no
 * faster than the ship's own top speed. */
static unsigned int Ps1BotLand(Ps1Bot *bot, int carrier, int afterburner)
{
    FixedVector approach;
    int across;
    int up;
    int ahead;
    int range;

    if (afterburner)
        return Ps1BotTap(bot, 8) ? PAD_L2 : 0;
#ifdef PS1_WC2
    /* Close to the home ship at an ordinary speed is landed. */
    if (anShipSpeed[0] < bot->fullSpeed && Ps1BotTap(bot, 16))
        return PAD_R2 | PAD_RIGHT;
    Ps1BotLocal(&aShipPositionsArray[carrier], &across, &up, &ahead);
    (void)approach;
    (void)range;
    return Ps1BotSteer(bot, across, up, ahead);
#endif
    approach.x = aShipPositionsArray[carrier].x +
        aShipFwdVec[carrier].x * PS1_BOT_APPROACH_RANGE;
    approach.y = aShipPositionsArray[carrier].y +
        aShipFwdVec[carrier].y * PS1_BOT_APPROACH_RANGE;
    approach.z = aShipPositionsArray[carrier].z +
        aShipFwdVec[carrier].z * PS1_BOT_APPROACH_RANGE;
    Ps1BotLocal(&approach, &across, &up, &ahead);
    range = Ps1BotRange(across, up, ahead);
    /* Once at the point ahead of her, turn in. */
    if (range < 600 || bot->autopilotTries < 0) {
        bot->autopilotTries = -1;
        Ps1BotLocal(&aShipPositionsArray[carrier], &across, &up, &ahead);
    }
    return Ps1BotSteer(bot, across, up, ahead);
}

static unsigned int Ps1BotTravel(Ps1Bot *bot, int afterburner)
{
    const MissionObjective *objective;
    unsigned int buttons;
    int across;
    int up;
    int ahead;

    if (cCurrentObjective < 0 ||
        cCurrentObjective >= cMissionObjectiveCountValue)
        return 0;
    if (cCurrentObjective != bot->lastObjective) {
        bot->lastObjective = cCurrentObjective;
        bot->autopilotTries = 0;
    }
    /* (First of all, in a field: slowly, and clear of what comes near.
     * While the autopilot was being asked the ship flew on at full speed
     * with no one looking, and a rock had it.) */
    if (pActiveHazardField != 0) {
        bot->fieldFrames++;
        /* (the afterburner off before anything: left lit from the
         * fight, its key was the only one the game saw, so the throttle
         * never came down, and the ship went among the rocks at twice
         * its speed) */
        if (afterburner)
            return Ps1BotTap(bot, 8) ? PAD_L2 : 0;
        if (anShipSpeed[0] > bot->fullSpeed / 2 && Ps1BotHold(bot, 8))
            return PAD_R2 | PAD_DOWN;
        buttons = Ps1BotAvoid(-1);
        if (buttons != 0)
            return buttons;
    }
    /* The autopilot, a few times; where it will not (a field of rocks or
     * mines), on the ship's own engines. */
    if (bot->autopilotTries < 4) {
        if (Ps1BotTap(bot, 30)) {
            bot->autopilotTries++;
            return PAD_SELECT | PAD_UP;
        }
        return 0;
    }
    /* A field of rocks or mines is flown at half throttle. */
    if (pActiveHazardField != 0 && anShipSpeed[0] > bot->fullSpeed / 2 &&
        Ps1BotHold(bot, 8))
        return PAD_R2 | PAD_DOWN;
    if (pActiveHazardField == 0 && anShipSpeed[0] < bot->fullSpeed &&
        Ps1BotTap(bot, 16))
        return PAD_R2 | PAD_RIGHT;
    objective = &aMissionObjectivesArray[cCurrentObjective];
    Ps1BotLocal(&objective->position, &across, &up, &ahead);
    buttons = Ps1BotAvoid(-1);
    if (buttons == 0)
        buttons = Ps1BotSteer(bot, across, up, ahead);
    /* The afterburner in open space only: a field is flown slowly. */
    if ((pActiveHazardField == 0) != (afterburner != 0) &&
        Ps1BotTap(bot, 8))
        buttons |= PAD_L2;
    if (Ps1BotTap(bot, 300))
        bot->autopilotTries = 0;
    return buttons;
}

/* The second player keeps near the first, who is their wingman here. */
static unsigned int Ps1BotFollow(Ps1Bot *bot, int afterburner)
{
    unsigned int buttons;
    int leader = nYourWingman;
    int across;
    int up;
    int ahead;
    int range;

    if (leader < 1 || leader > 9)
        return 0;
    Ps1BotLocal(&aShipPositionsArray[leader], &across, &up, &ahead);
    range = Ps1BotRange(across, up, ahead);
    if (range < 800)
        return afterburner && Ps1BotTap(bot, 8) ? PAD_L2 : 0;
    buttons = Ps1BotAvoid(-1);
    if (buttons != 0)
        return buttons;
    buttons = Ps1BotSteer(bot, across, up, ahead);
    if ((range > 4000) != (afterburner != 0) && Ps1BotTap(bot, 8))
        buttons |= PAD_L2;
    return buttons;
}

/* Three pilots, for tests that must end three ways (bot=N on the disc's
 * line of arguments):
 *   0  fights what is hostile, keeps clear of rocks, lands: comes home;
 *   1  fights the same, then goes for the nav point on the afterburner
 *      and, in a field of rocks, straight at the nearest: dies on a rock;
 *   2  turns to face what is hostile and never fires: is shot down. */
extern int g_nPs1BotKind;

/* The second pilot's way on: the afterburner lit and kept lit, the
 * nearest rock if there is a field, else the nav point. */
static unsigned int Ps1BotCharge(Ps1Bot *bot, int afterburner)
{
    const MissionObjective *objective;
    unsigned int buttons = 0;
    int nearest = 0x7fffffff;
    int rock = -1;
    int obj;
    int across;
    int up;
    int ahead;

    for (obj = 1; obj <= SPACE_LAST_MOVING_OBJECT; obj++) {
        int range;

        if (aeObjectClass[obj] != OBJECT_CLASS_ASTEROID)
            continue;
        Ps1BotLocal(&aShipPositionsArray[obj], &across, &up, &ahead);
        range = Ps1BotRange(across, up, ahead);
        if (range < nearest) {
            nearest = range;
            rock = obj;
        }
    }
    if (rock >= 0)
        Ps1BotLocal(&aShipPositionsArray[rock], &across, &up, &ahead);
    else if (cCurrentObjective >= 0 &&
             cCurrentObjective < cMissionObjectiveCountValue) {
        objective = &aMissionObjectivesArray[cCurrentObjective];
        Ps1BotLocal(&objective->position, &across, &up, &ahead);
    } else
        return 0;
    buttons = Ps1BotSteer(bot, across, up, ahead);
    if (!afterburner && Ps1BotTap(bot, 8))
        buttons |= PAD_L2;
    return buttons;
}

/* The buttons PLAYER's pilot holds this frame of the flight. */
static unsigned int Ps1BotChoose(int player, int afterburner)
{
    Ps1Bot *bot = &g_aPs1Bots[player];
    int carrier;
    int enemy;
    int range;

    bot->frames++;
    /* Full throttle to start with. */
    if (bot->frames < 12)
        return PAD_R2 | PAD_RIGHT;
    if (bot->fullSpeed == 0)
        bot->fullSpeed = anShipSpeed[0];
    if (bot->fullSpeed < anShipSpeed[0] && !afterburner)
        bot->fullSpeed = anShipSpeed[0];
    if (aeSpecialManeuvers[0] == SPECIAL_MANEUVER_BLOWING_UP) {
        static int said;

        if (!said) {
            /* (what was about when it died) */
            int obj, across, up, ahead;

            said = 1;
            for (obj = 1; obj <= SPACE_LAST_MOVING_OBJECT; obj++) {
                if (aeObjectClass[obj] == 0)
                    continue;
                Ps1BotLocal(&aShipPositionsArray[obj], &across, &up, &ahead);
                if (Ps1BotRange(across, up, ahead) < 3000)
                    printf("WC1 BOT: died near object %d class %d type %d "
                           "at %d (%d %d %d) radius %d\n", obj,
                           (int)aeObjectClass[obj], (int)aeObjectTypeList[obj],
                           Ps1BotRange(across, up, ahead), across, up, ahead,
                           (int)asObjectCollisionRadius[obj]);
            }
            printf("WC1 BOT: died at frame %u objective %d speed %d "
                   "afterburner %d cleared %d hazard %d\n", bot->frames,
                   cCurrentObjective, (int)(anShipSpeed[0] >> 8), afterburner,
                   (int)bLandingAuthorized, pActiveHazardField != 0);
        }
        return 0;
    }
    enemy = Ps1BotFindEnemy(&range);
    if (bot->frames % 150 == 0)
        printf("WC1 BOT %d: frame %u objective %d enemy %d at %d, "
               "shields %d %d armor %d %d %d %d speed %d\n",
               player, bot->frames, cCurrentObjective, enemy, range,
               aasShipShield[0][0], aasShipShield[0][1],
               aasShipArmor[0][0], aasShipArmor[0][1], aasShipArmor[0][2],
               aasShipArmor[0][3], (int)(anShipSpeed[0] >> 8));
    if (g_nPs1BotKind == 2) {
        /* (nose on the enemy, guns cold) */
        int across, up, ahead;

        if (enemy >= 0) {
            /* (and slowly: a ship at speed, turning, was still flying
             * after forty thousand frames of their fire) */
#ifndef PS1_WC2
            if (anShipSpeed[0] > 0 && range < 4000 && Ps1BotHold(bot, 8))
                return PAD_R2 | PAD_DOWN;
#endif
            Ps1BotLocal(&aShipPositionsArray[enemy], &across, &up, &ahead);
            return Ps1BotSteer(bot, across, up, ahead);
        }
        /* (none near: on to where they are, as the first pilot goes,
         * but never home) */
        return Ps1BotTravel(bot, afterburner);
    }
    if (bot->frames % 6000 == 0 && player == 0) {
        int home = Ps1BotFindCarrier(), a = 0, u = 0, f = 0;

        if (home >= 0)
            Ps1BotLocal(&aShipPositionsArray[home], &a, &u, &f);
        printf("WC1 BOT: home %d at %d (%d %d %d), target %d, cleared %d, "
               "right VDU %d, choices %d, waited %d\n", home,
               home >= 0 ? Ps1BotRange(a, u, f) : -1, a, u, f,
               (int)acShipTargetTable[0], (int)bLandingAuthorized,
               (int)get_mode(VDU_RIGHT), (int)nCommMenuChoiceCount,
               bot->landingWait);
    }
    if (enemy >= 0)
        return Ps1BotFight(bot, enemy, range, afterburner);
    if (g_nPs1BotKind == 1)
        return Ps1BotCharge(bot, afterburner);
    if (player != 0)
        return Ps1BotFollow(bot, afterburner);
    carrier = Ps1BotFindCarrier();
#ifdef PS1_WC2
    if (carrier >= 0 && cCurrentObjective >= 0 &&
        aMissionObjectivesArray[cCurrentObjective].type ==
            OBJECTIVE_HOME_BASE) {
#else
    if (carrier >= 0 && cCurrentObjective >= 0 &&
        aMissionObjectivesArray[cCurrentObjective].type == 1) {
#endif
        /* A home ship that does not answer is flown to for a while, and
         * asked again. */
        if (bLandingAuthorized == 0) {
            /* Not into her while she has yet to answer: the autopilot
             * sets the ship down pointed at her, and a ship that flew
             * on while its pilot asked met her hull first (dead, its
             * shields full). In towards her, asking; short of her hull,
             * about and out; far enough out, in again. */
            int across, up, ahead, range;
            int hull = asObjectCollisionRadius[carrier];

            Ps1BotLocal(&aShipPositionsArray[carrier], &across, &up, &ahead);
            range = Ps1BotRange(across, up, ahead);
            bot->landingWait++;
            if (afterburner)
                return Ps1BotTap(bot, 8) ? PAD_L2 : 0;
            /* (Asking is by the comm display, and while it is up the
             * pad's directions are its lines, not the ship's: so by
             * turns. Out from her and about, nose on her, the display
             * shut; then she is asked, the ship flying in as it was
             * pointed, until she is near or has had her time.) */
            if (bot->asking > 0) {
                bot->asking--;
                if (range < hull + 2000 || bot->asking == 0) {
                    bot->asking = 0;
                    bot->holdingOff = 1;
                } else
                    return Ps1BotRequestLanding(bot, carrier);
            }
            if (get_mode(VDU_RIGHT) == VDU_MODE_COMMUNICATIONS &&
                nCommMenuChoiceCount > 0)
                return Ps1BotTap(bot, 6) ? PAD_CIRCLE : 0;
            if (range > hull + 6000)
                bot->holdingOff = 0;
            if (bot->holdingOff)
                return Ps1BotSteer(bot, -across, -up, -ahead);
            if (ahead <= 0 || across > range / 8 || across < -range / 8 ||
                up > range / 8 || up < -range / 8)
                return Ps1BotSteer(bot, across, up, ahead);
            bot->asking = 150;
            return Ps1BotRequestLanding(bot, carrier);
        }
        return Ps1BotLand(bot, carrier, afterburner);
    }
    return Ps1BotTravel(bot, afterburner);
}

/* The pilot's buttons. Chosen once a frame of the game's and the same
 * until its next: Wing Commander reads the pad several times a frame,
 * how many by how long the frame took, and a button struck for one
 * reading was down and up again before the game looked. */
unsigned int Ps1BotButtons(int player, int afterburner)
{
#ifdef PS1_WC2
    return Ps1BotChoose(player, afterburner);
#else
    Ps1Bot *bot = &g_aPs1Bots[player];

    if (nCurrentSpaceFrameValue != bot->gameFrame) {
        bot->gameFrame = nCurrentSpaceFrameValue;
        bot->buttons = Ps1BotChoose(player, afterburner);
    }
    return bot->buttons;
#endif
}

void Ps1BotFlightStarted(void)
{
    memset(g_aPs1Bots, 0, sizeof(g_aPs1Bots));
    g_aPs1Bots[0].lastObjective = -1;
    printf("WC1 BOT: flight started, %d objectives\n",
           cMissionObjectiveCountValue);
}

void Ps1BotFlightEnded(void)
{
    static const char *const endings[] = {
        "flying", "landed", "ejected", "stranded", "dead", "quit"
    };
    int index;
    int visitedCount = 0;

    for (index = 0; index < cMissionObjectiveCountValue; index++)
        visitedCount += visited(index) != 0;
    if (nArcadeState == 4) {
        /* (what was about when it died) */
        int obj, across, up, ahead;

        for (obj = 1; obj <= SPACE_LAST_MOVING_OBJECT; obj++) {
            if (aeObjectClass[obj] == 0)
                continue;
            Ps1BotLocal(&aShipPositionsArray[obj], &across, &up, &ahead);
            if (Ps1BotRange(across, up, ahead) < 2500)
                printf("WC1 BOT: dead near object %d class %d type %d at %d "
                       "(%d %d %d) radius %d, its way %d %d %d\n", obj,
                       (int)aeObjectClass[obj], (int)aeObjectTypeList[obj],
                       Ps1BotRange(across, up, ahead), across, up, ahead,
                       (int)asObjectCollisionRadius[obj],
                       (int)(aShipVelocity[obj].x >> 8),
                       (int)(aShipVelocity[obj].y >> 8),
                       (int)(aShipVelocity[obj].z >> 8));
        }
        printf("WC1 BOT: dead at objective %d, speed %d, hazard %d, own way "
               "%d %d %d\n", cCurrentObjective, (int)(anShipSpeed[0] >> 8),
               pActiveHazardField != 0, (int)(aShipVelocity[0].x >> 8),
               (int)(aShipVelocity[0].y >> 8), (int)(aShipVelocity[0].z >> 8));
    }
    printf("WC1 BOT: pilot %d: flight ended %s after %u frames: %d kills, "
           "%d of %d objectives visited\n", g_nPs1BotKind,
           nArcadeState >= 0 && nArcadeState <= 5 ? endings[nArcadeState]
                                                   : "?",
           g_aPs1Bots[0].frames, nPlayerKillTotal, visitedCount,
           cMissionObjectiveCountValue);
}

#endif /* PS1_BOT */
