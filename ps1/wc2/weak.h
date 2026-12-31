/* Wing Commander II's functions that the port replaces (wc2/interpose.c).
 * The units that define them are compiled with this header before them,
 * which makes their definitions weak: the linker takes the port's
 * instead, for the calls inside those units too, and drops the originals
 * with what only they use. The game's source stays as it is. */
#ifndef PS1_WC2_WEAK_H
#define PS1_WC2_WEAK_H

/* eventmgr.c: floating point, which the console does in software. */
#pragma weak MultiplyFixed
#pragma weak DivideFixed
#pragma weak SinFixed
#pragma weak CosFixed
#pragma weak ArcSin
#pragma weak ArcCos
#pragma weak Magnitude
#pragma weak PlanarMagnitude
#pragma weak Vector_magnitude
/* And a shape's 16-bit words read at odd addresses, which stops the
 * console. */
#pragma weak MeasureShapeFrameStorage

/* winmain.c: the debug heap's list of every block. */
#pragma weak AllocateGuardedMemory
#pragma weak FreeGuardedAllocation

/* dib.cpp: the screen kept while there is no window. The port's is the
 * allocator's spare block too. */
#pragma weak g_11_abFrameBackingStore

/* gr.c: the copy of each shape in row runs, and its megabyte of
 * scratch. */
#pragma weak PrepareShapeRLEData
#pragma weak GetPreparedShapeData

/* port/graphics/raster.c: the portable rasteriser's turning and scaling,
 * a 64-bit division for each pixel. */
#pragma weak RotateRLEImage
/* And its measure of a viewport's pixels, from the debug heap's list. */
#pragma weak SdlClipViewportCopy

#endif /* PS1_WC2_WEAK_H */
