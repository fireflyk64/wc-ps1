/* RetroVega on the PlayStation: the entry, the clock, and the end. */
#include <psxapi.h>
#include <psxetc.h>
#include <psxgpu.h>
#include <hwregs_c.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

#define PS1_RAM_END 0x80200000U
#define PS1_STACK_SIZE 0x8000U
/* What the port's own allocations have: the files written, a save read
 * from the card. The rest is the game's extended memory. */
#define RV_HEAP_BYTES 0x10000U

extern char _end[];

int errno;

static volatile unsigned int g_nPs1VBlanks;

int rv_main(int argc, char **argv);
int SdlChangeDirectory(const char *path);

#ifdef PS1_BOT
/* A test build's profile: where the program was at each field, in
 * pieces of 64 bytes of its code. */
#define RV_PROFILE_SHIFT 6
/* (The profile's tables are 36 KB, which a test build's paged memory
 * then lacks: the pilots fly in less than a player has. Only when a
 * profile is wanted, RV_PROFILE.) */
#ifdef RV_PROFILE
#define RV_PROFILE_BUCKETS 0x2400
#else
#define RV_PROFILE_BUCKETS 16
#endif
extern char __text_start[];
static unsigned short g_awRvProfile[RV_PROFILE_BUCKETS];
static unsigned short g_awRvCallers[RV_PROFILE_BUCKETS];
void *__wrap_memcpy(void *destination, const void *source, size_t size);

/* The last fields' places, and who called them: what a long lap of the
 * flight's frame was doing (interpose.c says them). */
unsigned int g_anRvStall[16][2];
unsigned int g_anRvStack[8];

unsigned int g_nRvStalls;

static void RvProfileSample(void)
{
    const unsigned int *thread = **(const unsigned int ***)0x80000108;

    g_anRvStall[g_nRvStalls & 15][0] = thread[34];
    g_anRvStall[g_nRvStalls & 15][1] = thread[33];
    g_nRvStalls++;
    {
        /* (what the stack holds that could be a place to return to) */
        const unsigned int *stack = (const unsigned int *)thread[31];
        int at, found = 0;

        for (at = 0; at < 200 && found < 8; at++)
            if (stack[at] >= (unsigned int)__text_start &&
                stack[at] < (unsigned int)__text_start + 0x90000 &&
                (stack[at] & 3) == 0)
                g_anRvStack[found++] = stack[at];
        while (found < 8)
            g_anRvStack[found++] = 0;
    }
    unsigned int bucket =
        (thread[34] - (unsigned int)__text_start) >> RV_PROFILE_SHIFT;
    extern int g_nRvPassNow, g_nRvProfilePasses;

    /* (only in the passes asked for, when any is) */
    if (g_nRvProfilePasses != 0 &&
        !(g_nRvProfilePasses >> g_nRvPassNow & 1))
        return;
    if (bucket < RV_PROFILE_BUCKETS && g_awRvProfile[bucket] != 0xffff)
        g_awRvProfile[bucket]++;
    /* In the copy: who asked for it. */
    if (thread[34] - (unsigned int)__wrap_memcpy < 0x100) {
        bucket = (thread[33] - (unsigned int)__text_start) >>
            RV_PROFILE_SHIFT;
        if (bucket < RV_PROFILE_BUCKETS && g_awRvCallers[bucket] != 0xffff)
            g_awRvCallers[bucket]++;
    }
}

void RvProfileReport(void)
{
    int line;

    for (line = 0; line < 60; line++) {
        unsigned int best = 0;
        unsigned int index;

        for (index = 1; index < RV_PROFILE_BUCKETS; index++) {
            if (g_awRvProfile[index] > g_awRvProfile[best])
                best = index;
        }
        if (g_awRvProfile[best] == 0)
            break;
        printf("RV: profile %x %u\n", (unsigned int)__text_start +
               (best << RV_PROFILE_SHIFT), g_awRvProfile[best]);
        g_awRvProfile[best] = 0;
    }
    memset(g_awRvProfile, 0, sizeof g_awRvProfile);
    for (line = 0; line < 12; line++) {
        unsigned int best = 0;
        unsigned int index;

        for (index = 1; index < RV_PROFILE_BUCKETS; index++) {
            if (g_awRvCallers[index] > g_awRvCallers[best])
                best = index;
        }
        if (g_awRvCallers[best] == 0)
            break;
        printf("RV: copies %x %u\n", (unsigned int)__text_start +
               (best << RV_PROFILE_SHIFT), g_awRvCallers[best]);
        g_awRvCallers[best] = 0;
    }
    memset(g_awRvCallers, 0, sizeof g_awRvCallers);
}
#endif

