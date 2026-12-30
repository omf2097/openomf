/**
 * @file input_backend.h
 * @brief Input backend vtable
 * @copyright MIT License
 * @date 2026
 * @author OpenOMF Project
 */

#ifndef INPUT_BACKEND_H
#define INPUT_BACKEND_H

#include "input/input_types.h"
#include <stdbool.h>

typedef struct input_backend input_backend;

typedef enum
{
    INPUT_BACKEND_UNAVAILABLE,
    INPUT_BACKEND_HEALTHY,
    INPUT_BACKEND_ONLY_IF_FORCED,

    INPUT_BACKEND_AVAILABILITY_COUNT,
} input_backend_availability;

typedef input_backend_availability (*get_input_backend_availability_fn)(void);
typedef const char *(*get_input_backend_description_fn)(void);
typedef const char *(*get_input_backend_name_fn)(void);

// Lifecycle.
typedef void (*create_input_backend_fn)(input_backend *backend);
typedef void (*destroy_input_backend_fn)(input_backend *backend);
typedef bool (*setup_input_backend_context_fn)(void *ctx);
typedef void (*close_input_backend_context_fn)(void *ctx);

// Events, cursor, text input, clipboard
typedef bool (*poll_input_event_fn)(void *ctx, omf_event *event);
typedef void (*set_cursor_visible_fn)(void *ctx, bool visible);
typedef void (*set_text_input_active_fn)(void *ctx, bool active);
typedef char *(*get_clipboard_text_fn)(void *ctx); // Caller frees with omf_free()

// Keyboard state
typedef const uint8_t *(*get_keyboard_state_fn)(void *ctx, int *num_keys);

// Game controllers
typedef int (*controller_count_fn)(void *ctx);
typedef const char *(*controller_name_fn)(void *ctx, int device_index);
typedef omf_controller_id (*controller_open_fn)(void *ctx, int device_index);
typedef void (*controller_close_fn)(void *ctx, omf_controller_id id);
typedef int32_t (*controller_instance_id_fn)(void *ctx, omf_controller_id id);
typedef bool (*controller_attached_fn)(void *ctx, omf_controller_id id);
typedef int16_t (*controller_get_axis_fn)(void *ctx, omf_controller_id id, omf_controller_axis axis);
typedef bool (*controller_get_button_fn)(void *ctx, omf_controller_id id, omf_controller_button button);
typedef void (*controller_rumble_fn)(void *ctx, omf_controller_id id, float magnitude, int duration_ms);

struct input_backend {
    get_input_backend_availability_fn get_availability;
    get_input_backend_description_fn get_description;
    get_input_backend_name_fn get_name;

    create_input_backend_fn create;
    destroy_input_backend_fn destroy;

    setup_input_backend_context_fn setup_context;
    close_input_backend_context_fn close_context;

    poll_input_event_fn poll_event;
    set_cursor_visible_fn set_cursor_visible;
    set_text_input_active_fn set_text_input_active;
    get_clipboard_text_fn get_clipboard_text;

    get_keyboard_state_fn get_keyboard_state;

    controller_count_fn controller_count;
    controller_name_fn controller_name;
    controller_open_fn controller_open;
    controller_close_fn controller_close;
    controller_instance_id_fn controller_instance_id;
    controller_attached_fn controller_attached;
    controller_get_axis_fn controller_get_axis;
    controller_get_button_fn controller_get_button;
    controller_rumble_fn controller_rumble;

    void *ctx;
};

#endif // INPUT_BACKEND_H
