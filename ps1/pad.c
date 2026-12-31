/* The controllers as the game's keyboard and mouse, for a pad with one
 * direction pad, four face buttons, four shoulder buttons, Select and
 * Start. The layout follows the Super NES release's: Select shifts the
 * face buttons to the less urgent controls.
 *
 * In flight, each player's pad:
 *   direction pad   steer; it ramps up as the arrow keys do
 *   Cross           guns            Circle     fire a missile
 *   Square          next target     Triangle   communications
 *   L1, R1          roll            L2         afterburner on and off
 *   R2 held         the throttle on the direction pad: up faster, down
 *                   slower, left stop, right full speed
 *   Select held     Cross next gun, Circle next missile, Square lock the
 *                   target, Triangle damage display; on the direction
 *                   pad, up autopilot and down the navigation map
 *   Start           pause; with Select, leave the flight
 *   Select+L1+R1    eject
 * With the communications menu open the direction pad picks a line, Cross
 * or Triangle sends it and Circle closes it. The split screen's second
 * player has all but what stops the flight for both: communications,
 * autopilot, the map, pause, leaving and ejecting.
 *
 * In the rooms and menus the first pad moves the pointer: Cross and
 * Circle are its buttons, Start is Enter and Select is Escape. Where the
 * game asks for a name, up and down turn the letter under the cursor
 * (a capital with L1 or R1 held), right takes it, left rubs out, and
 * Cross or Start ends the name. */
#include <psxapi.h>
#include <psxpad.h>

#include "wc1.h"
#include "ps1/ps1.h"
/* What the pad has to know of the game: its keys, and how it takes a key,
 * a move of the mouse and a button. */
#ifdef PS1_WC2
#include "ps1/wc2/padgame.h"
#else
#include "ps1/padgame.h"
#endif

#define PS1_PAD_COUNT 2
/* The pointer's pace in pixels a second: slow at first, to stop on a
 * small target. The rooms run at a few frames a second, so it goes by the
 * clock. */
#define PS1_POINTER_SLOW_SPEED 40
#define PS1_POINTER_SPEED 200
#define PS1_POINTER_SLOW_TICKS 250
/* A key the pad holds: once, or pressed again every frame. */
#define PS1_KEY_HELD 1
#define PS1_KEY_REPEATS 2
/* Two waits for a key this close together are for one name. */
#define PS1_TEXT_TICKS 500
#define PS1_LETTER_REPEAT_FRAMES 8

typedef struct Ps1Pad {
    unsigned char buffer[34];
    unsigned short buttons;  /* down now, as PAD_* bits */
    unsigned short previous; /* down when the game last read it */
    unsigned short sampled;
    unsigned int presses;    /* for Ps1TakePadPresses */
    unsigned char afterburner;
    unsigned char view; /* Wing Commander II: front, left, right, rear */
    unsigned char held[SCAN_CODE_COUNT]; /* keys this pad holds down */
} Ps1Pad;

static Ps1Pad g_aPs1Pads[PS1_PAD_COUNT];
static int g_nPs1Pad;
static int g_bPs1Flight;
static int g_nPs1FlightSuspended;
static int g_nPs1PointerX = 160;
static int g_nPs1PointerY = 100;
static unsigned int g_nPs1PointerStarted; /* 0 while the pad is still */
static unsigned int g_nPs1PointerMoved;
static int g_nPs1PointerRemainder;
static int g_nPs1CommSelection;
static unsigned int g_nPs1TextWanted;
static int g_bPs1TextWanted;
static int g_bPs1Letter; /* the last character is the one being turned */
static int g_nPs1Letter;
static int g_nPs1LetterFrames;
/* The game takes one key each time it waits and drops the rest, so the
 * keys of the name wait their turn here. */
static unsigned char g_abPs1TextKeys[4];
static int g_nPs1TextKeys;
static unsigned int g_nPs1TextWaits;  /* times the game has waited */
static unsigned int g_nPs1TextStruck; /* the wait the last key went to */

