/* The choice of campaign before the game starts. The SDL2 port's
 * launcher makes it; the console asks when the disc holds more than the
 * first campaign. */
#include <psxapi.h>
#include <psxgpu.h>
#include <psxpad.h>

#include <stdio.h>
#include <string.h>

#include "ps1/ps1.h"

extern int nLaunchCampaign;
extern int nPilotTransferState;

typedef struct Ps1MenuEntry {
    const char *label;
    unsigned char campaign;
    unsigned char transfer;
} Ps1MenuEntry;

static int Ps1DiscHas(const char *path)
{
    FILE *file = fopen(path, "rb");

    if (file == 0)
        return 0;
    fclose(file);
    return 1;
}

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

void Ps1ChooseCampaign(char **arguments, int *count)
{
    Ps1MenuEntry entries[5];
    char text[256];
    int entryCount = 0;
    int chosen = 0;
    int drawn = -1;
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
    Ps1TakePadPresses(0);
    for (;;) {
        unsigned int presses;

        if (drawn != chosen) {
            char *cursor = text;
            int entry;

            cursor += sprintf(cursor, "\n\n  CAMPAIGN\n\n");
            for (entry = 0; entry < entryCount; entry++)
                cursor += sprintf(cursor, "  %c %s\n\n",
                                  entry == chosen ? '>' : ' ',
                                  entries[entry].label);
            sprintf(cursor, "\n  UP, DOWN AND CROSS");
            /* On both buffers, whichever is shown. */
            Ps1ClearScreen();
            Ps1ShowText(text);
            Ps1ShowText(text);
            drawn = chosen;
        }
        VSync(0);
        presses = Ps1TakePadPresses(0);
        if (presses & PAD_UP)
            chosen = (chosen + entryCount - 1) % entryCount;
        if (presses & PAD_DOWN)
            chosen = (chosen + 1) % entryCount;
        if (presses & (PAD_CROSS | PAD_START | PAD_CIRCLE))
            break;
    }
    Ps1ClearScreen();
    nLaunchCampaign = entries[chosen].campaign;
    nPilotTransferState = entries[chosen].transfer;
}
