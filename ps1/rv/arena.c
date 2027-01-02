/* RetroVega's extended memory on a console with 2 MB. The game takes all
 * the XMS there is (tens of megabytes on a PC), loads its art into it and
 * reaches it only through the driver's move, which is ours (hle.c). So
 * the arena here is bigger than the console's memory: it is kept in pages
 * of a disc sector's size, and a page whose bytes came straight from a
 * file is known by where on the disc they are. Such a page costs memory
 * only while it is in use: when room is short the one least lately used
 * is dropped, and read from the disc again if it is wanted. Pages the
 * game made itself stay in memory, and those are what must fit.
 *
 * Where a page's bytes came from is seen at the move: the game reads a
 * file a buffer at a time and moves the buffer into its block, and the
 * files' reads say what they read and where to (files.c). */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ps1/ps1.h"
#include "ps1/rv/rvps1.h"

#define RV_PAGE 2048U
#define RV_PAGES (RV_ARENA_BYTES / RV_PAGE)
#define RV_NO_FRAME 0xffffU

enum {
    RV_PAGE_EMPTY,  /* never written: zeroes */
    RV_PAGE_DISC,   /* its first `filled` bytes are the disc's at `source` */
    RV_PAGE_OWN     /* the game's own bytes: in memory for good */
};

typedef struct RvPage {
    uint32_t source;    /* the disc's byte the page's first is */
    uint16_t frame;
    uint16_t filled;
    uint8_t state;
    uint8_t used;       /* since the hand last passed */
    uint8_t whole;      /* not 0: read with the pages of the same number
                         * beside it (a song's) */
    uint8_t fills;      /* parts of it still to come from the disc
                         * (RvArenaFillLater) */
} RvPage;

static RvPage g_astRvPages[RV_PAGES];
static int RvArenaRelease(void);
static unsigned int g_nRvHeld;
#ifdef PS1_BOT
/* (tests: which of the game's blocks the drawing went without, in a
 * flight: the reads put off, by the page they were for) */
unsigned short g_awRvMissAt[RV_PAGES];
#endif
static uint8_t *g_pbRvFrames;
static unsigned int g_nRvFrames;
static uint16_t g_awRvFramePage[1024];
static unsigned int g_nRvFreeFrames;
static unsigned int g_nRvHand;
static unsigned int g_nRvOwnPages;
static unsigned int g_nRvFaults;
static uint32_t g_adwRvSectors[2 * RV_PAGE / 4];

/* The last reads from the disc: where their bytes are in memory. */
#define RV_READS 4
static struct {
    const uint8_t *buffer;
    uint32_t size;
    uint32_t source;
} g_astRvReads[RV_READS];
static unsigned int g_nRvRead;

int Ps1ReadDiscSectors(int lba, int count, void *destination);
int Ps1DiscSectorsReady(int lba, int count);
void Ps1DiscSeek(int lba);
int Ps1DiscTail(void);
int Ps1TakeDiscSectors(int lba, int count, void *destination);

/* A picture that does not wait. While the game draws a flight's frame a
 * read of a page that is on the disc and not in memory would stop the
 * game for the tenth of a second the drive takes, or two; a ship's view
 * as it turns, an explosion's first frame. Where the port has said how
 * to go on without (RvArenaSoft: a jump out of the drawing call, which
 * then draws what it has, interpose.c), such a read is not made: the
 * page is noted as wanted, and comes in while the game runs on
 * (RvArenaIdle). A read is whole or not at all. */
#define RV_WANTS 40
static jmp_buf *g_pRvMiss;
static uint16_t g_awRvWant[RV_WANTS];
static unsigned int g_nRvWants;
unsigned int g_nRvSoftMisses;

void *RvArenaSoft(void *jump)
{
    void *before = g_pRvMiss;

    g_pRvMiss = jump;
    return before;
}

static void RvWant(unsigned int index)
{
    unsigned int at;

    for (at = 0; at < g_nRvWants; at++)
        if (g_awRvWant[at] == index)
            return;
    if (g_nRvWants < RV_WANTS)
        g_awRvWant[g_nRvWants++] = (uint16_t)index;
}
extern void (*g_pfnPs1ReadNote)(unsigned int address, const void *buffer,
                                int size);

static void RvNoteRead(unsigned int address, const void *buffer, int size)
{
    g_astRvReads[g_nRvRead].buffer = buffer;
    g_astRvReads[g_nRvRead].size = (uint32_t)size;
    g_astRvReads[g_nRvRead].source = address;
    g_nRvRead = (g_nRvRead + 1) % RV_READS;
}

static void RvReleaseFrame(RvPage *page);

/* Whether a read of PAGE would wait for the drive. */
static int RvFillsReady(unsigned int index);

