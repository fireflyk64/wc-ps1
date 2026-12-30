/* Wing Commander II's functions that the port replaces or wraps, without
 * a change to the game's source: see ps1/interpose.c, which does the same
 * for Wing Commander. */
#include "wc1.h"
#include "ps1/fixedmath.h"
#include "ps1/memory.h"

#include <stdlib.h>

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

/* winmain.c's allocations, without the list. */
void *AllocateGuardedMemory(unsigned int size)
{
    return Ps1AllocateMemory(size);
}

void FreeGuardedAllocation(void *memory)
{
    Ps1FreeMemory(memory);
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
