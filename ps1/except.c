/* What the console does when the processor refuses an instruction.
 *
 * The games were written for processors that read a 16- or 32-bit word at
 * any address. The console's stops at one that is not a multiple of the
 * word's size, and the BIOS's answer to that is to hang. Here such an
 * access is done a byte at a time and the game goes on, as it would on a
 * PC. Each costs some two hundred instructions, so the ones the games make
 * often are read by bytes in the port's own copies of those functions
 * (interpose.c); a test build prints where the rest are.
 *
 * Anything else the processor refuses, a wild jump or pointer, is a fault
 * in the program: the screen says where instead of freezing. */
#include <psxapi.h>

#include "ps1/ps1.h"

#include <stdio.h>
#include <string.h>

typedef struct Ps1Exception {
    unsigned int registers[32]; /* by number; 0, k0 and k1 are not used */
    unsigned int hi;
    unsigned int lo;
    unsigned int status;
    unsigned int cause;
    unsigned int epc;
    unsigned int badAddress;
} Ps1Exception;

#define PS1_CAUSE_LOAD_ADDRESS 4
#define PS1_CAUSE_STORE_ADDRESS 5
#define PS1_RAM_BYTES 0x200000U
#define PS1_KERNEL_BYTES 0x10000U

/* The processor comes to 0x80000080 for each exception. The BIOS has four
 * instructions there, a jump to its handler, which Ps1OldVector gets a
 * copy of: interrupts and system calls still go that way. The rest save
 * the registers and call Ps1HandleException on a stack of their own. Only
 * k0 is free to use. */
extern unsigned int Ps1ExceptionEntry[];
extern unsigned int Ps1OldVector[4];
Ps1Exception g_stPs1Exception;
unsigned int g_anPs1ExceptionStack[512] __attribute__((aligned(8)));

__asm__(
"    .section .text.Ps1ExceptionEntry,\"ax\",@progbits\n"
"    .set push\n"
"    .set noreorder\n"
"    .set noat\n"
"    .globl Ps1ExceptionEntry\n"
"    .globl Ps1OldVector\n"
"Ps1ExceptionEntry:\n"
"    mfc0  $26, $13\n"
"    nop\n"
"    andi  $26, $26, 0x7c\n"
"    beqz  $26, Ps1OldVector\n"
"    xori  $26, $26, 0x20\n"
"    beqz  $26, Ps1OldVector\n"
"    nop\n"
"    lui   $26, %hi(g_stPs1Exception)\n"
"    addiu $26, $26, %lo(g_stPs1Exception)\n"
"    sw    $1, 4($26)\n"
"    sw    $2, 8($26)\n"
"    sw    $3, 12($26)\n"
"    sw    $4, 16($26)\n"
"    sw    $5, 20($26)\n"
"    sw    $6, 24($26)\n"
"    sw    $7, 28($26)\n"
"    sw    $8, 32($26)\n"
"    sw    $9, 36($26)\n"
"    sw    $10, 40($26)\n"
"    sw    $11, 44($26)\n"
"    sw    $12, 48($26)\n"
"    sw    $13, 52($26)\n"
"    sw    $14, 56($26)\n"
"    sw    $15, 60($26)\n"
"    sw    $16, 64($26)\n"
"    sw    $17, 68($26)\n"
"    sw    $18, 72($26)\n"
"    sw    $19, 76($26)\n"
"    sw    $20, 80($26)\n"
"    sw    $21, 84($26)\n"
"    sw    $22, 88($26)\n"
"    sw    $23, 92($26)\n"
"    sw    $24, 96($26)\n"
"    sw    $25, 100($26)\n"
"    sw    $28, 112($26)\n"
"    sw    $29, 116($26)\n"
"    sw    $30, 120($26)\n"
"    sw    $31, 124($26)\n"
"    mfhi  $2\n"
"    mflo  $3\n"
"    sw    $2, 128($26)\n"
"    sw    $3, 132($26)\n"
"    mfc0  $2, $12\n"
"    mfc0  $3, $13\n"
"    mfc0  $4, $14\n"
"    mfc0  $5, $8\n"
"    nop\n"
"    sw    $2, 136($26)\n"
"    sw    $3, 140($26)\n"
"    sw    $4, 144($26)\n"
"    sw    $5, 148($26)\n"
"    lui   $29, %hi(g_anPs1ExceptionStack + 2024)\n"
"    addiu $29, $29, %lo(g_anPs1ExceptionStack + 2024)\n"
"    jal   Ps1HandleException\n"
"    move  $4, $26\n"
"    lui   $26, %hi(g_stPs1Exception)\n"
"    addiu $26, $26, %lo(g_stPs1Exception)\n"
"    lw    $2, 128($26)\n"
"    lw    $3, 132($26)\n"
"    nop\n"
"    mthi  $2\n"
"    mtlo  $3\n"
"    lw    $1, 4($26)\n"
"    lw    $2, 8($26)\n"
"    lw    $3, 12($26)\n"
"    lw    $4, 16($26)\n"
"    lw    $5, 20($26)\n"
"    lw    $6, 24($26)\n"
"    lw    $7, 28($26)\n"
"    lw    $8, 32($26)\n"
"    lw    $9, 36($26)\n"
"    lw    $10, 40($26)\n"
"    lw    $11, 44($26)\n"
"    lw    $12, 48($26)\n"
"    lw    $13, 52($26)\n"
"    lw    $14, 56($26)\n"
"    lw    $15, 60($26)\n"
"    lw    $16, 64($26)\n"
"    lw    $17, 68($26)\n"
"    lw    $18, 72($26)\n"
"    lw    $19, 76($26)\n"
"    lw    $20, 80($26)\n"
"    lw    $21, 84($26)\n"
"    lw    $22, 88($26)\n"
"    lw    $23, 92($26)\n"
"    lw    $24, 96($26)\n"
"    lw    $25, 100($26)\n"
"    lw    $28, 112($26)\n"
"    lw    $29, 116($26)\n"
"    lw    $30, 120($26)\n"
"    lw    $31, 124($26)\n"
"    lw    $26, 144($26)\n"
"    nop\n"
"    jr    $26\n"
"    rfe\n"
"Ps1OldVector:\n"
"    nop\n"
"    nop\n"
"    nop\n"
"    nop\n"
"    .set pop\n"
"    .previous\n");

