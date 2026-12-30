/* A choice from a list before the game starts, where the SDL2 port has
 * its launcher: the campaign, when the disc holds more than one. */
#include <psxapi.h>
#include <psxgpu.h>
#include <psxpad.h>

#include <stdio.h>
#include <string.h>

#include "ps1/ps1.h"

int Ps1DiscHas(const char *path)
{
    FILE *file = fopen(path, "rb");

    if (file == 0)
        return 0;
    fclose(file);
    return 1;
}

int Ps1ChooseFromMenu(const char *title, const char *const *labels,
                      int entryCount)
{
    char text[320];
    int chosen = 0;
    int drawn = -1;

    Ps1TakePadPresses(0);
    for (;;) {
        unsigned int presses;

        if (drawn != chosen) {
            char *cursor = text;
            int entry;

            cursor += sprintf(cursor, "\n\n  %s\n\n", title);
            for (entry = 0; entry < entryCount; entry++)
                cursor += sprintf(cursor, "  %c %s\n\n",
                                  entry == chosen ? '>' : ' ',
                                  labels[entry]);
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
    return chosen;
}
