/* What Wing Commander II's files ask of the SDL2 port that the
 * PlayStation does without or does more simply: the enhanced renderer,
 * the frames between the game's own, translations, joysticks, the
 * C library's corners. The split screen has the co-op game's calls
 * (wc2/split.c), the pad has the keyboard's (pad.c). */
#include "wc1.h"
#include "ps1/ps1.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int Ps1Unlink(const char *path);

/* ---- The enhanced renderer and its double-resolution text ---- */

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
                         unsigned char *shape, short frame, short angle,
                         float scale, short flip)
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

/* The exact scale and place of a ship on screen: the game's own. */
float SdlGetObjectScreenScale(short object, short gameScale)
{
    (void)object;
    return (float)gameScale;
}

void SdlSetObjectScreenScale(short object, short gameScale,
                             double exactScale)
{
    (void)object;
    (void)gameScale;
    (void)exactScale;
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

/* The pointer is drawn into a frame only where the game has one whole. */
int SdlCanDrawMenuCursor(void)
{
    const Viewport *view = g_16_stEventQueuePointerData.viewport;

    if (g_nMouseCursorDrawDepth <= 0 || view == 0 ||
        g_16_stEventQueuePointerData.shape == 0)
        return 0;
    if (view == &g_27_stViewScratchInfo || view->pixels == 0 ||
        view->rowOffsets == 0)
        return 0;
    return g_18_pDisplayPixelBuffer != 0 &&
        g_101_stScrViewInfo.pixels == g_18_pDisplayPixelBuffer &&
        g_101_stScrViewInfo.rowOffsets != 0;
}

/* ---- Frames between the game's own ---- */

void SdlResetFrameInterpolation(void)
{
}

void SdlCaptureFlightPoses(void)
{
}

void SdlCaptureFlightView(void)
{
}

void SdlSnapshotFlightChildren(int drawObjects)
{
    (void)drawObjects;
}

int SdlKeepStepShipView(short obj)
{
    (void)obj;
    return 0;
}

int SdlFlightFrameDeferred(void)
{
    return 0;
}

int SdlDrawingInterpolatedFrame(void)
{
    return 0;
}

void SdlPresentInterpolatedFlightFrames(DWORD deadline, long interval)
{
    (void)deadline;
    (void)interval;
}

/* The title's frames go by the game's clock. */
void SdlPaceTitleFrame(int ticks)
{
    static int next;

    while (g_196_nInputTimerTicks < next)
        PumpWindowMessages(0);
    next = g_196_nInputTimerTicks + ticks;
}

/* ---- Translations: the game's English ---- */

char *SdlTranslateText(const char *context, const char *source)
{
    (void)context;
    return (char *)source;
}

int SdlTranslatePacketSection(const char *filename, short section,
                              struct PacketSectionHandle *handle)
{
    (void)filename;
    (void)section;
    (void)handle;
    return 1;
}

short SdlCinematicFontCharacter(short character)
{
    return character;
}

/* A cutscene's line into DESTINATION's 256 bytes, with the pilot's names
 * and the scene's numbers where the line marks them. */
void SdlExpandCutsceneText(const unsigned char *source, char *destination)
{
    char number[12];
    int used = 0;

    if (destination == 0)
        return;
    memset(destination, 0, 256);
    for (; *source != 0 && used < 255; source++) {
        const char *insert = 0;

        switch (*source) {
        case 0x85:
            insert = g_stPilotNameVariables.lastName;
            break;
        case 0x86:
            insert = g_stPilotNameVariables.callsign;
            break;
        case 0x89:
            insert = g_stPilotNameVariables.firstName;
            break;
        case 0x40:
            sprintf(number, "%d", (int)g_117_nCutsceneFormatValueWord);
            insert = number;
            break;
        case 0x87:
        case 0x88:
            sprintf(number, "%d",
                    (int)((short *)g_pCampaignGlobals)[*source - 0x87 + 54]);
            insert = number;
            break;
        default:
            destination[used++] = (char)*source;
            break;
        }
        while (insert != 0 && *insert != 0 && used < 255)
            destination[used++] = *insert++;
    }
}

/* The FM Towns release's font, which only its data uses. */
const unsigned char abTownsFont[8];

/* ---- Joysticks: the pad is the keyboard ---- */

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
    return 1;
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

void SdlApplyJoystickFlightControls(void)
{
}

void SdlShutdownJoysticks(void)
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

/* ---- The launcher's corners ---- */

void SdlFinishCutsceneOnly(void)
{
}

int SdlPickFolder(const char *start, char *path, size_t size)
{
    (void)start;
    (void)path;
    (void)size;
    return 0;
}

char *SDL_GetPrefPath(const char *organization, const char *application)
{
    (void)organization;
    (void)application;
    return 0;
}

void SDL_DestroyWindow(SDL_Window *window)
{
    (void)window;
}

void SDL_Quit(void)
{
}

/* ---- The C library ---- */

void *SDL_LoadFile(const char *path, size_t *size)
{
    unsigned char *contents;
    int length = 0;

    contents = Ps1LoadFile(path, &length);
    if (size != 0)
        *size = (size_t)length;
    return contents;
}

void SDL_free(void *memory)
{
    free(memory);
}

int SDL_strncasecmp(const char *left, const char *right, size_t length)
{
    for (; length != 0; length--, left++, right++) {
        int difference = tolower((unsigned char)*left) -
            tolower((unsigned char)*right);

        if (difference != 0 || *left == '\0')
            return difference;
    }
    return 0;
}

int SdlPrintf(const char *format, ...)
{
    va_list arguments;
    int written;

    va_start(arguments, format);
    written = vfprintf(stdout, format, arguments);
    va_end(arguments);
    return written;
}

int SdlFprintf(FILE *stream, const char *format, ...)
{
    va_list arguments;
    int written;

    va_start(arguments, format);
    written = vfprintf(stream, format, arguments);
    va_end(arguments);
    return written;
}

int SdlVsnprintf(char *buffer, size_t size, const char *format,
                 va_list arguments)
{
    return vsnprintf(buffer, size, format, arguments);
}

int SdlSnprintf(char *buffer, size_t size, const char *format, ...)
{
    va_list arguments;
    int written;

    va_start(arguments, format);
    written = vsnprintf(buffer, size, format, arguments);
    va_end(arguments);
    return written;
}

void SdlTracef(const char *format, ...)
{
    (void)format;
}

int SdlGetChar(void)
{
    SdlPumpEvents();
    return 0;
}

int SdlUnlink(const char *path)
{
    return Ps1Unlink(path);
}

const char *SdlDescribeWorkingDirectory(void)
{
    return "the disc";
}

char *strerror(int error)
{
    (void)error;
    return "no such file";
}

int isalnum(int character)
{
    return (character >= '0' && character <= '9') ||
        (character >= 'A' && character <= 'Z') ||
        (character >= 'a' && character <= 'z');
}

long labs(long value)
{
    return value < 0 ? -value : value;
}

/* The game looks for a saved game by its name, with no wildcard. */
long SdlFindFirst(const char *pattern, struct _finddata_t *found)
{
    FILE *file = fopen(pattern, "rb");

    if (file == 0)
        return -1;
    memset(found, 0, sizeof(*found));
    fseek(file, 0, SEEK_END);
    found->size = ftell(file);
    fclose(file);
    strncpy(found->name, pattern, sizeof(found->name) - 1);
    return 1;
}

int SdlFindNext(long handle, struct _finddata_t *found)
{
    (void)handle;
    (void)found;
    return -1;
}

int SdlFindClose(long handle)
{
    (void)handle;
    return 0;
}

/* The square root of wipe.c's diagonal, whose whole part is all it
 * keeps. */
double sqrt(double value)
{
    unsigned int whole = value > 0 ? (unsigned int)value : 0;
    unsigned int root = 0;
    unsigned int bit = 1U << 30;

    while (bit > whole)
        bit >>= 2;
    while (bit != 0) {
        if (whole >= root + bit) {
            whole -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return (double)root;
}