/* The letter wheel, with each character's scan code. */
static const char g_szPs1Letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
static const unsigned char g_abPs1LetterScanCodes[] = {
    SCAN_A, SCAN_B, SCAN_C, SCAN_D, SCAN_E, SCAN_F, SCAN_G, SCAN_H, SCAN_I,
    SCAN_J, SCAN_K, SCAN_L, SCAN_M, SCAN_N, SCAN_O, SCAN_P, SCAN_Q, SCAN_R,
    SCAN_S, SCAN_T, SCAN_U, SCAN_V, SCAN_W, SCAN_X, SCAN_Y, SCAN_Z, SCAN_0,
    SCAN_1, SCAN_2, SCAN_3, SCAN_4, SCAN_5, SCAN_6, SCAN_7, SCAN_8, SCAN_9
};

void Ps1InitializePads(void)
{
    InitPAD(g_aPs1Pads[0].buffer, sizeof(g_aPs1Pads[0].buffer),
            g_aPs1Pads[1].buffer, sizeof(g_aPs1Pads[1].buffer));
    StartPAD();
    ChangeClearPAD(0);
}

int Ps1PadConnected(int pad)
{
    return ((PADTYPE *)g_aPs1Pads[pad].buffer)->stat == 0;
}

#ifdef PS1_BOT
static int Ps1FlightInput(void);
static void Ps1WarpPointer(int x, int y);
#endif

static void Ps1SamplePads(void)
{
    int index;

    for (index = 0; index < PS1_PAD_COUNT; index++) {
        Ps1Pad *pad = &g_aPs1Pads[index];
        const PADTYPE *state = (const PADTYPE *)pad->buffer;

        pad->buttons = state->stat == 0 ? (unsigned short)~state->btn : 0;
#ifdef PS1_BOT
        if (index == 0) {
            int moved;
            int x;
            int y;

            pad->buttons |= Ps1ScriptButtons(Ps1Fields(), Ps1FlightInput(),
                                             &moved, &x, &y);
            if (moved)
                Ps1WarpPointer(x, y);
        }
#endif
        pad->presses |= pad->buttons & ~pad->sampled;
        if ((pad->buttons & PAD_SELECT) != 0 &&
            (pad->buttons & (PAD_L2 | PAD_R2)) == (PAD_L2 | PAD_R2) &&
            (pad->sampled & (PAD_L2 | PAD_R2)) != (PAD_L2 | PAD_R2))
            pad->presses |= PS1_PAD_LAYOUT;
        pad->sampled = pad->buttons;
    }
}

unsigned int Ps1PadButtons(int pad)
{
    Ps1SamplePads();
    return g_aPs1Pads[pad].buttons;
}

unsigned int Ps1TakePadPresses(int pad)
{
    unsigned int presses;

    Ps1SamplePads();
    presses = g_aPs1Pads[pad].presses;
    g_aPs1Pads[pad].presses = 0;
    return presses;
}

/* The virtual key of a scan code, for the game's text and debug keys. */
static int Ps1VirtualKey(int scanCode)
{
    unsigned int index;

    switch (scanCode) {
    case SCAN_RETURN:
        return VK_RETURN;
    case SCAN_ESCAPE:
        return VK_ESCAPE;
    case SCAN_BACKSPACE:
        return VK_BACK;
    case SCAN_TAB:
        return VK_TAB;
    case SCAN_SPACE:
        return ' ';
    }
    for (index = 0; index < sizeof(g_abPs1LetterScanCodes); index++) {
        if (g_abPs1LetterScanCodes[index] == scanCode)
            return g_szPs1Letters[index];
    }
    return 0;
}

/* Hands the game one key transition, as its window procedure did. */
static void Ps1QueueKey(Ps1Pad *pad, int scanCode, int pressed)
{
    int virtualKey = Ps1VirtualKey(scanCode);

    Ps1GameKey(scanCode, virtualKey, pressed, pressed && pad->held[scanCode]);
    pad->held[scanCode] = pressed;
}

