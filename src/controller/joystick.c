#include "controller/joystick.h"
#include "input/input.h"
#include "utils/allocator.h"
#include "utils/log.h"
#include <stdlib.h>
#include <string.h>

#define UP -32768
#define DOWN 32767
#define LEFT -32768
#define RIGHT 32767
#define CENTER 0

void joystick_free(controller *ctrl) {
    joystick *k = ctrl->data;
    input_controller_close(k->joy);
    omf_free(k->keys);
    omf_free(k);
}

static inline void joystick_cmd(controller *ctrl, int action, ctrl_event **ev) {
    controller_cmd(ctrl, action, ev);
}

int joystick_count(void) {
    return input_controller_count();
}

int joystick_nth_id(int n) {
    int count = input_controller_count();
    if(n >= 1 && n <= count) {
        return n - 1;
    }
    return -1;
}

int joystick_offset(int id, const char *name) {
    int offset = 0;
    for(int i = 0; i < id; i++) {
        const char *other = input_controller_name(i);
        if(i != id && other && !strcmp(name, other)) {
            offset++;
        }
    }
    return offset;
}

int joystick_name_to_id(const char *name, int offset) {
    int count = input_controller_count();
    for(int i = 0; i < count; i++) {
        const char *other = input_controller_name(i);
        if(other && !strcmp(name, other)) {
            if(offset) {
                offset--;
            } else {
                return i;
            }
        }
    }
    return -1;
}

static int internal_joystick_poll(joystick *k, controller *ctrl, ctrl_event **ev, bool allow_esc) {
    if(!input_controller_attached(k->joy)) {
        controller_close(ctrl, ev);
        return 0;
    }

    int16_t x_axis = input_controller_get_axis(k->joy, (omf_controller_axis)k->keys->x_axis);
    int16_t y_axis = input_controller_get_axis(k->joy, (omf_controller_axis)k->keys->y_axis);
    bool dpadup = input_controller_get_button(k->joy, (omf_controller_button)k->keys->dpad[0]);
    bool dpaddown = input_controller_get_button(k->joy, (omf_controller_button)k->keys->dpad[1]);
    bool dpadleft = input_controller_get_button(k->joy, (omf_controller_button)k->keys->dpad[2]);
    bool dpadright = input_controller_get_button(k->joy, (omf_controller_button)k->keys->dpad[3]);

    int action = ACT_NONE;

    if(x_axis <= LEFT / 2 && y_axis <= UP / 2) {
        action = ACT_UP | ACT_LEFT;
    } else if(x_axis <= LEFT / 2 && y_axis >= DOWN / 2) {
        action = ACT_DOWN | ACT_LEFT;
    } else if(x_axis >= RIGHT / 2 && y_axis <= UP / 2) {
        action = ACT_UP | ACT_RIGHT;
    } else if(x_axis >= RIGHT / 2 && y_axis >= DOWN / 2) {
        action = ACT_DOWN | ACT_RIGHT;
    } else if(x_axis >= RIGHT / 2) {
        action = ACT_RIGHT;
    } else if(x_axis <= LEFT / 2) {
        action = ACT_LEFT;
    } else if(y_axis <= UP / 2) {
        action = ACT_UP;
    } else if(y_axis >= DOWN / 2) {
        action = ACT_DOWN;
    } else if(dpadup && dpadleft) {
        action = ACT_UP | ACT_LEFT;
    } else if(dpaddown && dpadleft) {
        action = ACT_DOWN | ACT_LEFT;
    } else if(dpadup && dpadright) {
        action = ACT_UP | ACT_RIGHT;
    } else if(dpaddown && dpadright) {
        action = ACT_DOWN | ACT_RIGHT;
    } else if(dpadright) {
        action = ACT_RIGHT;
    } else if(dpadleft) {
        action = ACT_LEFT;
    } else if(dpadup) {
        action = ACT_UP;
    } else if(dpaddown) {
        action = ACT_DOWN;
    }

    if(input_controller_get_button(k->joy, (omf_controller_button)k->keys->punch)) {
        action |= ACT_PUNCH;
    } else if(input_controller_get_button(k->joy, (omf_controller_button)k->keys->kick)) {
        action |= ACT_KICK;
    }

    if(action) {
        joystick_cmd(ctrl, action, ev);
    }

    if(allow_esc && input_controller_get_button(k->joy, (omf_controller_button)k->keys->escape)) {
        joystick_cmd(ctrl, ACT_ESC, ev);
    }

    if(ctrl->current == 0) {
        joystick_cmd(ctrl, ACT_STOP, ev);
    }

    return 0;
}

