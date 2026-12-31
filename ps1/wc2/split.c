/* Wing Commander II's flight for two players, on the calls the game
 * makes for its co-op game: the second player has no ship of their own
 * here (wc2/split_state.txt says what there is of that). In a session of
 * one, each call answers as the SDL2 port's does without a network. */
#include "wc1.h"
#include "ps1/ps1.h"

/* A new frame of the flight has begun: the pad's buttons are taken once
 * for it (pad.c). */
extern int g_bPs1FlightFrame;

void Ps1InitializeSplit(void)
{
}

int Ps1SplitActive(void)
{
    return 0;
}

/* RunSpaceFlight has drawn a frame and is about to show it. */
void SdlDeferFlightFrame(int flightLoop)
{
    (void)flightLoop;
}

/* The top of RunSpaceFlight's loop. */
void SdlNetFrameTop(void)
{
    g_bPs1FlightFrame = 1;
}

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

int SdlNetFlyDirectMission(void)
{
    return 0;
}

int SdlNetKeepContinueSave(void)
{
    return 0;
}

int SdlNetBarracks(void)
{
    return 0;
}

void SdlNetFlyMission(void)
{
}

void SdlNetMissionStarting(void)
{
}

void SdlNetStatusCheck(void)
{
}

void SdlNetMissionEnded(void)
{
}

long SdlNetFrameInterval(long interval)
{
    return interval;
}

void SdlNetTick(void)
{
}

int SdlNetDamage(short attacker, short victim, short *damage,
                 const struct FixedVector *direction, int *result)
{
    (void)attacker;
    (void)victim;
    (void)damage;
    (void)direction;
    (void)result;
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
    (void)obj;
    return 0;
}

int SdlNetSkipApproachSpeed(short ship)
{
    (void)ship;
    return 0;
}

int SdlNetKeepFarShip(short obj)
{
    (void)obj;
    return 0;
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

short SdlNetWreckTime(int type, short time)
{
    (void)type;
    return time;
}

int SdlNetCloak(short ship, int on)
{
    (void)ship;
    (void)on;
    return 0;
}

void SdlNetTurretShot(void)
{
}

int SdlNetTurretManned(int turret)
{
    (void)turret;
    return 0;
}
