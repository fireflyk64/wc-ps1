/* The PlayStation port's entry, clock and timers, and the C runtime and
 * Win32 names the game calls that the console's SDK lacks. */
#include <psxapi.h>
#include <psxetc.h>
#include <psxgpu.h>
#include <hwregs_c.h>

#include "wc1.h"
#include "ps1/ps1.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* The stack sits at the top of the console's 2 MB; LZW decoding alone
 * keeps 20 KB of tables on it. */
#define PS1_RAM_END 0x80200000U
#define PS1_STACK_SIZE 0x14000U

extern char _end[];

int errno;

static volatile unsigned int g_nPs1VBlanks;

unsigned int Ps1Fields(void)
{
    return g_nPs1VBlanks;
}

static struct Ps1Timer {
    LPTIMECALLBACK callback;
    DWORD user;
    UINT period;
    UINT elapsed;
    UINT eventType;
} g_stPs1Timer;

/* In the vertical blank interrupt: the clock, and the game's frame timer,
 * whose callback only clears bFrameTickPendingFlag. */
static void Ps1VBlank(void)
{
    struct Ps1Timer *timer = &g_stPs1Timer;

    g_nPs1VBlanks++;
    Ps1SoundTick();
    if (timer->callback == 0)
        return;
    timer->elapsed += 17;
    if (timer->elapsed < timer->period)
        return;
    timer->elapsed = 0;
    timer->callback(1, 0, timer->user, 0, 0);
    if ((timer->eventType & 1) == 0)
        timer->callback = 0;
}

/* Milliseconds since the start, in steps of a 60 Hz field. */
unsigned int Ps1Ticks(void)
{
    return g_nPs1VBlanks * 50 / 3;
}

DWORD SdlGetTicks(void)
{
    return Ps1Ticks();
}

/* Scan lines since the start, 64 microseconds each, from the timer that
 * counts horizontal blanks (the SDK starts it for its own VSync): the
 * game's frame profile reads it. The
 * timer wraps every four seconds, so a longer gap between two readings
 * loses time. */
unsigned int Ps1ScanLines(void)
{
    static unsigned int total;
    static unsigned short previous;
    unsigned short now;

    now = (unsigned short)TIMER_VALUE(1);
    total += (unsigned short)(now - previous);
    previous = now;
    return total;
}

#ifdef PS1_BOT
void Ps1PrintMemoryClasses(void);
#endif

#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
/* The developer's frame rate, on the TTY every 32 frames. */
void Ps1NoteFrame(void)
{
    static unsigned int started;
    static int frames;
    unsigned int now = Ps1ScanLines();

    if (++frames == 32) {
        static unsigned int fields;

        /* The clock's interrupts beside the fields the line counter says
         * went by: fewer means some were lost. */
        printf("WC1: %u ms a frame, %u KB in use, %u of %u fields\n",
               (now - started) * 64 / 32000,
               (unsigned int)nGuardedAllocationBytes >> 10,
               g_nPs1VBlanks - fields, (now - started) * 2 / 525);
#ifdef PS1_BOT
        Ps1PrintMemoryClasses();
#endif
        frames = 0;
        started = now;
        fields = g_nPs1VBlanks;
    }
}
#endif

BOOL QueryPerformanceCounter(LARGE_INTEGER *counter)
{
    counter->QuadPart = Ps1ScanLines();
    return TRUE;
}

void SdlSleep(DWORD milliseconds)
{
    unsigned int until = Ps1Ticks() + milliseconds;

    while ((int)(until - Ps1Ticks()) > 0)
        VSync(0);
}

void SDL_Delay(Uint32 milliseconds)
{
    SdlSleep(milliseconds);
}

UINT timeSetEvent(UINT delay, UINT resolution, LPTIMECALLBACK callback,
                  DWORD user, UINT eventType)
{
    (void)resolution;
    g_stPs1Timer.callback = 0;
    g_stPs1Timer.user = user;
    g_stPs1Timer.period = delay;
    g_stPs1Timer.elapsed = 0;
    g_stPs1Timer.eventType = eventType;
    g_stPs1Timer.callback = callback;
    return 1;
}

