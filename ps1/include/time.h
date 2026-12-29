#ifndef PS1_TIME_SHIM_H
#define PS1_TIME_SHIM_H
#ifdef __cplusplus
extern "C" {
#endif
typedef long time_t;
time_t time(time_t *result);
#ifdef __cplusplus
}
#endif
#endif