/* A key struck and let go. */
static void Ps1StrikeKey(Ps1Pad *pad, int scanCode)
{
    Ps1QueueKey(pad, scanCode, 1);
    Ps1QueueKey(pad, scanCode, 0);
}

/* The keys PAD holds become those WANTED lists: each scan code's entry
 * is 0, PS1_KEY_HELD or PS1_KEY_REPEATS. */
static void Ps1HoldKeys(Ps1Pad *pad, const unsigned char *wanted)
{
    int scanCode;

    for (scanCode = 0; scanCode < SCAN_CODE_COUNT; scanCode++) {
        int want = wanted != 0 ? wanted[scanCode] : 0;

        if (want != 0 && (!pad->held[scanCode] || want == PS1_KEY_REPEATS))
            Ps1QueueKey(pad, scanCode, 1);
        else if (want == 0 && pad->held[scanCode])
            Ps1QueueKey(pad, scanCode, 0);
    }
}

static int Ps1FlightInput(void)
{
    return g_bPs1Flight && g_nPs1FlightSuspended == 0;
}

/* The communications menu is open on the first player's right display. */
static int Ps1CommMenuOpen(const Ps1Pad *pad)
{
    return pad == &g_aPs1Pads[0] && Ps1GameCommMenuOpen();
}

/* The line of the communications menu the pad has picked, which comm.c
 * draws in yellow. */
int SdlGetCommunicationMenuSelection(void)
{
    if (PS1_COMM_CHOICES <= 0) {
        g_nPs1CommSelection = 0;
        return -1;
    }
    if (g_nPs1CommSelection >= PS1_COMM_CHOICES)
        g_nPs1CommSelection = 0;
    return g_nPs1CommSelection;
}

static void Ps1PumpCommMenu(Ps1Pad *pad, unsigned int pressed)
{
    int selection = SdlGetCommunicationMenuSelection();

    if ((pressed & PAD_UP) != 0) {
        g_nPs1CommSelection =
            (selection == 0 ? PS1_COMM_CHOICES : selection) - 1;
        InvalidateVduMode(VDU_RIGHT);
    } else if ((pressed & PAD_DOWN) != 0) {
        g_nPs1CommSelection =
            selection + 1 >= PS1_COMM_CHOICES ? 0 : selection + 1;
        InvalidateVduMode(VDU_RIGHT);
    } else if ((pressed & (PAD_CROSS | PAD_TRIANGLE)) != 0) {
        Ps1StrikeKey(pad, SCAN_1 + selection);
        g_nPs1CommSelection = 0;
    } else if ((pressed & PAD_CIRCLE) != 0) {
        Ps1StrikeKey(pad, SCAN_ESCAPE);
    }
}

