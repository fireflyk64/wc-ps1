/* The scaling and turning of sprites for the PlayStation. The portable
 * rasteriser (RotateRLEImage) divides two 64-bit numbers for each pixel
 * it draws, which the console's processor does in software; this steps
 * through the source in 16.16 fixed point instead, a division for each
 * sprite. It also draws from the shape as the game loads it: the copy in
 * row runs that PrepareShapeRLEData keeps beside each shape would take
 * memory the console does not have. */
#include "wc1.h"
#include "ps1/memory.h"

#include <string.h>

/* Below this, a step through the source no longer fits 16.16. */
#define PS1_MINIMUM_SCALE 0x40

static int Ps1Absolute(int value)
{
    return value < 0 ? -value : value;
}

/* The pixels of RotateRLEImage's last loop: the destination from
 * (minimumX, minimumY) to (maximumX, maximumY), each pixel taken from
 * the SCRATCH copy of the frame where the transform puts it. 0 when the
 * scale is too small for it. */
static int Ps1DrawTransformedPixels(RasterClip *clip, const unsigned char *scratch,
                             int sourceLeft, int sourceTop, int sourceWidth,
                             int sourceHeight, int x, int y, int cosine,
                             int sine, int scaleX, int scaleY, int minimumX,
                             int minimumY, int maximumX, int maximumY)
{
    RasterSurface *surface = clip->surface;
    int destinationWidth = surface->maximumX + 1;
    unsigned char *row;
    unsigned char *destination;
    const unsigned char *sourceRow;
    int relativeX;
    int relativeY;
    int columnStepX;
    int columnStepY;
    int rowStepX;
    int rowStepY;
    int rowX;
    int rowY;
    int sourceX;
    int sourceY;
    int count;
    int width;
    unsigned char pixel;

    if (Ps1Absolute(scaleX) < PS1_MINIMUM_SCALE ||
        Ps1Absolute(scaleY) < PS1_MINIMUM_SCALE)
        return 0;
    if (maximumX < minimumX || maximumY < minimumY)
        return 1;

    /* Where the first pixel reads the source, as the portable loop works
     * it out for every pixel, and how far a pixel across or a row down
     * moves that. Half a pixel and the frame's origin are folded in, so
     * that the high word is the scratch's column or row. */
    relativeX = minimumX - clip->left - x;
    relativeY = minimumY - clip->top - y;
    rowX = (int)(((long long)relativeX * cosine +
                  (long long)relativeY * sine) * 0x10000 / scaleX) +
        0x8000 - (sourceLeft << 16);
    rowY = (int)(((long long)-relativeX * sine +
                  (long long)relativeY * cosine) * 0x10000 / scaleY) +
        0x8000 - (sourceTop << 16);
    columnStepX = (int)((long long)cosine * 0x10000 / scaleX);
    columnStepY = (int)((long long)-sine * 0x10000 / scaleY);
    rowStepX = (int)((long long)sine * 0x10000 / scaleX);
    rowStepY = (int)((long long)cosine * 0x10000 / scaleY);

    width = maximumX - minimumX + 1;
    row = surface->pixels + minimumY * destinationWidth + minimumX;
    for (count = maximumY - minimumY + 1; count != 0; count--) {
        destination = row;
        sourceX = rowX;
        sourceY = rowY;
        if (columnStepY == 0) {
            /* Not turned: a row of the destination is a row of the
             * source. */
            if ((unsigned int)(sourceY >> 16) < (unsigned int)sourceHeight) {
                int remaining = width;

                sourceRow = scratch + (sourceY >> 16) * sourceWidth;
                do {
                    if ((unsigned int)(sourceX >> 16) <
                            (unsigned int)sourceWidth) {
                        pixel = sourceRow[sourceX >> 16];
                        if (pixel != 0xff)
                            *destination = pixel;
                    }
                    destination++;
                    sourceX += columnStepX;
                } while (--remaining != 0);
            }
        } else {
            int remaining = width;

            do {
                if ((unsigned int)(sourceX >> 16) <
                        (unsigned int)sourceWidth &&
                    (unsigned int)(sourceY >> 16) <
                        (unsigned int)sourceHeight) {
                    pixel = scratch[(sourceY >> 16) * sourceWidth +
                                    (sourceX >> 16)];
                    if (pixel != 0xff)
                        *destination = pixel;
                }
                destination++;
                sourceX += columnStepX;
                sourceY += columnStepY;
            } while (--remaining != 0);
        }
        row += destinationWidth;
        rowX += rowStepX;
        rowY += rowStepY;
    }
    return 1;
}

/* The same pixels at a scale too small to step by: the portable loop's
 * arithmetic, a division for each pixel. Only far-off specks come here. */
static void Ps1DrawTransformedSlowly(RasterClip *clip,
                                     const unsigned char *scratch,
                                     int sourceLeft, int sourceTop,
                                     int sourceWidth, int sourceHeight,
                                     int x, int y, int cosine, int sine,
                                     int scaleX, int scaleY, int minimumX,
                                     int minimumY, int maximumX,
                                     int maximumY)
{
    RasterSurface *surface = clip->surface;
    int destinationWidth = surface->maximumX + 1;
    int destinationX;
    int destinationY;

    for (destinationY = minimumY; destinationY <= maximumY;
         destinationY++) {
        for (destinationX = minimumX; destinationX <= maximumX;
             destinationX++) {
            long long relativeX = destinationX - clip->left - x;
            long long relativeY = destinationY - clip->top - y;
            long long fixedX =
                (relativeX * cosine + relativeY * sine) * 0x10000;
            long long fixedY =
                (-relativeX * sine + relativeY * cosine) * 0x10000;
            int sourceX = ((int)(fixedX / scaleX + 0x8000) >> 16) -
                sourceLeft;
            int sourceY = ((int)(fixedY / scaleY + 0x8000) >> 16) -
                sourceTop;
            unsigned char pixel;

            if (sourceX < 0 || sourceX >= sourceWidth || sourceY < 0 ||
                sourceY >= sourceHeight)
                continue;
            pixel = scratch[sourceY * sourceWidth + sourceX];
            if (pixel != 0xff)
                surface->pixels[destinationY * destinationWidth +
                                destinationX] = pixel;
        }
    }
}