static int RvWouldWait(const RvPage *page)
{
    if (page->fills != 0)
        return !RvFillsReady((unsigned int)(page - g_astRvPages));
    return page->state == RV_PAGE_DISC && page->frame == RV_NO_FRAME &&
        !Ps1DiscSectorsReady((int)(page->source / RV_PAGE),
                             page->source % RV_PAGE != 0 ? 2 : 1);
}

/* The pages of LENGTH bytes from OFFSET, before a read of them that may
 * not wait: those it would wait for are wanted, and the drawing call
 * left. */
static void RvSoftCheck(unsigned int offset, unsigned int length)
{
    unsigned int index, missed = 0;

    missed = 0;
    if (g_pRvMiss == 0 || length == 0)
        return;
    for (index = offset / RV_PAGE; index <= (offset + length - 1) / RV_PAGE;
         index++)
        if (RvWouldWait(&g_astRvPages[index])) {
            RvWant(index);
            missed = 1;
        }
    if (missed) {
        g_nRvSoftMisses++;
        longjmp(*g_pRvMiss, 1);
    }
}

/* The same for bytes that are not whole pages, a file's being put in a
 * block in order: as many of the first LENGTH as can be the disc's
 * without being read, which is all of them unless a page has other
 * bytes too. */
unsigned int RvArenaBackBytes(unsigned int offset, unsigned int length,
                              unsigned int source)
{
    unsigned int done = 0;

    if (offset > RV_ARENA_BYTES || length > RV_ARENA_BYTES - offset)
        Ps1Fatal("A move past the game's memory.");
    while (done < length) {
        RvPage *page = &g_astRvPages[(offset + done) / RV_PAGE];
        unsigned int at = (offset + done) % RV_PAGE;
        unsigned int count = RV_PAGE - at;

        if (count > length - done)
            count = length - done;
        if (page->state == RV_PAGE_EMPTY && at == 0) {
            page->state = RV_PAGE_DISC;
            page->source = source + done;
            page->filled = 0;
        } else if (!(page->state == RV_PAGE_DISC && at <= page->filled &&
                     page->source + at == source + done))
            break;
        /* What is in memory of it is short of these bytes: it is read
         * again when it is wanted. */
        RvReleaseFrame(page);
        if (at + count > page->filled)
            page->filled = (uint16_t)(at + count);
        done += count;
    }
    return done;
}

/* LENGTH bytes of the arena from OFFSET (whole pages' worth, a block's)
 * are the disc's from byte SOURCE, though nothing has been read: they
 * are read when they are wanted. */
void RvArenaBack(unsigned int offset, unsigned int length,
                 unsigned int source, int whole)
{
    unsigned int index = offset / RV_PAGE;

    if (offset % RV_PAGE != 0 || offset > RV_ARENA_BYTES ||
        length > RV_ARENA_BYTES - offset)
        Ps1Fatal("A block that is not whole pages.");
    for (; length != 0; index++, source += RV_PAGE) {
        RvPage *page = &g_astRvPages[index];
        unsigned int count = length < RV_PAGE ? length : RV_PAGE;

        if (page->state == RV_PAGE_OWN)
            g_nRvOwnPages--;
        RvReleaseFrame(page);
        page->state = RV_PAGE_DISC;
        page->source = source;
        page->filled = (uint16_t)count;
        page->used = 0;
        page->whole = (uint8_t)whole;
        length -= count;
    }
}

/* The disc's byte that the byte at MEMORY was read from, 0 when LENGTH
 * bytes there are not of one of the last reads. */
static uint32_t RvSourceOf(const uint8_t *memory, uint32_t length)
{
    unsigned int index;

    /* The newest first: the game reads into one buffer over and over. */
    for (index = 1; index <= RV_READS; index++) {
        unsigned int read = (g_nRvRead + RV_READS - index) % RV_READS;
        const uint8_t *buffer = g_astRvReads[read].buffer;

        /* A move may round an odd length up by a byte. */
        if (buffer != 0 && memory >= buffer &&
            memory + length <= buffer + g_astRvReads[read].size + 1)
            return g_astRvReads[read].source + (uint32_t)(memory - buffer);
    }
    return 0;
}

unsigned int RvArenaInitialize(void)
{
    unsigned int bytes;
    unsigned int index;

    g_pbRvFrames = RvTakeArena(&bytes);
    g_nRvFrames = bytes / RV_PAGE;
    if (g_nRvFrames > 1024)
        g_nRvFrames = 1024;
    g_nRvFreeFrames = g_nRvFrames;
    for (index = 0; index < g_nRvFrames; index++)
        g_awRvFramePage[index] = RV_NO_FRAME;
    for (index = 0; index < RV_PAGES; index++)
        g_astRvPages[index].frame = RV_NO_FRAME;
    g_pfnPs1ReadNote = RvNoteRead;
    return RV_ARENA_BYTES;
}

