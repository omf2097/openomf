#ifndef GL_CONTEXT_H
#define GL_CONTEXT_H

#include <SDL.h>
#include <stdbool.h>

#include "utils/vector.h"
#include "video/video_mode.h"

bool has_gl_available(int major_version, int minor_version);
bool create_gl_context(SDL_GLContext **context, SDL_Window *window);
bool create_window(SDL_Window **window, const video_mode *mode);
bool resize_window(SDL_Window *window, const video_mode *mode);
bool set_vsync(bool enable);
void ortho2d(float *matrix, float left, float right, float bottom, float top);
int sdl_get_display_count(void);
const char *sdl_get_display_name(int display);
void sdl_get_display_modes(int display, vector *modes);

#endif // GL_CONTEXT_H
