#include "input/backends/null/null_input_backend.h"
#include "input/backends/input_backend.h"
#include "utils/log.h"

static uint8_t empty_keystate[OMF_SCANCODE_MAX];

static input_backend_availability get_availability(void) {
    return INPUT_BACKEND_ONLY_IF_FORCED;
}

static const char *get_description(void) {
    return "NULL input";
}

static const char *get_name(void) {
    return "NULL";
}

static void create_backend(input_backend *backend) {
    (void)backend;
}

static void destroy_backend(input_backend *backend) {
    (void)backend;
}

static bool setup_backend_context(void *ctx) {
    (void)ctx;
    log_info("NULL input backend initialized!");
    return true;
}

static void close_backend_context(void *ctx) {
    (void)ctx;
    log_info("NULL input backend closed!");
}

static bool poll_event(void *ctx, omf_event *event) {
    (void)ctx;
    (void)event;
    return false;
}

static void set_cursor_visible(void *ctx, bool visible) {
    (void)ctx;
    (void)visible;
}

static void set_text_input_active(void *ctx, bool active) {
    (void)ctx;
    (void)active;
}

static char *get_clipboard_text(void *ctx) {
    (void)ctx;
    return NULL;
}

static const uint8_t *get_keyboard_state(void *ctx, int *num_keys) {
    (void)ctx;
    if(num_keys) {
        *num_keys = OMF_SCANCODE_MAX;
    }
    return empty_keystate;
}

static int controller_count(void *ctx) {
    (void)ctx;
    return 0;
}

static const char *controller_name(void *ctx, int device_index) {
    (void)ctx;
    (void)device_index;
    return NULL;
}

static omf_controller_id controller_open(void *ctx, int device_index) {
    (void)ctx;
    (void)device_index;
    return -1;
}

static void controller_close(void *ctx, omf_controller_id id) {
    (void)ctx;
    (void)id;
}

static int32_t controller_instance_id(void *ctx, omf_controller_id id) {
    (void)ctx;
    (void)id;
    return -1;
}

static bool controller_attached(void *ctx, omf_controller_id id) {
    (void)ctx;
    (void)id;
    return false;
}

static int16_t controller_get_axis(void *ctx, omf_controller_id id, omf_controller_axis axis) {
    (void)ctx;
    (void)id;
    (void)axis;
    return 0;
}

static bool controller_get_button(void *ctx, omf_controller_id id, omf_controller_button button) {
    (void)ctx;
    (void)id;
    (void)button;
    return false;
}

static void controller_rumble(void *ctx, omf_controller_id id, float magnitude, int duration_ms) {
    (void)ctx;
    (void)id;
    (void)magnitude;
    (void)duration_ms;
}

void null_input_backend_set_callbacks(input_backend *null_backend) {
    null_backend->get_availability = get_availability;
    null_backend->get_description = get_description;
    null_backend->get_name = get_name;
    null_backend->create = create_backend;
    null_backend->destroy = destroy_backend;
    null_backend->setup_context = setup_backend_context;
    null_backend->close_context = close_backend_context;
    null_backend->poll_event = poll_event;
    null_backend->set_cursor_visible = set_cursor_visible;
    null_backend->set_text_input_active = set_text_input_active;
    null_backend->get_clipboard_text = get_clipboard_text;
    null_backend->get_keyboard_state = get_keyboard_state;
    null_backend->controller_count = controller_count;
    null_backend->controller_name = controller_name;
    null_backend->controller_open = controller_open;
    null_backend->controller_close = controller_close;
    null_backend->controller_instance_id = controller_instance_id;
    null_backend->controller_attached = controller_attached;
    null_backend->controller_get_axis = controller_get_axis;
    null_backend->controller_get_button = controller_get_button;
    null_backend->controller_rumble = controller_rumble;
}
