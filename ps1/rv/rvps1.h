/* RetroVega on the PlayStation: what the port's units for it offer each
 * other. The game is a DOS program (games/retrovega); hle.c answers what
 * it asks of DOS, the BIOS and the PC's ports, as host/hle.c there does
 * for its native build. */
#ifndef PS1_RVPS1_H
#define PS1_RVPS1_H

#include <stdint.h>

#define RV_SCREEN_WIDTH 640
#define RV_SCREEN_HEIGHT 400

/* platform.c: scan lines since the start, 15,734 a second. */
unsigned int RvScanLines(void);
#define RV_LINES_A_SECOND 15734U
/* The memory left for the game's big blocks (DOS's extended memory),
 * taken once. */
void *RvTakeArena(unsigned int *bytes);

/* arena.c: the game's extended memory, pages of it on the disc. */
#define RV_ARENA_BYTES 0x800000U
unsigned int RvArenaInitialize(void);
void RvArenaWrite(unsigned int offset, const unsigned char *bytes,
                  unsigned int length);
void RvArenaRead(unsigned int offset, unsigned char *bytes,
                 unsigned int length);
void RvArenaMove(unsigned int to, unsigned int from, unsigned int length);
unsigned char *RvArenaBytes(unsigned int offset, unsigned int length);
void RvArenaDiscard(unsigned int offset);
void RvArenaReport(void);
/* From now on a read that would wait for the drive jumps to JUMP (a
 * jmp_buf) instead, and its pages are brought in while the game runs
 * on; 0 for reads that wait. Returns what it was. */
void *RvArenaSoft(void *jump);
/* Pages read ahead as the drive brings them, without waiting. */
void RvArenaIdle(void);
void RvArenaBack(unsigned int offset, unsigned int length,
                 unsigned int source, int whole);
unsigned int RvArenaBackBytes(unsigned int offset, unsigned int length,
                              unsigned int source);

/* sound.c: the keys gathered, to the sound chip; MUSICQUIET when the
 * music's interrupt is not in the middle of running. */
void RvSoundBlank(int musicQuiet);
void RvSoundReport(void);
/* fast.c: the game's own work, the console's way. */
void RvFastImage(unsigned asset, int x, int y, int y0, int y1);
/* ... columns X0 to X1 of it only. */
void RvFastImagePart(unsigned asset, int x0, int x1, int y0, int y1);

/* songs.c: the songs, on the disc as the game would make them. */
int RvSongFileWanted(const char *name);
void RvSongsReady(void);
/* hle.c: the vertical blank's part of the PC's interrupts. */
void RvBlank(void);

/* hle.c */
void RvInitializeDos(void);
/* A key by its PC scan code (0x100 with it for a grey key), the pointer
 * and its buttons. */
void RvKey(int scan, int down);
void RvMouseAt(int x, int y);
void RvMouseState(int *x, int *y);
void RvMouseButton(int button, int down);
/* The timer's and the keyboard's interrupts that are due. */
void RvPump(void);
/* The keys waiting and the pointer are each player's own. */
void RvSwitchInput(int player);

/* video.c */
void RvInitializeVideo(void);
/* Rows of the game's screen, LENGTH bytes from byte OFFSET of it. */
void RvScreenWrite(unsigned int offset, const unsigned char *pixels,
                   unsigned int length);
void RvScreenRead(unsigned int offset, unsigned char *pixels,
                  unsigned int length);
/* One colour of the palette, 6 bits a part, as the DAC is given it. */
void RvSetColour(int index, int red, int green, int blue);
/* What has changed since the last time, shown. */
void RvPresent(void);
/* One view or two (the split screen), and the one the game's screen is. */
void RvSetViews(int count);
void RvSelectView(int view);

/* sparse.c: a flight's picture as two layers, only what changes of
 * each sent. Video memory right of the display: a view's cockpit, the
 * rows a band of the world passes through under it, the colour tables. */
#define RV_SPARSE_X 640
#define RV_SPARSE_TOP 40
#define RV_SPARSE_CLUT_Y 509
#define RV_SPARSE_BAND_ROWS 100
int RvSparseOn(void);
int RvSparseSide(void);
void RvSparseDots(const short *dots, int count);
void RvSparseCockpitHide(void);
void RvSparseCockpitShow(void);
void RvSparseCockpitNew(void);
void RvSparseOverlay(int on);
void RvSparseOverlayRect(int which, int x, int top, int width, int rows,
                         int first, const unsigned char *band,
                         int screenTop, int screenRows);
void RvSparse(int on, unsigned char *band);
void RvSparseViews(void);
void RvSparseDirty(int first, int end);
void RvSparseWide(int first, int end);
void RvSparseBegin(void);
int RvSparseCockpitRows(int *first, int *end, int most);
int RvSparseCockpitPending(void);
void RvSparseCockpitBand(int first, int end, unsigned char *band);
void RvSparseCockpitRect(int slot, int x, int top, int width, int rows,
                         int first, const unsigned char *band);
void RvSparseStars(const short *stars, int count, unsigned char dim,
                   unsigned char bright);
/* The game has drawn in columns FROM to TO of a row, of rows. */
void RvSparseTouch(int row, int from, int to);
void RvSparseTouchRows(int first, int end, int from, int to);
void RvSparseClearTouched(int first, int end, unsigned char *band);
void RvSparseWorldBegin(const short *extents, int top, int rows);
void RvSparseWorldBand(int first, int end, unsigned char *band);
void RvSparseWorldEnd(void);

/* stars.c: the game's rv_stars_place by the geometry unit. */
int RvStarsFast(unsigned int seed, const long *basis, int cx, int cy,
                int rows, short *out, int most);

/* pad.c: the controllers into keys and the pointer. */
void RvInitializePads(void);
void RvReadPads(void);
/* The player the game's keys, pointer and screen are from now on: their
 * controller, their keys held, their view. */
void RvSelectPlayer(int player);

/* split.c, interpose.c */
int RvSplitActive(void);
int RvSplitSecondPass(void);
void RvSplitThought(int slot);
/* Whether the flight's frame just made had a picture. */
int RvFramePictured(void);

void RvArenaStick(unsigned int offset, unsigned int length);
void RvArenaFlight(int on);
int RvArenaFlightOn(void);
void RvArenaFillLater(unsigned int offset, unsigned int length,
                      unsigned int source);
void RvStepBegin(void);
void RvMusicPoll(void);

/* A test build's laps round the flight's frame: the time since the last
 * lap goes to PART (the second player's turn: to PART + 16). */
#ifdef PS1_BOT
void RvLap(int part);
#else
#define RvLap(part) ((void)0)
#endif

#endif /* PS1_RVPS1_H */
