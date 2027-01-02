/* The controllers as RetroVega's keyboard and mouse. */
#include <psxapi.h>
#include <psxpad.h>

#include <string.h>

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

static unsigned char g_abRvPadBuffer[2][34];
static unsigned int g_anRvButtons[2];

void RvInitializePads(void)
{
    InitPAD(g_abRvPadBuffer[0], 34, g_abRvPadBuffer[1], 34);
    StartPAD();
    ChangeClearPAD(0);
}

int Ps1PadConnected(int pad)
{
    return g_abRvPadBuffer[pad][0] == 0;
}

unsigned int Ps1PadButtons(int pad)
{
    const PADTYPE *state = (const PADTYPE *)g_abRvPadBuffer[pad];

    if (state->stat != 0)
        return 0;
    return (unsigned short)~state->btn;
}

/* (the game's rvTyping, rvhooks.h: 1 while it takes typed text) */
extern unsigned char rv_dgroup[];
#define RV_TYPING (rv_dgroup[0x036E])

/* The first controller as the PC's keys. The game steers its pointer in
 * the rooms, and the ship in flight, by the arrow keys, so the direction
 * pad is those; Cross is the mouse's left button, which clicks in the
 * rooms and is the trigger in flight. The layout follows the Wing
 * Commander discs': Select shifts the face buttons to the less urgent
 * controls, and R2 held makes the direction pad the throttle. */
#define RV_GREY 0x100
/* (RV_COMM, with Triangle held: the comm menu's lines are picked by
 * digits, which a controller has not. Triangle opens the menu as it
 * goes down; while it is held the pad's directions are 1 to 4, Cross 5
 * and Circle 9, "never mind". Without this nothing could be asked of
 * anyone from a controller: no order to the wingman, no clearance to
 * land.) */
enum { RV_PLAIN, RV_SELECT, RV_THROTTLE, RV_COMM };

static const struct {
    unsigned char layer;
    unsigned int button;
    unsigned short scan;
} g_astRvKeys[] = {
    { RV_PLAIN, PAD_LEFT, RV_GREY | 0x4b },
    { RV_PLAIN, PAD_RIGHT, RV_GREY | 0x4d },
    { RV_PLAIN, PAD_UP, RV_GREY | 0x48 },
    { RV_PLAIN, PAD_DOWN, RV_GREY | 0x50 },
    { RV_PLAIN, PAD_CIRCLE, 0x1c },     /* Enter: a missile; the hotspot */
    { RV_PLAIN, PAD_SQUARE, 0x14 },     /* T: the next target */
    { RV_COMM, PAD_TRIANGLE, 0x2e },    /* C: communications */
    { RV_COMM, PAD_UP, 0x02 },          /* 1 */
    { RV_COMM, PAD_RIGHT, 0x03 },       /* 2 */
    { RV_COMM, PAD_DOWN, 0x04 },        /* 3 */
    { RV_COMM, PAD_LEFT, 0x05 },        /* 4 */
    { RV_COMM, PAD_CROSS, 0x06 },       /* 5 */
    { RV_COMM, PAD_CIRCLE, 0x0a },      /* 9: never mind */
    { RV_PLAIN, PAD_L1, 0x10 },         /* Q, E: roll */
    { RV_PLAIN, PAD_R1, 0x12 },
    { RV_PLAIN, PAD_L2, 0x0f },         /* Tab: the afterburner; the next
                                           hotspot */
    { RV_PLAIN, PAD_START, 0x01 },      /* Escape: closes what is open */
    { RV_SELECT, PAD_CROSS, 0x22 },     /* G: the next gun */
    { RV_SELECT, PAD_CIRCLE, 0x11 },    /* W: the next missile */
    { RV_SELECT, PAD_SQUARE, 0x26 },    /* L: lock the target */
    { RV_SELECT, PAD_TRIANGLE, 0x20 },  /* D: the damage display */
    { RV_SELECT, PAD_UP, 0x1e },        /* A: the autopilot */
    { RV_SELECT, PAD_DOWN, 0x31 },      /* N: the navigation page */
    { RV_SELECT, PAD_LEFT, 0x15 },      /* Y: the nearest target */
    { RV_SELECT, PAD_RIGHT, 0x13 },     /* R: the radar's range */
    { RV_THROTTLE, PAD_UP, 0x0d },      /* =: faster */
    { RV_THROTTLE, PAD_DOWN, 0x0c },    /* -: slower */
    { RV_THROTTLE, PAD_LEFT, 0x0e },    /* Backspace: stop */
    { RV_THROTTLE, PAD_RIGHT, 0x2b },   /* \: full speed */
};
#define RV_KEY_COUNT (sizeof g_astRvKeys / sizeof g_astRvKeys[0])
static unsigned char g_aabRvKeyDown[2][RV_KEY_COUNT];
static int g_nRvPad;

void RvReadPads(void)
{
    unsigned int buttons = Ps1PadButtons(g_nRvPad);
    unsigned char *held = g_aabRvKeyDown[g_nRvPad];
#ifdef PS1_BOT
    /* (a test pilot at the first controller, in a flight: bot.c) */
    extern int g_bPs1BotAsked;
    unsigned int RvBotButtons(void);
    int RvBotFlying(void);

    if (g_bPs1BotAsked && g_nRvPad == 0 && RvBotFlying())
        buttons = RvBotButtons();
#endif
    int layer = (buttons & PAD_SELECT) ? RV_SELECT
        : (buttons & PAD_R2) ? RV_THROTTLE
        : (buttons & PAD_TRIANGLE) ? RV_COMM : RV_PLAIN;
    int trigger = layer == RV_PLAIN && (buttons & PAD_CROSS) != 0;
    unsigned int index;

    for (index = 0; index < RV_KEY_COUNT; index++) {
        int down = g_astRvKeys[index].layer == layer &&
            (buttons & g_astRvKeys[index].button) != 0;

        if (down != held[index]) {
            held[index] = (unsigned char)down;
            RvKey(g_astRvKeys[index].scan, down);
        }
    }
    /* A bunk's name is typed, which a controller cannot: Cross, there,
     * is Enter, and the game names the bunk itself ("Bunk 3") when
     * nothing was typed. So a save from a controller is: the bunk,
     * SAVE, and Cross again. (As it was, the click that should have
     * ended it did nothing, and nothing said that Circle would.) */
    {
        static unsigned char entered;
        int enter = RV_TYPING && g_nRvPad == 0 && layer == RV_PLAIN &&
            (buttons & PAD_CROSS) != 0;

        if (RV_TYPING && g_nRvPad == 0)
            trigger = 0;
        if (enter != entered) {
            entered = (unsigned char)enter;
            RvKey(0x1c, enter);
        }
    }
    if (trigger != (int)g_anRvButtons[g_nRvPad]) {
        g_anRvButtons[g_nRvPad] = (unsigned int)trigger;
        RvMouseButton(0, trigger);
    }
}

void RvSelectPlayer(int player)
{
    /* What the last player's controller sent is theirs. */
    RvPump();
    RvSwitchInput(player);
    g_nRvPad = player;
    RvSelectView(player);
    RvReadPads();
    RvPump();
}
