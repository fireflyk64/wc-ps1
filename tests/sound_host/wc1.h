/* The little of the game that ps1/sound.c touches, for the test on this
 * machine (tests/sound_test.cpp). */
#ifndef SOUND_HOST_WC1_H
#define SOUND_HOST_WC1_H

#include <stddef.h>
#include <stdio.h>

typedef struct FixedVector {
    long x, y, z;
} FixedVector;

#define SPACE_OBJECT_COUNT 64
#define EYE_OBJECT 0

extern short nMusicTrackComplete;
extern int nFuneralSequenceActive;
extern int nMusicVolumeSetting;
extern int nSfxVolumeSetting;
extern int anVolumeLevels[11];
extern int bAfterburnerSfxEnabled;
extern short aiSoundEffectSourceActiveArray[SPACE_OBJECT_COUNT];
extern FixedVector aShipPositionsArray[SPACE_OBJECT_COUNT];
extern FixedVector aShipRightVector[SPACE_OBJECT_COUNT];

int SdlUsingDosData(void);
void ComputeVectorDelta(const FixedVector *from, const FixedVector *to,
                        FixedVector *delta);
long Vector_magnitude(const FixedVector *vector);
void NormalizeFixedVector(FixedVector *vector);
long dot_product(const FixedVector *first, const FixedVector *second);

#endif
