#include "video/renderers/opengl3/sdl_window.h"
#include "game/utils/version.h"
#include "utils/log.h"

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
    if(mode->fullscreen) {
        flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    }
    const int pos = SDL_WINDOWPOS_CENTERED_DISPLAY(display);
    SDL_Window *w = SDL_CreateWindow(title, pos, pos, width, height, flags);
    if(w == NULL) {
        log_error("Could not create window: %s", SDL_GetError());
        return false;
    }
    log_info("Window created on display %d (%s)", display, mode->fullscreen ? "fullscreen" : "windowed");
    SDL_SetWindowMinimumSize(w, NATIVE_W, NATIVE_H);

    SDL_DisableScreenSaver();
    *window = w;
    return true;
}

bool resize_window(SDL_Window *window, const video_mode *mode) {
    const int display = pick_display(mode->display);
    const bool is_fullscreen = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
    const bool on_display = SDL_GetWindowDisplayIndex(window) == display;

    // Everything is already correct; bail.
    if(mode->fullscreen && is_fullscreen && on_display) {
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

    if(mode->fullscreen && SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP) < 0) {
        log_error("Could not set fullscreen mode: %s", SDL_GetError());
        return false;
    }
    return true;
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
