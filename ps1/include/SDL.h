/* The few SDL names the shared port headers and the original files spell,
 * for the PlayStation build, which has no SDL. */
#ifndef PS1_SDL_SHIM_H
#define PS1_SDL_SHIM_H

#include <stdint.h>
#include <stddef.h>

typedef uint8_t Uint8;
typedef int8_t Sint8;
typedef uint16_t Uint16;
typedef int16_t Sint16;
typedef uint32_t Uint32;
typedef int32_t Sint32;
typedef uint64_t Uint64;
typedef int64_t Sint64;

typedef struct SDL_Window SDL_Window;
typedef struct SDL_mutex SDL_mutex;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Texture SDL_Texture;
typedef int SDL_Scancode;
typedef int SDL_Keycode;
typedef Sint32 SDL_JoystickID;
typedef int SDL_bool;
typedef struct SDL_Color {
    Uint8 r, g, b, a;
} SDL_Color;
typedef struct SDL_Rect {
    int x, y, w, h;
} SDL_Rect;
typedef struct SDL_Point {
    int x, y;
} SDL_Point;

/* Scancodes, by their USB usage as in SDL. */
enum {
    SDL_SCANCODE_UNKNOWN = 0,
    SDL_SCANCODE_M = 16,
    SDL_SCANCODE_RETURN = 40,
    SDL_SCANCODE_TAB = 43,
    SDL_SCANCODE_SPACE = 44,
    SDL_SCANCODE_F1 = 58,
    SDL_SCANCODE_F2 = 59,
    SDL_SCANCODE_F3 = 60,
    SDL_SCANCODE_RIGHT = 79,
    SDL_SCANCODE_LEFT = 80,
    SDL_SCANCODE_DOWN = 81,
    SDL_SCANCODE_UP = 82
};
#define KMOD_CTRL 0x00c0
#define KMOD_SHIFT 0x0003
#define KMOD_ALT 0x0300
typedef struct SDL_KeyboardEvent SDL_KeyboardEvent;
typedef struct SDL_ControllerSensorEvent SDL_ControllerSensorEvent;
typedef union SDL_Event {
    Uint32 type;
} SDL_Event;

#ifdef __cplusplus
extern "C"
#endif
void SDL_Delay(Uint32 milliseconds);
#ifdef __cplusplus
extern "C" {
#endif
const char *SDL_GetError(void);
void SDL_SetWindowSize(SDL_Window *window, int width, int height);
void *SDL_LoadFile(const char *path, size_t *size);
void SDL_free(void *memory);
int SDL_strncasecmp(const char *left, const char *right, size_t length);
char *SDL_GetPrefPath(const char *organization, const char *application);
void SDL_DestroyWindow(SDL_Window *window);
void SDL_Quit(void);
#ifdef __cplusplus
}
#endif

#define SDL_arraysize(array) (sizeof(array) / sizeof((array)[0]))

#endif /* PS1_SDL_SHIM_H */
