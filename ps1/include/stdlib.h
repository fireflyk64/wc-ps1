/* The SDK's C library, with the names it lacks (platform.c). */
#ifndef PS1_STDLIB_SHIM_H
#define PS1_STDLIB_SHIM_H

#include_next <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

void exit(int status) __attribute__((noreturn));
/* The random numbers of the game's own C runtime: 0 to 32767. */
int Ps1Random(void);
void Ps1SeedRandom(unsigned int seed);
#define rand Ps1Random
#define srand Ps1SeedRandom
int atoi(const char *text);
long atol(const char *text);

#ifdef __cplusplus
}
#endif

#endif /* PS1_STDLIB_SHIM_H */