static void RvReleaseFrame(RvPage *page)
{
    if (page->frame != RV_NO_FRAME) {
        g_awRvFramePage[page->frame] = RV_NO_FRAME;
        g_nRvFreeFrames++;
        page->frame = RV_NO_FRAME;
    }
}

/* A frame for a page: a free one, else that of a page of the disc's not
 * used since the hand last came by. */
static unsigned int RvTakeFrame(void)
{
    unsigned int passes;

    if (g_nRvFreeFrames != 0) {
        unsigned int index;

        for (index = 0; index < g_nRvFrames; index++) {
            unsigned int frame = (g_nRvHand + index) % g_nRvFrames;

            if (g_awRvFramePage[frame] == RV_NO_FRAME) {
                g_nRvFreeFrames--;
                return frame;
            }
        }
    }
    for (passes = 0; passes < 2 * g_nRvFrames + 1; passes++) {
        unsigned int frame = g_nRvHand;
        RvPage *page = &g_astRvPages[g_awRvFramePage[frame]];

        g_nRvHand = (g_nRvHand + 1) % g_nRvFrames;
        if (page->state != RV_PAGE_DISC)
            continue;
        if (page->used) {
            /* (2: kept for good, RvArenaStick) */
            if (page->used == 1)
                page->used = 0;
            continue;
        }
        page->frame = RV_NO_FRAME;
        return frame;
    }
    /* (nothing to give up but what is held for the flight: the hold
     * is for speed, and is let go when the memory is wanted. The game's
     * own blocks grow in a flight, which the hold cannot know.) */
    if (RvArenaRelease())
        return RvTakeFrame();
    {
        char text[80];

        sprintf(text, "Out of memory: %u KB of the game's own blocks.",
                g_nRvOwnPages * RV_PAGE / 1024);
        Ps1Fatal(text);
    }
    return 0;
}

/* Reading ahead. A page read from the disc is the first of a ship's
 * view or a song's bars, and the pages after it are wanted in a moment:
 * each would stop the game for the tenth of a second the drive takes to
 * start. The drive reads on by itself after a read (files.c), so while
 * the game runs the pages that follow are taken as their sectors come,
 * without waiting for any (RvArenaIdle, from the port's pump). */
#define RV_AHEAD_PAGES 24
#define RV_AHEAD_SPARE 48   /* frames left free for the game's own */
static int g_bRvWhole;
static int g_bRvNoWait;   /* a flight is on: no song read whole at once */
static unsigned int g_nRvAheadPage;
static unsigned int g_nRvAheadCount;
static int g_bRvNoAhead;
static int g_bRvAhead;

/* Parts of pages that come from the disc later. An asset the game
 * brings into its memory in a flight begins and ends inside pages that
 * hold other assets' bytes too: those parts cannot be the disc's as
 * whole pages are, and reading them at once stops the flight for the
 * drive. So the page is given its memory and the part is noted here:
 * it is read when the page is next used (waiting, where the game must
 * have it; or not at all yet, where the port has said how to go on
 * without, as for a page of the disc's), or as the drive brings it. */
#define RV_FILLS 64
static struct {
    uint16_t page, at, length;
    uint32_t source;
} g_astRvFill[RV_FILLS];
static unsigned int g_nRvFills;
static uint8_t *RvPageIn(unsigned int index, int fresh);

static int RvFillDo(unsigned int which, int wait)
{
    unsigned int index = g_astRvFill[which].page;
    RvPage *page = &g_astRvPages[index];
    unsigned int offset = g_astRvFill[which].source % RV_PAGE;
    int sector = (int)(g_astRvFill[which].source / RV_PAGE);
    int count = offset + g_astRvFill[which].length > RV_PAGE ? 2 : 1;

    if (!wait && !Ps1DiscSectorsReady(sector, count))
        return 0;
    {
#ifdef PS1_BOT
        unsigned int RvScanLines(void);
        void RvDiscTook(unsigned int lines);
        unsigned int before = RvScanLines();
#endif
        /* (what has come, taken without waiting, is not a read of the
         * program's own: files.c) */
        if (!(wait && g_pRvMiss == 0
              ? Ps1ReadDiscSectors(sector, count, g_adwRvSectors)
              : Ps1TakeDiscSectors(sector, count, g_adwRvSectors)))
            Ps1Fatal("The disc could not be read.");
#ifdef PS1_BOT
        if (wait)
            RvDiscTook(RvScanLines() - before);
#endif
    }
    memcpy(g_pbRvFrames + page->frame * RV_PAGE + g_astRvFill[which].at,
           (const uint8_t *)g_adwRvSectors + offset,
           g_astRvFill[which].length);
    g_astRvFill[which] = g_astRvFill[--g_nRvFills];
    page->fills--;
    return 1;
}

/* All of PAGE's parts in, waiting for the drive if WAIT; else those
 * whose sectors have come. Whether none is left. */
