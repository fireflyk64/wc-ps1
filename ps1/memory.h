/* The game's allocations on the PlayStation (platform.c). */
#ifndef PS1_MEMORY_H
#define PS1_MEMORY_H

#ifdef __cplusplus
extern "C" {
#endif

/* AllocateGuardedMemory and FreeGuardedAllocation without the Kilrathi
 * Saga's debug heap, whose 2 KB of guard bytes around every block the
 * console's 2 MB cannot afford. The block is zeroed, as there. */
void *Ps1AllocateMemory(unsigned int size);
void Ps1FreeMemory(void *memory);
/* The size of the allocation MEMORY is, or -1 when it is not one. */
int Ps1MemorySize(const void *memory);

/* DrawSpriteTransformed's drawing, from the shape itself (raster.c). */
struct RasterClip;
struct Shape;
void Ps1DrawTransformedShape(struct RasterClip *clip, struct Shape *shape,
                             int frame, int x, int y,
                             unsigned char *scratch,
                             unsigned int angleTenths, int scaleX,
                             int scaleY, int coloured);

/* ReadTextInput waits for a key, and has one: the pad writes meanwhile
 * (pad.c). */
void Ps1ExpectText(int waiting);
/* The barracks asks yes or no and waits for a key: Cross and Circle
 * answer meanwhile (pad.c). */
void Ps1ExpectAnswer(int waiting);

/* RunSpaceFlight's calls for the split screen. */
void Ps1SplitBegin(void);
void Ps1SplitView(void);
void Ps1SplitFinish(void);
/* Whether a player, not the game, flies OBJ. */
int Ps1SplitFlies(short obj);

#ifdef __cplusplus
}
#endif

#endif /* PS1_MEMORY_H */
