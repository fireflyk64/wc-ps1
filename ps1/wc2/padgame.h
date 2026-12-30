/* Wing Commander II's side of the pad (pad.c): how the game takes a key,
 * a move of the mouse and a button. Its keys are the PC keyboard's scan
 * codes. */
#ifndef PS1_WC2_PADGAME_H
#define PS1_WC2_PADGAME_H

#define SCAN_CODE_COUNT 0x80
enum {
    SCAN_ESCAPE = 0x01, SCAN_1 = 0x02, SCAN_2, SCAN_3, SCAN_4, SCAN_5,
    SCAN_6, SCAN_7, SCAN_8, SCAN_9, SCAN_0, SCAN_MINUS, SCAN_EQUALS,
    SCAN_BACKSPACE, SCAN_TAB, SCAN_Q, SCAN_W, SCAN_E, SCAN_R, SCAN_T,
    SCAN_Y, SCAN_U, SCAN_I, SCAN_O, SCAN_P, SCAN_RETURN = 0x1c,
    SCAN_A = 0x1e, SCAN_S, SCAN_D, SCAN_F, SCAN_G, SCAN_H, SCAN_J, SCAN_K,
    SCAN_L, SCAN_BACKSLASH = 0x2b, SCAN_Z, SCAN_X, SCAN_C, SCAN_V, SCAN_B,
    SCAN_N, SCAN_M, SCAN_SPACE = 0x39, SCAN_F1 = 0x3b, SCAN_F2, SCAN_F3,
    SCAN_F4, SCAN_F5, SCAN_F6, SCAN_F7, SCAN_F8, SCAN_F9, SCAN_F10
};
#ifndef VK_TAB
#define VK_TAB 0x09
#endif
#ifndef VK_BACK
#define VK_BACK 0x08
#endif
#ifndef KEY_STATE_DOWN
#define KEY_STATE_DOWN 0x8000
#endif

#define PS1_MOUSE_X g_6_stHostMouseTextBlock.x
#define PS1_MOUSE_Y g_6_stHostMouseTextBlock.y
#define PS1_MOUSE_PRIMARY g_6_stHostMouseTextBlock.primaryButton
#define PS1_MOUSE_SECONDARY g_6_stHostMouseTextBlock.secondaryButton
#define PS1_ESCAPE_FLAG g_bSceneEscapeRequested
#define PS1_INPUT_TAIL g_pInputEventTail
#define PS1_WINDOW_ALIVE g_16_bMainWindowRunning
#define PS1_COMM_CHOICES g_nCommMenuChoiceCount
/* The guns and the afterburner go by their keys, which act while held
 * (the SDL2 port's SdlSustainHeldFlightKeys). */
#define PS1_GUNS_ARE_A_KEY 1

int SdlGetAsyncKeyState(int virtualKey);

/* One key transition, as the game's window procedure queued it: the
 * virtual key, the scan code and the character. REPEAT is a key already
 * down pressed again. */
static void Ps1GameKey(int scanCode, int virtualKey, int pressed, int repeat)
{
    int character = virtualKey;

    if (character >= 'A' && character <= 'Z' &&
        SdlGetAsyncKeyState(VK_SHIFT) == 0)
        character += 'a' - 'A';
    if (scanCode >= SCAN_F1)
        character = 0;
    if (pressed && scanCode == SCAN_ESCAPE)
        g_bSceneEscapeRequested = 1;
    if (pressed && !repeat && scanCode != SCAN_ESCAPE)
        g_nInputPressCount++;
    QueueInputEvent(pressed ? INPUT_EVENT_KEY_DOWN : INPUT_EVENT_KEY_UP,
                    (unsigned short)g_6_stHostMouseTextBlock.x,
                    (unsigned short)g_6_stHostMouseTextBlock.y,
                    (unsigned short)virtualKey, 0, 0, 0,
                    (unsigned int)scanCode, (unsigned int)character);
    if (pressed && !repeat)
        SdlNoteGameKeyPress(scanCode);
    SetInputKeyState(scanCode, (unsigned char)pressed);
    if (!pressed) {
        g_dwDebugOverlayKey = virtualKey;
        g_dwDebugOverlayKeyLatch = virtualKey;
    }
}

static void Ps1GameMouse(int type, int x, int y, int primary, int secondary)
{
    if (type == INPUT_EVENT_BUTTON_DOWN)
        g_nInputPressCount++;
    QueueInputEvent(type, (unsigned short)x, (unsigned short)y, 0, primary,
                    secondary, 0, 0, 0);
}

static int Ps1GameCommMenuOpen(void)
{
    return g_nCommMenuChoiceCount > 0 && IsCommChoiceMenuOpen() != 0;
}

#endif /* PS1_WC2_PADGAME_H */
