/* What the SDL2 port offers the game that the PlayStation build leaves
 * out: voices, the FM Towns and Super Wing Commander
 * data, translations, the enhanced renderer's extras, joysticks, and
 * autosave. Each answers as the SDL2 port does with that feature off. */
#include "wc1.h"
#include "swc/swc_cockpit.h"

/* Voices. */
int SdlVoicePlaying(void)
{
    return 0;
}

short SdlVoiceMouthFrame(const short *commands, short fallback)
{
    (void)commands;
    return fallback;
}

void SdlStopVoice(void)
{
}

void SdlRegisterVoicePacket(const char *filename, short section,
                            const unsigned char *data, size_t size)
{
    (void)filename;
    (void)section;
    (void)data;
    (void)size;
}

void SdlForgetVoicePacket(const void *data)
{
    (void)data;
}

int SdlPlaySceneVoice(const unsigned char *scene,
                      const unsigned char *record, int listening)
{
    (void)scene;
    (void)record;
    (void)listening;
    return 0;
}

int SdlPlayRadioVoice(const char *filename, short speaker, short record,
                      short rank, const char *text)
{
    (void)filename;
    (void)speaker;
    (void)record;
    (void)rank;
    (void)text;
    return 0;
}

int SdlSceneVoicePlaying(void)
{
    return 0;
}

int SdlListeningCloseup(void)
{
    return 0;
}

int SdlRadioVoicePlaying(void)
{
    return 0;
}

void SdlStopRadioVoice(void)
{
}

/* The FM Towns release. */
int SdlUsingTownsData(void)
{
    return 0;
}

void SdlLoadTownsInstallTable(void)
{
}

void SdlTownsMusicCommand(int track, int command)
{
    (void)track;
    (void)command;
}

int SdlPlayTownsEffect(int effect, int volume, int pan, int source,
                       int looping)
{
    (void)effect;
    (void)volume;
    (void)pan;
    (void)source;
    (void)looping;
    return 0;
}

int SdlStopTownsEffect(int handle)
{
    (void)handle;
    return 0;
}

int SdlUsingTownsJapanese(void)
{
    return 0;
}

const char *SdlTownsFilename(const char *path)
{
    return path;
}

const char *SdlTranslateTownsText(const char *text)
{
    return text;
}

int SdlMeasureTownsText(const char *text)
{
    (void)text;
    return -1;
}

int SdlDrawTownsText(const char *text)
{
    (void)text;
    return 0;
}

int SdlDrawTownsCharacter(unsigned char character)
{
    (void)character;
    return 0;
}

short SdlReadTownsTextInput(char *destination, short maximumLength,
                            short mode)
{
    (void)destination;
    (void)maximumLength;
    (void)mode;
    return -1;
}

/* Translations. */
char *SdlTranslateText(const char *context, const char *source)
{
    (void)context;
    return (char *)source;
}

void SdlTranslateRadio(const char *filename, short speaker, short line,
                       char *text, size_t capacity)
{
    (void)filename;
    (void)speaker;
    (void)line;
    (void)text;
    (void)capacity;
}

int SdlTranslatePacketSection(const char *filename, short section,
                              struct PacketSectionHandle *handle)
{
    (void)filename;
    (void)section;
    (void)handle;
    return 1;
}

/* Super Wing Commander. */
char szObjectiveStatusMessage[28];
int anSwcWeaponNoticeTicks[2];
int nSwcSpaceGlareTicks;
int bSwcExplosionGlare;
int nSwcCinemaResult;
struct CockpitScannerGeometry stSwcCockpitScanner;
const unsigned char aSwcInitialWeaponAmmo[22][10];
unsigned char aSwcWeaponAmmo[10][10];
const ShortVector aSwcChildOffsets[63];

int SdlSwcFlightActive(void)
{
    return 0;
}

void SdlUpdateSwcFlightCamera(void)
{
}

int SdlSwcVisitCinema(int view, int obj, short frames)
{
    (void)view;
    (void)obj;
    (void)frames;
    return 0;
}

