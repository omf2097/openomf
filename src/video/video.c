#include "utils/rect.h"
#include <SDL.h>
#include <assert.h>

#include "utils/c_array_util.h"
#include "utils/log.h"
#include "video/renderers/renderer.h"
#include "video/video.h"

#ifdef ENABLE_OPENGL3_RENDERER
#include "video/renderers/opengl3/gl3_renderer.h"
#endif
#ifdef ENABLE_NULL_RENDERER
#include "video/renderers/null/null_renderer.h"
#endif

#define MAX_AVAILABLE_RENDERERS 8 ///< Maximum number of renderers that can be registered

/**
 * @brief Callback type for initializing a renderer
 * @param renderer Renderer structure to initialize with callbacks
 */
typedef void (*renderer_init)(renderer *renderer);

/**
 * List of all built-in renderers. Most preferred renderers at the top.
 */
static renderer_init all_renderers[] = {
#ifdef ENABLE_OPENGL3_RENDERER
    gl3_renderer_set_callbacks,
#endif
#ifdef ENABLE_NULL_RENDERER
    null_renderer_set_callbacks,
#endif
};
static int all_renderers_count = N_ELEMENTS(all_renderers); ///< Count of built-in renderers

/**
 * @brief Information about an available renderer
 */
static struct available_renderer {
    renderer_init set_callbacks;        ///< Callback to set up renderer function pointers
    const char *name;                   ///< Renderer name
    const char *description;            ///< Renderer description
    renderer_availability availability; ///< Availability
} available_renderers[MAX_AVAILABLE_RENDERERS];
static int renderer_count = 0; ///< Number of available renderers

static renderer current_renderer; ///< Currently active renderer
static video_mode current_mode;   ///< Output configuration last given to the renderer

static char const *const renderer_availability_names[] = {"Unavailable", "Healthy", "Only If Forced"};
static_assert(N_ELEMENTS(renderer_availability_names) == RENDERER_AVAILABILITY_COUNT,
              "Please update renderer_availability_names to match enum");

/**
 * @brief Scan for available renderers
 *
 * This is run at start to detect which renderers are available on the system.
 */
void video_scan_renderers(void) {
    renderer tmp;
    renderer_count = 0;
    log_debug("%d renderers are available", all_renderers_count);
    for(int i = 0; i < all_renderers_count; i++) {
        all_renderers[i](&tmp);
        if(renderer_count >= MAX_AVAILABLE_RENDERERS) {
            break;
        }
        struct available_renderer *next = &available_renderers[renderer_count];
        next->set_callbacks = all_renderers[i];
        next->availability = tmp.get_availability();
        next->name = tmp.get_name();
        log_debug("Renderer '%s' is '%s'", next->name, renderer_availability_names[next->availability]);
        if(next->availability != RENDERER_UNAVAILABLE) {
            next->description = tmp.get_description();
            renderer_count++;
        }
    }
}

/**
 * @brief Get information about a renderer by its index
 * @param index Renderer index
 * @param name Output for renderer name (can be NULL)
 * @param description Output for renderer description (can be NULL)
 * @return true if data was read, false if index is out of range
 */
bool video_get_renderer_info(int index, const char **name, const char **description) {
    if(index < 0 || index >= renderer_count) {
        return false;
    }
    if(name != NULL) {
        *name = available_renderers[index].name;
    }
    if(description != NULL) {
        *description = available_renderers[index].description;
    }
    return true;
}

/**
 * @brief Get the number of currently available renderers
 * @return Number of available renderers
 */
int video_get_renderer_count(void) {
    return renderer_count;
}

/**
 * @brief Attempt to find a renderer by name
 * @param try_name Renderer name to search for
 * @return true if renderer was found and set as current, false otherwise
 */
static bool hunt_renderer_by_name(const char *try_name) {
    for(int i = 0; i < renderer_count; i++) {
        if(strcmp(available_renderers[i].name, try_name) != 0) {
            continue;
        }
        available_renderers[i].set_callbacks(&current_renderer);
        return true;
    }
    return false;
}

