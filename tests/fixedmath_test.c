/* Checks the PlayStation port's integer fixed-point arithmetic
 * (src/port/ps1/fixedmath.c) against the floating point of mathfp.c. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "ps1/fixedmath.h"

#define DEGREES_TO_RADIANS 0.017453292519943295

static int failures;

static void Check(const char *name, long expected, long actual, int a, int b,
                  int c)
{
    if ((int32_t)expected == (int32_t)actual)
        return;
    if (failures++ < 20)
        printf("%s(%d, %d, %d): expected %ld, got %ld\n", name, a, b, c,
               expected, actual);
}

static int Random(int bits)
{
    int value = (int)(((unsigned int)rand() << 16) ^ (unsigned int)rand());

    return value >> (32 - bits);
}

int main(void)
{
    int index;

    for (index = 0; index < 2000000; index++) {
        /* Products and squares the game's 32-bit results can hold. */
        int a = Random(8 + index % 14);
        int b = Random(8 + (index / 14) % 14);
        int c = Random(8 + index % 14);
        double x = a * (1.0 / 256.0);
        double y = b * (1.0 / 256.0);
        double z = c * (1.0 / 256.0);

        Check("MultiplyFixed", (long)(x * y * 256.0), Ps1MultiplyFixed(a, b),
              a, b, 0);
        Check("PlanarMagnitude", (long)(sqrt(x * x + y * y) * 256.0),
              Ps1PlanarMagnitude(a, b), a, b, 0);
        Check("Vector_magnitude",
              (long)(sqrt(x * x + y * y + z * z) * 256.0),
              Ps1VectorMagnitude(a, b, c), a, b, c);
        if (a >= 0)
            Check("Magnitude", (long)(sqrt(a * 0.00390625f) * 256.0),
                  Ps1Magnitude(a), a, 0, 0);
        /* Where single precision holds both operands exactly. */
        if (abs(a) < (1 << 15) && abs(b) < (1 << 15)) {
            float numerator = (float)(a * (1.0 / 256.0));
            float denominator = b != 0 ? (float)(b * (1.0 / 256.0)) : 1.0f;
            long expected = (long)(numerator / denominator * 256.0);
            long actual = Ps1DivideFixed(a, b);

            /* The quotient is rounded to single precision there. */
            if (labs(expected - actual) > 1 + labs(expected) / 4000000)
                Check("DivideFixed", expected, actual, a, b, 0);
        }
    }
    /* Within a turn either way; past it the floating point differs by a
     * rounding from the angle it wraps to. */
    for (index = -359; index <= 359; index++) {
        Check("SinFixed", (long)(sin(index * DEGREES_TO_RADIANS) * 256.0),
              Ps1SinFixed((short)index), index, 0, 0);
        Check("CosFixed", (long)(cos(index * DEGREES_TO_RADIANS) * 256.0),
              Ps1CosFixed((short)index), index, 0, 0);
    }
    for (index = -256; index <= 256; index++) {
        Check("ArcSin", (long)(asin(index * 0.00390625f) * 57.295779513082323),
              Ps1ArcSin(index), index, 0, 0);
        Check("ArcCos", (long)(acos(index * 0.00390625f) * 57.295779513082323),
              Ps1ArcCos(index), index, 0, 0);
    }
    printf("%d failures\n", failures);
    return failures != 0;
}
