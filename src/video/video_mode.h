/**
 * @file video_mode.h
 * @brief Output configuration for the video subsystem
 */

#ifndef VIDEO_MODE_H
#define VIDEO_MODE_H

#include <stdbool.h>

#define NATIVE_W 320 ///< Native game resolution width
#define NATIVE_H 200 ///< Native game resolution height

/**
 * @brief Describes how the video output should be configured.
 */
typedef struct video_mode {
    int display;         ///< Display index to open the window on
    int screen_w;        ///< Window width in pixels, 0 for the native display width
    int screen_h;        ///< Window height in pixels, 0 for the native display height
    bool fullscreen;     ///< Run in fullscreen
    bool vsync;          ///< Enable vertical sync
    int aspect;          ///< Aspect ratio mode; 0 = 4:3, 1 = stretch to window
    int framerate_limit; ///< Maximum framerate, 0 for unlimited
    int fb_scale;        ///< Internal framebuffer scale factor
    int scaling_mode;    ///< Output scaling algorithm
} video_mode;

/**
 * @brief Check if configurations match
 * @param a First configuration
 * @param b Second configuration
 * @return true if all fields match
 */
static inline bool video_mode_equal(const video_mode *a, const video_mode *b) {
    return a->display == b->display && a->screen_w == b->screen_w && a->screen_h == b->screen_h &&
           a->fullscreen == b->fullscreen && a->vsync == b->vsync && a->aspect == b->aspect &&
           a->framerate_limit == b->framerate_limit && a->fb_scale == b->fb_scale && a->scaling_mode == b->scaling_mode;
}

#endif // VIDEO_MODE_H
