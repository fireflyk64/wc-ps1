/* C streams over the disc and the RAM files (files.c), on top of the SDK's
 * formatted output. */
#ifndef PS1_STDIO_SHIM_H
#define PS1_STDIO_SHIM_H

#include_next <stdio.h>
#include <stddef.h>
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Ps1Stream FILE;

extern FILE *const stdout;
extern FILE *const stderr;

#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
#ifndef EOF
#define EOF (-1)
#endif

FILE *fopen(const char *path, const char *mode);
int fclose(FILE *stream);
size_t fread(void *buffer, size_t size, size_t count, FILE *stream);
size_t fwrite(const void *buffer, size_t size, size_t count, FILE *stream);
int fseek(FILE *stream, long offset, int origin);
long ftell(FILE *stream);
int fflush(FILE *stream);
int fgetc(FILE *stream);
char *fgets(char *text, int size, FILE *stream);
int fputc(int character, FILE *stream);
int fputs(const char *text, FILE *stream);
int fprintf(FILE *stream, const char *format, ...);
int vfprintf(FILE *stream, const char *format, va_list arguments);
int fscanf(FILE *stream, const char *format, ...);
int feof(FILE *stream);
int fileno(FILE *stream);
int ungetc(int character, FILE *stream);
/* The BIOS has a remove and a rename of its own. */
int Ps1Remove(const char *path);
int Ps1Rename(const char *from, const char *to);
#define remove Ps1Remove
#define rename Ps1Rename

#ifdef __cplusplus
}
#endif

#endif /* PS1_STDIO_SHIM_H */
