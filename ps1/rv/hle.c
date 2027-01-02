/* What RetroVega asks of DOS, the BIOS, its drivers and the PC's ports,
 * answered on the console: games/retrovega/host/hle.c over again, for a
 * machine with 2 MB and no operating system. Only what the game uses is
 * here: int 10h (VESA mode 100h and its bank window), int 16h, int 21h
 * (upper memory blocks, the largest free block, the list of lists), int
 * 2Fh and the XMS driver (one arena: the memory the program leaves), int
 * 33h (the mouse), and the ports: the DAC, the retrace, the OPL3's, the
 * PIT, the PIC and the keyboard's.
 *
 * The timer's and the keyboard's interrupts come where the game lets
 * them, as in the host build: at _enable, at rv_halt, and where it reads
 * the BIOS clock, the mouse or the keyboard. The handlers the game
 * installs run as they would and chain to the BIOS's, which are here.
 *
 * A far pointer is the console's own: FP_SEG and FP_OFF are its halves.
 * The screen is no memory here: a move to the VESA window goes to the
 * video memory (video.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

#include "dos.h"
#include "conio.h"
#include "rv.h"

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

static void RvStop(const char *what, long value)
{
    char text[96];

    sprintf(text, "DOS: %s (%ld)", what, value);
    Ps1Fatal(text);
}

/* Real-mode memory the game addresses by segment: the BIOS's data and
 * DOS's lists, the upper memory blocks, and the VESA window, which is an
 * address range and nothing behind it. */
#define RV_LOW_BYTES 0x1000
/* (Upper memory: the game asks for it first for its screen band, 64,000
 * bytes, and that is all it is ever given here: its other askers have
 * arrays of the program's own. It was 128 KB, as DOSBox has; the other
 * half is 64 KB more for the game's paged blocks.) */
#define RV_UMB_BYTES 0x10000
#define RV_WINDOW 0x00a00000U
#define RV_LIST_SEGMENT 0x50
#define RV_LIST_OFFSET 0x10
#define RV_MCB_SEGMENT 0x80
#define RV_DOS_FREE_KB 288

static uint8_t g_abRvLow[RV_LOW_BYTES];
static uint8_t g_abRvUmb[RV_UMB_BYTES] __attribute__((aligned(16)));
static uint32_t g_dwRvUmbTop;

void *hle_mk_fp(unsigned seg, unsigned off)
{
    seg &= 0xffff;
    off &= 0xffff;
    if (seg < 0x100) {
        if (seg == 0x40)
            RvPump();
        if (seg * 16U + off >= RV_LOW_BYTES)
            RvStop("low memory past what is kept", (long)seg * 16 + off);
        return g_abRvLow + seg * 16U + off;
    }
    if (seg == 0xa000)
        return (void *)(RV_WINDOW + off);
    if (seg >= 0xd000 && seg < 0xf000)
        return g_abRvUmb + ((uint32_t)(seg - 0xd000) << 4) + off;
    return (void *)(((uint32_t)seg << 16) | off);
}

static uint16_t RvRead16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t RvRead32(const uint8_t *p)
{
    return (uint32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24);
}

static void RvWrite16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void RvWrite32(uint8_t *p, uint32_t v)
{
    RvWrite16(p, (uint16_t)v);
    RvWrite16(p + 2, (uint16_t)(v >> 16));
}

/* --- the clock and the interrupts --- */

#define RV_PIT_HZ 1193182U
static hle_isr g_apRvVector[256];
static int g_bRvInterrupts = 1;
static int g_bRvInInterrupt;
static uint32_t g_dwRvDivisor = 65536;
/* The timer: its rate in interrupts a 256 seconds, the scan line it was
 * last brought up to, and the part of an interrupt run since. */
