/* POSIX file descriptors over the disc and the RAM files (files.c). */
#ifndef PS1_UNISTD_SHIM_H
#define PS1_UNISTD_SHIM_H

#include <stddef.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_CREAT 0x100
#define O_TRUNC 0x200
#define O_APPEND 0x400
#define O_BINARY 0
#define O_TEXT 0

int Ps1Close(int file);
int Ps1Read(int file, void *buffer, unsigned int size);
int Ps1Write(int file, const void *buffer, unsigned int size);
long Ps1Seek(int file, long offset, int origin);
int Ps1Unlink(const char *path);
char *Ps1GetCwd(char *path, size_t size);

/* The BIOS has open, close, read, write and lseek of its own. */
#define close Ps1Close
#define read Ps1Read
#define write Ps1Write
#define lseek Ps1Seek
#define unlink Ps1Unlink
#define getcwd Ps1GetCwd

#ifdef __cplusplus
}
#endif

#endif /* PS1_UNISTD_SHIM_H */