static void Ps1PumpFlight(Ps1Pad *pad, unsigned int changed)
{
    unsigned char wanted[SCAN_CODE_COUNT];
    unsigned int buttons = pad->buttons;
    unsigned int pressed = changed & buttons;
    int first = pad == &g_aPs1Pads[0];

    memset(wanted, 0, sizeof(wanted));
    if ((pressed & PAD_L2) != 0 && (buttons & PAD_SELECT) == 0)
        pad->afterburner ^= 1;
#ifdef PS1_GUNS_ARE_A_KEY
    if (pad->afterburner)
        wanted[SCAN_TAB] = PS1_KEY_HELD;
#else
    if (pad->afterburner)
        wanted[SCAN_TAB] = PS1_KEY_REPEATS;
#endif

    if (Ps1CommMenuOpen(pad)) {
        PS1_MOUSE_PRIMARY = 0;
        Ps1HoldKeys(pad, wanted);
        Ps1PumpCommMenu(pad, pressed);
        return;
    }
#ifdef PS1_GUNS_ARE_A_KEY
    PS1_MOUSE_PRIMARY = 0;
    if ((buttons & PAD_SELECT) == 0 && (buttons & PAD_CROSS) != 0)
        wanted[SCAN_SPACE] = PS1_KEY_HELD;
#else
    /* The guns are the mouse's button: player_input fires them whatever
     * key the same frame brings. */
    PS1_MOUSE_PRIMARY = (buttons & PAD_SELECT) == 0 &&
        (buttons & PAD_CROSS) != 0;
#endif
    PS1_MOUSE_SECONDARY = 0;

    if ((buttons & PAD_SELECT) != 0) {
        if ((buttons & PAD_CROSS) != 0)
            wanted[SCAN_G] = PS1_KEY_HELD;
        if ((buttons & PAD_CIRCLE) != 0)
            wanted[SCAN_W] = PS1_KEY_HELD;
        if ((buttons & PAD_SQUARE) != 0)
            wanted[SCAN_L] = PS1_KEY_HELD;
        if ((buttons & PAD_TRIANGLE) != 0)
            wanted[SCAN_D] = PS1_KEY_HELD;
        if (first) {
            if ((buttons & PAD_UP) != 0)
                wanted[SCAN_A] = PS1_KEY_HELD;
            if ((buttons & PAD_DOWN) != 0)
                wanted[SCAN_N] = PS1_KEY_HELD;
#ifdef PS1_WC2
            /* Wing Commander II's own: the jump, and the next of the
             * front, left, right and rear views, where a ship with
             * turrets has its gunners' seats. */
            if ((buttons & PAD_LEFT) != 0)
                wanted[SCAN_J] = PS1_KEY_HELD;
            if ((pressed & PAD_RIGHT) != 0) {
                pad->view = (pad->view + 1) & 3;
                wanted[SCAN_F1 + pad->view] = PS1_KEY_HELD;
            }
#endif
            if ((buttons & (PAD_L1 | PAD_R1)) == (PAD_L1 | PAD_R1))
                wanted[SCAN_E] = PS1_KEY_HELD;
            if ((pressed & PAD_START) != 0) {
                PS1_ESCAPE_FLAG = 1;
                wanted[SCAN_ESCAPE] = PS1_KEY_HELD;
            }
        }
    } else {
        if ((buttons & PAD_CIRCLE) != 0)
            wanted[SCAN_RETURN] = PS1_KEY_HELD;
        if ((buttons & PAD_SQUARE) != 0)
            wanted[SCAN_T] = PS1_KEY_HELD;
        if (first && (buttons & PAD_TRIANGLE) != 0)
            wanted[SCAN_C] = PS1_KEY_HELD;
        if (first && (buttons & PAD_START) != 0)
            wanted[SCAN_P] = PS1_KEY_HELD;
        if ((buttons & PAD_R2) != 0) {
#ifdef PS1_GUNS_ARE_A_KEY
            if ((buttons & PAD_UP) != 0)
                wanted[SCAN_EQUALS] = PS1_KEY_HELD;
            if ((buttons & PAD_DOWN) != 0)
                wanted[SCAN_MINUS] = PS1_KEY_HELD;
#else
            if ((buttons & PAD_UP) != 0)
                wanted[SCAN_EQUALS] = PS1_KEY_REPEATS;
            if ((buttons & PAD_DOWN) != 0)
                wanted[SCAN_MINUS] = PS1_KEY_REPEATS;
#endif
            if ((buttons & PAD_LEFT) != 0)
                wanted[SCAN_BACKSPACE] = PS1_KEY_HELD;
            if ((buttons & PAD_RIGHT) != 0)
                wanted[SCAN_BACKSLASH] = PS1_KEY_HELD;
        }
    }
    Ps1HoldKeys(pad, wanted);
}

/* The game waits for the answer to a yes or no (interpose.c). */
static int g_bPs1AnswerWanted;

void Ps1ExpectAnswer(int waiting)
{
    g_bPs1AnswerWanted = waiting;
}