static uint32_t g_dwRvRate = RV_PIT_HZ / 256;
static uint32_t g_dwRvTimerPart;
static uint8_t g_bRvPitLow;
static uint8_t g_bRvPitPhase;
static uint8_t g_bRvPort60;
static uint16_t g_awRvKeyQueue[64];
static unsigned g_nRvKeyRead;
static unsigned g_nRvKeyWrite;
static unsigned long g_nRvInterruptCount;

static void RvBiosTimer(void)
{
    RvWrite32(g_abRvLow + 0x46c, RvRead32(g_abRvLow + 0x46c) + 1);
}

/* The BIOS's int 9: a make code to the keystroke buffer, as the enhanced
 * BIOS gives them (scan code, character). */
static uint16_t g_awRvKeys[32];
static unsigned g_nRvKeysRead;
static unsigned g_nRvKeysWrite;
static int g_bRvShift;
static int g_bRvControl;
static int g_bRvAlt;
static int g_bRvE0;
static const char g_szRvPlain[0x3a] =
    "\0\x1b" "1234567890-=\b\t" "qwertyuiop[]\r\0" "asdfghjkl;'`\0\\"
    "zxcvbnm,./\0*\0 ";
static const char g_szRvShifted[0x3a] =
    "\0\x1b" "!@#$%^&*()_+\b\0" "QWERTYUIOP{}\r\0" "ASDFGHJKL:\"~\0|"
    "ZXCVBNM<>?\0*\0 ";

static void RvBiosPut(uint8_t scan, uint8_t character)
{
    if (g_nRvKeysWrite - g_nRvKeysRead >= 31)
        return;
    g_awRvKeys[g_nRvKeysWrite++ % 32] = (uint16_t)(scan << 8 | character);
}

static void RvBiosKeyboard(void)
{
    uint8_t scan = g_bRvPort60;
    uint8_t code = scan & 0x7f;
    int down = !(scan & 0x80);
    int e0 = g_bRvE0;

    if (scan == 0xe0) {
        g_bRvE0 = 1;
        return;
    }
    g_bRvE0 = 0;
    switch (code) {
    case 0x2a:
    case 0x36:
        if (!e0)
            g_bRvShift = down;
        return;
    case 0x1d:
        g_bRvControl = down;
        return;
    case 0x38:
        g_bRvAlt = down;
        return;
    }
    if (!down)
        return;
    if (e0) {
        if (code == 0x1c)
            RvBiosPut(0xe0, 0x0d);
        else if (code == 0x35)
            RvBiosPut(0xe0, '/');
        else
            RvBiosPut(code, 0xe0);
        return;
    }
    if (code == 0x57) {
        RvBiosPut(0x85, 0);
        return;
    }
    if (code == 0x58) {
        RvBiosPut(0x86, 0);
        return;
    }
    if (code < 0x3a) {
        char c = g_bRvShift ? g_szRvShifted[code] : g_szRvPlain[code];

        if (code == 0x0f && g_bRvShift)
            c = 0;
        if (g_bRvControl && (c | 32) >= 'a' && (c | 32) <= 'z')
            c = (char)((c | 32) - 'a' + 1);
        if (g_bRvAlt)
            c = 0;
        RvBiosPut(code, (uint8_t)c);
        return;
    }
    RvBiosPut(code, 0);
}

void RvKey(int scan, int down)
{
    if (scan & 0x100) {
        if (g_nRvKeyWrite - g_nRvKeyRead < 63)
            g_awRvKeyQueue[g_nRvKeyWrite++ % 64] = 0xe0;
        scan &= 0xff;
    }
    if (g_nRvKeyWrite - g_nRvKeyRead < 64)
        g_awRvKeyQueue[g_nRvKeyWrite++ % 64] =
            (uint16_t)(scan | (down ? 0 : 0x80));
}

/* The timer's interrupts that are due, by the vertical blanks gone by
 * (59.94 a second, 262.5 lines each): called with g_bRvInInterrupt set.
 * The rate is in interrupts a 256 seconds: 15 blanks' worth fits the
 * arithmetic, a quarter second; later than that, the rest are skipped. */
