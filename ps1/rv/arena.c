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
} RvPage;

static RvPage g_astRvPages[RV_PAGES];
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

/* A picture that does not wait. While the game draws a flight's frame a
 * read of a page that is on the disc and not in memory would stop the
 * game for the tenth of a second the drive takes, or two; a ship's view
 * as it turns, an explosion's first frame. Where the port has said how
 * to go on without (RvArenaSoft: a jump out of the drawing call, which
 * then draws what it has, interpose.c), such a read is not made: the
 * page is noted as wanted, and comes in while the game runs on
 * (RvArenaIdle). A read is whole or not at all. */
#define RV_WANTS 12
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
static int RvWouldWait(const RvPage *page)
{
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
            page->used = 0;
            continue;
        }
        page->frame = RV_NO_FRAME;
        return frame;
    }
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
static unsigned int g_nRvAheadPage;
static unsigned int g_nRvAheadCount;
static int g_bRvAhead;

/* PAGE's bytes in memory, read from the disc when they are not; FRESH
 * when all of them are about to be written. */
static uint8_t *RvPageIn(unsigned int index, int fresh)
{
    RvPage *page = &g_astRvPages[index];
    uint8_t *bytes;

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

        g_nRvFaults++;
        /* What follows it on the disc is likely wanted next. */
        if (!g_bRvAhead) {
            g_nRvAheadPage = index + 1;
            g_nRvAheadCount = RV_AHEAD_PAGES;
        }
        if (!Ps1ReadDiscSectors((int)(page->source / RV_PAGE),
                                offset != 0 ? 2 : 1, g_adwRvSectors))
            Ps1Fatal("The disc could not be read.");
        memcpy(bytes, (const uint8_t *)g_adwRvSectors + offset, RV_PAGE);
        /* A song: all of it now, while the drive is there. Its bars are
         * wanted a few at a time for minutes, and each time the drive
         * would leave the pictures it was reading and come back. */
        if (page->whole && !g_bRvWhole) {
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

void RvArenaIdle(void)
{
    /* The pages a picture went without: each as its sectors come, and
     * the drive sent for the first that nothing is bringing. */
    if (g_nRvWants != 0) {
        jmp_buf *soft = g_pRvMiss;
        unsigned int at, kept = 0;
        int sent = 0;

        g_pRvMiss = 0;
        for (at = 0; at < g_nRvWants; at++) {
            unsigned int index = g_awRvWant[at];
            RvPage *page = &g_astRvPages[index];

            if (page->state != RV_PAGE_DISC || page->frame != RV_NO_FRAME)
                continue;
            if (!RvWouldWait(page)) {
                g_bRvAhead = 1;
                (void)RvPageIn(index, 0);
                g_bRvAhead = 0;
                continue;
            }
            if (!sent) {
                sent = 1;
                Ps1DiscSeek((int)(page->source / RV_PAGE));
            }
            g_awRvWant[kept++] = (uint16_t)index;
        }
        g_nRvWants = kept;
        g_pRvMiss = soft;
    }
    while (g_nRvAheadCount != 0) {
        RvPage *page;
        RvPage *before;

        if (g_nRvAheadPage >= RV_PAGES ||
            g_nRvFreeFrames <= RV_AHEAD_SPARE) {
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
        RvReleaseFrame(page);
        page->state = RV_PAGE_EMPTY;
        page->filled = 0;
    }
}

void RvArenaReport(void)
{
    printf("RV: memory: %u KB the game's own, %u KB free of %u, "
           "%u pages read again, %u reads put off\n",
           g_nRvOwnPages * RV_PAGE / 1024,
           g_nRvFreeFrames * RV_PAGE / 1024, g_nRvFrames * RV_PAGE / 1024,
           g_nRvFaults, g_nRvSoftMisses);
}
