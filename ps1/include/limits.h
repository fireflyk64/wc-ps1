#ifndef PS1_LIMITS_SHIM_H
#define PS1_LIMITS_SHIM_H
#include_next <limits.h>
#ifndef PATH_MAX
#define PATH_MAX 128
#endif
#endif