static volatile uint32_t g_dwRvBlanks;
static uint32_t g_dwRvBlanksTaken;

static void RvTimerInterrupts(void)
{
    uint32_t blanks = g_dwRvBlanks - g_dwRvBlanksTaken;
    uint32_t due;

    g_dwRvBlanksTaken += blanks;
    if (blanks > 15)
        blanks = 15;
    g_dwRvTimerPart += blanks * 525U * g_dwRvRate;
    due = g_dwRvTimerPart / (2U * RV_LINES_A_SECOND * 256U);
    g_dwRvTimerPart -= due * (2U * RV_LINES_A_SECOND * 256U);
    while (due-- != 0) {
        g_nRvInterruptCount++;
        if (g_apRvVector[8])
            g_apRvVector[8]();
    }
}

/* In the console's vertical blank interrupt: the PC's timer runs here,
 * so the music keeps time whatever the game is doing, unless the game
 * has interrupts off or one of them is running. */
void RvBlank(void)
{
    int quiet = !g_bRvInInterrupt;

    g_dwRvBlanks++;
    if (quiet && g_bRvInterrupts) {
        g_bRvInInterrupt = 1;
        RvTimerInterrupts();
        g_bRvInInterrupt = 0;
    }
    RvSoundBlank(quiet);
}

void RvPump(void)
{
    static uint32_t padsLine;
    uint32_t now;

    RvArenaIdle();
    if (!g_bRvInterrupts || g_bRvInInterrupt)
        return;
    now = RvScanLines();
    /* The controllers, 120 times a second at most. */
    if (now - padsLine >= 131) {
        void RvSecondPoll(void);
        int RvArenaFlightOn(void);

        padsLine = now;
        RvReadPads();
        if (!RvArenaFlightOn())
            RvSecondPoll();
    }
    g_bRvInInterrupt = 1;
    while (g_nRvKeyRead != g_nRvKeyWrite) {
        g_bRvPort60 = (uint8_t)g_awRvKeyQueue[g_nRvKeyRead++ % 64];
        g_nRvInterruptCount++;
        if (g_apRvVector[9])
            g_apRvVector[9]();
    }
    RvTimerInterrupts();
    g_bRvInInterrupt = 0;
}

void _disable(void)
{
    g_bRvInterrupts = 0;
}

void _enable(void)
{
    g_bRvInterrupts = 1;
    RvPump();
}

hle_isr _dos_getvect(int n)
{
    return g_apRvVector[n & 255];
}

void _dos_setvect(int n, hle_isr isr)
{
    g_apRvVector[n & 255] = isr;
}

void _chain_intr(hle_isr isr)
{
    if (isr)
        isr();
}

/* (a wait's idle moment: files.c) */
void Ps1Rest(void);
#define RvRest Ps1Rest

/* The game's sti/hlt: until the next interrupt. */
void rv_halt(void)
{
    unsigned long before = g_nRvInterruptCount;

    g_bRvInterrupts = 1;
    RvPump();
    RvPresent();
    while (g_nRvInterruptCount == before) {
        RvRest();
        RvPump();
    }
}

void hle_frame_done(void)
{
    RvPresent();
}

/* --- the VGA and the VESA card --- */

static unsigned g_nRvBank;
static unsigned g_nRvDacIndex;
static unsigned g_nRvDacPart;
static uint8_t g_abRvDacColour[3];
static unsigned g_bRvRetrace;

static unsigned RvRetrace(void)
{
    static uint32_t line;

    if (g_bRvRetrace) {
        g_bRvRetrace = 0;
        return 8;
    }
    RvPresent();
    /* A frame of a 60 Hz screen. */
    while (RvScanLines() - line < 262) {
        RvRest();
        RvPump();
    }
    line = RvScanLines();
    g_bRvRetrace = 1;
    return 0;
}