#ifdef PS1_BOT
/* A test build's list of the places that read or write at odd addresses,
 * and how often. */
#define PS1_ODD_PLACES 128
static struct Ps1OddPlace {
    unsigned int address;
    unsigned int count;
    unsigned int reported;
} g_aPs1OddPlaces[PS1_ODD_PLACES];

static void Ps1NoteOddAccess(unsigned int address)
{
    int index;

    for (index = 0; index < PS1_ODD_PLACES; index++) {
        struct Ps1OddPlace *place = &g_aPs1OddPlaces[index];

        if (place->count == 0)
            place->address = address;
        if (place->address == address) {
            place->count++;
            return;
        }
    }
}

/* From the main program, where printing is safe: the new places, and
 * those that have grown tenfold. */
void Ps1PrintOddAccesses(void)
{
    int index;

    for (index = 0; index < PS1_ODD_PLACES; index++) {
        struct Ps1OddPlace *place = &g_aPs1OddPlaces[index];

        if (place->count == 0)
            break;
        if (place->reported != 0 && place->count < place->reported * 10)
            continue;
        place->reported = place->count;
        printf("WC1 ODD: %x %u times\n", place->address, place->count);
    }
}
#endif

#ifdef PS1_BOT
/* A store through a null pointer lands in the kernel's memory, and stops
 * the console only later. A test build looks each field at the kernel's
 * jump tables, which nothing changes once the program runs, and says
 * where the program was. */
#define PS1_KERNEL_TABLE ((volatile unsigned int *)0x80000080)
#define PS1_KERNEL_WORDS 0x120
static unsigned int g_anPs1KernelTable[PS1_KERNEL_WORDS];
static int g_bPs1KernelKept;

void Ps1CheckKernel(void)
{
    int index;

    for (index = 0; index < PS1_KERNEL_WORDS; index++) {
        unsigned int now = PS1_KERNEL_TABLE[index];

        /* 0x100 to 0x17f are the kernel's variables. */
        if (index >= 0x20 && index < 0x40)
            continue;
        if (g_bPs1KernelKept && g_anPs1KernelTable[index] != now) {
            const unsigned int *thread =
                **(const unsigned int ***)0x80000108;

            printf("WC1 KERNEL: %x was %x, now %x, program at %x from %x\n",
                   0x80 + index * 4, g_anPs1KernelTable[index], now,
                   thread[34], thread[2 + 31]);
        }
        g_anPs1KernelTable[index] = now;
    }
    g_bPs1KernelKept = 1;
}
#endif

/* Whether SIZE bytes at ADDRESS are the console's memory, its kernel's
 * part aside, or the scratchpad. */
static int Ps1IsMemory(unsigned int address, unsigned int size)
{
    unsigned int offset = address & 0x1fffffff;
    unsigned int segment = address >> 29;

    if (segment != 0 && segment != 4 && segment != 5)
        return 0;
    if (offset >= 0x1f800000)
        return offset + size <= 0x1f800400;
    return offset >= PS1_KERNEL_BYTES && offset + size <= PS1_RAM_BYTES;
}

/* Where the branch INSTRUCTION at ADDRESS goes. Its own link register is
 * already written. */
static unsigned int Ps1BranchTarget(const Ps1Exception *exception,
                                    unsigned int address,
                                    unsigned int instruction)
{
    int left = (int)exception->registers[(instruction >> 21) & 31];
    int right = (int)exception->registers[(instruction >> 16) & 31];
    int taken;

    switch (instruction >> 26) {
    case 0: /* jr, jalr */
        return (unsigned int)left;
    case 1: /* bltz, bgez and those that link */
        taken = ((instruction >> 16) & 1) != 0 ? left >= 0 : left < 0;
        break;
    case 2: /* j */
    case 3: /* jal */
        return ((address + 4) & 0xf0000000) | (instruction & 0x3ffffff) << 2;
    case 4:
        taken = left == right;
        break;
    case 5:
        taken = left != right;
        break;
    case 6:
        taken = left <= 0;
        break;
    default:
        taken = left > 0;
        break;
    }
    return taken ? address + 4 + ((int)(short)instruction << 2)
                 : address + 8;
}

