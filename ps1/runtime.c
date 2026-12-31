/* The C runtime the console's SDK lacks or has wrong, for every game of
 * the port: the copies and fills by words, calloc, strchr and strrchr
 * (the link puts these in the SDK's place), the random numbers, atoi. */
#include <stdlib.h>
#include <string.h>

/* The SDK copies and fills a byte at a time, and the console's memory is
 * slow: the game's frames move by words here. The link puts these in the
 * SDK's place. */
typedef struct __attribute__((packed)) Ps1LooseWord {
    unsigned int word;
} Ps1LooseWord;

void *__wrap_memcpy(void *destination, const void *source, size_t size)
{
    unsigned char *to = destination;
    const unsigned char *from = source;

    if (size >= 8) {
        while (((unsigned int)to & 3) != 0) {
            *to++ = *from++;
            size--;
        }
        if (((unsigned int)from & 3) == 0) {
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
            for (; size >= 4; size -= 4) {
                *(unsigned int *)to = *(const unsigned int *)from;
                to += 4;
                from += 4;
            }
        } else {
            /* The two are not in step: whole words to the destination,
             * each read as the processor reads a word that lies across
             * two (sprites' rows come so). */
            for (; size >= 8; size -= 8) {
                unsigned int a = ((const Ps1LooseWord *)from)[0].word;
                unsigned int b = ((const Ps1LooseWord *)from)[1].word;

                ((unsigned int *)to)[0] = a;
                ((unsigned int *)to)[1] = b;
                to += 8;
                from += 8;
            }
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

/* The SDK's calloc does not clear the memory. */
void *__wrap_calloc(size_t count, size_t size)
{
    void *memory = malloc(count * size);

    if (memory != 0)
        memset(memory, 0, count * size);
    return memory;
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

/* The SDK's strncmp calls two strings alike when one ends before the
 * count does: "a" would be "alt-" (RetroVega's scripts name keys so). */
int __wrap_strncmp(const char *first, const char *second, size_t count)
{
    for (; count != 0; count--, first++, second++) {
        unsigned char a = (unsigned char)*first;
        unsigned char b = (unsigned char)*second;

        if (a != b)
            return (int)a - (int)b;
        if (a == '\0')
            break;
    }
    return 0;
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