int joystick_poll(controller *ctrl, ctrl_event **ev) {
    joystick *k = ctrl->data;

    ctrl->last = ctrl->current;
    ctrl->current = 0;

    return internal_joystick_poll(k, ctrl, ev, false);
}

int joystick_rumble(controller *ctrl, float magnitude, int duration) {
    joystick *k = ctrl->data;
    if(k->rumble == 1) {
        input_controller_rumble(k->joy, magnitude, duration);
    }
    return 0;
}

static inline void internal_joystick_default_keys(joystick_keys *keys) {
    keys->x_axis = OMF_CONTROLLER_AXIS_LEFTX;
    keys->y_axis = OMF_CONTROLLER_AXIS_LEFTY;
    keys->dpad[0] = OMF_CONTROLLER_BUTTON_DPAD_UP;
    keys->dpad[1] = OMF_CONTROLLER_BUTTON_DPAD_DOWN;
    keys->dpad[2] = OMF_CONTROLLER_BUTTON_DPAD_LEFT;
    keys->dpad[3] = OMF_CONTROLLER_BUTTON_DPAD_RIGHT;
    keys->punch = OMF_CONTROLLER_BUTTON_A;
    keys->kick = OMF_CONTROLLER_BUTTON_B;
    keys->escape = OMF_CONTROLLER_BUTTON_START;
}

int joystick_create(controller *ctrl, int joystick_id) {
    joystick *k = omf_calloc(1, sizeof(joystick));
    k->keys = omf_calloc(1, sizeof(joystick_keys));
    internal_joystick_default_keys(k->keys);
    k->rumble = 1;
    ctrl->data = k;
    ctrl->type = CTRL_TYPE_GAMEPAD;
    ctrl->poll_fun = &joystick_poll;
    ctrl->free_fun = &joystick_free;
    ctrl->rumble_fun = joystick_rumble;
    ctrl->supports_delay = true;

    k->joy = input_controller_open(joystick_id);
    if(k->joy >= 0) {
        log_debug("Game controller initialized");
        return 1;
    }

    log_error("Failed to open game controller %d", joystick_id);
    return 0;
}

static vector every_gamepad;

bool joystick_init(void) {
    int num_joysticks = input_controller_count();
    vector_create_with_size(&every_gamepad, sizeof(omf_controller_id), num_joysticks);

    for(int idx = 0; idx < num_joysticks; idx++) {
        joystick_deviceadded(idx);
    }
    return true;
}

void joystick_close(void) {
    iterator it;
    vector_iter_begin(&every_gamepad, &it);
    omf_controller_id *gamepad;
    foreach(it, gamepad) {
        input_controller_close(*gamepad);
    }
    vector_free(&every_gamepad);
}

void joystick_menu_poll_all(controller *menu_ctrl, ctrl_event **ev) {
    if(vector_size(&every_gamepad) == 0) {
        return;
    }

    joystick k;
    memset(&k, 0, sizeof(k));
    joystick_keys keys;
    internal_joystick_default_keys(&keys);
    k.keys = &keys;

    iterator it;
    vector_iter_begin(&every_gamepad, &it);
    omf_controller_id *gamepad;
    foreach(it, gamepad) {
        k.joy = *gamepad;
        internal_joystick_poll(&k, menu_ctrl, ev, true);
    }
}

void joystick_deviceadded(int device_index) {
    omf_controller_id gamepad = input_controller_open(device_index);
    if(gamepad < 0) {
        return;
    }
    vector_append(&every_gamepad, &gamepad);
}

void joystick_deviceremoved(int instance_id) {
    unsigned gamepad_count = vector_size(&every_gamepad);
    for(unsigned idx = 0; idx < gamepad_count; idx++) {
        omf_controller_id gamepad = *(omf_controller_id *)vector_get(&every_gamepad, idx);
        if(input_controller_instance_id(gamepad) == instance_id) {
            input_controller_close(gamepad);
            vector_swapdelete_at(&every_gamepad, idx);
            return;
        }
    }
}
