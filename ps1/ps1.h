/* The PlayStation port's own interfaces: what its files offer each other. */
#ifndef PS1_PORT_H
#define PS1_PORT_H

#ifdef __cplusplus
extern "C" {
#endif

/* platform.c */
unsigned int Ps1Ticks(void);
unsigned int Ps1ScanLines(void);
void Ps1NoteFrame(void);
void Ps1Fatal(const char *text);
/* The words of the disc's ARGS.TXT after PROGRAM, as a command line of at
 * most PS1_MAXIMUM_ARGUMENTS words and a spare one; their count. */
#define PS1_MAXIMUM_ARGUMENTS 8
int Ps1ReadArguments(char **arguments, char *program);

/* except.c */
void Ps1InitializeExceptions(void);
/* In a test build: where the odd addresses were, and whether the kernel's
 * tables are whole. */
void Ps1PrintOddAccesses(void);
void Ps1CheckKernel(void);

/* boot.c, the game's own: starts the game, and returns when it ends. */
void Ps1RunGame(void);

/* files.c */
void Ps1InitializeFiles(void);
/* A whole file from the disc or the RAM files, 0 when it is missing. The
 * caller frees it. */
unsigned char *Ps1LoadFile(const char *path, int *size);
int Ps1FileSector(const char *path);
int Ps1DiscSectorsReady(int lba, int count);
void Ps1KnowFolder(const char *folder);
int Ps1DescriptorSkip(int file, int count, unsigned int *discByte);

/* card.c */
void Ps1InitializeCard(void);
unsigned char *Ps1ReadCard(int *size);
int Ps1WriteCard(const unsigned char *contents, int size);
/* sound.c: holds the driver's clock while the card is used. */
void Ps1HoldSound(int hold);

/* video.c */
#define PS1_VIEW_COUNT 2
void Ps1InitializeVideo(void);
/* The views on screen, 1 or 2, and the one the game's frames go to. */
void Ps1SetViewCount(int count);
int Ps1ViewCount(void);
void Ps1SelectView(int view);
void Ps1CycleSplitLayout(void);
void Ps1ShowText(const char *text);
void Ps1ClearScreen(void);

/* menu.c: the player's choice from LABELS, under TITLE; its index. */
int Ps1ChooseFromMenu(const char *title, const char *const *labels,
                      int entryCount);
/* Whether the disc, or what is saved, has a file at PATH. */
int Ps1DiscHas(const char *path);

/* pad.c */
void Ps1InitializePads(void);
/* The controller whose buttons the game reads, 0 or 1. */
void Ps1SelectPad(int pad);
int Ps1PadConnected(int pad);
/* Buttons that went down on PAD since this was last asked, as PAD_* bits. */
unsigned int Ps1TakePadPresses(int pad);
unsigned int Ps1PadButtons(int pad);

/* Select with L2 and R2 together cycles the split screen's layout. */
#define PS1_PAD_LAYOUT 0x10000U

/* bot.c, in a build with PS1_BOT: the buttons PLAYER's test pilot holds
 * this frame, given whether their afterburner is lit. */
unsigned int Ps1BotButtons(int player, int afterburner);
/* script.c, in a build with PS1_BOT: the first controller's buttons in
 * the rooms and menus, from SCRIPT.TXT. */
unsigned int Ps1ScriptButtons(unsigned int field, int flying, int *moved,
                              int *x, int *y);
/* platform.c: the fields the console has shown. */
unsigned int Ps1Fields(void);
void Ps1BotFlightStarted(void);
void Ps1BotFlightEnded(void);

/* sound.c */
void Ps1InitializeSound(void);
/* The driver's sixtieth of a second, in the vertical blank interrupt. */
void Ps1SoundTick(void);
/* The game's side of it, whenever the game reads its controllers. */
void Ps1ServiceSound(void);

/* split.c */
void Ps1InitializeSplit(void);
int Ps1SplitActive(void);

#ifdef __cplusplus
}
#endif

#endif /* PS1_PORT_H */
