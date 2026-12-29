/* The game's files: read from the disc, and kept in RAM once written, as
 * the console has no disk; the written ones are saved to the memory card
 * when the game closes them, and taken from it at the start. C streams
 * and the old descriptor calls share one table. */
#include <psxcd.h>
#include <psxgpu.h>

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ps1/ps1.h"

#define PS1_SECTOR_SIZE 2048
#define PS1_STREAM_COUNT 12
#define PS1_RAM_FILE_COUNT 12
#define PS1_KNOWN_FILE_COUNT 128
#define PS1_PATH_SIZE 64
#define PS1_FIRST_DESCRIPTOR 3
/* The old runtime's open flags (fcntl.h of Visual C++ 4). */
#define PS1_OPEN_ACCESS 0x0003
#define PS1_OPEN_CREATE 0x0100
#define PS1_OPEN_TRUNCATE 0x0200

typedef struct Ps1RamFile {
    char path[PS1_PATH_SIZE];
    unsigned char *data;
    int size;
    int capacity;
} Ps1RamFile;

/* A file found on the disc, or (lba -1) looked for and missing. */
typedef struct Ps1KnownFile {
    char path[PS1_PATH_SIZE];
    int lba;
    int size;
} Ps1KnownFile;

struct Ps1Stream {
    int used;
    Ps1RamFile *ram; /* 0 for a file on the disc */
    int lba;
    int size;
    int position;
    int written;
    char path[PS1_PATH_SIZE];
};

static Ps1RamFile *Ps1CreateRamFile(const char *normalized);

static struct Ps1Stream g_aPs1Streams[PS1_STREAM_COUNT];
static Ps1RamFile g_aPs1RamFiles[PS1_RAM_FILE_COUNT];
static Ps1KnownFile g_aPs1KnownFiles[PS1_KNOWN_FILE_COUNT];
static int g_nPs1KnownFiles;
static char g_szPs1Directory[PS1_PATH_SIZE];
static uint32_t g_adwPs1Sector[PS1_SECTOR_SIZE / 4];
static int g_nPs1SectorLba = -1;

/* The console's output stands in for both standard streams. */
static struct Ps1Stream g_stPs1Console;
FILE *const stdout = &g_stPs1Console;
FILE *const stderr = &g_stPs1Console;

/* The memory card's save: a count, then each written file's path, size
 * and bytes. */
#define PS1_SAVE_MAGIC 0x31534357 /* "WCS1" */

static void Ps1SaveFiles(void)
{
    unsigned char *save;
    unsigned char *cursor;
    int size = 8;
    int count = 0;
    int index;

    for (index = 0; index < PS1_RAM_FILE_COUNT; index++) {
        if (g_aPs1RamFiles[index].path[0] != '\0') {
            size += PS1_PATH_SIZE + 4 + g_aPs1RamFiles[index].size;
            count++;
        }
    }
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
    for (index = 0; index < PS1_RAM_FILE_COUNT; index++) {
        if (g_aPs1RamFiles[index].path[0] != '\0')
            printf("WC1: to the card: %s, %d bytes\n",
                   g_aPs1RamFiles[index].path, g_aPs1RamFiles[index].size);
    }
#endif
    save = malloc(size);
    if (save == 0)
        return;
    index = PS1_SAVE_MAGIC;
    memcpy(save, &index, 4);
    memcpy(save + 4, &count, 4);
    cursor = save + 8;
    for (index = 0; index < PS1_RAM_FILE_COUNT; index++) {
        const Ps1RamFile *file = &g_aPs1RamFiles[index];

        if (file->path[0] == '\0')
            continue;
        memcpy(cursor, file->path, PS1_PATH_SIZE);
        memcpy(cursor + PS1_PATH_SIZE, &file->size, 4);
        memcpy(cursor + PS1_PATH_SIZE + 4, file->data, file->size);
        cursor += PS1_PATH_SIZE + 4 + file->size;
    }
    if (!Ps1WriteCard(save, size))
        printf("WC1: no memory card took the save\n");
    free(save);
}