UINT timeKillEvent(UINT timerId)
{
    (void)timerId;
    g_stPs1Timer.callback = 0;
    return 0;
}

/* The console runs one thread: nothing to guard, and nothing waits. */
void InitializeCriticalSection(CRITICAL_SECTION *criticalSection)
{
    criticalSection->mutex = 0;
}

void DeleteCriticalSection(CRITICAL_SECTION *criticalSection)
{
    (void)criticalSection;
}

#undef EnterCriticalSection
#undef LeaveCriticalSection
void SdlEnterCriticalSection(CRITICAL_SECTION *criticalSection)
{
    (void)criticalSection;
}

void SdlLeaveCriticalSection(CRITICAL_SECTION *criticalSection)
{
    (void)criticalSection;
}

HANDLE CreateThread(LPVOID attributes, size_t stackSize,
                    LPTHREAD_START_ROUTINE startRoutine, LPVOID parameter,
                    DWORD creationFlags, DWORD *threadId)
{
    (void)attributes;
    (void)stackSize;
    (void)startRoutine;
    (void)parameter;
    (void)creationFlags;
    (void)threadId;
    return 0;
}

HANDLE GetCurrentThread(void)
{
    return 0;
}

BOOL SetThreadPriority(HANDLE thread, int priority)
{
    (void)thread;
    (void)priority;
    return TRUE;
}

HANDLE CreateEventA(LPVOID security, BOOL manualReset, BOOL initialState,
                    const char *name)
{
    (void)security;
    (void)manualReset;
    (void)initialState;
    (void)name;
    return (HANDLE)1;
}

BOOL SetEvent(HANDLE event)
{
    (void)event;
    return TRUE;
}

BOOL ResetEvent(HANDLE event)
{
    (void)event;
    return TRUE;
}

DWORD WaitForSingleObject(HANDLE handle, DWORD milliseconds)
{
    (void)handle;
    (void)milliseconds;
    return WAIT_OBJECT_0;
}

BOOL CloseHandle(HANDLE handle)
{
    (void)handle;
    return TRUE;
}

HANDLE CreateFileA(const char *path, DWORD desiredAccess, DWORD shareMode,
                   LPVOID security, DWORD creationDisposition,
                   DWORD flags, HANDLE templateFile)
{
    (void)path;
    (void)desiredAccess;
    (void)shareMode;
    (void)security;
    (void)creationDisposition;
    (void)flags;
    (void)templateFile;
    return INVALID_HANDLE_VALUE;
}

BOOL DeviceIoControl(HANDLE device, DWORD controlCode, LPVOID input,
                     DWORD inputBytes, LPVOID output, DWORD outputBytes,
                     DWORD *returnedBytes, LPVOID overlapped)
{
    (void)device;
    (void)controlCode;
    (void)input;
    (void)inputBytes;
    (void)output;
    (void)outputBytes;
    (void)overlapped;
    if (returnedBytes != 0)
        *returnedBytes = 0;
    return FALSE;
}

UINT GetDriveTypeA(const char *root)
{
    (void)root;
    return 0;
}

BOOL GetVolumeInformationA(const char *root, char *volume,
                           DWORD volumeSize, DWORD *serial,
                           DWORD *maximumComponentLength, DWORD *flags,
                           char *filesystem, DWORD filesystemSize)
{
    (void)root;
    (void)volume;
    (void)volumeSize;
    (void)serial;
    (void)maximumComponentLength;
    (void)flags;
    (void)filesystem;
    (void)filesystemSize;
    return FALSE;
}

BOOL TextOutA(HDC dc, int x, int y, const char *text, int length)
{
    (void)dc;
    (void)x;
    (void)y;
    (void)text;
    (void)length;
    return TRUE;
}

