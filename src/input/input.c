#include "input/input.h"
#include "input/backends/input_backend.h"
#include "utils/c_array_util.h"
#include "utils/log.h"

#include <assert.h>
#include <string.h>

#ifdef ENABLE_SDL_INPUT_BACKEND
#include "input/backends/sdl/sdl_input_backend.h"
#endif
#ifdef ENABLE_NULL_INPUT_BACKEND
#include "input/backends/null/null_input_backend.h"
#endif

#define MAX_AVAILABLE_BACKENDS 8

typedef void (*input_backend_init)(input_backend *backend);

// All built-in backends, most preferred first.
static input_backend_init all_backends[] = {
#ifdef ENABLE_SDL_INPUT_BACKEND
    sdl_input_backend_set_callbacks,
#endif
#ifdef ENABLE_NULL_INPUT_BACKEND
    null_input_backend_set_callbacks,
#endif
};
static int all_backends_count = N_ELEMENTS(all_backends);

// Backends present on this platform -- filled by input_scan_backends.
static struct available_backend {
    input_backend_init set_callbacks;
    const char *name;
    const char *description;
    input_backend_availability availability;
} available_backends[MAX_AVAILABLE_BACKENDS];
static int input_backend_count = 0;

static input_backend current_backend;

static char const *const availability_names[] = {"Unavailable", "Healthy", "Only If Forced"};
static_assert(N_ELEMENTS(availability_names) == INPUT_BACKEND_AVAILABILITY_COUNT,
              "Please update availability_names to match enum");

void input_scan_backends(void) {
    input_backend tmp;
    input_backend_count = 0;
    for(int i = 0; i < all_backends_count; i++) {
        all_backends[i](&tmp);
        if(input_backend_count >= MAX_AVAILABLE_BACKENDS) {
            break;
        }
        struct available_backend *next = &available_backends[input_backend_count];
        next->set_callbacks = all_backends[i];
        next->availability = tmp.get_availability();
        next->name = tmp.get_name();
        log_debug("Input backend '%s' is '%s'", next->name, availability_names[next->availability]);
        if(next->availability != INPUT_BACKEND_UNAVAILABLE) {
            next->description = tmp.get_description();
            input_backend_count++;
        }
    }
}

bool input_get_backend_info(const int index, const char **name, const char **description) {
    if(index < 0 || index >= input_backend_count) {
        return false;
    }
    if(name != NULL) {
        *name = available_backends[index].name;
    }
    if(description != NULL) {
        *description = available_backends[index].description;
    }
    return true;
}

int input_get_backend_count(void) {
    return input_backend_count;
}

static bool hunt_backend_by_name(const char *try_name) {
    for(int i = 0; i < input_backend_count; i++) {
        if(strcmp(available_backends[i].name, try_name) != 0) {
            continue;
        }
        available_backends[i].set_callbacks(&current_backend);
        return true;
    }
    return false;
}

static bool find_best_backend(void) {
    for(int best = 0; best < input_backend_count; best++) {
        if(available_backends[best].availability == INPUT_BACKEND_HEALTHY) {
            available_backends[best].set_callbacks(&current_backend);
            return true;
        }
    }
    return false;
}

static bool input_find_backend(const char *try_name) {
    if(try_name != NULL && strlen(try_name) > 0) {
        if(hunt_backend_by_name(try_name)) {
            log_info("Found configured input backend '%s'!", current_backend.get_name());
            return true;
        }
        log_error("Unable to find specified input backend '%s', trying other alternatives ...", try_name);
    }
    if(find_best_backend()) {
        log_info("Found available input backend '%s'!", current_backend.get_name());
        return true;
    }
    log_error("Unable to find any available input backend!");
    memset(&current_backend, 0, sizeof(input_backend));
    return false;
}

bool input_init(const char *try_name) {
    if(!input_find_backend(try_name)) {
        goto exit_0;
    }
    current_backend.create(&current_backend);
    if(!current_backend.setup_context(current_backend.ctx)) {
        goto exit_1;
    }
    return true;

exit_1:
    current_backend.destroy(&current_backend);
exit_0:
    return false;
}

void input_close(void) {
    current_backend.close_context(current_backend.ctx);
    current_backend.destroy(&current_backend);
}

bool input_poll_event(omf_event *event) {
    return current_backend.poll_event ? current_backend.poll_event(current_backend.ctx, event) : false;
}

void input_set_cursor_visible(bool visible) {
    if(current_backend.set_cursor_visible) {
        current_backend.set_cursor_visible(current_backend.ctx, visible);
    }
}

void input_set_text_input_active(bool active) {
    if(current_backend.set_text_input_active) {
        current_backend.set_text_input_active(current_backend.ctx, active);
    }
}

char *input_get_clipboard_text(void) {
    return current_backend.get_clipboard_text ? current_backend.get_clipboard_text(current_backend.ctx) : NULL;
}

const uint8_t *input_get_keyboard_state(int *num_keys) {
    return current_backend.get_keyboard_state ? current_backend.get_keyboard_state(current_backend.ctx, num_keys)
                                              : NULL;
}

int input_controller_count(void) {
    return current_backend.controller_count ? current_backend.controller_count(current_backend.ctx) : 0;
}

const char *input_controller_name(int device_index) {
    return current_backend.controller_name ? current_backend.controller_name(current_backend.ctx, device_index) : NULL;
}

omf_controller_id input_controller_open(int device_index) {
    return current_backend.controller_open ? current_backend.controller_open(current_backend.ctx, device_index) : -1;
}

void input_controller_close(omf_controller_id id) {
    if(current_backend.controller_close) {
        current_backend.controller_close(current_backend.ctx, id);
    }
}

int32_t input_controller_instance_id(omf_controller_id id) {
    return current_backend.controller_instance_id ? current_backend.controller_instance_id(current_backend.ctx, id)
                                                  : -1;
}

bool input_controller_attached(omf_controller_id id) {
    return current_backend.controller_attached ? current_backend.controller_attached(current_backend.ctx, id) : false;
}

int16_t input_controller_get_axis(omf_controller_id id, omf_controller_axis axis) {
    return current_backend.controller_get_axis ? current_backend.controller_get_axis(current_backend.ctx, id, axis) : 0;
}

bool input_controller_get_button(omf_controller_id id, omf_controller_button button) {
    return current_backend.controller_get_button
               ? current_backend.controller_get_button(current_backend.ctx, id, button)
               : false;
}

void input_controller_rumble(omf_controller_id id, float magnitude, int duration_ms) {
    if(current_backend.controller_rumble) {
        current_backend.controller_rumble(current_backend.ctx, id, magnitude, duration_ms);
    }
}
