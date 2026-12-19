#include "video/renderers/opengl3/sdl_window.h"
#include "game/utils/version.h"
#include "utils/log.h"
#include "video/video.h"

#include <epoxy/gl.h>
#include <stdio.h>

bool create_gl_context(SDL_GLContext **context, SDL_Window *window) {
    SDL_GLContext *ctx = SDL_GL_CreateContext(window);
    if(ctx == NULL) {
        log_error("Could not acquire OpenGL context: %s", SDL_GetError());
        return false;
    }
    log_info("OpenGL context acquired!");
    log_info(" * Vendor: %s", glGetString(GL_VENDOR));
    log_info(" * Renderer: %s", glGetString(GL_RENDERER));
    log_info(" * Version: %s", glGetString(GL_VERSION));
    log_info(" * GLSL: %s", glGetString(GL_SHADING_LANGUAGE_VERSION));
    *context = ctx;
    return true;
}

/** Fake out gluOrtho2d
 * http://en.wikipedia.org/wiki/Orthographic_projection_(geometry)
 */
void ortho2d(GLfloat *matrix, float left, float right, float bottom, float top) {
    const GLfloat z_near = -1.0f;
    const GLfloat z_far = 1.0f;
    const GLfloat inv_z = 1.0f / (z_far - z_near);
    const GLfloat inv_y = 1.0f / (top - bottom);
    const GLfloat inv_x = 1.0f / (right - left);
    *matrix++ = 2.0f * inv_x;
    *matrix++ = 0.0f;
    *matrix++ = 0.0f;
    *matrix++ = 0.0f;
    *matrix++ = 0.0f;
    *matrix++ = 2.0f * inv_y;
    *matrix++ = 0.0f;
    *matrix++ = 0.0f;
    *matrix++ = 0.0f;
    *matrix++ = 0.0f;
    *matrix++ = -2.0f * inv_z;
    *matrix++ = 0.0f;
    *matrix++ = -(right + left) * inv_x;
    *matrix++ = -(top + bottom) * inv_y;
    *matrix++ = -(z_far + z_near) * inv_z;
    *matrix++ = 1.0f;
}

bool has_gl_available(int version_major, int version_minor) {
    SDL_Window *w;
    SDL_GLContext *c;
    bool ret = false;

    if(SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        log_debug("Unable to initialize SDL video for OpenGL probe: %s", SDL_GetError());
        return false;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, version_major);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, version_minor);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);

    if((w = SDL_CreateWindow("", 0, 0, 320, 200, SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL)) == NULL) {
        log_debug("Failed to create window for OpenGL probe: %s", SDL_GetError());
        goto exit_0;
    }
    if((c = SDL_GL_CreateContext(w)) == NULL) {
        log_debug("Failed to create GL Context for OpenGL probe: %s", SDL_GetError());
        goto exit_1;
    }

    // All succeeded! We got support!
    ret = true;

    SDL_GL_DeleteContext(c);
exit_1:
    SDL_DestroyWindow(w);
exit_0:
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return ret;
}

static int pick_display(int display) {
    const int count = SDL_GetNumVideoDisplays();
    if(display >= 0 && display < count) {
        return display;
    }
    log_warn("Display %d is not available (%d found), using display 0.", display, count);
    return 0;
}

static void pick_window_size(int display, const video_mode *mode, int *width, int *height) {
    if(mode->screen_w > 0 && mode->screen_h > 0) {
        *width = mode->screen_w;
        *height = mode->screen_h;
        return;
    }
    SDL_DisplayMode desktop;
    if(SDL_GetDesktopDisplayMode(display, &desktop) == 0) {
        *width = desktop.w;
        *height = desktop.h;
        return;
    }
    log_error("Could not get desktop size of display %d: %s", display, SDL_GetError());
    *width = NATIVE_W * 2;
    *height = NATIVE_H * 2;
}

static bool enter_borderless_fullscreen(SDL_Window *window) {
    if(SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP) < 0) {
        log_error("Could not set borderless fullscreen mode: %s", SDL_GetError());
        return false;
    }
    return true;
}

// Finds the display mode closest to the requested one.
static bool find_exclusive_mode(int display, const video_mode *mode, SDL_DisplayMode *closest) {
    SDL_DisplayMode want = {0};
    pick_window_size(display, mode, &want.w, &want.h);
    want.refresh_rate = mode->refresh_rate;
    if(SDL_GetClosestDisplayMode(display, &want, closest) == NULL) {
        log_error("No display mode close to %dx%d@%d: %s", want.w, want.h, want.refresh_rate, SDL_GetError());
        return false;
    }
    return true;
}

static bool window_has_display_mode(SDL_Window *window, const SDL_DisplayMode *target) {
    SDL_DisplayMode current;
    if(SDL_GetWindowDisplayMode(window, &current) < 0) {
        return false;
    }
    return current.w == target->w && current.h == target->h && current.refresh_rate == target->refresh_rate;
}

static bool enter_exclusive_fullscreen(SDL_Window *window, int display, const video_mode *mode) {
    SDL_DisplayMode closest;
    if(!find_exclusive_mode(display, mode, &closest)) {
        return false;
    }
    if(SDL_SetWindowDisplayMode(window, &closest) < 0 || SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN) < 0) {
        log_error("Could not set exclusive fullscreen mode: %s", SDL_GetError());
        return false;
    }
    log_info("Exclusive fullscreen at %dx%d@%d", closest.w, closest.h, closest.refresh_rate);
    return true;
}