/* The console keeps no settings: the game takes its defaults. */
DWORD RegOpenKeyExA(HKEY root, const char *subkey, DWORD options,
                    DWORD access, HKEY *result)
{
    (void)root;
    (void)subkey;
    (void)options;
    (void)access;
    (void)result;
    return ERROR_FILE_NOT_FOUND;
}

DWORD RegCloseKey(HKEY key)
{
    (void)key;
    return ERROR_SUCCESS;
}

DWORD RegQueryValueExA(HKEY key, const char *name, DWORD *reserved,
                       DWORD *type, BYTE *data, DWORD *size)
{
    (void)key;
    (void)name;
    (void)reserved;
    (void)type;
    (void)data;
    (void)size;
    return ERROR_FILE_NOT_FOUND;
}

DWORD RegSetValueExA(HKEY key, const char *name, DWORD reserved,
                     DWORD type, const BYTE *data, DWORD size)
{
    (void)key;
    (void)name;
    (void)reserved;
    (void)type;
    (void)data;
    (void)size;
    return ERROR_FILE_NOT_FOUND;
}

int MessageBoxA(HWND window, const char *text, const char *title, UINT type)
{
    (void)window;
    printf("%s: %s\n", title, text);
    Ps1ShowText(text);
    return (type & MB_OKCANCEL) != 0 ? IDCANCEL : IDOK;
}

void SdlOutputDebugString(const char *text)
{
    (void)text;
}

const char *SDL_GetError(void)
{
    return "";
}

void SDL_SetWindowSize(SDL_Window *window, int width, int height)
{
    (void)window;
    (void)width;
    (void)height;
}

/* The end of the game: say why and stop, as the console has nowhere to
 * return to. */
void Ps1Fatal(const char *text)
{
    printf("WC1: %s\n", text);
    Ps1ShowText(text);
    for (;;)
        VSync(0);
}

void exit(int status)
{
    char text[32];

    sprintf(text, "The game ended (%d).", status);
    Ps1Fatal(text);
}

/* The SDK copies and fills a byte at a time, and the console's memory is
 * slow: the game's frames move by words here. The link puts these in the
 * SDK's place. */
void *__wrap_memcpy(void *destination, const void *source, size_t size)
{
    unsigned char *to = destination;
    const unsigned char *from = source;

    if (size >= 16 && (((unsigned int)to ^ (unsigned int)from) & 3) == 0) {
        while (((unsigned int)to & 3) != 0) {
            *to++ = *from++;
            size--;
        }
        for (; size >= 16; size -= 16) {
            unsigned int a = ((const unsigned int *)from)[0];
            unsigned int b = ((const unsigned int *)from)[1];
            unsigned int c = ((const unsigned int *)from)[2];
            unsigned int d = ((const unsigned int *)from)[3];

            ((unsigned int *)to)[0] = a;
            ((unsigned int *)to)[1] = b;
            ((unsigned int *)to)[2] = c;
            ((unsigned int *)to)[3] = d;
            to += 16;
            from += 16;
        }
    }
    while (size-- != 0)
        *to++ = *from++;
    return destination;
}

void *__wrap_memset(void *destination, int value, size_t size)
{
    unsigned char *to = destination;
    unsigned int word = (unsigned char)value * 0x01010101U;

    if (size >= 16) {
        while (((unsigned int)to & 3) != 0) {
            *to++ = (unsigned char)value;
            size--;
        }
        for (; size >= 16; size -= 16) {
            ((unsigned int *)to)[0] = word;
            ((unsigned int *)to)[1] = word;
            ((unsigned int *)to)[2] = word;
            ((unsigned int *)to)[3] = word;
            to += 16;
        }
    }
    while (size-- != 0)
        *to++ = (unsigned char)value;
    return destination;
}

/* The SDK's strchr and strrchr do not find the terminator, as C's do and
 * LoadWingCmdrCfgFile needs; the link puts these in their place. */
char *__wrap_strchr(const char *text, int character)
{
    for (;; text++) {
        if (*text == (char)character)
            return (char *)text;
        if (*text == '\0')
            return 0;
    }
}