static void RvInt10(union REGS *r, struct SREGS *s)
{
    switch (r->x.ax) {
    case 0x0003:
        break;
    case 0x4f01: {
        uint8_t *m = (uint8_t *)(((uint32_t)(s ? s->es : 0) << 16) | r->x.di);

        memset(m, 0, 256);
        RvWrite16(m, 0x9b);
        m[2] = 7;
        RvWrite16(m + 4, 64);
        RvWrite16(m + 6, 64);
        RvWrite16(m + 8, 0xa000);
        RvWrite16(m + 16, RV_SCREEN_WIDTH);
        RvWrite16(m + 18, RV_SCREEN_WIDTH);
        RvWrite16(m + 20, RV_SCREEN_HEIGHT);
        m[25] = 8;
        r->x.ax = 0x004f;
        break;
    }
    case 0x4f02:
        r->x.ax = 0x004f;
        break;
    case 0x4f05:
        if (r->h.bh == 0)
            g_nRvBank = r->x.dx;
        r->x.ax = 0x004f;
        break;
    default:
        RvStop("int 10h", r->x.ax);
    }
}

/* --- the keyboard (int 16h) and the mouse (int 33h) --- */

static int RvInt16(union REGPACK *r)
{
    switch (r->h.ah) {
    case 0x10:
        while (g_nRvKeysRead == g_nRvKeysWrite)
            rv_halt();
        r->x.ax = g_awRvKeys[g_nRvKeysRead++ % 32];
        return 0;
    case 0x11:
        RvPump();
        if (g_nRvKeysRead == g_nRvKeysWrite)
            return 1;
        r->x.ax = g_awRvKeys[g_nRvKeysRead % 32];
        return 0;
    }
    RvStop("int 16h", r->h.ah);
    return 0;
}

static int g_nRvMouseX = RV_SCREEN_WIDTH / 2;
static int g_nRvMouseY = RV_SCREEN_HEIGHT / 2;
static int g_nRvMouseMinX;
static int g_nRvMouseMaxX = RV_SCREEN_WIDTH - 1;
static int g_nRvMouseMinY;
static int g_nRvMouseMaxY = RV_SCREEN_HEIGHT - 1;
static int g_nRvMouseButtons;
static int g_nRvMickeysX;
static int g_nRvMickeysY;
static int g_anRvPresses[2];
static int g_anRvPressX[2];
static int g_anRvPressY[2];

static int RvClamp(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}

void RvMouseAt(int x, int y)
{
    g_nRvMickeysX += x - g_nRvMouseX;
    g_nRvMickeysY += (y - g_nRvMouseY) * 2;
    g_nRvMouseX = RvClamp(x, g_nRvMouseMinX, g_nRvMouseMaxX);
    g_nRvMouseY = RvClamp(y, g_nRvMouseMinY, g_nRvMouseMaxY);
}

void RvMouseState(int *x, int *y)
{
    *x = g_nRvMouseX;
    *y = g_nRvMouseY;
}

void RvMouseButton(int button, int down)
{
    if (button < 0 || button > 1)
        return;
    if (down && !(g_nRvMouseButtons & (1 << button))) {
        g_anRvPresses[button]++;
        g_anRvPressX[button] = g_nRvMouseX;
        g_anRvPressY[button] = g_nRvMouseY;
    }
    g_nRvMouseButtons = down ? g_nRvMouseButtons | 1 << button
                             : g_nRvMouseButtons & ~(1 << button);
}

/* The split screen: the BIOS's keystrokes waiting and the mouse are each
 * player's own. */
