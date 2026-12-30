/* Wing Commander's start: what its WinMain does once there is a window. */
#include "wc1.h"
#include "ps1/ps1.h"

#include <stdlib.h>
#include <string.h>

typedef struct Ps1MenuEntry {
    const char *label;
    unsigned char campaign;
    unsigned char transfer;
} Ps1MenuEntry;

/* The words of the command line that are the port's own: "sm1" and
 * "sm2" choose the campaign, "transfer" opens its pilot transfer. They
 * are taken out of ARGUMENTS. Returns whether any was there. */
static int Ps1TakeCampaignWords(char **arguments, int *count)
{
    int taken = 0;
    int from;
    int to = 1;

    for (from = 1; from < *count; from++) {
        if (strcmp(arguments[from], "sm1") == 0) {
            nLaunchCampaign = 1;
        } else if (strcmp(arguments[from], "sm2") == 0) {
            nLaunchCampaign = 2;
        } else if (strcmp(arguments[from], "transfer") == 0) {
            nPilotTransferState = 1;
        } else {
            arguments[to++] = arguments[from];
            continue;
        }
        taken = 1;
    }
    arguments[to] = arguments[*count];
    *count = to;
    return taken;
}

/* The campaign, from the command line's own words or, when the disc has
 * the Secret Missions, from the player. */
static void Ps1ChooseCampaign(char **arguments, int *count)
{
    Ps1MenuEntry entries[5];
    const char *labels[5];
    int entryCount = 0;
    int chosen;
    int entry;
    int sm1;
    int sm2;

    if (Ps1TakeCampaignWords(arguments, count) || *count > 1)
        return;
    sm1 = Ps1DiscHas("GAMEDAT\\CAMP.001");
    sm2 = Ps1DiscHas("GAMEDAT\\CAMP.002");
    if (!sm1 && !sm2)
        return;
    entries[entryCount].label = "WING COMMANDER";
    entries[entryCount].campaign = 0;
    entries[entryCount++].transfer = 0;
    if (sm1) {
        entries[entryCount].label = "THE SECRET MISSIONS";
        entries[entryCount].campaign = 1;
        entries[entryCount++].transfer = 0;
        entries[entryCount].label = "  TRANSFER A PILOT TO IT";
        entries[entryCount].campaign = 1;
        entries[entryCount++].transfer = 1;
    }
    if (sm2) {
        entries[entryCount].label = "THE SECRET MISSIONS 2";
        entries[entryCount].campaign = 2;
        entries[entryCount++].transfer = 0;
        entries[entryCount].label = "  TRANSFER A PILOT TO IT";
        entries[entryCount].campaign = 2;
        entries[entryCount++].transfer = 1;
    }
    for (entry = 0; entry < entryCount; entry++)
        labels[entry] = entries[entry].label;
    chosen = Ps1ChooseFromMenu("CAMPAIGN", labels, entryCount);
    nLaunchCampaign = entries[chosen].campaign;
    nPilotTransferState = entries[chosen].transfer;
}

void Ps1RunGame(void)
{
    static char *gameArguments[PS1_MAXIMUM_ARGUMENTS + 2];
    int gameArgumentCount;

    DIBinstall(0);
    hMainWindow = 0;
    SdlStartEventPump();
    CheckLauncherAndConfig();
    /* Only the Kilrathi Saga supplies the ix audio streams. */
    bIxAudioEnabled = 0;
    MonoDebug_install();
    InitializeAudioSystem(0);
    InitializeAudioStreamer(0);
    srand(Ps1Ticks());
    InitGameClockEpoch();
    nSessionStartTime = time(0);
    pCurrentEventManagerPump = 0;
    gameArgumentCount = Ps1ReadArguments(gameArguments, "WC1");
    Ps1ChooseCampaign(gameArguments, &gameArgumentCount);
    GameMain(gameArgumentCount, gameArguments);
}