/* Does the load or store that stopped at an odd address, and steps over
 * it. Returns 0 when it is something else. */
static int Ps1DoOddAccess(Ps1Exception *exception)
{
    int delayed = (int)exception->cause < 0;
    unsigned int place = exception->epc + (delayed ? 4 : 0);
    unsigned int instruction;
    unsigned int address;
    unsigned int value;
    unsigned int *reg;
    unsigned char *bytes;

    if ((exception->epc & 3) != 0 || !Ps1IsMemory(exception->epc, 8))
        return 0;
    instruction = *(const unsigned int *)place;
    address = exception->registers[(instruction >> 21) & 31] +
        (int)(short)instruction;
    if (!Ps1IsMemory(address, 4))
        return 0;
    bytes = (unsigned char *)address;
    reg = &exception->registers[(instruction >> 16) & 31];
    value = *reg;
    switch (instruction >> 26) {
    case 0x21: /* lh */
        value = (int)(signed char)bytes[1] << 8 | bytes[0];
        break;
    case 0x25: /* lhu */
        value = bytes[1] << 8 | bytes[0];
        break;
    case 0x23: /* lw */
        value = (unsigned int)bytes[3] << 24 | bytes[2] << 16 |
            bytes[1] << 8 | bytes[0];
        break;
    case 0x2b: /* sw */
        bytes[3] = value >> 24;
        bytes[2] = value >> 16;
        /* fall through */
    case 0x29: /* sh */
        bytes[1] = value >> 8;
        bytes[0] = value;
        break;
    default:
        return 0;
    }
    /* A branch is worked out before its delay slot's load arrives. */
    exception->epc = delayed ?
        Ps1BranchTarget(exception, exception->epc,
                        *(const unsigned int *)exception->epc) :
        exception->epc + 4;
    if (instruction >> 26 < 0x28 && reg != &exception->registers[0])
        *reg = value;
#ifdef PS1_BOT
    Ps1NoteOddAccess(place);
#endif
    return 1;
}

extern char __text_start[];
extern char __CTOR_LIST__[];

/* The program's own fault, back in its main thread: where it was, and the
 * calls that led there. */
static void Ps1ReportFault(void)
{
    static char text[256];
    const Ps1Exception *exception = &g_stPs1Exception;
    unsigned int stack = exception->registers[29];
    int length;
    int found = 0;

    length = sprintf(text, "FAULT %u AT %x\nADDRESS %x\nFROM %x",
                     (exception->cause >> 2) & 31, exception->epc,
                     exception->badAddress, exception->registers[31]);
    if ((stack & 3) == 0) {
        for (; Ps1IsMemory(stack, 4) && found < 12; stack += 4) {
            unsigned int value = *(const unsigned int *)stack;

            if ((value & 3) == 0 &&
                value >= (unsigned int)__text_start + 8 &&
                value < (unsigned int)__CTOR_LIST__ &&
                ((const unsigned int *)value)[-2] >> 26 == 3) {
                length += sprintf(text + length, "%s%x",
                                  found % 4 == 0 ? "\n" : " ", value);
                found++;
            }
        }
    }
    Ps1Fatal(text);
}

void Ps1HandleException(Ps1Exception *exception)
{
    static int faulted;
    unsigned int code = (exception->cause >> 2) & 31;

    if ((code == PS1_CAUSE_LOAD_ADDRESS || code == PS1_CAUSE_STORE_ADDRESS) &&
        Ps1DoOddAccess(exception))
        return;
    if (faulted) {
        for (;;)
            ;
    }
    faulted = 1;
    /* Return into Ps1ReportFault, on this exception's stack, with the
     * interrupts on: the registers it reports stay as they were saved. */
    __asm__ volatile(
        "mtc0 %0, $12\n"
        "nop\n"
        "nop\n"
        "jr   %1\n"
        "nop\n"
        : : "r"((exception->status & ~0x3fU) | 0x0401U),
            "r"(Ps1ReportFault));
}

void Ps1InitializeExceptions(void)
{
    unsigned int *vector = (unsigned int *)0x80000080;
    unsigned int entry = (unsigned int)Ps1ExceptionEntry;

    EnterCriticalSection();
    memcpy(Ps1OldVector, vector, sizeof(Ps1OldVector));
    vector[0] = 0x3c1a0000 | entry >> 16;            /* lui k0 */
    vector[1] = 0x375a0000 | (entry & 0xffff);       /* ori k0 */
    vector[2] = 0x03400008;                          /* jr k0 */
    vector[3] = 0;
    FlushCache();
    ExitCriticalSection();
}