static volatile int g_nRvBlankHeld;

#ifdef PS1_BOT
unsigned int g_nRvBlankLines;
#endif

static void RvVBlank(void)
{
    g_nPs1VBlanks++;
    /* The console's memory card calls are timed by this interrupt and
     * fail when it does more than count: held meanwhile (card.c). */
    if (g_nRvBlankHeld)
        return;
#ifdef PS1_BOT
    {
        /* (what the blank's own work costs: the music, the keys) */
        extern unsigned int g_nRvBlankLines;
        unsigned short before = (unsigned short)TIMER_VALUE(1);

        RvBlank();
        g_nRvBlankLines += (unsigned short)
            ((unsigned short)TIMER_VALUE(1) - before);
    }
    RvProfileSample();
#else
    RvBlank();
#endif
#ifdef PS1_BOT
    Ps1CheckKernel();
#endif
}

unsigned int Ps1Fields(void)
{
    return g_nPs1VBlanks;
}

unsigned int Ps1Ticks(void)
{
    return g_nPs1VBlanks * 50 / 3;
}

/* From the timer that counts horizontal blanks, which wraps every four
 * seconds: read more often than that, it loses nothing. */
unsigned int RvScanLines(void)
{
    static unsigned int total;
    static unsigned short previous;
    unsigned short now = (unsigned short)TIMER_VALUE(1);

    total += (unsigned short)(now - previous);
    previous = now;
    return total;
}

void *RvTakeArena(unsigned int *bytes)
{
    unsigned int start = ((unsigned int)_end + RV_HEAP_BYTES + 15) & ~15U;

    *bytes = (PS1_RAM_END - PS1_STACK_SIZE - start) & ~1023U;
    return (void *)start;
}

void Ps1Fatal(const char *text)
{
    printf("RV: %s\n", text);
    Ps1ShowText(text);
    for (;;)
        VSync(0);
}

void exit(int status)
{
    char text[32];

    sprintf(text, "The game ended (%d).", status);
    Ps1Fatal(text);
}

/* The music's clock and the sound chip's keys wait while the memory
 * card is read or written: the timer's interrupts missed are made up
 * after (hle.c), a quarter second of them at most. */
void Ps1HoldSound(int hold)
{
    g_nRvBlankHeld += hold ? 1 : -1;
}

time_t time(time_t *result)
{
    time_t now = (time_t)(Ps1Ticks() / 1000);

    if (result != 0)
        *result = now;
    return now;
}

int main(int argumentCount, const char **arguments)
{
    static char program[] = "RV.EXE";
    static char *words[PS1_MAXIMUM_ARGUMENTS + 3];
    int count;

    (void)argumentCount;
    (void)arguments;
    InitHeap(_end, RV_HEAP_BYTES);
    Ps1InitializeExceptions();
    RvInitializeVideo();
    /* Something to read for the quarter minute before the first room:
     * where the room's picture will cover it. */
    Ps1ShowText("\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n"
                "                              R E T R O V E G A\n\n\n"
                "                                 Loading...");
    VSyncCallback(RvVBlank);
    {
        /* (the library's own wait for a vertical blank: idle as the
         * rest of the waits are, files.c) */
        void Ps1Rest(void);

        VSyncHaltFunction(Ps1Rest);
    }
    Ps1InitializeCard();
    RvInitializePads();
    Ps1InitializeFiles();
    RvInitializeDos();
    count = Ps1ReadArguments(words, program);
    /* The game opens its files by their plain names. */
    SdlChangeDirectory("\\RVDATA");
    Ps1KnowFolder("RVDATA");
    words[count] = 0;
    printf("RV: %u KB for the game's blocks\n",
           (PS1_RAM_END - PS1_STACK_SIZE - (unsigned int)_end -
            RV_HEAP_BYTES) >> 10);
    rv_main(count, words);
    Ps1Fatal("The game ended.");
    return 0;
}