static void Ps1LoadSavedFiles(void)
{
    unsigned char *save;
    unsigned char *cursor;
    Ps1RamFile *file;
    int size;
    int count;
    int length;

    save = Ps1ReadCard(&size);
    if (save == 0)
        return;
    memcpy(&count, save, 4);
    if (count == PS1_SAVE_MAGIC) {
        memcpy(&count, save + 4, 4);
        cursor = save + 8;
        while (count-- > 0 && cursor + PS1_PATH_SIZE + 4 <= save + size) {
            memcpy(&length, cursor + PS1_PATH_SIZE, 4);
            if (length < 0 ||
                cursor + PS1_PATH_SIZE + 4 + length > save + size ||
                cursor[PS1_PATH_SIZE - 1] != '\0')
                break;
            file = Ps1CreateRamFile((const char *)cursor);
            if (file == 0)
                break;
            file->data = malloc(length != 0 ? length : 1);
            if (file->data == 0) {
                file->path[0] = '\0';
                break;
            }
            memcpy(file->data, cursor + PS1_PATH_SIZE + 4, length);
            file->size = length;
            file->capacity = length;
            cursor += PS1_PATH_SIZE + 4 + length;
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
            printf("WC1: %s from the memory card, %d bytes\n", file->path,
                   length);
#endif
        }
    }
    free(save);
}

void Ps1InitializeFiles(void)
{
    CdInit();
    Ps1LoadSavedFiles();
}

/* PATH from the current directory, as the disc spells it: upper case,
 * with / between the directories and none in front. */
static int Ps1NormalizePath(const char *path, char *normalized)
{
    char joined[PS1_PATH_SIZE * 2];
    const char *cursor;
    char *end;
    size_t length;

    if (path == 0)
        return 0;
    if (path[0] != '\0' && path[1] == ':')
        path += 2;
    if (path[0] == '/' || path[0] == '\\' || g_szPs1Directory[0] == '\0')
        joined[0] = '\0';
    else
        sprintf(joined, "%s/", g_szPs1Directory);
    if (strlen(joined) + strlen(path) >= sizeof(joined))
        return 0;
    strcat(joined, path);

    end = normalized;
    cursor = joined;
    while (*cursor != '\0') {
        const char *component = cursor;

        while (*cursor != '\0' && *cursor != '/' && *cursor != '\\')
            cursor++;
        length = (size_t)(cursor - component);
        while (*cursor == '/' || *cursor == '\\')
            cursor++;
        if (length == 0 || (length == 1 && component[0] == '.'))
            continue;
        if (length == 2 && component[0] == '.' && component[1] == '.') {
            while (end > normalized && *--end != '/')
                ;
            continue;
        }
        if ((size_t)(end - normalized) + length + 2 > PS1_PATH_SIZE)
            return 0;
        if (end != normalized)
            *end++ = '/';
        while (length-- != 0)
            *end++ = toupper((unsigned char)*component++);
    }
    *end = '\0';
    return 1;
}

int SdlResolvePath(const char *path, char *resolved,
                   unsigned long resolvedSize)
{
    char normalized[PS1_PATH_SIZE];

    if (resolved == 0 || !Ps1NormalizePath(path, normalized) ||
        strlen(normalized) + 2 > resolvedSize)
        return 0;
    /* Rooted, so that it means the same from any directory. */
    sprintf(resolved, "/%s", normalized);
    return 1;
}

int SdlChangeDirectory(const char *path)
{
    char normalized[PS1_PATH_SIZE];

    if (!Ps1NormalizePath(path, normalized))
        return -1;
    strcpy(g_szPs1Directory, normalized);
    return 0;
}

int SdlSetCurrentDirectoryA(const char *path)
{
    return SdlChangeDirectory(path) == 0;
}