void RvSwitchInput(int player)
{
    static struct {
        uint16_t keys[32];
        unsigned read, write;
        int x, y, buttons, mickeysX, mickeysY;
        int presses[2], pressX[2], pressY[2];
        int shift, control, alt;
    } other;
    static int now;
    static int started;
    typeof(other) mine;

    if (player == now)
        return;
    now = player;
    memcpy(mine.keys, g_awRvKeys, sizeof mine.keys);
    mine.read = g_nRvKeysRead;
    mine.write = g_nRvKeysWrite;
    mine.x = g_nRvMouseX;
    mine.y = g_nRvMouseY;
    mine.buttons = g_nRvMouseButtons;
    mine.mickeysX = g_nRvMickeysX;
    mine.mickeysY = g_nRvMickeysY;
    memcpy(mine.presses, g_anRvPresses, sizeof mine.presses);
    memcpy(mine.pressX, g_anRvPressX, sizeof mine.pressX);
    memcpy(mine.pressY, g_anRvPressY, sizeof mine.pressY);
    mine.shift = g_bRvShift;
    mine.control = g_bRvControl;
    mine.alt = g_bRvAlt;
    if (!started) {
        started = 1;
        other = mine;
        other.read = other.write = 0;
        other.buttons = 0;
        other.presses[0] = other.presses[1] = 0;
    }
    memcpy(g_awRvKeys, other.keys, sizeof other.keys);
    g_nRvKeysRead = other.read;
    g_nRvKeysWrite = other.write;
    g_nRvMouseX = other.x;
    g_nRvMouseY = other.y;
    g_nRvMouseButtons = other.buttons;
    g_nRvMickeysX = other.mickeysX;
    g_nRvMickeysY = other.mickeysY;
    memcpy(g_anRvPresses, other.presses, sizeof other.presses);
    memcpy(g_anRvPressX, other.pressX, sizeof other.pressX);
    memcpy(g_anRvPressY, other.pressY, sizeof other.pressY);
    g_bRvShift = other.shift;
    g_bRvControl = other.control;
    g_bRvAlt = other.alt;
    other = mine;
}

static void RvInt33(union REGS *r)
{
    int button;

    RvPump();
    switch (r->x.ax) {
    case 0x00:
        r->x.ax = 0xffff;
        r->x.bx = 2;
        break;
    case 0x01:
    case 0x02:
        break;
    case 0x03:
        r->x.bx = (unsigned short)g_nRvMouseButtons;
        r->x.cx = (unsigned short)g_nRvMouseX;
        r->x.dx = (unsigned short)g_nRvMouseY;
        break;
    case 0x04:
        g_nRvMouseX = RvClamp((short)r->x.cx, g_nRvMouseMinX, g_nRvMouseMaxX);
        g_nRvMouseY = RvClamp((short)r->x.dx, g_nRvMouseMinY, g_nRvMouseMaxY);
        break;
    case 0x05:
        button = r->x.bx & 1;
        r->x.ax = (unsigned short)g_nRvMouseButtons;
        r->x.bx = (unsigned short)g_anRvPresses[button];
        r->x.cx = (unsigned short)g_anRvPressX[button];
        r->x.dx = (unsigned short)g_anRvPressY[button];
        g_anRvPresses[button] = 0;
        break;
    case 0x07:
        g_nRvMouseMinX = (short)r->x.cx;
        g_nRvMouseMaxX = (short)r->x.dx;
        break;
    case 0x08:
        g_nRvMouseMinY = (short)r->x.cx;
        g_nRvMouseMaxY = (short)r->x.dx;
        break;
    case 0x0b:
        r->x.cx = (unsigned short)g_nRvMickeysX;
        r->x.dx = (unsigned short)g_nRvMickeysY;
        g_nRvMickeysX = g_nRvMickeysY = 0;
        break;
    default:
        RvStop("int 33h", r->x.ax);
    }
}

/* --- DOS (int 21h) and the XMS driver --- */

static unsigned g_nRvStrategy;
static unsigned g_nRvUmbLink;
static uint32_t g_dwRvConventional;