static int RvPageFills(unsigned int index, int wait)
{
    /* (the first on the disc first: the drive's sectors behind the one
     * read last are soon gone) */
    for (;;) {
        unsigned int which, first = RV_FILLS;

        for (which = 0; which < g_nRvFills; which++) {
            unsigned int offset = g_astRvFill[which].source % RV_PAGE;

            /* (without waiting: any whose sectors have come, not only
             * the first. Held up behind the first, a part whose sectors
             * the drive had stopped on was never read, and the page and
             * all the pictures after it never came.) */
            if (g_astRvFill[which].page == index &&
                (wait || Ps1DiscSectorsReady(
                     (int)(g_astRvFill[which].source / RV_PAGE),
                     offset + g_astRvFill[which].length > RV_PAGE ? 2 : 1)) &&
                (first == RV_FILLS ||
                 g_astRvFill[which].source < g_astRvFill[first].source))
                first = which;
        }
        if (first == RV_FILLS || !RvFillDo(first, wait))
            break;
    }
    return g_astRvPages[index].fills == 0;
}

static int RvFillsReady(unsigned int index)
{
    unsigned int which;

    for (which = 0; which < g_nRvFills; which++)
        if (g_astRvFill[which].page == index) {
            unsigned int offset = g_astRvFill[which].source % RV_PAGE;

            if (!Ps1DiscSectorsReady(
                    (int)(g_astRvFill[which].source / RV_PAGE),
                    offset + g_astRvFill[which].length > RV_PAGE ? 2 : 1))
                return 0;
        }
    return 1;
}

static int RvFillSector(unsigned int index)
{
    unsigned int which, first = RV_FILLS;

    /* (the first on the disc of those still to come) */
    for (which = 0; which < g_nRvFills; which++)
        if (g_astRvFill[which].page == index &&
            (first == RV_FILLS ||
             g_astRvFill[which].source < g_astRvFill[first].source))
            first = which;
    return first == RV_FILLS ? 0
        : (int)(g_astRvFill[first].source / RV_PAGE);
}

static void RvDropFills(unsigned int index)
{
    unsigned int which = 0;

    while (which < g_nRvFills) {
        if (g_astRvFill[which].page == index)
            g_astRvFill[which] = g_astRvFill[--g_nRvFills];
        else
            which++;
    }
    g_astRvPages[index].fills = 0;
}

static void RvMakeOwn(RvPage *page);

static void RvFillAdd(unsigned int index, unsigned int at,
                      unsigned int length, uint32_t source)
{
    if (g_nRvFills == RV_FILLS)
        (void)RvFillDo(0, 1);       /* (no room to note it: one read now) */
    g_astRvFill[g_nRvFills].page = (uint16_t)index;
    g_astRvFill[g_nRvFills].at = (uint16_t)at;
    g_astRvFill[g_nRvFills].length = (uint16_t)length;
    g_astRvFill[g_nRvFills].source = source;
    g_nRvFills++;
    g_astRvPages[index].fills++;
}

/* LENGTH bytes of the arena from OFFSET are the disc's from byte SOURCE,
 * to be read later: for the parts of pages RvArenaBackBytes could not
 * take. */
void RvArenaFillLater(unsigned int offset, unsigned int length,
                      unsigned int source)
{
    if (offset > RV_ARENA_BYTES || length > RV_ARENA_BYTES - offset)
        Ps1Fatal("A move past the game's memory.");
    while (length != 0) {
        unsigned int index = offset / RV_PAGE;
        unsigned int at = offset % RV_PAGE;
        unsigned int count = RV_PAGE - at;
        RvPage *page = &g_astRvPages[index];

        if (count > length)
            count = length;
        if (page->state == RV_PAGE_DISC && page->frame == RV_NO_FRAME) {
            /* (the disc's from elsewhere so far: that too is a part to
             * come) */
            uint32_t had = page->source;
            unsigned int filled = page->filled;

            (void)RvPageIn(index, 1);
            RvMakeOwn(page);
            if (filled != 0)
                RvFillAdd(index, 0, filled, had);
        } else if (page->state != RV_PAGE_OWN) {
            int empty = page->state == RV_PAGE_EMPTY &&
                page->frame == RV_NO_FRAME;
            uint8_t *bytes = RvPageIn(index, 1);

            if (empty)
                memset(bytes, 0, RV_PAGE);
            RvMakeOwn(page);
        }
        RvFillAdd(index, at, count, source);
        offset += count;
        source += count;
        length -= count;
    }
}

/* PAGE's bytes in memory, read from the disc when they are not; FRESH
 * when all of them are about to be written. */