unsigned int SdlGetCurrentDirectoryA(unsigned int size, char *path)
{
    if (path == 0 || strlen(g_szPs1Directory) + 2 > size)
        return 0;
    sprintf(path, "/%s", g_szPs1Directory);
    return strlen(path);
}

char *Ps1GetCwd(char *path, size_t size)
{
    return SdlGetCurrentDirectoryA(size, path) != 0 ? path : 0;
}

static Ps1RamFile *Ps1FindRamFile(const char *normalized)
{
    int index;

    for (index = 0; index < PS1_RAM_FILE_COUNT; index++) {
        if (g_aPs1RamFiles[index].path[0] != '\0' &&
            strcmp(g_aPs1RamFiles[index].path, normalized) == 0)
            return &g_aPs1RamFiles[index];
    }
    return 0;
}

static Ps1RamFile *Ps1CreateRamFile(const char *normalized)
{
    Ps1RamFile *file = Ps1FindRamFile(normalized);
    int index;

    if (file != 0)
        return file;
    for (index = 0; index < PS1_RAM_FILE_COUNT; index++) {
        file = &g_aPs1RamFiles[index];
        if (file->path[0] == '\0') {
            strcpy(file->path, normalized);
            file->data = 0;
            file->size = 0;
            file->capacity = 0;
            return file;
        }
    }
    return 0;
}

static int Ps1ReadSectors(int lba, int count, void *destination)
{
    CdlLOC location;
    int attempt;

    for (attempt = 0; attempt < 8; attempt++) {
        CdIntToPos(lba, &location);
        if (CdControl(CdlSetloc, (const uint8_t *)&location, 0) &&
            CdRead(count, destination, CdlModeSpeed) &&
            CdReadSync(0, 0) == 0)
            return 1;
    }
    return 0;
}

/* Where NORMALIZED is on the disc; each file is looked for once. */
static const Ps1KnownFile *Ps1FindDiscFile(const char *normalized)
{
    char discPath[PS1_PATH_SIZE + 4];
    Ps1KnownFile *known;
    CdlFILE file;
    char *cursor;
    int index;

    for (index = 0; index < g_nPs1KnownFiles; index++) {
        if (strcmp(g_aPs1KnownFiles[index].path, normalized) == 0)
            return &g_aPs1KnownFiles[index];
    }
    sprintf(discPath, "\\%s;1", normalized);
    for (cursor = discPath; *cursor != '\0'; cursor++) {
        if (*cursor == '/')
            *cursor = '\\';
    }
    if (g_nPs1KnownFiles == PS1_KNOWN_FILE_COUNT)
        g_nPs1KnownFiles = 0;
    known = &g_aPs1KnownFiles[g_nPs1KnownFiles++];
    strcpy(known->path, normalized);
    if (CdSearchFile(&file, discPath) != 0) {
        known->lba = CdPosToInt(&file.pos);
        known->size = file.size;
    } else {
        known->lba = -1;
        known->size = 0;
    }
    return known;
}

static struct Ps1Stream *Ps1OpenStream(const char *path, int write,
                                       int create, int truncate)
{
    char normalized[PS1_PATH_SIZE];
    const Ps1KnownFile *known;
    struct Ps1Stream *stream;
    Ps1RamFile *ram;
    int index;

    if (!Ps1NormalizePath(path, normalized) || normalized[0] == '\0')
        return 0;
    stream = 0;
    for (index = 0; index < PS1_STREAM_COUNT; index++) {
        if (!g_aPs1Streams[index].used) {
            stream = &g_aPs1Streams[index];
            break;
        }
    }
    if (stream == 0) {
        printf("WC1: too many open files at %s\n", normalized);
        return 0;
    }

    ram = Ps1FindRamFile(normalized);
    known = ram == 0 && !truncate ? Ps1FindDiscFile(normalized) : 0;
    if (known != 0 && known->lba < 0)
        known = 0;
    /* A new file is kept in RAM; one on the disc moves there when it is
     * first written (Ps1WriteStream). */
    if (ram == 0 && known == 0 && write && create)
        ram = Ps1CreateRamFile(normalized);
    if (ram == 0 && known == 0) {
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
        printf("WC1: no file %s (%s)\n", normalized, path);
#endif
        return 0;
    }
    if (ram != 0 && truncate)
        ram->size = 0;

    stream->used = 1;
    stream->ram = ram;
    stream->lba = known != 0 ? known->lba : 0;
    stream->size = ram != 0 ? ram->size : known->size;
    stream->position = 0;
    stream->written = 0;
    strcpy(stream->path, normalized);
    return stream;
}