/**
 * @brief Find the best available renderer
 *
 * Selects the first available renderer as the best option.
 *
 * @return true if a renderer was found and set as current, false otherwise
 */
static bool find_best_renderer(void) {
    for(int best = 0; best < renderer_count; best++) {
        if(available_renderers[best].availability == RENDERER_HEALTHY) {
            available_renderers[best].set_callbacks(&current_renderer);
            return true;
        }
    }
    return false;
}

/**
 * @brief Find and select a renderer
 *
 * Tries to find the specified renderer by name, falling back to the best
 * available renderer if not found or if no name is specified.
 *
 * @param try_name Preferred renderer name (NULL to use best available)
 * @return true if a renderer was found, false if no renderer is available
 */
static bool video_find_renderer(const char *try_name) {
    if(try_name != NULL && strlen(try_name) > 0) {
        if(hunt_renderer_by_name(try_name)) {
            log_info("Found configured renderer '%s'!", current_renderer.get_name());
            return true;
        }
        log_error("Unable to find specified renderer '%s', trying other alternatives ...", try_name);
    }
    if(find_best_renderer()) {
        log_info("Found available renderer '%s'!", current_renderer.get_name());
        return true;
    }
    log_error("Unable to find any available renderer!");
    memset(&current_renderer, 0, sizeof(renderer));
    return false;
}

video_mode video_mode_from_settings(const settings_video *v) {
    return (video_mode){
        .display = v->display,
        .screen_w = v->screen_w,
        .screen_h = v->screen_h,
        .refresh_rate = v->refresh_rate,
        .fs_mode = fullscreen_mode_from_int(v->fs_mode),
        .vsync = v->vsync,
        .aspect = v->aspect,
        .framerate_limit = v->framerate_limit,
        .fb_scale = v->fb_scale,
        .scaling_mode = v->scaling_mode,
    };
}

bool video_init(const char *try_name, const video_mode *mode) {
    if(!video_find_renderer(try_name)) {
        goto exit_0;
    }
    current_renderer.create(&current_renderer);
    if(!current_renderer.setup_context(current_renderer.ctx, mode)) {
        goto exit_1;
    }
    current_mode = *mode;
    return true;

exit_1:
    current_renderer.destroy(&current_renderer);
exit_0:
    return false;
}

void video_draw_atlas(bool draw_atlas) {
    current_renderer.signal_draw_atlas(current_renderer.ctx, draw_atlas);
}

bool video_reinit(const video_mode *mode) {
    current_mode = *mode;
    return current_renderer.reset_context_with(current_renderer.ctx, mode);
}

const video_mode *video_get_mode(void) {
    return &current_mode;
}

int video_get_display_count(void) {
    if(!SDL_WasInit(SDL_INIT_VIDEO)) {
        return 1;
    }
    const int count = SDL_GetNumVideoDisplays();
    return count > 0 ? count : 1;
}

const char *video_get_display_name(int display) {
    const char *name = SDL_WasInit(SDL_INIT_VIDEO) ? SDL_GetDisplayName(display) : NULL;
    return name != NULL ? name : "Unknown";
}

static int compare_display_modes(const void *a, const void *b) {
    const video_display_mode *ma = a;
    const video_display_mode *mb = b;
    if(ma->w != mb->w) {
        return ma->w - mb->w;
    }
    if(ma->h != mb->h) {
        return ma->h - mb->h;
    }
    return ma->refresh_rate - mb->refresh_rate;
}

static bool has_display_mode(const vector *modes, const video_display_mode *mode) {
    for(unsigned i = 0; i < vector_size(modes); i++) {
        if(compare_display_modes(vector_get(modes, i), mode) == 0) {
            return true;
        }
    }
    return false;
}