static uint8_t *RvPageIn(unsigned int index, int fresh)
{
    RvPage *page = &g_astRvPages[index];
    uint8_t *bytes;

    if (page->fills != 0)
        (void)RvPageFills(index, 1);
    if (page->used == 0)
        page->used = 1;
    if (page->frame != RV_NO_FRAME)
        return g_pbRvFrames + page->frame * RV_PAGE;
    page->frame = (uint16_t)RvTakeFrame();
    g_awRvFramePage[page->frame] = (uint16_t)index;
    bytes = g_pbRvFrames + page->frame * RV_PAGE;
    if (fresh)
        return bytes;
    if (page->state == RV_PAGE_DISC) {
        unsigned int offset = page->source % RV_PAGE;

#ifdef PS1_BOT
        if (g_bRvNoWait && g_awRvMissAt[index] != 0xffff)
            g_awRvMissAt[index]++;
#endif
        g_nRvFaults++;
        /* What follows it on the disc is likely wanted next. (Not
         * aboard ship, where a room's art is as much as the memory
         * holds: every two dozen pages brought ahead of a glyph or a
         * palette put out two dozen of the backdrop's, and the rows
         * under a pilot who turned his head went back to the small
         * copy.) */
        if (!g_bRvAhead && !g_bRvNoAhead) {
            g_nRvAheadPage = index + 1;
            g_nRvAheadCount = RV_AHEAD_PAGES;
        }
        {
#ifdef PS1_BOT
            unsigned int RvScanLines(void);
            void RvDiscTook(unsigned int lines);
            unsigned int before = RvScanLines();
#endif
            /* (a page brought for later, or taken by a drawing that
             * does not wait, which reads only what has come: neither is
             * a read the program waits on, files.c) */
            if (!(g_bRvAhead || g_pRvMiss != 0
                  ? Ps1TakeDiscSectors((int)(page->source / RV_PAGE),
                                       offset != 0 ? 2 : 1, g_adwRvSectors)
                  : Ps1ReadDiscSectors((int)(page->source / RV_PAGE),
                                       offset != 0 ? 2 : 1, g_adwRvSectors)))
                Ps1Fatal("The disc could not be read.");
#ifdef PS1_BOT
            RvDiscTook(RvScanLines() - before);
#endif
        }
        memcpy(bytes, (const uint8_t *)g_adwRvSectors + offset, RV_PAGE);
        /* A song: all of it now, while the drive is there. Its bars are
         * wanted a few at a time for minutes, and each time the drive
         * would leave the pictures it was reading and come back. */
        if (page->whole && !g_bRvWhole && (g_bRvAhead || g_bRvNoWait)) {
            /* (in a flight: the rest as it comes, RvArenaIdle) */
            unsigned int other;

            for (other = index + 1; other < RV_PAGES &&
                 g_astRvPages[other].whole == page->whole; other++)
                if (g_astRvPages[other].state == RV_PAGE_DISC &&
                    g_astRvPages[other].frame == RV_NO_FRAME)
                    RvWant(other);
        } else if (page->whole && !g_bRvWhole) {
            unsigned int first = index;
            unsigned int other;

            g_bRvWhole = 1;
            while (first > 0 && g_astRvPages[first - 1].whole == page->whole &&
                   g_astRvPages[first - 1].state == RV_PAGE_DISC &&
                   g_astRvPages[first - 1].source + RV_PAGE ==
                       g_astRvPages[first].source)
                first--;
            for (other = first; other < RV_PAGES; other++) {
                RvPage *next = &g_astRvPages[other];

                if (next->whole != page->whole ||
                    next->state != RV_PAGE_DISC ||
                    (other != first &&
                     next->source != next[-1].source + RV_PAGE))
                    break;
                if (other != index)
                    (void)RvPageIn(other, 0);
            }
            /* (Should this page's frame have gone to one of them.) */
            if (page->frame == RV_NO_FRAME)
                bytes = RvPageIn(index, 0);
            g_bRvWhole = 0;
        }
    } else
        memset(bytes, 0, RV_PAGE);
    return bytes;
}

unsigned int Ps1Fields(void);

