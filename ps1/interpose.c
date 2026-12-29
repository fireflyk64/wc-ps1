/* The game's functions that the port replaces or wraps, without a change
 * to the game's source.
 *
 * Replaced: the units that define these are compiled with weak.h, so
 * the definitions here are the ones linked.
 *
 * Wrapped: the one unit that makes the call is compiled with the
 * function's name defined as the wrapper's (the Makefile's WRAPS), and
 * the wrapper calls the game's function. */
#include "wc1.h"
#include "ps1/fixedmath.h"
#include "ps1/memory.h"

/* mathfp.c, in integers. */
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

long ArcSin(int value)
{
    return Ps1ArcSin(value);
}

long ArcCos(int value)
{
    return Ps1ArcCos(value);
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

/* winmain.c's allocations, without the guard bytes. */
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
void PrepareShapeRLEData(struct Shape *shape)
{
    (void)shape;
}

struct RLEShape *GetPreparedShapeData(struct Shape *shape)
{
    return (struct RLEShape *)shape;
}

int RotateRLEImage(RasterClip *clip, struct RLEShape *shape, int frame,
                   int x, int y, unsigned char *scratch,
                   unsigned int angleTenths, int scaleX, int scaleY,
                   unsigned int flags)
{
    Ps1DrawTransformedShape(clip, (struct Shape *)shape, frame, x, y,
                            scratch, angleTenths, scaleX, scaleY,
                            flags != 0);
    return 0;
}

/* spc.c turns each ship toward its goal: not the one the split screen's
 * second player flies. */
int Ps1RotateObjectToGoal(short obj)
{
    if (Ps1SplitFlies(obj))
        return 0;
    return rotate_object_to_goal(obj);
}

/* trainsim.c's ReadTextInput waits for a key: the pad writes
 * meanwhile (pad.c). */
short Ps1WaitForTextKey(void)
{
    short key;

    Ps1ExpectText(1);
    key = WaitForStreamInputKey();
    Ps1ExpectText(0);
    return key;
}

/* barracks.c asks yes or no (awaken, replace, transfer, quit) and waits
 * for Y: the pad answers. */
short Ps1WaitForAnswerKey(void)
{
    short key;

    Ps1ExpectAnswer(1);
    key = WaitForStreamInputKey();
    Ps1ExpectAnswer(0);
    return key;
}