char *__wrap_strrchr(const char *text, int character)
{
    const char *found = 0;

    for (;; text++) {
        if (*text == (char)character)
            found = text;
        if (*text == '\0')
            return (char *)found;
    }
}

static unsigned int g_nPs1RandomSeed = 1;

/* Visual C++ 4's rand, whose range the game's arithmetic counts on. */
int Ps1Random(void)
{
    g_nPs1RandomSeed = g_nPs1RandomSeed * 214013U + 2531011U;
    return (g_nPs1RandomSeed >> 16) & 0x7fff;
}

void Ps1SeedRandom(unsigned int seed)
{
    g_nPs1RandomSeed = seed;
}

int atoi(const char *text)
{
    return (int)strtol(text, 0, 10);
}

long atol(const char *text)
{
    return strtol(text, 0, 10);
}

time_t time(time_t *result)
{
    time_t now = (time_t)(Ps1Ticks() / 1000);

    if (result != 0)
        *result = now;
    return now;
}

static char *Ps1UnsignedText(unsigned long value, char *text, int radix,
                             int negative)
{
    char digits[34];
    int count = 0;
    char *cursor = text;

    if (radix != 10 && radix != 16) {
        text[0] = '\0';
        return text;
    }
    do {
        digits[count++] = "0123456789abcdef"[value % (unsigned int)radix];
        value /= (unsigned int)radix;
    } while (value != 0);
    if (negative)
        *cursor++ = '-';
    while (count != 0)
        *cursor++ = digits[--count];
    *cursor = '\0';
    return text;
}

char *SdlLtoa(long value, char *text, int radix)
{
    if (radix == 10 && value < 0)
        return Ps1UnsignedText(0UL - (unsigned long)value, text, radix, 1);
    return Ps1UnsignedText((unsigned long)value, text, radix, 0);
}

char *SdlItoa(int value, char *text, int radix)
{
    return SdlLtoa(value, text, radix);
}

char *SdlUltoa(unsigned long value, char *text, int radix)
{
    return Ps1UnsignedText(value, text, radix, 0);
}

char *SdlStrupr(char *text)
{
    char *cursor;

    for (cursor = text; *cursor != '\0'; cursor++)
        *cursor = toupper((unsigned char)*cursor);
    return text;
}

int SDL_strcasecmp(const char *left, const char *right)
{
    int difference;

    do {
        difference = tolower((unsigned char)*left) -
            tolower((unsigned char)*right);
    } while (difference == 0 && *left++ != '\0' && *right++ != '\0');
    return difference;
}

size_t SDL_strlcpy(char *destination, const char *source, size_t size)
{
    size_t length = strlen(source);

    if (size != 0) {
        size_t copied = length < size - 1 ? length : size - 1;

        memcpy(destination, source, copied);
        destination[copied] = '\0';
    }
    return length;
}

int SDL_snprintf(char *text, size_t size, const char *format, ...)
{
    va_list arguments;
    int length;

    va_start(arguments, format);
    length = vsnprintf(text, size, format, arguments);
    va_end(arguments);
    return length;
}

Uint32 SDL_crc32(Uint32 crc, const void *data, size_t length)
{
    static Uint32 table[256];
    const unsigned char *bytes = data;
    Uint32 value;
    int bit;
    int index;

    if (table[1] == 0) {
        for (index = 0; index < 256; index++) {
            value = index;
            for (bit = 0; bit < 8; bit++)
                value = (value >> 1) ^ ((value & 1) ? 0xedb88320U : 0);
            table[index] = value;
        }
    }
    crc = ~crc;
    while (length-- != 0)
        crc = table[(crc ^ *bytes++) & 0xff] ^ (crc >> 8);
    return ~crc;
}

/* Each allocation has its size, for the game's memory figures, and its
 * place in the list of them all in front of it. */
typedef struct Ps1Block {
    unsigned int size;
    unsigned int reserved; /* keeps the block on an 8-byte boundary */
    struct Ps1Block *previous;
    struct Ps1Block *next;
} Ps1Block;

static Ps1Block *g_pPs1Blocks;

