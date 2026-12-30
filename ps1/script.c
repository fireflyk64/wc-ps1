/* A script for the first controller, in a build with PS1_BOT: the rooms
 * and menus played from SCRIPT.TXT at the disc's root, for tests of what
 * the test pilot (bot.c) does not fly. Its words:
 *
 *   p X Y    the pointer to (X, Y) of the game's 320 by 200
 *   x o q t  Cross, Circle, Square, Triangle, pressed and let go
 *   s e      Start, Select
 *   u d l r  the direction pad
 *   w N      wait N fields
 *   m WORD   print "WC1 SCRIPT: WORD"
 *   i        print the pilot and where the campaign is
 *
 * It waits while a flight is on, and holds nothing once it ends. */
#ifdef PS1_BOT
#include <psxpad.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wc1.h"
#include "ps1/ps1.h"

#define PS1_SCRIPT_PRESS_FIELDS 8
#define PS1_SCRIPT_REST_FIELDS 10

static char *g_pPs1Script;
static char *g_pPs1ScriptCursor;
static unsigned int g_nPs1ScriptUntil;
static unsigned int g_nPs1ScriptHeld;
static int g_bPs1ScriptStarted;

static char *Ps1ScriptWord(void)
{
    char *word;

    while (*g_pPs1ScriptCursor == ' ' || *g_pPs1ScriptCursor == '\n' ||
           *g_pPs1ScriptCursor == '\r' || *g_pPs1ScriptCursor == '\t')
        g_pPs1ScriptCursor++;
    if (*g_pPs1ScriptCursor == '\0')
        return 0;
    word = g_pPs1ScriptCursor;
    while (*g_pPs1ScriptCursor != '\0' && *g_pPs1ScriptCursor != ' ' &&
           *g_pPs1ScriptCursor != '\n' && *g_pPs1ScriptCursor != '\r' &&
           *g_pPs1ScriptCursor != '\t')
        g_pPs1ScriptCursor++;
    if (*g_pPs1ScriptCursor != '\0')
        *g_pPs1ScriptCursor++ = '\0';
    return word;
}

static int Ps1ScriptNumber(void)
{
    const char *word = Ps1ScriptWord();

    return word != 0 ? atoi(word) : 0;
}

/* The buttons the script holds at FIELD of the console's clock. FLYING
 * stops it. A move of the pointer is left in (*x, *y), with 1 returned
 * through MOVED. */
unsigned int Ps1ScriptButtons(unsigned int field, int flying, int *moved,
                              int *x, int *y)
{
    *moved = 0;
    if (!g_bPs1ScriptStarted) {
        int size;

        g_bPs1ScriptStarted = 1;
        g_pPs1Script = (char *)Ps1LoadFile("\\SCRIPT.TXT", &size);
        if (g_pPs1Script != 0) {
            char *text = malloc(size + 1);

            if (text != 0) {
                memcpy(text, g_pPs1Script, size);
                text[size] = '\0';
            }
            free(g_pPs1Script);
            g_pPs1Script = text;
            g_pPs1ScriptCursor = text;
            g_nPs1ScriptUntil = field;
        }
    }
    if (g_pPs1Script == 0 || flying)
        return 0;
    while ((int)(field - g_nPs1ScriptUntil) >= 0) {
        const char *word;
        unsigned int button = 0;

        if (g_nPs1ScriptHeld != 0) {
            /* Let go, and rest before the next word. */
            g_nPs1ScriptHeld = 0;
            g_nPs1ScriptUntil = field + PS1_SCRIPT_REST_FIELDS;
            break;
        }
        word = Ps1ScriptWord();
        if (word == 0) {
            free(g_pPs1Script);
            g_pPs1Script = 0;
            printf("WC1 SCRIPT: over\n");
            return 0;
        }
        switch (word[0]) {
        case 'p':
            *x = Ps1ScriptNumber();
            *y = Ps1ScriptNumber();
            *moved = 1;
            g_nPs1ScriptUntil = field + PS1_SCRIPT_REST_FIELDS;
            return 0;
        case 'w':
            g_nPs1ScriptUntil = field + Ps1ScriptNumber();
            return 0;
        case 'm':
            word = Ps1ScriptWord();
            printf("WC1 SCRIPT: %s\n", word != 0 ? word : "");
            continue;
        case 'i': {
#ifdef PS1_WC2
            const PilotProfile *pilot = &g_stCurrentPilotProfile;

            printf("WC1 SCRIPT: pilot %s %s %s, series %d mission %d, "
                   "ship %d\n", pilot->firstName, pilot->lastName,
                   pilot->callsign, pilot->series, pilot->mission,
                   pilot->playerShipType);
#else
            const PilotRecord *pilot = stCampaignState.currentPilot;

            if (pilot == 0)
                printf("WC1 SCRIPT: no pilot\n");
            else
                printf("WC1 SCRIPT: pilot %s %s, series %d mission %d, "
                       "%d missions %d kills\n", pilot->name,
                       pilot->callsign, stCampaignState.currentSeries,
                       stCampaignState.currentMission, pilot->missions,
                       pilot->kills);
#endif
            continue;
        }
        case 'x': button = PAD_CROSS; break;
        case 'o': button = PAD_CIRCLE; break;
        case 'q': button = PAD_SQUARE; break;
        case 't': button = PAD_TRIANGLE; break;
        case 's': button = PAD_START; break;
        case 'e': button = PAD_SELECT; break;
        case 'u': button = PAD_UP; break;
        case 'd': button = PAD_DOWN; break;
        case 'l': button = PAD_LEFT; break;
        case 'r': button = PAD_RIGHT; break;
        default:
            printf("WC1 SCRIPT: no word %s\n", word);
            continue;
        }
        g_nPs1ScriptHeld = button;
        g_nPs1ScriptUntil = field + PS1_SCRIPT_PRESS_FIELDS;
        break;
    }
    return g_nPs1ScriptHeld;
}
#endif