void video_get_display_modes(int display, vector *modes) {
    if(!SDL_WasInit(SDL_INIT_VIDEO)) {
        return;
    }
    SDL_DisplayMode sdl_mode;
    for(int i = 0; i < SDL_GetNumDisplayModes(display); i++) {
        if(SDL_GetDisplayMode(display, i, &sdl_mode) != 0 || sdl_mode.w < NATIVE_W || sdl_mode.h < NATIVE_H) {
            continue;
        }
        const video_display_mode mode = {sdl_mode.w, sdl_mode.h, sdl_mode.refresh_rate};
        if(!has_display_mode(modes, &mode)) {
            vector_append(modes, &mode);
        }
    }
    vector_sort(modes, compare_display_modes);
}

void video_signal_scene_change(void) {
    current_renderer.signal_scene_change(current_renderer.ctx);
}

void video_render_prepare(unsigned framebuffer_options) {
    current_renderer.render_prepare(current_renderer.ctx, framebuffer_options);
}

void video_render_finish(void) {
    current_renderer.render_finish(current_renderer.ctx);
}

void video_render_area_prepare(const irect *area) {
    current_renderer.render_area_prepare(current_renderer.ctx, area);
}

void video_render_area_finish(surface *dst) {
    current_renderer.render_area_finish(current_renderer.ctx, dst);
}

void video_close(void) {
    current_renderer.close_context(current_renderer.ctx);
    current_renderer.destroy(&current_renderer);
}

void video_move_target(int x, int y) {
    current_renderer.move_target(current_renderer.ctx, x, y);
}

void video_schedule_screenshot(video_screenshot_signal callback) {
    current_renderer.capture_screen(current_renderer.ctx, callback);
}

/**
 * @brief Internal helper to invoke the renderer's draw_surface function
 * @param sur Source surface to draw
 * @param dst Destination rectangle
 * @param remap_offset Palette remapping offset
 * @param remap_rounds Number of remapping iterations
 * @param palette_offset Palette offset
 * @param palette_limit Maximum palette index
 * @param opacity Opacity value (0-255)
 * @param flip_mode Flip mode flags
 * @param options Rendering options
 */
static inline void draw_args(const surface *sur, irect *dst, int remap_offset, int remap_rounds, int palette_offset,
                             int palette_limit, int opacity, unsigned int flip_mode, unsigned int options) {
    current_renderer.draw_surface(current_renderer.ctx, sur, dst, remap_offset, remap_rounds, palette_offset,
                                  palette_limit, opacity, flip_mode, options);
}

void video_draw_full(const surface *src_surface, int x, int y, int w, int h, int remap_offset, int remap_rounds,
                     int palette_offset, int palette_limit, int opacity, unsigned int flip_mode, unsigned int options) {
    irect dst = irect_create(x, y, w, h);
    draw_args(src_surface, &dst, remap_offset, remap_rounds, palette_offset, palette_limit, opacity, flip_mode,
              options);
}

void video_draw_offset(const surface *src_surface, int x, int y, int offset, int limit) {
    irect dst = irect_create(x, y, src_surface->render_w, src_surface->render_h);
    draw_args(src_surface, &dst, 0, 0, offset, limit, 255, 0, 0);
}

void video_draw_size(const surface *src_surface, int x, int y, int w, int h) {
    irect dst = irect_create(x, y, w, h);
    draw_args(src_surface, &dst, 0, 0, 0, 255, 255, 0, 0);
}

void video_draw(const surface *src_surface, int x, int y) {
    irect dst = irect_create(x, y, src_surface->render_w, src_surface->render_h);
    draw_args(src_surface, &dst, 0, 0, 0, 255, 255, 0, 0);
}

void video_draw_remap(const surface *src_surface, int x, int y, int remap_offset, int remap_rounds,
                      unsigned int options) {
    irect dst = irect_create(x, y, src_surface->render_w, src_surface->render_h);
    draw_args(src_surface, &dst, remap_offset, remap_rounds, 0, 255, 255, 0, options);
}