void RvArenaIdle(void)
{
    /* (the drive brings a sector in a 150th of a second: once a field
     * is as often as anything can have changed) */
    static unsigned int field = 0xffffffffu;

    if (Ps1Fields() == field)
        return;
    field = Ps1Fields();
#ifdef PS1_BOT
    {
        static unsigned int calls;
        void Ps1PrintOddAccesses(void);

        if (++calls % 256 == 0)

            Ps1PrintOddAccesses();
    }
#endif
    /* The pages a picture went without: each as its sectors come, and
     * the drive sent for the first that nothing is bringing. */
    if (g_nRvWants != 0) {
        jmp_buf *soft = g_pRvMiss;
        unsigned int at, kept = 0;
        /* (of those nothing is bringing, the drive is sent for the
         * nearest on from where it reads, or failing one the first on
         * the disc: taken as they were asked for, pictures from two
         * places on the disc had the drive go to and fro between them) */
        int tail = Ps1DiscTail();
        int next = -1, lowest = -1;
        /* (and before any picture's, a song's: the music first. A
         * room's pictures are a second or two of the drive's reading,
         * and the room's music waited its turn behind them. Aboard
         * ship only: in a flight a song comes a page at a time, and
         * the drive went to and fro between it and the ships' views.) */
        int song = -1;

        g_pRvMiss = 0;
        for (at = 0; at < g_nRvWants; at++) {
            unsigned int index = g_awRvWant[at];
            RvPage *page = &g_astRvPages[index];

            if (page->fills != 0) {
                if (RvPageFills(index, 0))
                    continue;
                {
                    int sector = RvFillSector(index);

                    if (sector >= tail && (next < 0 || sector < next))
                        next = sector;
                    if (lowest < 0 || sector < lowest)
                        lowest = sector;
                }
                g_awRvWant[kept++] = (uint16_t)index;
                continue;
            }
            if (page->state != RV_PAGE_DISC || page->frame != RV_NO_FRAME)
                continue;
            if (!RvWouldWait(page)) {
                g_bRvAhead = 1;
                (void)RvPageIn(index, 0);
                g_bRvAhead = 0;
                continue;
            }
            {
                int sector = (int)(page->source / RV_PAGE);

                if (sector >= tail && (next < 0 || sector < next))
                    next = sector;
                if (lowest < 0 || sector < lowest)
                    lowest = sector;
                if (page->whole && !g_bRvNoWait &&
                    (song < 0 || sector < song))
                    song = sector;
            }
            g_awRvWant[kept++] = (uint16_t)index;
        }
        if (song >= 0)
            Ps1DiscSeek(song);
        else if (next >= 0)
            Ps1DiscSeek(next);
        else if (lowest >= 0)
            Ps1DiscSeek(lowest);
        g_nRvWants = kept;
        g_pRvMiss = soft;
    }
    while (g_nRvAheadCount != 0) {
        RvPage *page;
        RvPage *before;

        /* (while frames are still free the last of them are the game's
         * own blocks'; once none is, a page ahead takes the place of
         * one not used for longest, as any read does) */
        if (g_nRvAheadPage >= RV_PAGES ||
            (g_nRvFreeFrames != 0 && g_nRvFreeFrames <= RV_AHEAD_SPARE)) {
            g_nRvAheadCount = 0;
            break;
        }
        page = &g_astRvPages[g_nRvAheadPage];
        before = page - 1;
        /* Only on along the disc, in the same block's run. */
        if (page->state != RV_PAGE_DISC || before->state != RV_PAGE_DISC ||
            page->source != before->source + RV_PAGE) {
            g_nRvAheadCount = 0;
            break;
        }
        if (page->frame == RV_NO_FRAME) {
            if (!Ps1DiscSectorsReady((int)(page->source / RV_PAGE),
                                     page->source % RV_PAGE != 0 ? 2 : 1))
                break;
            g_bRvAhead = 1;
            (void)RvPageIn(g_nRvAheadPage, 0);
            g_bRvAhead = 0;
            /* Not used yet: the first to go if room is short. */
            if (page->used == 1)
                page->used = 0;
        }
        g_nRvAheadPage++;
        g_nRvAheadCount--;
    }
}

static void RvMakeOwn(RvPage *page)
{
    if (page->state != RV_PAGE_OWN) {
        page->state = RV_PAGE_OWN;
        g_nRvOwnPages++;
    }
}

void RvArenaWrite(unsigned int offset, const unsigned char *bytes,
                  unsigned int length)
{
    if (offset > RV_ARENA_BYTES || length > RV_ARENA_BYTES - offset)
        Ps1Fatal("A move past the game's memory.");
    while (length != 0) {
        unsigned int index = offset / RV_PAGE;
        unsigned int at = offset % RV_PAGE;
        unsigned int count = RV_PAGE - at;
        RvPage *page = &g_astRvPages[index];
        uint32_t source;

        if (count > length)
            count = length;
        source = RvSourceOf(bytes, count);
#ifdef RV_ARENA_TRACE
        {
            static int lines;

            if (lines < 60) {
                lines++;
                printf("RV: write %x+%u from %x: disc %x, page state %d "
                       "filled %u source %x; last read %x+%u\n", offset,
                       count, (unsigned int)bytes, source, page->state,
                       page->filled, page->source,
                       (unsigned int)g_astRvReads[(g_nRvRead + RV_READS - 1) %
                                                  RV_READS].buffer,
                       g_astRvReads[(g_nRvRead + RV_READS - 1) %
                                    RV_READS].size);
            }
        }
#endif
        if (source != 0 && page->state != RV_PAGE_OWN &&
            ((page->state == RV_PAGE_EMPTY && at == 0) ||
             (page->state == RV_PAGE_DISC && at <= page->filled &&
              page->source + at == source))) {
            /* More of the same file, in step. */
            if (page->state == RV_PAGE_EMPTY) {
                page->state = RV_PAGE_DISC;
                page->source = source;
                page->filled = 0;
            }
            memcpy(RvPageIn(index, page->filled == 0) + at, bytes, count);
            if (at + count > page->filled)
                page->filled = (uint16_t)(at + count);
        } else {
            memcpy(RvPageIn(index, count == RV_PAGE) + at, bytes, count);
            RvMakeOwn(page);
        }
        offset += count;
        bytes += count;
        length -= count;
    }
}

