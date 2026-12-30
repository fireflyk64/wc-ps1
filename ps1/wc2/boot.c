/* Wing Commander II's start: what its WinMain, and the SDL2 port's main,
 * do once there is a window. */
#include "wc1.h"
#include "ps1/ps1.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The campaign: 0, or 1 and 2 for the Special Operations. The command
 * line's own words "wc2", "so1" and "so2" choose it, and are taken out of
 * ARGUMENTS; with none, and a disc that has more than the first
 * campaign, the player chooses. */
static int Ps1ChooseCampaign(char **arguments, int *count)
{
    static const char *const names[3] = {
        "WING COMMANDER II", "SPECIAL OPERATIONS 1", "SPECIAL OPERATIONS 2"
    };
    const char *labels[3];
    int campaigns[3];
    char path[32];
    int entryCount = 0;
    int campaign = -1;
    int from;
    int to = 1;

    for (from = 1; from < *count; from++) {
        if (strcmp(arguments[from], "wc2") == 0)
            campaign = 0;
        else if (strcmp(arguments[from], "so1") == 0)
            campaign = 1;
        else if (strcmp(arguments[from], "so2") == 0)
            campaign = 2;
        else
            arguments[to++] = arguments[from];
    }
    arguments[to] = arguments[*count];
    *count = to;
    if (campaign >= 0)
        return campaign;
    if (*count > 1)
        return 0;
    for (campaign = 0; campaign < 3; campaign++) {
        sprintf(path, "GAMEDAT\\MODULE.%03d", campaign);
        if (Ps1DiscHas(path)) {
            labels[entryCount] = names[campaign];
            campaigns[entryCount++] = campaign;
        }
    }
    if (entryCount < 2)
        return 0;
    return campaigns[Ps1ChooseFromMenu("CAMPAIGN", labels, entryCount)];
}

void Ps1RunGame(void)
{
    static char *gameArguments[PS1_MAXIMUM_ARGUMENTS + 2];
    int gameArgumentCount;

    gameArgumentCount = Ps1ReadArguments(gameArguments, "WC2");
    if (!SdlSelectCampaign(Ps1ChooseCampaign(gameArguments,
                                              &gameArgumentCount)))
        Ps1Fatal("The disc lacks that campaign's files.");
    DIBinstall(0);
    g_10_hMainWindow = 0;
    SdlStartEventPump();
    CheckLauncherAndConfig();
    MonoDebug_install();
    InitializeAudioSystem(0);
    InitializeAudioStreamer(0);
    srand(Ps1Ticks());
    InitGameClockRandomEpoch();
    g_11_dwGameZeroTime = (unsigned int)time(0);
    g_176_pfnCurrentInputPump = 0;
    g_196_nInputTimerTicks = 0;
    AllocateApplicationScratchBuffer();
    g_bApplicationControllerActive = 1;
    RunGameApplication((short)gameArgumentCount, gameArguments);
}