void SdlUpdateSwcFlightMusic(void)
{
}

int SdlSwcCos(int angle)
{
    (void)angle;
    return 0;
}

short SdlSwcMessageShowing(void)
{
    return 0;
}

void SdlSwcTransmit(short object, short message)
{
    (void)object;
    (void)message;
}

short SdlSwcAutopilotValid(short showReason)
{
    (void)showReason;
    return 0;
}

void SdlSwcFlagReached(short objective, short reached)
{
    (void)objective;
    (void)reached;
}

short SdlSwcComponentMalfunction(char component)
{
    (void)component;
    return 0;
}

void SdlSwcCockpitDamage(short region)
{
    (void)region;
}

void SdlDrawSwcCockpitReadout(signed char slot, const char *text)
{
    (void)slot;
    (void)text;
}

int SdlReadSwcSaveGame(short slot, struct SaveGameDiskRecord *record)
{
    (void)slot;
    (void)record;
    return 0;
}

int SdlWriteSwcSaveGame(short slot, const struct SaveGameDiskRecord *record)
{
    (void)slot;
    (void)record;
    return 0;
}

/* The enhanced renderer: hi-res HUD text, in-between frames, overlays. */
void SdlBeginSpaceFrame(const struct ScreenViewportGeometry *geometry,
                        int viewportMode, int fullViewportCopy,
                        unsigned char clearColour)
{
    (void)geometry;
    (void)viewportMode;
    (void)fullViewportCopy;
    (void)clearColour;
}

void SdlCompleteSpaceFrame(void)
{
}

void SdlCancelSpaceFrame(void)
{
}

int SdlRecordSpaceSprite(const struct Viewport *viewport, float x, float y,
                         struct Shape *shape, short frame, short angle,
                         short scale, short flip)
{
    (void)viewport;
    (void)x;
    (void)y;
    (void)shape;
    (void)frame;
    (void)angle;
    (void)scale;
    (void)flip;
    return 0;
}

int SdlBeginHiResGlyph(const struct Viewport *view, int cursorX, int y,
                       int width, int height, unsigned char character,
                       unsigned char colour, unsigned char background,
                       int centered)
{
    (void)view;
    (void)cursorX;
    (void)y;
    (void)width;
    (void)height;
    (void)character;
    (void)colour;
    (void)background;
    (void)centered;
    return 0;
}

void SdlEndHiResGlyph(void)
{
}

void SdlCopyHiResGlyphs(const struct Viewport *source,
                        const struct Viewport *destination)
{
    (void)source;
    (void)destination;
}

void SdlNoteHiResFlightPointer(void)
{
}

void SdlCopyHiResGlyphRuns(const struct Viewport *source,
                           const struct Viewport *destination, int originX,
                           int originY)
{
    (void)source;
    (void)destination;
    (void)originX;
    (void)originY;
}

void SdlResetFrameInterpolation(void)
{
}

void SdlCaptureFlightPoses(void)
{
}

void SdlSnapshotFlightTransform(void)
{
}

void SdlSnapshotFlightChildren(void)
{
}

void SdlRefineViewPosition(const struct FixedVector *direction,
                           struct FixedVector *view)
{
    (void)direction;
    (void)view;
}

void SdlCaptureFlightView(void)
{
}

void SdlSetViewOverlaySubtitle(short colour, const char *text)
{
    (void)colour;
    (void)text;
}

void SdlSetViewOverlayLogo(short fromDistance, short toDistance, short y)
{
    (void)fromDistance;
    (void)toDistance;
    (void)y;
}

void SdlSetViewOverlayZoomText(const char *text, short x, short y,
                               short fromScale, short toScale)
{
    (void)text;
    (void)x;
    (void)y;
    (void)fromScale;
    (void)toScale;
}

void SdlSetViewOverlaySprite(int id, struct Shape *shape, short frame,
                             short flip, short x, short y, short scale)
{
    (void)id;
    (void)shape;
    (void)frame;
    (void)flip;
    (void)x;
    (void)y;
    (void)scale;
}

void SdlSetFlightStepPresents(int presents)
{
    (void)presents;
}