void RvArenaRead(unsigned int offset, unsigned char *bytes,
                 unsigned int length)
{
    if (offset > RV_ARENA_BYTES || length > RV_ARENA_BYTES - offset)
        Ps1Fatal("A move past the game's memory.");
    RvSoftCheck(offset, length);
    while (length != 0) {
        unsigned int index = offset / RV_PAGE;
        unsigned int at = offset % RV_PAGE;
        unsigned int count = RV_PAGE - at;
        RvPage *page = &g_astRvPages[index];

        if (count > length)
            count = length;
        if (page->state == RV_PAGE_EMPTY && page->frame == RV_NO_FRAME)
            memset(bytes, 0, count);
        else
            memcpy(bytes, RvPageIn(index, 0) + at, count);
        offset += count;
        bytes += count;
        length -= count;
    }
}

void RvArenaMove(unsigned int to, unsigned int from, unsigned int length)
{
    static unsigned char piece[256];

    while (length != 0) {
        unsigned int count = length < sizeof piece ? length : sizeof piece;

        RvArenaRead(from, piece, count);
        RvArenaWrite(to, piece, count);
        from += count;
        to += count;
        length -= count;
    }
}

/* LENGTH bytes at OFFSET where they lie, for the game's moves of its own:
 * within a page they are the page's; else a copy, to read. */
unsigned char *RvArenaBytes(unsigned int offset, unsigned int length)
{
    static unsigned char copy[2 * RV_PAGE];

    RvSoftCheck(offset, length);
    if (offset % RV_PAGE + length <= RV_PAGE)
        return RvPageIn(offset / RV_PAGE, 0) + offset % RV_PAGE;
    if (length > sizeof copy)
        Ps1Fatal("A long reach into the game's memory.");
    RvArenaRead(offset, copy, length);
    return copy;
}

/* The arena from OFFSET up is free again: its blocks are handed out in
 * order, so a new one's place is where the free part starts. */
void RvArenaDiscard(unsigned int offset)
{
    unsigned int index;

    for (index = (offset + RV_PAGE - 1) / RV_PAGE; index < RV_PAGES;
         index++) {
        RvPage *page = &g_astRvPages[index];

        if (page->state == RV_PAGE_EMPTY && page->frame == RV_NO_FRAME)
            continue;
        if (page->state == RV_PAGE_OWN)
            g_nRvOwnPages--;
        if (page->fills != 0)
            RvDropFills(index);
        RvReleaseFrame(page);
        page->state = RV_PAGE_EMPTY;
        page->filled = 0;
    }
}

#ifdef PS1_BOT

void RvArenaMisses(void)
{
    unsigned int round;

    for (round = 0; round < 10; round++) {
        unsigned int index, best = 0, most = 0, total = 0, run;

        /* (runs of pages with misses: a block's, as a rule) */
        for (index = 0; index < RV_PAGES; index++) {
            if (g_awRvMissAt[index] == 0)
                continue;
            total = 0;
            for (run = index; run < RV_PAGES && g_awRvMissAt[run] != 0; run++)
                total += g_awRvMissAt[run];
            if (total > most) {
                most = total;
                best = index;
            }
            index = run;
        }
        if (most == 0)
            break;
        for (run = best; run < RV_PAGES && g_awRvMissAt[run] != 0; run++)
            g_awRvMissAt[run] = 0;
        printf("RV: read in %u times: pages %u to %u (memory %u KB to %u KB)\n",
               most, best, run - 1, best * RV_PAGE / 1024, run * RV_PAGE / 1024);
    }
}
#endif

void RvArenaReport(void)
{
    printf("RV: memory: %u KB the game's own, %u KB free of %u, "
           "%u pages read again, %u reads put off\n",
           g_nRvOwnPages * RV_PAGE / 1024,
           g_nRvFreeFrames * RV_PAGE / 1024, g_nRvFrames * RV_PAGE / 1024,
           g_nRvFaults, g_nRvSoftMisses);
}

/* The pages of LENGTH bytes at OFFSET stay in memory once they are read
 * (the art's directory: a few bytes of it are asked for at every turn,
 * anywhere in it, and each time on the disc is the drive sent across
 * it). No more than RV_STICKY pages are kept so. */
#define RV_STICKY 40
static unsigned int g_nRvSticky;