/* ReadTextInput waits for a key, and has one: while it waits, the
 * direction pad writes. A wait soon after the last goes on with the same
 * name; a later one starts another. */
void Ps1ExpectText(int waiting)
{
    if (waiting) {
        if (Ps1Ticks() - g_nPs1TextWanted > PS1_TEXT_TICKS) {
            g_bPs1Letter = 0;
            g_nPs1TextKeys = 0;
        }
        g_nPs1TextWaits++;
    }
    g_bPs1TextWanted = waiting;
    g_nPs1TextWanted = Ps1Ticks();
}

static int Ps1TextInput(void)
{
    return g_bPs1TextWanted;
}

#ifdef PS1_WC2
/* Wing Commander II says when a text field opens and closes. */
void SdlBeginPadTextEntry(const char *text, int maximumLength, int mode,
                          int pathSeparators)
{
    (void)text;
    (void)maximumLength;
    (void)mode;
    (void)pathSeparators;
    g_bPs1Letter = 0;
    g_nPs1TextKeys = 0;
    g_bPs1TextWanted = 1;
}

void SdlEndPadTextEntry(void)
{
    g_bPs1TextWanted = 0;
}
#endif

static void Ps1TypeKey(int scanCode)
{
    if (g_nPs1TextKeys < (int)sizeof(g_abPs1TextKeys))
        g_abPs1TextKeys[g_nPs1TextKeys++] = scanCode;
}

static void Ps1PumpText(Ps1Pad *pad, unsigned int changed)
{
    unsigned int buttons = pad->buttons;
    unsigned int pressed = changed & buttons;
    int count = sizeof(g_abPs1LetterScanCodes);
    int turn = 0;

#ifdef PS1_WC2
    /* The field takes its keys from the queue, one each time it looks. */
    g_nPs1TextWaits++;
#endif
    if (g_nPs1TextKeys != 0) {
        if (g_nPs1TextStruck != g_nPs1TextWaits) {
            g_nPs1TextStruck = g_nPs1TextWaits;
            Ps1StrikeKey(pad, g_abPs1TextKeys[0]);
            g_nPs1TextKeys--;
            memmove(g_abPs1TextKeys, g_abPs1TextKeys + 1, g_nPs1TextKeys);
        }
        return;
    }
    /* Up and down repeat while they are held. */
    if ((buttons & (PAD_UP | PAD_DOWN)) != 0) {
        if ((pressed & (PAD_UP | PAD_DOWN)) != 0 ||
            ++g_nPs1LetterFrames >= PS1_LETTER_REPEAT_FRAMES) {
            turn = (buttons & PAD_UP) != 0 ? 1 : -1;
            g_nPs1LetterFrames = 0;
        }
    } else {
        g_nPs1LetterFrames = 0;
    }
    if (turn != 0) {
        if (g_bPs1Letter) {
            Ps1TypeKey(SCAN_BACKSPACE);
            g_nPs1Letter = (g_nPs1Letter + turn + count) % count;
        }
        g_bPs1Letter = 1;
        Ps1TypeKey(g_abPs1LetterScanCodes[g_nPs1Letter]);
    } else if ((pressed & PAD_RIGHT) != 0) {
        /* The letter stays; the next turn starts another at A. */
        if (!g_bPs1Letter)
            Ps1TypeKey(SCAN_SPACE);
        g_bPs1Letter = 0;
        g_nPs1Letter = 0;
    } else if ((pressed & PAD_LEFT) != 0) {
        Ps1TypeKey(SCAN_BACKSPACE);
        g_bPs1Letter = 0;
    } else if ((pressed & (PAD_CROSS | PAD_START)) != 0) {
        Ps1TypeKey(SCAN_RETURN);
        g_bPs1Letter = 0;
    } else if ((pressed & (PAD_CIRCLE | PAD_SELECT)) != 0) {
        Ps1TypeKey(SCAN_ESCAPE);
        g_bPs1Letter = 0;
    }
}