int SdlFlightFrameDeferred(void)
{
    return 0;
}

int SdlDrawingInterpolatedFrame(void)
{
    return 0;
}

void SdlPresentInterpolatedFlightFrames(long deadline, long interval)
{
    (void)deadline;
    (void)interval;
}

void SdlSetThrusterScreenPosition(short object, float x, float y)
{
    (void)object;
    (void)x;
    (void)y;
}

void SdlGetThrusterScreenPosition(short object, float *x, float *y)
{
    (void)object;
    (void)x;
    (void)y;
}

/* The display static the Kilrathi Saga dropped, as the SDL2 port draws
 * it, from a generator of its own. */
void SdlDrawViewportStatic(struct Viewport *viewport, int effect,
                           unsigned short colour)
{
    static unsigned int seed = 0x1f123bb5U;
    unsigned int sample;
    short bright;
    short x;
    short y;

    if (viewport == 0 || viewport->pixels == 0)
        return;
    bright = (effect >= 3 ? 1 : 2);
    for (y = viewport->top; y <= viewport->bottom; y++) {
        for (x = viewport->left; x <= viewport->right; x++) {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            sample = seed >> 16;
            if ((short)(sample & 3) > bright)
                continue;
            DrawViewportPixel(viewport, x, y,
                              ((sample & 4) != 0 ? colour : cBlackColour));
        }
    }
}

/* Joysticks: the controllers are the keyboard here (pad.c). */
BOOL SdlReadJoystick(unsigned int device, JOYINFO *information)
{
    (void)device;
    (void)information;
    return FALSE;
}

BOOL SdlReadJoystickAxisRange(unsigned int device, unsigned int *xMinimum,
                              unsigned int *xMaximum,
                              unsigned int *yMinimum,
                              unsigned int *yMaximum)
{
    (void)device;
    (void)xMinimum;
    (void)xMaximum;
    (void)yMinimum;
    (void)yMaximum;
    return FALSE;
}

short SdlGetJoystickDeadZoneSteps(void)
{
    return 0;
}

int SdlAcceptJoystickCalibration(short device, unsigned short minimumX,
                                 unsigned short minimumY,
                                 unsigned short maximumX,
                                 unsigned short maximumY,
                                 unsigned short centreX,
                                 unsigned short centreY)
{
    (void)device;
    (void)minimumX;
    (void)minimumY;
    (void)maximumX;
    (void)maximumY;
    (void)centreX;
    (void)centreY;
    return 0;
}

void SdlRestoreJoystickCalibration(unsigned short minimumX,
                                   unsigned short minimumY,
                                   unsigned short maximumX,
                                   unsigned short maximumY,
                                   short horizontalRange,
                                   short verticalRange)
{
    (void)minimumX;
    (void)minimumY;
    (void)maximumX;
    (void)maximumY;
    (void)horizontalRange;
    (void)verticalRange;
}

void SdlShapeJoystickDeadZone(struct InputDeviceSample *sample)
{
    (void)sample;
}

short SdlScaleJoystickTurn(short step)
{
    return step;
}

void SdlApplyJoystickFlightControls(void)
{
}

void SdlTakeFlightStickSample(void)
{
}

void SdlApplyGyroAiming(void)
{
}

void SdlQueueJoystickWeaponRumble(int weaponType)
{
    (void)weaponType;
}

void SdlQueueJoystickDamageRumble(int damage)
{
    (void)damage;
}

void SdlQueueJoystickCollisionRumble(int collisionSpeed)
{
    (void)collisionSpeed;
}

/* Autosave and mission retry. */
void SdlResetAutosave(void)
{
}

void SdlResumeAutosave(int resumeAutosave)
{
    (void)resumeAutosave;
}

void SdlAutosaveCampaign(void)
{
}

void SdlCaptureMissionCheckpoint(void)
{
}

void SdlCaptureFlightCheckpoint(void)
{
}

void SdlResumeFlightCheckpoint(void)
{
}

int SdlRetryMission(void)
{
    return 0;
}
