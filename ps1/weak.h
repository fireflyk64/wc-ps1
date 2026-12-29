/* The game's functions that the port replaces (interpose.c). The units
 * that define them are compiled with this header before them, which
 * makes their definitions weak: the linker takes the port's instead,
 * for the calls inside those units too, and drops the originals with
 * what only they use. The game's source stays as it is. */
#ifndef PS1_WEAK_H
#define PS1_WEAK_H

/* mathfp.c: floating point, which the console does in software. */
#pragma weak MultiplyFixed
#pragma weak DivideFixed
#pragma weak SinFixed
#pragma weak CosFixed
#pragma weak ArcSin
#pragma weak ArcCos
#pragma weak Magnitude
#pragma weak PlanarMagnitude
#pragma weak Vector_magnitude

/* winmain.c: the debug heap's 2 KB of guard bytes around every block. */
#pragma weak AllocateGuardedMemory
#pragma weak FreeGuardedAllocation

/* gr.c: the copy of each shape in row runs, and its megabyte of
 * scratch. */
#pragma weak PrepareShapeRLEData
#pragma weak GetPreparedShapeData

/* screens.c: the portable rasteriser's turning and scaling, a 64-bit
 * division for each pixel. */
#pragma weak RotateRLEImage

#endif /* PS1_WEAK_H */