/* The disc file of STREAM as a RAM file, to write to. */
static int Ps1MoveStreamToRam(struct Ps1Stream *stream)
{
    int sectors = (stream->size + PS1_SECTOR_SIZE - 1) / PS1_SECTOR_SIZE;
    Ps1RamFile *ram = Ps1CreateRamFile(stream->path);

    if (ram == 0)
        return 0;
    if (ram->data == 0 && sectors != 0) {
        ram->capacity = sectors * PS1_SECTOR_SIZE;
        ram->data = malloc(ram->capacity);
        if (ram->data == 0 ||
            !Ps1ReadSectors(stream->lba, sectors, ram->data)) {
            free(ram->data);
            ram->data = 0;
            ram->path[0] = '\0';
            return 0;
        }
        ram->size = stream->size;
    }
    stream->ram = ram;
    return 1;
}

static int Ps1ReadStream(struct Ps1Stream *stream, void *buffer, int size)
{
    unsigned char *destination = buffer;
    int total;

    if (stream->ram != 0)
        stream->size = stream->ram->size;
    if (size > stream->size - stream->position)
        size = stream->size - stream->position;
    if (size <= 0)
        return 0;
    total = size;
    if (stream->ram != 0) {
        memcpy(destination, stream->ram->data + stream->position, size);
        stream->position += size;
        return total;
    }
    while (size > 0) {
        int sector = stream->lba + stream->position / PS1_SECTOR_SIZE;
        int offset = stream->position % PS1_SECTOR_SIZE;
        int count;

        if (offset == 0 && size >= PS1_SECTOR_SIZE &&
            ((unsigned int)destination & 3) == 0) {
            count = size / PS1_SECTOR_SIZE;
            if (!Ps1ReadSectors(sector, count, destination))
                break;
            count *= PS1_SECTOR_SIZE;
        } else {
            if (sector != g_nPs1SectorLba) {
                g_nPs1SectorLba = -1;
                if (!Ps1ReadSectors(sector, 1, g_adwPs1Sector))
                    break;
                g_nPs1SectorLba = sector;
            }
            count = PS1_SECTOR_SIZE - offset;
            if (count > size)
                count = size;
            memcpy(destination, (unsigned char *)g_adwPs1Sector + offset,
                   count);
        }
        destination += count;
        stream->position += count;
        size -= count;
    }
    return total - size;
}

static int Ps1WriteStream(struct Ps1Stream *stream, const void *buffer,
                          int size)
{
    Ps1RamFile *ram;
    int end = stream->position + size;

    if (size < 0 || (stream->ram == 0 && !Ps1MoveStreamToRam(stream)))
        return -1;
    ram = stream->ram;
    if (end > ram->capacity) {
        int capacity = (end + 0x3ff) & ~0x3ff;
        unsigned char *data = realloc(ram->data, capacity);

        if (data == 0)
            return -1;
        ram->data = data;
        ram->capacity = capacity;
    }
    if (stream->position > ram->size)
        memset(ram->data + ram->size, 0, stream->position - ram->size);
    memcpy(ram->data + stream->position, buffer, size);
    stream->position = end;
    if (end > ram->size)
        ram->size = end;
    stream->size = ram->size;
    stream->written = 1;
    return size;
}

static void Ps1CloseStream(struct Ps1Stream *stream)
{
    stream->used = 0;
    if (stream->written)
        Ps1SaveFiles();
}

