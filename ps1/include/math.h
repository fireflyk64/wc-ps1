/* The game's few uses of floating point (math.c), in software. */
#ifndef PS1_MATH_SHIM_H
#define PS1_MATH_SHIM_H

#ifdef __cplusplus
extern "C" {
#endif

double sin(double x);
double cos(double x);
double sqrt(double x);
double asin(double x);
double acos(double x);
double atan2(double y, double x);
double fabs(double x);
double floor(double x);
double ldexp(double x, int exponent);
#define M_PI 3.14159265358979323846

#ifdef __cplusplus
}
#endif

#endif /* PS1_MATH_SHIM_H */