static bool enter_fullscreen(SDL_Window *window, int display, const video_mode *mode) {
    switch(mode->fs_mode) {
        case FULLSCREEN_OFF:
            return true;
        case FULLSCREEN_BORDERLESS:
            return enter_borderless_fullscreen(window);
        case FULLSCREEN_EXCLUSIVE:
            if(enter_exclusive_fullscreen(window, display, mode)) {
                // Exclusive mode CAN actually fail!
                return true;
            }
            log_warn("Falling back to borderless fullscreen.");
            enter_borderless_fullscreen(window);
            return false;
    }
    return false;
}

bool create_window(SDL_Window **window, const video_mode *mode) {
    char title[32];
    snprintf(title, 32, "OpenOMF v%s", get_version_string());

    // Request OpenGL 3.3 core context. This also gives us GLSL 330.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);

    // RGBA8888
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);

    const int display = pick_display(mode->display);
    int width, height;
    pick_window_size(display, mode, &width, &height);

    Uint32 flags = SDL_WINDOW_SHOWN | SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE;
    if(mode->fs_mode == FULLSCREEN_BORDERLESS) {
        // Avoid flashing by requesting borderless at startup
        flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    }
    const int pos = SDL_WINDOWPOS_CENTERED_DISPLAY(display);
    SDL_Window *w = SDL_CreateWindow(title, pos, pos, width, height, flags);
    if(w == NULL) {
        log_error("Could not create window: %s", SDL_GetError());
        return false;
    }
    log_info("Window created on display %d", display);
    SDL_SetWindowMinimumSize(w, NATIVE_W, NATIVE_H);
    if(mode->fs_mode == FULLSCREEN_EXCLUSIVE) {
        // On failure this falls back to borderless; the window is still usable, so do not fail here.
        enter_fullscreen(w, display, mode);
    }

    SDL_DisableScreenSaver();
    *window = w;
    return true;
}

bool resize_window(SDL_Window *window, const video_mode *mode) {
    const int display = pick_display(mode->display);
    const Uint32 flags = SDL_GetWindowFlags(window);
    const bool is_fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
    const bool is_borderless = (flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP;
    const bool on_display = SDL_GetWindowDisplayIndex(window) == display;

    // Everything is already correct; bail.
    if(mode->fs_mode == FULLSCREEN_BORDERLESS && is_borderless && on_display) {
        return true;
    }

    // Everything is already correct; bail.
    SDL_DisplayMode exclusive_mode;
    if(mode->fs_mode == FULLSCREEN_EXCLUSIVE && is_fullscreen && !is_borderless && on_display &&
       find_exclusive_mode(display, mode, &exclusive_mode) && window_has_display_mode(window, &exclusive_mode)) {
        return true;
    }

    // Disable fullscreen so that we can move/resize.
    if(is_fullscreen && SDL_SetWindowFullscreen(window, 0) < 0) {
        log_error("Could not leave fullscreen mode: %s", SDL_GetError());
        return false;
    }

    int width, height;
    pick_window_size(display, mode, &width, &height);
    const int pos = SDL_WINDOWPOS_CENTERED_DISPLAY(display);
    SDL_SetWindowSize(window, width, height);
    SDL_SetWindowPosition(window, pos, pos);
    return enter_fullscreen(window, display, mode);
}

bool set_vsync(bool enable) {
    // If we don't want to enable vsync, just log and okay out.
    if(!enable) {
        log_info("VSYNC is disabled!");
        return true;
    }
    // Try for adaptive vsync first.
    if(SDL_GL_SetSwapInterval(-1) == 0) {
        log_info("Adaptive VSYNC enabled!");
        return true;
    } else {
        log_error("Adaptive VSYNC not supported: %s", SDL_GetError());
    }
    // Fallback to normal, static vsync
    if(SDL_GL_SetSwapInterval(1) == 0) {
        log_info("Non-adaptive VSYNC enabled!");
        return true;
    } else {
        log_error("VSYNC not supported: %s", SDL_GetError());
    }
    // Fallback to no vsync, in which case we do SDL_Delay.
    if(SDL_GL_SetSwapInterval(0) == 0) {
        log_info("VSYNC is disabled!");
        return true;
    } else {
        log_error("Unable to set any VSYNC mode -- something is really broken.");
    }
    // We're out of fallbacks to give -- fail.
    return false;
}

int sdl_get_display_count(void) {
    if(!SDL_WasInit(SDL_INIT_VIDEO)) {
        return 1;
    }
    const int count = SDL_GetNumVideoDisplays();
    return count > 0 ? count : 1;
}

const char *sdl_get_display_name(int display) {
    const char *name = SDL_WasInit(SDL_INIT_VIDEO) ? SDL_GetDisplayName(display) : NULL;
    return name != NULL ? name : "Unknown";
}

void sdl_get_display_modes(int display, vector *modes) {
    if(!SDL_WasInit(SDL_INIT_VIDEO)) {
        return;
    }
    SDL_DisplayMode sdl_mode;
    for(int i = 0; i < SDL_GetNumDisplayModes(display); i++) {
        if(SDL_GetDisplayMode(display, i, &sdl_mode) != 0 || sdl_mode.w < NATIVE_W || sdl_mode.h < NATIVE_H) {
            continue;
        }
        const video_display_mode mode = {sdl_mode.w, sdl_mode.h, sdl_mode.refresh_rate};
        vector_append(modes, &mode);
    }
}
