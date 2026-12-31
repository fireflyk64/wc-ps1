/* Wing Commander II's functions that the port replaces or wraps, without
 * a change to the game's source: see ps1/interpose.c, which does the same
 * for Wing Commander. */
#include "wc1.h"
#include "ps1/fixedmath.h"
#include "ps1/memory.h"

#include <stdlib.h>
#include <string.h>

/* eventmgr.c's arithmetic, in integers. */
long MultiplyFixed(int left, int right)
{
    return Ps1MultiplyFixed(left, right);
}

long DivideFixed(int numerator, int denominator)
{
    return Ps1DivideFixed(numerator, denominator);
}

long SinFixed(short degrees)
{
    return Ps1SinFixed(degrees);
}

long CosFixed(short degrees)
{
    return Ps1CosFixed(degrees);
}

short ArcSin(int value)
{
    return (short)Ps1ArcSin(value);
}

short ArcCos(int value)
{
    return (short)Ps1ArcCos(value);
}

long Magnitude(int value)
{
    return Ps1Magnitude(value);
}

long PlanarMagnitude(int x, int y)
{
    return Ps1PlanarMagnitude(x, y);
}

long Vector_magnitude(const FixedVector *vector)
{
    return Ps1VectorMagnitude(vector->x, vector->y, vector->z);
}

/* eventmgr.c's count of the pixels in a frame of a shape. The runs are
 * of any length, so the 16-bit words between them are at odd addresses as
 * often as not: they are read a byte at a time. */
static unsigned int Ps1ReadWord(const unsigned char *bytes)
{
    return bytes[0] | bytes[1] << 8;
}

int MeasureShapeFrameStorage(unsigned char *shape, short frame)
{
    const unsigned char *src;
    unsigned int line;
    int entry = (frame + 1) * 4;
    int size = 0;

    if (shape == 0 || frame < 0 || entry >= (int)Ps1ReadWord(shape + 4))
        return 0;
    src = shape + (Ps1ReadWord(shape + entry) |
                   Ps1ReadWord(shape + entry + 2) << 16) + 8;
    /* A line: its length and whether it is in runs, its place (two
     * words), its pixels. */
    while ((line = Ps1ReadWord(src)) != 0) {
        int left = line >> 1;

        src += 6;
        if ((line & 1) == 0) {
            size += left;
            src += left;
            continue;
        }
        while (left > 0) {
            int run = *src >> 1;

            src += (*src & 1) != 0 ? 2 : 1 + run;
            size += run;
            left -= run;
        }
    }
    return size;
}

/* winmain.c's allocations, without the list. */
void *AllocateGuardedMemory(unsigned int size)
{
    return Ps1AllocateMemory(size);
}

void FreeGuardedAllocation(void *memory)
{
    Ps1FreeMemory(memory);
}

/* A mistake in the game itself: mission.c's table of a ship's views and
 * campglob.c's table of the pilots' status come from calloc, and go back
 * through the game's own allocator, which never gave them out. On a PC
 * that logs "Unknown memory lost" and leaks them. Here they come from the
 * allocator they go back to. */
void *Ps1AllocateReleased(size_t count, size_t size)
{
    return Ps1AllocateMemory(count * size);
}

/* Another of the game's mistakes: some packets are kept twice, as a
 * resource slot's and as an object type's. An ejected pilot's is freed as
 * the type's when the scene changes, and as the slot's once more when the
 * slot goes to another ship; a mine's as both in turn. Here whatever has a
 * packet that is freed forgets it at once. */
void Ps1FreeMissionPacket(void *slot, unsigned short releaseFlags)
{
    void *packet;
    int type;

    memcpy(&packet, slot, sizeof(packet)); /* it can be at an odd address */
    FreePacketAndClear(slot, releaseFlags);
    if (packet == 0)
        return;
    for (type = 0; type < (int)(sizeof(g_aObjectTypeData) /
                                sizeof(g_aObjectTypeData[0])); type++) {
        if (g_aObjectTypeData[type].shapeSet == packet)
            g_aObjectTypeData[type].shapeSet = 0;
    }
    for (type = 0; type < (int)(sizeof(g_aObjectResourceSlots) /
                                sizeof(g_aObjectResourceSlots[0])); type++) {
        if (g_aObjectResourceSlots[type].shapeSet == packet)
            g_aObjectResourceSlots[type].shapeSet = 0;
    }
}

/* dib.cpp's copy of the screen for a window that is made again, which
 * happens only as the game starts and stops. In between it is the
 * allocator's spare block. The flight frees and takes its view buffer of
 * this size over and over, and in a full mission the pieces between the
 * ships' packets are smaller. */
unsigned char g_abPs1Spare[PS1_SPARE_HEADER + PS1_SPARE_BYTES]
    __attribute__((aligned(8)));
__asm__(".globl g_11_abFrameBackingStore\n"
        ".set g_11_abFrameBackingStore, g_abPs1Spare + 16\n");

/* mission.c loads every view of a large ship ahead, a hundred kilobytes
 * and more, as a PC with memory to spare could: without one, geom.c reads
 * it from the disc when the ship turns to show it. Here the loading ahead
 * stops while there is still one piece of memory for what the flight must
 * have: its 64000 byte view buffer and the next ship's packets. */
#define PS1_FLIGHT_RESERVE (128 * 1024)
#define PS1_DEBRIS_SECTION 0x27

