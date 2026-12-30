/* Wing Commander's side of the pad (pad.c): how the game takes a key, a
 * move of the mouse and a button. Its scan codes are the game's own. */
#ifndef PS1_PADGAME_H
#define PS1_PADGAME_H

#define PS1_MOUSE_X nHostMouseMessageX
#define PS1_MOUSE_Y nHostMouseMessageY
#define PS1_MOUSE_PRIMARY bHostPrimaryMouseButton
#define PS1_MOUSE_SECONDARY bHostSecondaryMouseButton
#define PS1_ESCAPE_FLAG bEscapePressedFlag
#define PS1_INPUT_TAIL pInputEventTail
#define PS1_WINDOW_ALIVE bMainWindowAlive
#define PS1_COMM_CHOICES nCommMenuChoiceCount

/* One key transition, as the game's window procedure queued it. */
static void Ps1GameKey(int scanCode, int virtualKey, int pressed, int repeat)
{
    (void)repeat;
    if (bKeyEventQueueEnabled != 0)
        QueueInputEvent(pressed ? INPUT_EVENT_KEY_DOWN : INPUT_EVENT_KEY_UP,
                        0, 0, virtualKey, 0, 0, 0);
    QueueInputEvent(pressed ? INPUT_EVENT_KEY_DOWN : INPUT_EVENT_KEY_UP,
                    0, 0, scanCode, 0, 0, 0);
    SetInputKeyState(scanCode, pressed);
    if (!pressed) {
        dwDebugOverlayKey = virtualKey;
        dwDebugOverlayKeyLatch = virtualKey;
    }
}

static void Ps1GameMouse(int type, int x, int y, int primary, int secondary)
{
    QueueInputEvent(type, x, y, 0, primary, secondary, 0);
}

/* The communications menu is open on the right display. */
static int Ps1GameCommMenuOpen(void)
{
    return nCommMenuChoiceCount > 0 &&
        get_mode(VDU_RIGHT) == VDU_MODE_COMMUNICATIONS;
}

#endif /* PS1_PADGAME_H */
