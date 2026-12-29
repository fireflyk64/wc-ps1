/* Integer fixed-point arithmetic for the PlayStation (fixedmath.c): what
 * mathfp.c's functions return, without floating point. */
#ifndef PS1_FIXEDMATH_H
#define PS1_FIXEDMATH_H

#ifdef __cplusplus
extern "C" {
#endif

long Ps1MultiplyFixed(int left, int right);
long Ps1DivideFixed(int numerator, int denominator);
long Ps1SinFixed(short degrees);
long Ps1CosFixed(short degrees);
long Ps1ArcSin(int value);
long Ps1ArcCos(int value);
long Ps1Magnitude(int value);
long Ps1PlanarMagnitude(int x, int y);
long Ps1VectorMagnitude(int x, int y, int z);

#ifdef __cplusplus
}
#endif

#endif /* PS1_FIXEDMATH_H */