void *Ps1FetchMissionPacket(char *fileName, short section, short flags)
{
    static int views;

    /* The views are the run of sections from 0 that is marked as extra;
     * the wreckage after them is not optional. */
    if (flags != 4)
        views = 0;
    else if (section == 0)
        views = 1;
    if (views && section != PS1_DEBRIS_SECTION &&
        !Ps1CanAllocate(PS1_FLIGHT_RESERVE))
        return 0;
    return FetchDiskPacketRetrying(fileName, section, flags);
}

/* When memory is short all the same, one ship's views that nothing in
 * space is showing go. */
int Ps1ReclaimMemory(void)
{
    int slot;
    int view;
    int obj;
    int freed = 0;

    for (slot = 4; slot >= 0 && freed == 0; slot--) {
        void **views = g_apPacketReferenceGroups[slot];
        int count;

        if (views == 0)
            continue;
        count = Ps1MemorySize(views) / (int)sizeof(void *);
        for (view = 0; view < count; view++) {
            if (views[view] == 0)
                continue;
            for (obj = 0; obj < SPACE_OBJECT_COUNT; obj++) {
                if (g_apObjectShape[obj] == views[view])
                    break;
            }
            if (obj < SPACE_OBJECT_COUNT)
                continue;
            FreePacketAndClear(&views[view], 0);
            freed++;
        }
    }
#ifdef PS1_BOT
    printf("WC1 RECLAIM: %d views\n", freed);
#endif
    return freed != 0;
}

/* gr.c's DrawSpriteTransformed prepares a copy of the shape and hands it
 * to RotateRLEImage. Here nothing is prepared, the shape stands for its
 * copy, and RotateRLEImage draws from the shape (raster.c). */
void PrepareShapeRLEData(unsigned char *shape)
{
    (void)shape;
}

unsigned char *GetPreparedShapeData(unsigned char *shape)
{
    return shape;
}

int RotateRLEImage(RasterClip *clip, unsigned char *shape, int frame,
                   int x, int y, unsigned char *scratch,
                   unsigned int angleTenths, int scaleX, int scaleY,
                   unsigned int flags)
{
    Ps1DrawTransformedShape(clip, (struct Shape *)shape, frame, x, y,
                            scratch, angleTenths, scaleX, scaleY,
                            flags != 0);
    return 0;
}

/* startup.c sets up the Sound Blaster's speech: a buffer for the card's
 * DMA, asked for again and again until one lies inside a 64 KB page of a
 * PC's memory. The console has no such page and plays no speech. */
short Ps1InitializeSoundBlaster(short port, short irq)
{
    (void)port;
    (void)irq;
    return 1;
}

/* port/graphics/raster.c trims a copy between two viewports to the
 * pixels each really has, and finds how many that is in the debug heap's
 * list of blocks. The port's allocator knows it without the list. Returns
 * whether there is anything to copy. */
static int Ps1ViewportExtent(const Viewport *viewport, int *width,
                             int *height)
{
    int bytes;
    int stride;
    int first;
    int rows;

    if (viewport->pixels == 0 || viewport->rowOffsets == 0 ||
        viewport->left < 0 || viewport->top < 0)
        return 0;
    if (viewport->pixels == g_101_stScrViewInfo.pixels) {
        bytes = g_28_nDisplayRowBytes * g_38_nSurfaceHeight;
    } else {
        bytes = Ps1MemorySize(viewport->pixels);
        if (Ps1MemorySize(viewport->rowOffsets) <
            (int)((viewport->top + 2) * sizeof(short)))
            return 0;
    }
    stride = (unsigned short)(viewport->rowOffsets[viewport->top + 1] -
                              viewport->rowOffsets[viewport->top]);
    first = SignExtendClipCoord(viewport->rowOffsets[viewport->top]) +
        viewport->left;
    if (bytes <= 0 || stride <= 0 || first < 0 || first >= bytes)
        return 0;
    *width = viewport->right - viewport->left + 1;
    if (*width > stride - first % stride)
        *width = stride - first % stride;
    if (*width <= 0 || *width > bytes - first)
        return 0;
    rows = (bytes - first - *width) / stride + 1;
    *height = viewport->bottom - viewport->top + 1;
    if (*height > rows)
        *height = rows;
    return *height > 0;
}

int SdlClipViewportCopy(Viewport *source, Viewport *destination)
{
    int sourceWidth;
    int sourceHeight;
    int width;
    int height;

    if (!Ps1ViewportExtent(source, &sourceWidth, &sourceHeight) ||
        !Ps1ViewportExtent(destination, &width, &height))
        return 0;
    if (sourceWidth < width)
        width = sourceWidth;
    if (sourceHeight < height)
        height = sourceHeight;
    source->right = source->left + width - 1;
    source->bottom = source->top + height - 1;
    destination->right = destination->left + width - 1;
    destination->bottom = destination->top + height - 1;
    return 1;
}

/* gameflow.c's cutscenes load an animation fifteen sections ahead, a
 * megabyte of the opening scene's. Here a section after the first of a
 * batch waits when memory is short: the game takes that as the end of
 * the batch, plays what it has and comes back for the rest. */
#define PS1_FLIC_RESERVE (192 * 1024)

void *Ps1LoadNamedPacket(const char *filename, short section,
                         void *destination, unsigned short flags,
                         void *decompressionWorkspace, int registerHandle)
{
    HeapUsage usage;

    if (flags == 0x0c && destination == 0 &&
        g_aSceneFlicCopyTable[0].shape != 0) {
        GetHeapUsage(&usage);
        if (usage.total - usage.alloc < PS1_FLIC_RESERVE)
            return 0;
    }
    return LoadNamedPacket(filename, section, destination, flags,
                           decompressionWorkspace, registerHandle);
}