#ifdef PS1_BOT
/* The pointer put at (x, y), for the test script. */
static void Ps1WarpPointer(int x, int y)
{
    g_nPs1PointerX = x < 0 ? 0 : x > 319 ? 319 : x;
    g_nPs1PointerY = y < 0 ? 0 : y > 199 ? 199 : y;
    Ps1GameMouse(INPUT_EVENT_MOUSE_MOVE, g_nPs1PointerX, g_nPs1PointerY, 0,
                 0);
    PS1_MOUSE_X = g_nPs1PointerX;
    PS1_MOUSE_Y = g_nPs1PointerY;
}
#endif

static void Ps1PumpPointer(Ps1Pad *pad, unsigned int changed)
{
    unsigned char wanted[SCAN_CODE_COUNT];
    unsigned int buttons = pad->buttons;
    int primary = (buttons & PAD_CROSS) != 0;
    int secondary = (buttons & PAD_CIRCLE) != 0;
    int step;
    int x = g_nPs1PointerX;
    int y = g_nPs1PointerY;

    if ((buttons & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT)) != 0) {
        unsigned int now = Ps1Ticks() | 1;
        int distance;

        if (g_nPs1PointerStarted == 0) {
            g_nPs1PointerStarted = now;
            g_nPs1PointerMoved = now - 17;
            g_nPs1PointerRemainder = 0;
        }
        distance = (int)(now - g_nPs1PointerMoved) *
            (now - g_nPs1PointerStarted < PS1_POINTER_SLOW_TICKS
                 ? PS1_POINTER_SLOW_SPEED : PS1_POINTER_SPEED) +
            g_nPs1PointerRemainder;
        g_nPs1PointerMoved = now;
        step = distance / 1000;
        g_nPs1PointerRemainder = distance % 1000;
        if ((buttons & PAD_LEFT) != 0)
            x -= step;
        if ((buttons & PAD_RIGHT) != 0)
            x += step;
        if ((buttons & PAD_UP) != 0)
            y -= step;
        if ((buttons & PAD_DOWN) != 0)
            y += step;
        x = x < 0 ? 0 : x > 319 ? 319 : x;
        y = y < 0 ? 0 : y > 199 ? 199 : y;
    } else {
        g_nPs1PointerStarted = 0;
    }
    if (x != g_nPs1PointerX || y != g_nPs1PointerY) {
        InputEvent *queued = PS1_INPUT_TAIL;

        g_nPs1PointerX = x;
        g_nPs1PointerY = y;
        /* A move still waiting takes the new place, as the host's moves
         * do. */
        if (queued != 0 && queued->type == INPUT_EVENT_MOUSE_MOVE) {
            queued->x = x;
            queued->y = y;
        } else {
            Ps1GameMouse(INPUT_EVENT_MOUSE_MOVE, x, y, primary, secondary);
        }
    }
    if (g_bPs1AnswerWanted) {
        /* A yes or no: Cross and Circle say it and click nothing. */
        if ((changed & buttons & PAD_CROSS) != 0)
            Ps1StrikeKey(pad, SCAN_Y);
        else if ((changed & buttons & PAD_CIRCLE) != 0)
            Ps1StrikeKey(pad, SCAN_N);
    } else if ((changed & (PAD_CROSS | PAD_CIRCLE)) != 0) {
        int pressed = (changed & buttons & (PAD_CROSS | PAD_CIRCLE)) != 0;

        Ps1GameMouse(pressed ? INPUT_EVENT_BUTTON_DOWN
                             : INPUT_EVENT_BUTTON_UP,
                     x, y, primary, secondary);
    }
    PS1_MOUSE_X = x;
    PS1_MOUSE_Y = y;
    PS1_MOUSE_PRIMARY = primary;
    PS1_MOUSE_SECONDARY = secondary;

    memset(wanted, 0, sizeof(wanted));
    if ((buttons & PAD_START) != 0)
        wanted[SCAN_RETURN] = PS1_KEY_HELD;
    if ((buttons & PAD_SELECT) != 0) {
        if ((changed & PAD_SELECT) != 0)
            PS1_ESCAPE_FLAG = 1;
        wanted[SCAN_ESCAPE] = PS1_KEY_HELD;
    }
    if ((buttons & PAD_TRIANGLE) != 0)
        wanted[SCAN_SPACE] = PS1_KEY_HELD;
    if ((buttons & PAD_SQUARE) != 0)
        wanted[SCAN_Y] = PS1_KEY_HELD;
    Ps1HoldKeys(pad, wanted);
}