#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
/* What the memory went to: the allocations by size, largest first. */
static void Ps1PrintBlocks(void)
{
    unsigned int ceiling = 0xffffffff;
    int line;
    static const unsigned int limits[7] = {
        256, 1024, 4096, 8192, 16384, 65536, 0xffffffff
    };
    unsigned int floor = 0;
    int size;

    for (size = 0; size < 7; size++) {
        const Ps1Block *block;
        unsigned int count = 0;
        unsigned int total = 0;

        for (block = g_pPs1Blocks; block != 0; block = block->next) {
            if (block->size >= floor && block->size < limits[size]) {
                count++;
                total += block->size;
            }
        }
        printf("WC1: under %u: %u blocks, %u KB\n", limits[size], count,
               total >> 10);
        floor = limits[size];
    }

    for (line = 0; line < 6; line++) {
        const Ps1Block *block;
        unsigned int largest = 0;
        unsigned int count = 0;

        for (block = g_pPs1Blocks; block != 0; block = block->next) {
            if (block->size < ceiling && block->size > largest)
                largest = block->size;
        }
        if (largest == 0)
            break;
        for (block = g_pPs1Blocks; block != 0; block = block->next) {
            if (block->size == largest)
                count++;
        }
        printf("WC1: %u of %u bytes\n", count, largest);
        ceiling = largest;
    }
}
#endif

#ifdef PS1_BOT
/* The test pilot's line on where the memory is: blocks and KB under
 * 1 KB, 4 KB, 16 KB and above. */
void Ps1PrintMemoryClasses(void)
{
    static const unsigned int limits[4] = { 1024, 4096, 16384, 0xffffffff };
    unsigned int counts[4] = { 0, 0, 0, 0 };
    unsigned int totals[4] = { 0, 0, 0, 0 };
    const Ps1Block *block;

    for (block = g_pPs1Blocks; block != 0; block = block->next) {
        int size = 0;

        while (block->size >= limits[size])
            size++;
        counts[size]++;
        totals[size] += block->size;
    }
    printf("WC1 MEM: %u/%u %u/%u %u/%u %u/%u\n",
           counts[0], totals[0] >> 10, counts[1], totals[1] >> 10,
           counts[2], totals[2] >> 10, counts[3], totals[3] >> 10);
}
#endif

#if defined(SDL_PORT_LEGACY_DEBUG_OUTPUT) && defined(PS1_BOT)
extern char __text_start[];
extern char __CTOR_LIST__[];

/* A test build says who asks for each large block: the return addresses
 * on the stack above the allocator, for addr2line. */
static void Ps1PrintLargeAllocation(unsigned int size)
{
    unsigned int *stack = (unsigned int *)__builtin_frame_address(0);
    int found = 0;
    int word;

    printf("WC1 BIG: %u", size);
    for (word = 0; word < 160 && found < 7; word++) {
        unsigned int value = stack[word];

        if (value >= (unsigned int)__text_start &&
            value < (unsigned int)__CTOR_LIST__ && (value & 3) == 0 &&
            ((unsigned int *)value)[-2] >> 26 == 3) {
            printf(" %x", value);
            found++;
        }
    }
    printf("\n");
}
#endif

void *Ps1AllocateMemory(unsigned int size)
{
    Ps1Block *block = malloc(size + sizeof(Ps1Block));

#if defined(SDL_PORT_LEGACY_DEBUG_OUTPUT) && defined(PS1_BOT)
    if (size >= 0x6000)
        Ps1PrintLargeAllocation(size);
#endif

    if (block == 0) {
        char text[64];

#ifdef SDL_PORT_LEGACY_DEBUG_OUTPUT
        Ps1PrintBlocks();
#endif

        sprintf(text, "Out of memory: %u bytes, %u in use.", size,
                (unsigned int)nGuardedAllocationBytes);
        Ps1Fatal(text);
    }
    block->size = size;
    block->previous = 0;
    block->next = g_pPs1Blocks;
    if (g_pPs1Blocks != 0)
        g_pPs1Blocks->previous = block;
    g_pPs1Blocks = block;
    memset(block + 1, 0, size);
    nGuardedAllocationTotalBytes += size;
    nGuardedAllocationBytes += size;
    if (nGuardedAllocationPeakBytes < nGuardedAllocationBytes)
        nGuardedAllocationPeakBytes = nGuardedAllocationBytes;
    return block + 1;
}

