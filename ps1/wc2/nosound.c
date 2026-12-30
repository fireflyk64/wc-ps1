/* Wing Commander II without sound, until its driver is written. The
 * game is told the DOS release's driver plays its scores and effects,
 * so that it does not look for the Kilrathi Saga's recordings. */
#include "wc1.h"
#include "ps1/ps1.h"

void Ps1InitializeSound(void)
{
}

void Ps1SoundTick(void)
{
}

void Ps1ServiceSound(void)
{
}

void Ps1HoldSound(int hold)
{
    (void)hold;
}

int SdlUsingOriginFxMusic(void)
{
    return 1;
}

int SdlUsingOriginFxSoundEffects(void)
{
    return 1;
}

int SdlOriginFxPlaysTrack(int track)
{
    (void)track;
    return 1;
}

int SdlOriginFxMusicCommand(int track, int command)
{
    (void)track;
    (void)command;
    return 0;
}

void SdlPlayOriginFxMusicNow(int track)
{
    (void)track;
}

void SdlStopOriginFxMusic(void)
{
}

void SdlServiceOriginFxMusic(void)
{
}

int SdlOriginalTitleMusicReady(void)
{
    return 0;
}

int SdlStartOriginalTitleMusic(void)
{
    return 0;
}

int SdlPlayGameSoundEffect(int soundNumber, int sourceObject, int looping)
{
    (void)soundNumber;
    (void)sourceObject;
    (void)looping;
    return 1;
}

int SdlPlayCutsceneSoundEffect(int soundNumber, int effect)
{
    (void)soundNumber;
    (void)effect;
    return 1;
}

void SdlStopCutsceneSoundEffects(int effect)
{
    (void)effect;
}

void SdlStopDosSoundEffects(void)
{
}

void SdlLeaveOriginFxMusicAtLoop(void)
{
}
