/* The PlayStation port's entry, clock and timers, and the C runtime and
 * Win32 names the game calls that the console's SDK lacks. */
#include <psxapi.h>
#include <psxetc.h>
#include <psxgpu.h>
#include <hwregs_c.h>

#include "wc1.h"
#include "ps1/ps1.h"
#include "ps1/memory.h"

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
#ifdef PS1_BOT
    Ps1CheckKernel();
#endif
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

/* The steady clock of a test (seed=N on the disc's line): it moves by a
 * frame's time at each frame shown, and by a little at each reading so
 * that a wait for a time to come ends. Nothing of it is the console's
 * time, so nothing in a flight depends on how long a frame took. */
#ifdef PS1_WC2
#define PS1_STEADY_FRAME 66667U     /* microseconds: four fields */
#else
#define PS1_STEADY_FRAME 50000U     /* three fields */
#endif
#define PS1_STEADY_READING 50U
static unsigned int g_nPs1SteadyClock;

void Ps1SteadyFrame(void)
{
    g_nPs1SteadyClock += PS1_STEADY_FRAME;
}

/* Milliseconds since the start, in steps of a 60 Hz field. */
unsigned int Ps1Ticks(void)
{
    extern int g_bPs1Seeded;

    if (g_bPs1Seeded) {
        g_nPs1SteadyClock += PS1_STEADY_READING;
        return g_nPs1SteadyClock / 1000;
    }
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
        Ps1PrintOddAccesses();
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

time_t time(time_t *result)
{
    extern int g_nPs1Seed, g_bPs1Seeded;
    time_t now = g_bPs1Seeded ? (time_t)g_nPs1Seed
        : (time_t)(Ps1Ticks() / 1000);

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
    unsigned int mark; /* Ps1BlockMark while the block is allocated */
    struct Ps1Block *previous;
    struct Ps1Block *next;
} Ps1Block;

static Ps1Block *g_pPs1Blocks;

static unsigned int Ps1BlockMark(const Ps1Block *block)
{
    return (unsigned int)block ^ 0x57433153U;
}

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

/* A test build says who asks for each large block, its size in hex, and
 * who frees what is not a block: the return addresses on the stack above
 * the allocator, for addr2line. */
static void Ps1PrintCallers(const char *what, unsigned int value0)
{
    unsigned int *stack = (unsigned int *)__builtin_frame_address(0);
    int found = 0;
    int word;

    printf("WC1 %s: %x", what, value0);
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

__attribute__((weak)) int Ps1ReclaimMemory(void)
{
    return 0;
}

/* What the port and the SDK allocate for themselves, and the game's few
 * plain mallocs, get the same second chance as the game's own blocks. */
void *__real_malloc(size_t size);

void *__wrap_malloc(size_t size)
{
    void *memory;

    do {
        memory = __real_malloc(size);
    } while (memory == 0 && Ps1ReclaimMemory());
    return memory;
}

int Ps1CanAllocate(unsigned int size)
{
    void *memory = __real_malloc(size + sizeof(Ps1Block));

    free(memory);
    return memory != 0;
}

/* The spare block, for one large allocation at a time. */
static int g_bPs1SpareTaken;

static Ps1Block *Ps1TakeSpare(unsigned int size)
{
    if (g_abPs1Spare == 0 || g_bPs1SpareTaken || size > PS1_SPARE_BYTES ||
        size < PS1_SPARE_BYTES / 4)
        return 0;
    g_bPs1SpareTaken = 1;
#ifdef PS1_BOT
    printf("WC1 SPARE: %u bytes\n", size);
#endif
    return (Ps1Block *)g_abPs1Spare;
}

void *Ps1AllocateMemory(unsigned int size)
{
    Ps1Block *block = __real_malloc(size + sizeof(Ps1Block));

    if (block == 0)
        block = Ps1TakeSpare(size);
    if (block == 0)
        block = malloc(size + sizeof(Ps1Block));

#if defined(SDL_PORT_LEGACY_DEBUG_OUTPUT) && defined(PS1_BOT)
    if (size >= 0x6000)
        Ps1PrintCallers("BIG", size);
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
    block->mark = Ps1BlockMark(block);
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

/* The block that MEMORY is, or 0 when it is not an allocated one. */
static Ps1Block *Ps1FindBlock(const void *memory)
{
    Ps1Block *block = (Ps1Block *)memory - 1;

    if (((unsigned int)memory & 7) != 0 ||
        ((char *)block < _end && block != (Ps1Block *)g_abPs1Spare) ||
        (unsigned int)memory >= PS1_RAM_END - PS1_STACK_SIZE ||
        block->mark != Ps1BlockMark(block))
        return 0;
    return block;
}

int Ps1MemorySize(const void *memory)
{
    const Ps1Block *block = Ps1FindBlock(memory);

    return block != 0 ? (int)block->size : -1;
}

/* The game's own debug heap looks a block up in its list before it frees
 * it, and passes over one that is not there, so a mistake costs a PC a
 * leak at most. The same here, by the block's mark: without it, a pointer
 * from elsewhere had the list's links written through whatever lay before
 * it. The mistakes that are known are put right where they are made
 * (wc2/interpose.c), and a test build prints any other. */
void Ps1FreeMemory(void *memory)
{
    Ps1Block *block = Ps1FindBlock(memory);

    if (block == 0) {
#if defined(SDL_PORT_LEGACY_DEBUG_OUTPUT) && defined(PS1_BOT)
        if (memory != 0)
            Ps1PrintCallers(Ps1FindBlock((char *)memory - 12) != 0 ?
                            "FREE (tagged)" : "FREE", (unsigned int)memory);
#endif
        return;
    }
    block->mark = 0;
    if (block->previous != 0)
        block->previous->next = block->next;
    else
        g_pPs1Blocks = block->next;
    if (block->next != 0)
        block->next->previous = block->previous;
    nGuardedAllocationBytes -= block->size;
    if (block == (Ps1Block *)g_abPs1Spare)
        g_bPs1SpareTaken = 0;
    else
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


int main(int argumentCount, const char **arguments)
{
    (void)argumentCount;
    (void)arguments;
    InitHeap(_end, PS1_RAM_END - PS1_STACK_SIZE - (unsigned int)_end);
    Ps1InitializeExceptions();
    Ps1InitializeVideo();
    VSyncCallback(Ps1VBlank);
    {
        /* (the library's own wait for a vertical blank: idle as the
         * rest of the waits are, files.c) */
        void Ps1Rest(void);

        VSyncHaltFunction(Ps1Rest);
    }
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