#ifdef PS1_WC2
/* Wing Commander II asks for its events many times a frame, while it
 * waits for the frame's time: in flight the buttons are taken once a
 * frame, when wc2/split.c says a new one has begun. */
int g_bPs1FlightFrame;
#endif

void SdlPumpEvents(void)
{
    Ps1Pad *pad = &g_aPs1Pads[g_nPs1Pad];
    unsigned int changed;

    Ps1ServiceSound();
#ifdef PS1_WC2
    if (Ps1FlightInput()) {
        if (!g_bPs1FlightFrame)
            return;
        g_bPs1FlightFrame = 0;
    }
#endif
    Ps1SamplePads();
#ifdef PS1_BOT
    if (Ps1FlightInput())
        pad->buttons = Ps1BotButtons(g_nPs1Pad, pad->afterburner);
#endif
    changed = pad->buttons ^ pad->previous;
    pad->previous = pad->buttons;
    if (Ps1FlightInput())
        Ps1PumpFlight(pad, changed);
    else if (Ps1TextInput())
        Ps1PumpText(pad, changed);
    else
        Ps1PumpPointer(pad, changed);
}

void SdlPumpEventsWhileWaiting(void)
{
}

/* The controller the game reads from now on. The keys the other one
 * holds are let go, and its buttons are read afresh when its turn comes. */
void Ps1SelectPad(int index)
{
    if (index == g_nPs1Pad || index < 0 || index >= PS1_PAD_COUNT)
        return;
    Ps1HoldKeys(&g_aPs1Pads[g_nPs1Pad], 0);
    g_aPs1Pads[g_nPs1Pad].previous = 0;
    g_nPs1Pad = index;
    PS1_MOUSE_PRIMARY = 0;
    FlushInputEvents();
}

void SdlStartEventPump(void)
{
    PS1_WINDOW_ALIVE = 1;
}

/* RunSpaceFlight holds the pointer for its whole flight; the port takes
 * that as the time the buttons fly the ship. */
void SdlSetMouseGrab(int enabled)
{
    int index;

    Ps1HoldKeys(&g_aPs1Pads[g_nPs1Pad], 0);
    for (index = 0; index < PS1_PAD_COUNT; index++) {
        g_aPs1Pads[index].afterburner = 0;
        g_aPs1Pads[index].view = 0;
    }
    PS1_MOUSE_PRIMARY = 0;
#if defined(PS1_BOT) && defined(PS1_WC2)
    /* The test pilot is told of the flight here; Wing Commander's split
     * screen tells its own. */
    if (enabled && !g_bPs1Flight)
        Ps1BotFlightStarted();
    else if (!enabled && g_bPs1Flight)
        Ps1BotFlightEnded();
#endif
    g_bPs1Flight = enabled;
    g_nPs1FlightSuspended = 0;
}

void SdlSuspendMouseGrab(void)
{
    if (g_nPs1FlightSuspended++ == 0)
        Ps1HoldKeys(&g_aPs1Pads[g_nPs1Pad], 0);
}

void SdlResumeMouseGrab(void)
{
    if (g_nPs1FlightSuspended > 0)
        g_nPs1FlightSuspended--;
}

#ifndef PS1_WC2
void SdlServiceSceneInput(void)
{
    PumpWindowMessages();
    FlushInputEvents();
}
#endif

/* The keys the game asks the state of: the arrows, the roll keys and
 * Control, which with E ejects. */