void RvArenaStick(unsigned int offset, unsigned int length)
{
    unsigned int index;

    if (length == 0)
        return;
    for (index = offset / RV_PAGE; index <= (offset + length - 1) / RV_PAGE;
         index++) {
        RvPage *page = &g_astRvPages[index];

        if (page->state == RV_PAGE_DISC && page->used < 2 &&
            g_nRvSticky < RV_STICKY) {
            page->used = 2;
            g_nRvSticky++;
        }
    }
}

/* Part of the paged memory brought in now, all of it, and kept there
 * until the flight ends: a ship's views, read before the fight so that
 * none is fetched from the disc in it (a ship that turned to a view the
 * drive had yet to bring was not drawn until it came). No more of the
 * memory than two fifths is ever held so, the rest being what everything
 * else is paged through. Returns whether all of it is held. */
int RvArenaHold(unsigned int offset, unsigned int length)
{
    unsigned int index;
    jmp_buf *soft = g_pRvMiss;
    int all = 1;

    if (length == 0)
        return 1;
    g_pRvMiss = 0;      /* (waited for) */
    for (index = offset / RV_PAGE; index <= (offset + length - 1) / RV_PAGE;
         index++) {
        RvPage *page = &g_astRvPages[index];
        unsigned char byte;

        if (page->state != RV_PAGE_DISC || page->used >= 2)
            continue;
        /* (what is left must still be enough to page everything else
         * through: the game's own blocks and the 128 KB more they grow
         * by in a flight (the cockpit's small copy, the ships' turned
         * ones), the pages kept for good and 96 KB besides) */
        if (g_nRvHeld >= g_nRvFrames * 2 / 5 ||
            g_nRvHeld + g_nRvOwnPages + RV_STICKY + 48 + 64 >= g_nRvFrames) {
            all = 0;
            break;
        }
        RvArenaRead(index * RV_PAGE, &byte, 1);
        if (page->frame == RV_NO_FRAME) {
            all = 0;
            break;
        }
        page->used = 3;
        g_nRvHeld++;
    }
    g_pRvMiss = soft;
    return all;
}

/* What has just been read is held as well, if there is room: the
 * cockpit's picture under its instruments, which is put back every
 * frame of a flight and was fetched from the disc again whenever
 * something else had needed its pages. */
void RvArenaKeep(unsigned int offset, unsigned int length)
{
    unsigned int index;

    if (length == 0 || !g_bRvNoWait)
        return;
    for (index = offset / RV_PAGE; index <= (offset + length - 1) / RV_PAGE;
         index++) {
        RvPage *page = &g_astRvPages[index];

        if (page->state != RV_PAGE_DISC || page->used >= 2 ||
            page->frame == RV_NO_FRAME || page->fills != 0)
            continue;
        if (g_nRvHeld >= g_nRvFrames * 2 / 5 ||
            g_nRvHeld + g_nRvOwnPages + RV_STICKY + 48 >= g_nRvFrames)
            return;
        page->used = 3;
        g_nRvHeld++;
    }
}

static int RvArenaRelease(void)
{
    unsigned int index;

    if (g_nRvHeld == 0)
        return 0;
    for (index = 0; index < RV_PAGES; index++)
        if (g_astRvPages[index].used == 3)
            g_astRvPages[index].used = 1;
    g_nRvHeld = 0;
#ifdef PS1_BOT
    if (g_bRvNoWait)
        printf("RV: what was held for the flight is let go: the memory is wanted\n");
#endif
    return 1;
}

/* A flight begins or ends: in one, a song's pages are not all read at
 * once when its first is. */
unsigned int g_nRvFlights;     /* how many flights have begun */

/* What was wanted is wanted no longer (another room, a face up close):
 * the drive is not sent on for the last picture's pages before this
 * one's. */
void RvArenaForgetWants(void)
{
    g_nRvWants = 0;
}

void RvArenaAhead(int on)
{
    g_bRvNoAhead = !on;
    if (!on)
        g_nRvAheadCount = 0;
}

void RvArenaFlight(int on)
{
    if (on) {
        g_nRvFlights++;
        g_bRvNoAhead = 0;
#ifdef PS1_BOT
        memset(g_awRvMissAt, 0, sizeof g_awRvMissAt);
#endif
    }
    extern int g_nPs1RingKeep;

    g_bRvNoWait = on;
    g_nPs1RingKeep = on ? 6 : 0;
    if (!on)
        (void)RvArenaRelease();
}

int RvArenaFlightOn(void)
{
    return g_bRvNoWait;
}

/* The drawing call the port has said how to go on without is left now,
 * as for a page on the disc: for work that is to be done a part a
 * frame. Nothing if no such call is being made. */
void RvArenaLeave(void)
{
    if (g_pRvMiss != 0)
        longjmp(*g_pRvMiss, 1);
}