static void RvInt21(union REGS *r, struct SREGS *s)
{
    r->x.cflag = 0;
    switch (r->h.ah) {
    case 0x48: {
        uint32_t bytes = (uint32_t)r->x.bx << 4;

        if ((g_nRvStrategy & 0x40) && g_nRvUmbLink && r->x.bx != 0xffff &&
            g_dwRvUmbTop + bytes <= RV_UMB_BYTES) {
            r->x.ax = (unsigned short)(0xd000 + (g_dwRvUmbTop >> 4));
            g_dwRvUmbTop += bytes;
            break;
        }
        {
            uint32_t used = (g_dwRvConventional + 1023) / 1024;
            uint32_t kb = used < RV_DOS_FREE_KB ? RV_DOS_FREE_KB - used : 0;

            r->x.ax = 8;
            r->x.bx = (unsigned short)((g_nRvStrategy & 0x40) && g_nRvUmbLink
                ? (RV_UMB_BYTES - g_dwRvUmbTop) >> 4 : kb * 64);
            r->x.cflag = 1;
        }
        break;
    }
    case 0x52:
        if (s)
            s->es = RV_LIST_SEGMENT;
        r->x.bx = RV_LIST_OFFSET;
        break;
    case 0x58:
        switch (r->h.al) {
        case 0:
            r->x.ax = (unsigned short)g_nRvStrategy;
            break;
        case 1:
            g_nRvStrategy = r->x.bx;
            break;
        case 2:
            r->h.al = (unsigned char)g_nRvUmbLink;
            break;
        case 3:
            g_nRvUmbLink = r->x.bx;
            break;
        }
        break;
    default:
        RvStop("int 21h", r->h.ah);
    }
}

/* The arena: one block of extended memory, handle 1, kept by arena.c. */
static uint32_t g_dwRvArenaBytes;
static int g_bRvArenaTaken;

void rv_xms(RvRegs *x)
{
    if (g_dwRvArenaBytes == 0)
        g_dwRvArenaBytes = RvArenaInitialize();
    switch ((x->eax >> 8) & 0xff) {
    case 0x88:
        x->eax = g_bRvArenaTaken ? 0 : g_dwRvArenaBytes / 1024;
        x->edx = x->eax;
        x->ebx &= ~0xffUL;
        break;
    case 0x89:
        if (g_bRvArenaTaken || x->edx > g_dwRvArenaBytes / 1024) {
            x->eax = 0;
            x->ebx = (x->ebx & ~0xffUL) | 0xa0;
            break;
        }
        g_bRvArenaTaken = 1;
        x->eax = 1;
        x->edx = 1;
        break;
    case 0x0a:
        g_bRvArenaTaken = 0;
        x->eax = 1;
        break;
    default:
        RvStop("XMS", (long)x->eax);
    }
}

/* What a move's end is: the arena (handle 1), the screen through the bank
 * window, or the console's memory; its place there. */
enum { RV_END_MEMORY, RV_END_ARENA, RV_END_SCREEN };

static int RvMoveEnd(uint16_t handle, uint32_t off, uint32_t *place)
{
    *place = off;
    if (handle == 1)
        return RV_END_ARENA;
    if (handle != 0)
        RvStop("XMS move with an unknown handle", handle);
    if (off >= RV_WINDOW && off < RV_WINDOW + 0x10000U) {
        *place = g_nRvBank * 0x10000U + (off - RV_WINDOW);
        return RV_END_SCREEN;
    }
    return RV_END_MEMORY;
}

int hle_xms_move(const void *record)
{
    const uint8_t *m = record;
    uint32_t n = RvRead32(m);
    uint32_t from;
    uint32_t to;
    int fromKind = RvMoveEnd(RvRead16(m + 4), RvRead32(m + 6), &from);
    int toKind = RvMoveEnd(RvRead16(m + 10), RvRead32(m + 12), &to);

    if (fromKind == RV_END_MEMORY) {
        if (toKind == RV_END_MEMORY)
            memmove((void *)to, (const void *)from, n);
        else if (toKind == RV_END_ARENA)
            RvArenaWrite(to, (const unsigned char *)from, n);
        else
            RvScreenWrite(to, (const unsigned char *)from, n);
    } else if (fromKind == RV_END_ARENA) {
        if (toKind == RV_END_MEMORY)
            RvArenaRead(from, (unsigned char *)to, n);
        else if (toKind == RV_END_ARENA)
            RvArenaMove(to, from, n);
        else
            RvStop("a move from the blocks to the screen", (long)n);
    } else if (toKind == RV_END_MEMORY)
        RvScreenRead(from, (unsigned char *)to, n);
    return 1;
}