int SdlGetAsyncKeyState(int virtualKey)
{
    const Ps1Pad *pad = &g_aPs1Pads[g_nPs1Pad];
    unsigned int buttons = pad->buttons;
    unsigned int button;

    /* In a name, a shoulder button held makes the letter a capital. */
    if (virtualKey == VK_SHIFT && Ps1TextInput())
        return (buttons & (PAD_L1 | PAD_R1)) != 0 ? KEY_STATE_DOWN : 0;
    if (!Ps1FlightInput())
        return 0;
    if (virtualKey == VK_CONTROL)
        return pad->held[SCAN_E] ? KEY_STATE_DOWN : 0;
    /* Select, the throttle's R2 and the communications menu take the
     * direction pad from the steering. */
    if ((buttons & (PAD_SELECT | PAD_R2)) != 0 || Ps1CommMenuOpen(pad))
        return 0;
    switch (virtualKey) {
    case VK_UP:
        button = PAD_UP;
        break;
    case VK_DOWN:
        button = PAD_DOWN;
        break;
    case VK_LEFT:
        button = PAD_LEFT;
        break;
    case VK_RIGHT:
        button = PAD_RIGHT;
        break;
    case VK_INSERT:
        button = PAD_L1;
        break;
    case VK_DELETE:
        button = PAD_R1;
        break;
    default:
        return 0;
    }
    return (buttons & button) != 0 ? KEY_STATE_DOWN : 0;
}

int SdlSetCursorPosition(int x, int y)
{
    g_nPs1PointerX = x < 0 ? 0 : x > 319 ? 319 : x;
    g_nPs1PointerY = y < 0 ? 0 : y > 199 ? 199 : y;
    return TRUE;
}

#ifdef PS1_WC2
/* Where the pointer is drawn. */
void SdlNewestCursorPosition(int *x, int *y)
{
    *x = g_nPs1PointerX;
    *y = g_nPs1PointerY;
}

/* The autopilot's own loops read no keys; Select there skips the fly-by
 * when ALLOWSKIP says it may. */
int SdlServiceAutopilotInput(int allowSkip)
{
    InputEvent *event;
    int skip = 0;

    PumpWindowMessages(0);
    for (event = g_pInputEventHead; event != 0; event = event->next) {
        if (event->type == INPUT_EVENT_KEY_DOWN &&
            event->field_14 == SCAN_ESCAPE && allowSkip)
            skip = 1;
    }
    FlushInputEvents();
    g_bSceneEscapeRequested = 0;
    return skip;
}

/* Once a frame in flight: the direction pad and the roll buttons turn
 * the ship while they are held, as the arrow keys' repeats did, and an
 * axis nothing holds comes back to rest. */
void SdlSteerWithHeldKeys(void)
{
    static signed char g_cPs1LastSteer = (signed char)0x80;
    signed char key = (signed char)PollKeyboardState();
    signed char savedKey;
    signed char savedPrevious;

    if (g_nCockpitControlState == 0) {
        if (!SdlGetAsyncKeyState(VK_UP) && !SdlGetAsyncKeyState(VK_DOWN))
            g_anFlightInput[0] = 0;
        if (!SdlGetAsyncKeyState(VK_LEFT) && !SdlGetAsyncKeyState(VK_RIGHT))
            g_anFlightInput[1] = 0;
        if (!SdlGetAsyncKeyState(VK_INSERT) &&
            !SdlGetAsyncKeyState(VK_DELETE))
            g_anFlightInput[2] = 0;
    }
    if (key == 0) {
        g_cPs1LastSteer = (signed char)0x80;
        return;
    }
    savedKey = g_cCurrentKey;
    savedPrevious = g_cPreviousKey;
    g_cCurrentKey = key;
    g_cPreviousKey = g_cPs1LastSteer;
    process_player_input();
    g_cCurrentKey = savedKey;
    g_cPreviousKey = savedPrevious;
    g_cPs1LastSteer = key;
}
#endif
