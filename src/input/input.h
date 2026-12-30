/**
 * @file input.h
 * @brief Public input subsystem API
 * @copyright MIT License
 * @date 2026
 * @author OpenOMF Project
 */

#ifndef INPUT_H
#define INPUT_H

#include "input/input_types.h"
#include <stdbool.h>

/**
 * @brief Probe the built-in backends. Must be called once before input_init.
 */
void input_scan_backends(void);

/**
 * @brief Look up an available backend by index.
 * @param index Backend index, 0 ... input_get_backend_count() - 1.
 * @param name Out: short name. May be NULL.
 * @param description Out: human-readable description. May be NULL.
 * @return true on success, false if index is out of range.
 */
bool input_get_backend_info(int index, const char **name, const char **description);

/**
 * @brief Number of available backends.
 */
int input_get_backend_count(void);

/**
 * @brief Initialize the input subsystem.
 * @param try_name Backend name to use, or NULL/empty to auto-pick the first available.
 * @return true on success.
 */
bool input_init(const char *try_name);

/**
 * @brief Close the input subsystem.
 */
void input_close(void);

bool input_poll_event(omf_event *event);
void input_set_cursor_visible(bool visible);
void input_set_text_input_active(bool active);
char *input_get_clipboard_text(void);

const uint8_t *input_get_keyboard_state(int *num_keys);
omf_scancode input_scancode_from_name(const char *name);
const char *input_scancode_name(omf_scancode scancode);

int input_controller_count(void);
const char *input_controller_name(int device_index);
omf_controller_id input_controller_open(int device_index);
void input_controller_close(omf_controller_id id);
int32_t input_controller_instance_id(omf_controller_id id);
bool input_controller_attached(omf_controller_id id);
int16_t input_controller_get_axis(omf_controller_id id, omf_controller_axis axis);
bool input_controller_get_button(omf_controller_id id, omf_controller_button button);
void input_controller_rumble(omf_controller_id id, float magnitude, int duration_ms);

#endif // INPUT_H