uint8_t *hle_xms_at(unsigned handle, unsigned long off, unsigned long n)
{
    if (handle != 1)
        return (uint8_t *)off;
    return RvArenaBytes((unsigned int)off, (unsigned int)n);
}

/* --- the interrupt calls --- */

int int86x(int n, const union REGS *in, union REGS *out, struct SREGS *s)
{
    union REGS r = *in;

    switch (n) {
    case 0x10:
        RvInt10(&r, s);
        break;
    case 0x21:
        RvInt21(&r, s);
        break;
    case 0x2f:
        if (r.x.ax == 0x4300)
            r.h.al = 0x80;
        else if (r.x.ax == 0x4310) {
            if (s)
                s->es = 0xf000;
            r.x.bx = 0;
        } else
            RvStop("int 2Fh", r.x.ax);
        break;
    case 0x33:
        RvInt33(&r);
        break;
    default:
        RvStop("an interrupt", n);
    }
    *out = r;
    return r.x.ax;
}

int int86(int n, const union REGS *in, union REGS *out)
{
    return int86x(n, in, out, 0);
}

int intdos(const union REGS *in, union REGS *out)
{
    return int86x(0x21, in, out, 0);
}

int intdosx(const union REGS *in, union REGS *out, struct SREGS *s)
{
    return int86x(0x21, in, out, s);
}

void segread(struct SREGS *s)
{
    memset(s, 0, sizeof *s);
}

void intr(int n, union REGPACK *r)
{
    if (n != 0x16)
        RvStop("intr", n);
    r->x.flags = RvInt16(r) ? INTR_ZF : 0;
}

/* --- the sound effects' mix: none yet --- */

uint16_t hle_pcm_due(uint16_t rate)
{
    (void)rate;
    return 0;
}

void hle_pcm_put(const uint8_t *samples, uint16_t count)
{
    (void)samples;
    (void)count;
}

void hle_pcm_stop(void)
{
}

/* --- the ports --- */

static uint8_t g_bRvOplStatus;
static uint8_t g_bRvOplAddress;

static void RvOplRegister(unsigned reg, uint8_t value)
{
    /* The timers' control: only what the detection reads back. */
    if (reg == 4) {
        if (value & 0x80)
            g_bRvOplStatus = 0;
        else if ((value & 1) && !(value & 0x40))
            g_bRvOplStatus = 0xc0;
    }
}

unsigned outp(unsigned port, unsigned v)
{
    v &= 0xff;
    switch (port) {
    case 0x3c8:
        g_nRvDacIndex = v;
        g_nRvDacPart = 0;
        break;
    case 0x3c9:
        g_abRvDacColour[g_nRvDacPart] = (uint8_t)(v & 63);
        if (++g_nRvDacPart == 3) {
            RvSetColour(g_nRvDacIndex & 255, g_abRvDacColour[0],
                        g_abRvDacColour[1], g_abRvDacColour[2]);
            g_nRvDacPart = 0;
            g_nRvDacIndex++;
        }
        break;
    case 0x388:
        g_bRvOplAddress = (uint8_t)v;
        break;
    case 0x389:
        RvOplRegister(g_bRvOplAddress, (uint8_t)v);
        break;
    case 0x38a:
    case 0x38b:
        break;
    case 0x43:
        g_bRvPitPhase = 0;
        break;
    case 0x40:
        if (g_bRvPitPhase++ == 0)
            g_bRvPitLow = (uint8_t)v;
        else {
            g_bRvPitPhase = 0;
            g_dwRvDivisor = g_bRvPitLow | v << 8;
            if (!g_dwRvDivisor)
                g_dwRvDivisor = 65536;
            g_dwRvRate = (RV_PIT_HZ / g_dwRvDivisor) * 256 +
                (RV_PIT_HZ % g_dwRvDivisor) * 256 / g_dwRvDivisor;
        }
        break;
    case 0x20:
    case 0x330:
    case 0x331:
        break;
    default:
        RvStop("a port written", (long)port);
    }
    return v;
}

