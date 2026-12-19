#include "video/renderers/null/null_renderer.h"

#include "utils/log.h"
#include "video/renderers/renderer.h"

static renderer_availability get_availability(void) {
    return RENDERER_ONLY_IF_FORCED;
}

static const char *get_description(void) {
    return "Zero output renderer";
}

static const char *get_name(void) {
    return "NULL";
}

static bool setup_context(void *userdata, const video_mode *mode) {
    log_info("NULL Renderer initialized!");
    return true;
}

static bool reset_context_with(void *userdata, const video_mode *mode) {
    log_info("NULL renderer reset.");
    return true;
}

static void close_context(void *userdata) {
    log_info("NULL renderer closed.");
}

static void draw_surface(void *userdata, const surface *src_surface, irect *dst, int remap_offset, int remap_rounds,
                         int palette_offset, int palette_limit, int opacity, unsigned int flip_mode,
                         unsigned int options) {
}
static void move_target(void *userdata, int x, int y) {
}
static void render_prepare(void *userdata, unsigned framebuffer_options) {
}

static void render_finish(void *userdata) {
}
static void render_area_prepare(void *userdata, const irect *area) {
}
static void render_area_finish(void *userdata, surface *dst) {
}

static void capture_screen(void *userdata, video_screenshot_signal screenshot_cb) {
}

static void signal_scene_change(void *userdata) {
}
static void signal_draw_atlas(void *userdata, bool toggle) {
}

static void renderer_create(renderer *gl3_renderer) {
}
static void renderer_destroy(renderer *gl3_renderer) {
}

static int get_display_count(void) {
    return 1;
}

static const char *get_display_name(int display) {
    (void)display;
    return "NULL";
}

static void get_display_modes(int display, vector *modes) {
    (void)display;
    (void)modes;
}

void null_renderer_set_callbacks(renderer *gl3_renderer) {
    gl3_renderer->get_availability = get_availability;
    gl3_renderer->get_description = get_description;
    gl3_renderer->get_name = get_name;

    gl3_renderer->create = renderer_create;
    gl3_renderer->destroy = renderer_destroy;

    gl3_renderer->setup_context = setup_context;
    gl3_renderer->reset_context_with = reset_context_with;
    gl3_renderer->close_context = close_context;

    gl3_renderer->draw_surface = draw_surface;
    gl3_renderer->move_target = move_target;
    gl3_renderer->render_prepare = render_prepare;
    gl3_renderer->render_finish = render_finish;
    gl3_renderer->render_area_prepare = render_area_prepare;
    gl3_renderer->render_area_finish = render_area_finish;

    gl3_renderer->capture_screen = capture_screen;
    gl3_renderer->signal_scene_change = signal_scene_change;
    gl3_renderer->signal_draw_atlas = signal_draw_atlas;

    gl3_renderer->get_display_count = get_display_count;
    gl3_renderer->get_display_name = get_display_name;
    gl3_renderer->get_display_modes = get_display_modes;
}