/* DrawSpriteTransformed's drawing: FRAME of SHAPE at (x, y) of CLIP,
 * turned and scaled, through SCRATCH, which holds a frame of 64000
 * pixels. With COLOURED, the pixels go through the palette translation,
 * as DrawRLEImageColor's do. */
void Ps1DrawTransformedShape(RasterClip *clip, struct Shape *shape,
                             int frame, int x, int y,
                             unsigned char *scratch,
                             unsigned int angleTenths, int scaleX,
                             int scaleY, int coloured)
{
    RasterSurface *surface = clip->surface;
    int destinationWidth = surface->maximumX + 1;
    int destinationHeight = surface->maximumY + 1;
    int clipLeft;
    int clipTop;
    int clipRight;
    int clipBottom;
    int minimumX = 0x7fffffff;
    int minimumY = 0x7fffffff;
    int maximumX = -0x7fffffff - 1;
    int maximumY = -0x7fffffff - 1;
    int cosine;
    int sine;
    int corner;
    int count;
    short width;
    short height;
    short leftExtent;
    short topExtent;

    if (scaleX == 0 || scaleY == 0 || destinationWidth <= 0 ||
        destinationHeight <= 0)
        return;
    clipLeft = clip->left > 0 ? clip->left : 0;
    clipTop = clip->top > 0 ? clip->top : 0;
    clipRight = clip->right < destinationWidth - 1 ?
        clip->right : destinationWidth - 1;
    clipBottom = clip->bottom < destinationHeight - 1 ?
        clip->bottom : destinationHeight - 1;
    if (clipRight < clipLeft || clipBottom < clipTop)
        return;
    GetShapeFrameExtents(shape, (short)frame, &width, &height, &leftExtent,
                         &topExtent);
    if (width <= 0 || height <= 0 ||
        (unsigned int)(width * height) > 0xfa00U)
        return;

    /* Where the frame's corners land bounds what is drawn. */
    GetRLETransformTrig((int)angleTenths, &cosine, &sine);
    for (corner = 0; corner < 4; corner++) {
        long long scaledX = (long long)((corner & 1) != 0
            ? width - leftExtent - 1 : -leftExtent) * scaleX;
        long long scaledY = (long long)((corner & 2) != 0
            ? height - topExtent - 1 : -topExtent) * scaleY;
        int transformedX = x +
            (int)((scaledX * cosine - scaledY * sine + 0x80000000LL) >> 32);
        int transformedY = y +
            (int)((scaledX * sine + scaledY * cosine + 0x80000000LL) >> 32);

        if (transformedX < minimumX)
            minimumX = transformedX;
        if (transformedX > maximumX)
            maximumX = transformedX;
        if (transformedY < minimumY)
            minimumY = transformedY;
        if (transformedY > maximumY)
            maximumY = transformedY;
    }
    minimumX += clip->left;
    maximumX += clip->left;
    minimumY += clip->top;
    maximumY += clip->top;
    if (minimumX < clipLeft)
        minimumX = clipLeft;
    if (maximumX > clipRight)
        maximumX = clipRight;
    if (minimumY < clipTop)
        minimumY = clipTop;
    if (maximumY > clipBottom)
        maximumY = clipBottom;
    if (maximumX < minimumX || maximumY < minimumY)
        return;

    memset(scratch, 0xff, (unsigned int)(width * height));
    DecodeShapeFrame(shape, (short)frame, scratch, width, height,
                     leftExtent, topExtent);
    if (coloured) {
        for (count = 0; count < width * height; count++) {
            if (scratch[count] != 0xff)
                scratch[count] = abRasterPaletteTranslation[scratch[count]];
        }
    }
    if (cosine == 0x10000 && sine == 0 && scaleX == 0x10000 &&
        scaleY == 0x10000) {
        /* Neither turned nor scaled, as most of what Wing Commander II
         * draws is: the frame's rows as they are. */
        int row;

        for (row = minimumY; row <= maximumY; row++) {
            const unsigned char *source = scratch +
                (row - clip->top - y + topExtent) * width +
                (minimumX - clip->left - x + leftExtent);
            unsigned char *destination = surface->pixels +
                row * destinationWidth + minimumX;

            for (count = maximumX - minimumX + 1; count > 0; count--) {
                unsigned char pixel = *source++;

                if (pixel != 0xff)
                    *destination = pixel;
                destination++;
            }
        }
        return;
    }
    if (!Ps1DrawTransformedPixels(clip, scratch, -leftExtent, -topExtent,
                                  width, height, x, y, cosine, sine,
                                  scaleX, scaleY, minimumX, minimumY,
                                  maximumX, maximumY))
        Ps1DrawTransformedSlowly(clip, scratch, -leftExtent, -topExtent,
                                 width, height, x, y, cosine, sine, scaleX,
                                 scaleY, minimumX, minimumY, maximumX,
                                 maximumY);
}