unsigned inp(unsigned port)
{
    switch (port) {
    case 0x3da:
        return RvRetrace();
    case 0x388:
    case 0x38a:
        return g_bRvOplStatus;
    case 0x60:
        return g_bRvPort60;
    case 0x330:
    case 0x331:
        return 0xff;
    }
    RvStop("a port read", (long)port);
    return 0xff;
}

/* --- files, the heap --- */

int SdlOpen(const char *path, int flags, ...);

/* The log has nowhere to be kept: its lines go to the console's TTY. A
 * file written is kept in RAM and goes to the memory card (files.c). */
FILE *rv_host_fopen(const char *name, const char *mode)
{
#undef fopen
    if (!strcmp(name, "RVLOG.TXT"))
        return strchr(mode, 'r') ? 0 : stdout;
    return fopen(name, mode);
}

int rv_host_open(const char *name, int flags, ...)
{
    return SdlOpen(name, flags);
}

unsigned _dos_open(const char *path, unsigned mode, int *fd)
{
    (void)mode;
    *fd = SdlOpen(path, 0);
    return *fd < 0 ? 2 : 0;
}

unsigned _dos_read(int fd, void *buf, unsigned n, unsigned *got)
{
#ifdef PS1_BOT
    unsigned int RvScanLines(void);
    unsigned int before = RvScanLines();
#endif
    int count = read(fd, buf, n);

#ifdef PS1_BOT
    if (RvScanLines() - before > 150)
        printf("RV: file: %u ms for %u bytes, for %p\n",
               (RvScanLines() - before) * 636 / 10000, n,
               __builtin_return_address(0));
#endif

    *got = count < 0 ? 0 : (unsigned)count;
    return count < 0 ? 5 : 0;
}

unsigned _dos_close(int fd)
{
    return close(fd) ? 6 : 0;
}

/* Watcom's walk of the far heap: at its end at once (_HEAPEND). */
struct _heapinfo;

int _fheapwalk(struct _heapinfo *hi)
{
    (void)hi;
    return 5;
}

int _fheapshrink(void)
{
    return 0;
}

/* The far heap: the console's, its total kept (int 21h's largest block
 * says what DOS would have left). */
void *hle_fmalloc(size_t n)
{
    uint32_t *p = malloc(n + 16);

    if (!p)
        return 0;
    p[0] = n;
    g_dwRvConventional += (n + 15) / 16 * 16 + 16;
    return (uint8_t *)p + 16;
}

void hle_ffree(void *q)
{
    uint32_t *p;

    if (!q)
        return;
    p = (uint32_t *)((uint8_t *)q - 16);
    g_dwRvConventional -= (p[0] + 15) / 16 * 16 + 16;
    free(p);
}

void RvInitializeDos(void)
{
    uint8_t *mcb;

    g_apRvVector[8] = RvBiosTimer;
    g_apRvVector[9] = RvBiosKeyboard;
    RvWrite16(hle_mk_fp(RV_LIST_SEGMENT, RV_LIST_OFFSET - 2), RV_MCB_SEGMENT);
    mcb = hle_mk_fp(RV_MCB_SEGMENT, 0);
    mcb[0] = 'Z';
    RvWrite16(mcb + 1, 0);
    RvWrite16(mcb + 3, RV_DOS_FREE_KB * 64);
}