static long Ps1SeekStream(struct Ps1Stream *stream, long offset, int origin)
{
    long position;

    if (stream->ram != 0)
        stream->size = stream->ram->size;
    switch (origin) {
    case SEEK_SET:
        position = offset;
        break;
    case SEEK_CUR:
        position = stream->position + offset;
        break;
    case SEEK_END:
        position = stream->size + offset;
        break;
    default:
        return -1;
    }
    if (position < 0)
        return -1;
    stream->position = position;
    return position;
}

unsigned char *Ps1LoadFile(const char *path, int *size)
{
    struct Ps1Stream *stream = Ps1OpenStream(path, 0, 0, 0);
    unsigned char *data;

    if (stream == 0)
        return 0;
    data = malloc(stream->size + 1);
    if (data != 0) {
        *size = Ps1ReadStream(stream, data, stream->size);
        data[*size] = '\0';
    }
    stream->used = 0;
    return data;
}

/* The descriptor calls. */
static struct Ps1Stream *Ps1DescriptorStream(int file)
{
    file -= PS1_FIRST_DESCRIPTOR;
    if (file < 0 || file >= PS1_STREAM_COUNT || !g_aPs1Streams[file].used)
        return 0;
    return &g_aPs1Streams[file];
}

int SdlOpen(const char *path, int flags, ...)
{
    struct Ps1Stream *stream;

    stream = Ps1OpenStream(path, (flags & PS1_OPEN_ACCESS) != 0,
                           (flags & PS1_OPEN_CREATE) != 0,
                           (flags & PS1_OPEN_TRUNCATE) != 0);
    if (stream == 0)
        return -1;
    return (int)(stream - g_aPs1Streams) + PS1_FIRST_DESCRIPTOR;
}

int Ps1Close(int file)
{
    struct Ps1Stream *stream = Ps1DescriptorStream(file);

    if (stream == 0) {
#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
        printf("WC1: close of %d\n", file);
#endif
        return -1;
    }
    Ps1CloseStream(stream);
    return 0;
}

int Ps1Read(int file, void *buffer, unsigned int size)
{
    struct Ps1Stream *stream = Ps1DescriptorStream(file);

    return stream != 0 ? Ps1ReadStream(stream, buffer, (int)size) : -1;
}

int Ps1Write(int file, const void *buffer, unsigned int size)
{
    struct Ps1Stream *stream = Ps1DescriptorStream(file);

    return stream != 0 ? Ps1WriteStream(stream, buffer, (int)size) : -1;
}

long Ps1Seek(int file, long offset, int origin)
{
    struct Ps1Stream *stream = Ps1DescriptorStream(file);

    return stream != 0 ? Ps1SeekStream(stream, offset, origin) : -1;
}

long SdlFileLength(int file)
{
    struct Ps1Stream *stream = Ps1DescriptorStream(file);

    if (stream == 0)
        return -1;
    return stream->ram != 0 ? stream->ram->size : stream->size;
}

int Ps1Unlink(const char *path)
{
    char normalized[PS1_PATH_SIZE];
    Ps1RamFile *ram;

    if (!Ps1NormalizePath(path, normalized))
        return -1;
    ram = Ps1FindRamFile(normalized);
    if (ram == 0)
        return -1;
    free(ram->data);
    ram->data = 0;
    ram->path[0] = '\0';
    return 0;
}

/* The C streams. */
FILE *fopen(const char *path, const char *mode)
{
    int write = strchr(mode, 'w') != 0 || strchr(mode, 'a') != 0 ||
        strchr(mode, '+') != 0;
    struct Ps1Stream *stream;

    stream = Ps1OpenStream(path, write, mode[0] != 'r', mode[0] == 'w');
    if (stream != 0 && mode[0] == 'a')
        stream->position = stream->size;
    return stream;
}

int fclose(FILE *stream)
{
    if (stream == 0 || stream == &g_stPs1Console)
        return EOF;
    Ps1CloseStream(stream);
    return 0;
}