static Ps1Block *Ps1FindBlock(const void *memory)
{
    Ps1Block *block;

    if (((unsigned int)memory & 3) != 0)
        return 0;
    for (block = g_pPs1Blocks; block != 0; block = block->next) {
        if ((const void *)(block + 1) == memory)
            return block;
    }
    return 0;
}

int Ps1MemorySize(const void *memory)
{
    const Ps1Block *block = Ps1FindBlock(memory);

    return block != 0 ? (int)block->size : -1;
}

void Ps1FreeMemory(void *memory)
{
    Ps1Block *block = (Ps1Block *)memory - 1;

    if (memory == 0)
        return;
    if (block->previous != 0)
        block->previous->next = block->next;
    else
        g_pPs1Blocks = block->next;
    if (block->next != 0)
        block->next->previous = block->previous;
    nGuardedAllocationBytes -= block->size;
    free(block);
}

/* C++ allocation for the game's three C++ units. */
void *Ps1OperatorNew(size_t size) __asm__("_Znwj");
void *Ps1OperatorNewArray(size_t size) __asm__("_Znaj");
void Ps1OperatorDelete(void *memory) __asm__("_ZdlPv");
void Ps1OperatorDeleteArray(void *memory) __asm__("_ZdaPv");
void Ps1OperatorDeleteSized(void *memory, size_t size) __asm__("_ZdlPvj");

void *Ps1OperatorNew(size_t size)
{
    return malloc(size);
}

void *Ps1OperatorNewArray(size_t size)
{
    return malloc(size);
}

void Ps1OperatorDelete(void *memory)
{
    free(memory);
}

void Ps1OperatorDeleteArray(void *memory)
{
    free(memory);
}

void Ps1OperatorDeleteSized(void *memory, size_t size)
{
    (void)size;
    free(memory);
}


/* The words of ARGS.TXT at the disc's root, when it has one, are the
 * game's command line: "Origin l m0 s1" starts in the first mission.
 * LoadWingCmdrCfgFile takes them after a program name and leaves the last
 * one out of its count, so a spare one follows them. */
int Ps1ReadArguments(char **arguments, char *program)
{
    char *text;
    char *cursor;
    int count = 1;
    int size;

    arguments[0] = program;
    text = (char *)Ps1LoadFile("\\ARGS.TXT", &size);
    if (text != 0) {
        cursor = text;
        while (count <= PS1_MAXIMUM_ARGUMENTS && cursor < text + size) {
            while (cursor < text + size && isspace((unsigned char)*cursor))
                cursor++;
            if (cursor >= text + size)
                break;
            arguments[count++] = cursor;
            while (cursor < text + size && !isspace((unsigned char)*cursor))
                cursor++;
            if (cursor < text + size)
                *cursor++ = '\0';
            else
                text[size - 1] = '\0';
        }
    }
    arguments[count++] = "-";
    return count - 1;
}

int main(int argumentCount, const char **arguments)
{
    (void)argumentCount;
    (void)arguments;
    InitHeap(_end, PS1_RAM_END - PS1_STACK_SIZE - (unsigned int)_end);
    Ps1InitializeVideo();
    VSyncCallback(Ps1VBlank);
    Ps1InitializeCard();
    Ps1InitializePads();
    Ps1InitializeFiles();
    Ps1InitializeSound();
    Ps1InitializeSplit();
    printf("WC1: %u KB of heap\n",
           (PS1_RAM_END - PS1_STACK_SIZE - (unsigned int)_end) >> 10);

    Ps1RunGame();
    Ps1Fatal("The game ended.");
    return 0;
}
