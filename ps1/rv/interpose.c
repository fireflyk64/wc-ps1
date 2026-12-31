/* What the port puts in the place of RetroVega's own, at the link. */
#include <stdint.h>
#include <stdio.h>

#include "rvhooks.h"

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

/* Whether the flight's frame now ending had a picture (RvFlightPicture). */
static int g_bRvFramePictured = 1;

/* The hook sites' calls go through thunks (thunks.c, the game's own
 * tool's), which say when each is entered and left: the multiplayer
 * layer's place in DOS, and the split screen's here. */
void host_thunk_enter(uint16_t function, const char *name, int16_t count,
                      const uint16_t *arguments)
{
    /* A flight's frame is drawn: shown. */
    if (function == RV_FN_rvFrameDone &&
        (g_bRvFramePictured || RvSplitSecondPass())) {
        RvPresent();
#ifdef PS1_BOT
        {
            static unsigned int frames, fields;

            if (++frames % 64 == 0) {
                printf("RV: %u ms a frame\n",
                       (Ps1Fields() - fields) * 1000 / 60 / 64);
                fields = Ps1Fields();
            }
        }
#endif
    }
    if (function == RV_FN_missionEnded)
        rvNetRole = 0;
#ifdef PS1_BOT
    if (function == RV_FN_missionEnded)
        RvProfileReport();
    if (function == RV_FN_missionStarting)
        RvProfileReport();
#endif
    (void)name;
    (void)count;
    (void)arguments;
}

void host_thunk_leave(uint16_t function, const char *name, int16_t count,
                      const uint16_t *arguments, uint16_t result)
{
    /* The game's AI has thought for a ship: the second player's takes
     * its player's word. */
    if (function == RV_FN_aiFighterThink)
        RvSplitThought(arguments[0]);
    (void)name;
    (void)count;
    (void)arguments;
    (void)result;
}

/* The game asks for 32 MB of extended memory and takes all there is; here
 * it has what the console leaves. */
int xms_init(unsigned long minimum, unsigned long maximum);

int RvStartMemory(unsigned long minimum, unsigned long maximum)
{
    (void)minimum;
    return xms_init(256, maximum);
}

/* The game's blocks are handed out in order from the arena's start, a
 * level's all given back at once: where a new block is, the free part
 * began. Each is made whole pages long, so that no page is two blocks'
 * (arena.c), and what a block gives back is rounded the same way. */
#define RV_PAGE 2048UL
void RvProfileReport(void);
unsigned short __real_xms_alloc(unsigned long bytes, int level);
void __real_xms_shrink(unsigned short block, unsigned long bytes);
void __real_xms_free_level(int level);
void xms_where(unsigned short block, unsigned *handle, unsigned long *offset);
unsigned long xms_free_kb(void);

unsigned short __wrap_xms_alloc(unsigned long bytes, int level)
{
    unsigned short block =
        __real_xms_alloc((bytes + RV_PAGE - 1) & ~(RV_PAGE - 1), level);

    if (block != 0) {
        unsigned handle;
        unsigned long offset;

        xms_where(block, &handle, &offset);
        RvArenaDiscard((unsigned int)offset);
    }
#ifdef PS1_BOT
    printf("RV: block %u of %lu bytes at level %d from %x\n", block, bytes,
           level, (unsigned int)__builtin_return_address(0));
#endif
    return block;
}

void __wrap_xms_shrink(unsigned short block, unsigned long bytes)
{
    __real_xms_shrink(block, (bytes + RV_PAGE - 1) & ~(RV_PAGE - 1));
}

void __wrap_xms_free_level(int level)
{
    __real_xms_free_level(level);
    /* Free from here up, to a KB. */
    RvArenaDiscard(RV_ARENA_BYTES - (unsigned int)xms_free_kb() * 1024);
#ifdef PS1_BOT
    RvArenaReport();
#endif
}

/* Blocks the game fills by its own work, megabytes on a PC, that the
 * console has no room for; the game goes on without each, as it does on a
 * PC short of memory: the engines' flames drawn ahead of time. */
unsigned short RvRefuseBlock(unsigned long bytes, int level)
{
    (void)bytes;
    (void)level;
    return 0;
}

/* The game steps its world once a frame, thirty frames a second on the
 * PC it was made for. Here a frame's picture takes longer than a
 * thirtieth, so a step whose time is already past goes without one: the
 * world keeps its pace and the picture comes as often as it can. */
#define RV_STEP_LINES (RV_LINES_A_SECOND / 30)
#define RV_MOST_SKIPPED 5
void scene_draw(void);

void RvFlightPicture(void)
{
    static unsigned int due;
    static int skipped;
    unsigned int now = RvScanLines();

    /* The second player's picture goes with the first's. */
    if (RvSplitSecondPass()) {
        scene_draw();
        return;
    }
    /* The game holds its own frames to thirty a second, each from its
     * start, unless a flight is shared and paced from outside: as this
     * one is, from here. */
    rvNetRole = 1;
    if ((int)(now - due) > (int)(8 * RV_STEP_LINES))
        due = now - RV_STEP_LINES;      /* (a pause, a load: no catching up) */
    if ((int)(now - due) >= (int)RV_STEP_LINES && skipped < RV_MOST_SKIPPED) {
        skipped++;
        due += RV_STEP_LINES;
        g_bRvFramePictured = 0;
        return;
    }
    skipped = 0;
    /* Ahead of the step's time: wait for it. */
    while ((int)(RvScanLines() - due) < 0)
        RvPump();
    due += RV_STEP_LINES;
    g_bRvFramePictured = 1;
    scene_draw();
}

int RvFramePictured(void)
{
    return g_bRvFramePictured;
}

void logic_frame(void);
void explode_frame(void);
void fx_frame(void);

/* The flight's calls the second player's turn leaves out: the world's
 * step and what follows from it. */
void RvLogicFrame(void)
{
    if (RvSplitSecondPass()) {
        frameCounter--;         /* (the step's count, taken back) */
        return;
    }
    logic_frame();
}

void RvExplodeFrame(void)
{
    if (!RvSplitSecondPass())
        explode_frame();
}

void RvFxFrame(void)
{
    if (!RvSplitSecondPass())
        fx_frame();
}