size_t fread(void *buffer, size_t size, size_t count, FILE *stream)
{
    int bytes;

    if (size == 0 || count == 0 || stream == &g_stPs1Console)
        return 0;
    bytes = Ps1ReadStream(stream, buffer, (int)(size * count));
    return bytes > 0 ? (size_t)bytes / size : 0;
}

size_t fwrite(const void *buffer, size_t size, size_t count, FILE *stream)
{
    int bytes;

    if (size == 0 || count == 0)
        return 0;
    if (stream == &g_stPs1Console) {
        const char *text = buffer;
        size_t index;

        for (index = 0; index < size * count; index++)
            putchar(text[index]);
        return count;
    }
    bytes = Ps1WriteStream(stream, buffer, (int)(size * count));
    return bytes > 0 ? (size_t)bytes / size : 0;
}

int fseek(FILE *stream, long offset, int origin)
{
    if (stream == &g_stPs1Console)
        return -1;
    return Ps1SeekStream(stream, offset, origin) < 0 ? -1 : 0;
}

long ftell(FILE *stream)
{
    return stream == &g_stPs1Console ? -1 : stream->position;
}

int fflush(FILE *stream)
{
    (void)stream;
    return 0;
}

int feof(FILE *stream)
{
    return stream == &g_stPs1Console || stream->position >= stream->size;
}

int fgetc(FILE *stream)
{
    unsigned char character;

    if (stream == &g_stPs1Console ||
        Ps1ReadStream(stream, &character, 1) != 1)
        return EOF;
    return character;
}

char *fgets(char *text, int size, FILE *stream)
{
    int character = EOF;
    int length = 0;

    while (length < size - 1 && (character = fgetc(stream)) != EOF) {
        text[length++] = character;
        if (character == '\n')
            break;
    }
    if (length == 0)
        return 0;
    text[length] = '\0';
    return text;
}

int fputc(int character, FILE *stream)
{
    unsigned char byte = character;

    return fwrite(&byte, 1, 1, stream) == 1 ? byte : EOF;
}

int fputs(const char *text, FILE *stream)
{
    size_t length = strlen(text);

    return fwrite(text, 1, length, stream) == length ? 0 : EOF;
}

int vfprintf(FILE *stream, const char *format, va_list arguments)
{
    char text[256];
    int length;

    length = vsnprintf(text, sizeof(text), format, arguments);
    if (length >= (int)sizeof(text))
        length = sizeof(text) - 1;
    if (length > 0)
        fwrite(text, 1, length, stream);
    return length;
}

int fprintf(FILE *stream, const char *format, ...)
{
    va_list arguments;
    int length;

    va_start(arguments, format);
    length = vfprintf(stream, format, arguments);
    va_end(arguments);
    return length;
}

/* The game scans only words: each %s takes the next one. */
int fscanf(FILE *stream, const char *format, ...)
{
    va_list arguments;
    int character;
    int words = 0;
    char *word;

    va_start(arguments, format);
    while ((format = strstr(format, "%s")) != 0) {
        format += 2;
        word = va_arg(arguments, char *);
        do {
            character = fgetc(stream);
        } while (character != EOF && isspace(character));
        if (character == EOF)
            break;
        do {
            *word++ = character;
            character = fgetc(stream);
        } while (character != EOF && !isspace(character));
        *word = '\0';
        words++;
    }
    va_end(arguments);
    return words != 0 ? words : EOF;
}

int remove(const char *path)
{
    return Ps1Unlink(path);
}

int rename(const char *from, const char *to)
{
    char source[PS1_PATH_SIZE];
    char destination[PS1_PATH_SIZE];
    Ps1RamFile *ram;

    if (!Ps1NormalizePath(from, source) ||
        !Ps1NormalizePath(to, destination))
        return -1;
    ram = Ps1FindRamFile(source);
    if (ram == 0)
        return -1;
    Ps1Unlink(to);
    strcpy(ram->path, destination);
    return 0;
}
