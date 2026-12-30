#include "input/backends/sdl/sdl_input_backend.h"
#include "controller/game_controller_db.h"
#include "platform/msgbox.h"
#include "utils/allocator.h"
#include "utils/c_string_util.h"
#include "utils/log.h"

#include <SDL.h>
#include <string.h>

#define MAX_OPEN_CONTROLLERS 8

typedef struct sdl_controller_slot {
    bool in_use;
    SDL_GameController *pad;
    SDL_Haptic *haptic;
    bool rumble_supported;
} sdl_controller_slot;

typedef struct sdl_input_ctx {
    bool haptic_initialized;
    sdl_controller_slot slots[MAX_OPEN_CONTROLLERS];
} sdl_input_ctx;

static input_backend_availability get_availability(void) {
    return INPUT_BACKEND_HEALTHY;
}

static const char *get_description(void) {
    return "SDL2 input";
}

static const char *get_name(void) {
    return "SDL";
}

static void create_backend(input_backend *backend) {
    backend->ctx = omf_calloc(1, sizeof(sdl_input_ctx));
}

static void destroy_backend(input_backend *backend) {
    omf_free(backend->ctx);
}

static void scan_game_controllers(void) {
    log_info("Found %d joysticks attached", SDL_NumJoysticks());
    char guid_str[33];
    for(int i = 0; i < SDL_NumJoysticks(); i++) {
        SDL_Joystick *joy = SDL_JoystickOpen(i);
        if(joy) {
            SDL_JoystickGUID guid = SDL_JoystickGetGUID(joy);
            SDL_JoystickGetGUIDString(guid, guid_str, sizeof(guid_str));
            log_info("Opened Joystick %d", i);
            log_info(" * Name:              %s", SDL_JoystickNameForIndex(i));
            log_info(" * Number of Axes:    %d", SDL_JoystickNumAxes(joy));
            log_info(" * Number of Buttons: %d", SDL_JoystickNumButtons(joy));
            log_info(" * Number of Balls:   %d", SDL_JoystickNumBalls(joy));
            log_info(" * Number of Hats:    %d", SDL_JoystickNumHats(joy));
            log_info(" * GUID          :    %s", guid_str);
            SDL_JoystickClose(joy);
        } else {
            log_info("Joystick %d is unsupported", i);
        }
    }
}

static bool setup_backend_context(void *ptr) {
    sdl_input_ctx *ctx = (sdl_input_ctx *)ptr;
    if(SDL_InitSubSystem(SDL_INIT_EVENTS | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) != 0) {
        err_msgbox("SDL input initialization failed: %s", SDL_GetError());
        return false;
    }
    ctx->haptic_initialized = (SDL_InitSubSystem(SDL_INIT_HAPTIC) == 0);
    if(!ctx->haptic_initialized) {
        log_warn("Haptic subsystem failed to initialize -- rumble will be disabled.");
    }
    joystick_load_external_mappings();
    scan_game_controllers();
    log_info("SDL input backend initialized!");
    return true;
}

static void close_slot(sdl_controller_slot *slot) {
    if(!slot->in_use) {
        return;
    }
    if(slot->haptic) {
        SDL_HapticClose(slot->haptic);
    }
    if(slot->pad) {
        SDL_GameControllerClose(slot->pad);
    }
    memset(slot, 0, sizeof(*slot));
}

static void close_backend_context(void *ptr) {
    sdl_input_ctx *ctx = (sdl_input_ctx *)ptr;
    for(int i = 0; i < MAX_OPEN_CONTROLLERS; i++) {
        close_slot(&ctx->slots[i]);
    }
    if(ctx->haptic_initialized) {
        SDL_QuitSubSystem(SDL_INIT_HAPTIC);
        ctx->haptic_initialized = false;
    }
    SDL_QuitSubSystem(SDL_INIT_EVENTS | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
    log_info("SDL input backend closed!");
}

static uint16_t translate_mods(uint16_t sdl_mod) {
    uint16_t mod = OMF_KMOD_NONE;
    if(sdl_mod & KMOD_CTRL) {
        mod |= OMF_KMOD_CTRL;
    }
    if(sdl_mod & KMOD_SHIFT) {
        mod |= OMF_KMOD_SHIFT;
    }
    if(sdl_mod & KMOD_ALT) {
        mod |= OMF_KMOD_ALT;
    }
    return mod;
}

static bool poll_event(void *ptr, omf_event *out) {
    (void)ptr;
    SDL_Event ev;
    while(SDL_PollEvent(&ev)) {
        memset(out, 0, sizeof(*out));
        switch(ev.type) {
            case SDL_QUIT:
                out->type = OMF_EVENT_QUIT;
                return true;

            case SDL_KEYDOWN:
            case SDL_KEYUP:
                out->type = (ev.type == SDL_KEYDOWN) ? OMF_EVENT_KEY_DOWN : OMF_EVENT_KEY_UP;
                out->key.scancode = (omf_scancode)ev.key.keysym.scancode;
                out->key.sym = (omf_keycode)ev.key.keysym.sym;
                out->key.mod = translate_mods(ev.key.keysym.mod);
                out->key.repeat = ev.key.repeat != 0;
                return true;

            case SDL_TEXTINPUT:
                out->type = OMF_EVENT_TEXT_INPUT;
                snprintf(out->text.text, sizeof(out->text.text), "%s", ev.text.text);
                return true;

            case SDL_JOYDEVICEADDED:
                out->type = OMF_EVENT_JOY_ADDED;
                out->jdevice.which = ev.jdevice.which;
                return true;

            case SDL_JOYDEVICEREMOVED:
                out->type = OMF_EVENT_JOY_REMOVED;
                out->jdevice.which = ev.jdevice.which;
                return true;

            case SDL_MOUSEMOTION:
                out->type = OMF_EVENT_MOUSE_MOTION;
                return true;

            case SDL_WINDOWEVENT:
                switch(ev.window.event) {
                    case SDL_WINDOWEVENT_MINIMIZED:
                        out->type = OMF_EVENT_WINDOW_MINIMIZED;
                        return true;
                    case SDL_WINDOWEVENT_HIDDEN:
                        out->type = OMF_EVENT_WINDOW_HIDDEN;
                        return true;
                    case SDL_WINDOWEVENT_MAXIMIZED:
                        out->type = OMF_EVENT_WINDOW_MAXIMIZED;
                        return true;
                    case SDL_WINDOWEVENT_RESTORED:
                        out->type = OMF_EVENT_WINDOW_RESTORED;
                        return true;
                    case SDL_WINDOWEVENT_SHOWN:
                        out->type = OMF_EVENT_WINDOW_SHOWN;
                        return true;
                    default:
                        break;
                }
                break;

            default:
                break;
        }
    }
    return false;
}

static void set_cursor_visible(void *ptr, bool visible) {
    (void)ptr;
    SDL_ShowCursor(visible ? SDL_ENABLE : SDL_DISABLE);
}

static void set_text_input_active(void *ptr, bool active) {
    (void)ptr;
    if(active) {
        if(!SDL_IsTextInputActive()) {
            SDL_StartTextInput();
        }
    } else {
        if(SDL_IsTextInputActive()) {
            SDL_StopTextInput();
        }
    }
}

static char *get_clipboard_text(void *ptr) {
    (void)ptr;
    if(!SDL_HasClipboardText()) {
        return NULL;
    }
    char *sdl_clip = SDL_GetClipboardText();
    if(!sdl_clip) {
        return NULL;
    }
    char *copy = omf_strdup(sdl_clip);
    SDL_free(sdl_clip);
    return copy;
}

static const uint8_t *get_keyboard_state(void *ptr, int *num_keys) {
    (void)ptr;
    return SDL_GetKeyboardState(num_keys);
}

static int controller_count(void *ptr) {
    (void)ptr;
    return SDL_NumJoysticks();
}

static const char *controller_name(void *ptr, int device_index) {
    (void)ptr;
    return SDL_JoystickNameForIndex(device_index);
}

static omf_controller_id controller_open(void *ptr, int device_index) {
    sdl_input_ctx *ctx = (sdl_input_ctx *)ptr;
    int slot_idx = -1;
    for(int i = 0; i < MAX_OPEN_CONTROLLERS; i++) {
        if(!ctx->slots[i].in_use) {
            slot_idx = i;
            break;
        }
    }
    if(slot_idx < 0) {
        log_error("No free controller slots available");
        return -1;
    }

    SDL_GameController *pad = SDL_GameControllerOpen(device_index);
    if(!pad) {
        log_error("Failed to open game controller %d: %s", device_index, SDL_GetError());
        return -1;
    }

    sdl_controller_slot *slot = &ctx->slots[slot_idx];
    slot->in_use = true;
    slot->pad = pad;
    slot->haptic = SDL_HapticOpenFromJoystick(SDL_GameControllerGetJoystick(pad));
    if(slot->haptic && SDL_HapticRumbleSupported(slot->haptic) && SDL_HapticRumbleInit(slot->haptic) == 0) {
        slot->rumble_supported = true;
    }
    return slot_idx;
}

static sdl_controller_slot *get_slot(void *ptr, omf_controller_id id) {
    sdl_input_ctx *ctx = (sdl_input_ctx *)ptr;
    if(id < 0 || id >= MAX_OPEN_CONTROLLERS || !ctx->slots[id].in_use) {
        return NULL;
    }
    return &ctx->slots[id];
}

static void controller_close(void *ptr, omf_controller_id id) {
    sdl_controller_slot *slot = get_slot(ptr, id);
    if(slot) {
        close_slot(slot);
    }
}

static int32_t controller_instance_id(void *ptr, omf_controller_id id) {
    sdl_controller_slot *slot = get_slot(ptr, id);
    if(!slot || !slot->pad) {
        return -1;
    }
    return (int32_t)SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(slot->pad));
}

static bool controller_attached(void *ptr, omf_controller_id id) {
    sdl_controller_slot *slot = get_slot(ptr, id);
    return slot && slot->pad && SDL_GameControllerGetAttached(slot->pad);
}

static int16_t controller_get_axis(void *ptr, omf_controller_id id, omf_controller_axis axis) {
    sdl_controller_slot *slot = get_slot(ptr, id);
    if(!slot || !slot->pad) {
        return 0;
    }
    return SDL_GameControllerGetAxis(slot->pad, (SDL_GameControllerAxis)axis);
}

static bool controller_get_button(void *ptr, omf_controller_id id, omf_controller_button button) {
    sdl_controller_slot *slot = get_slot(ptr, id);
    if(!slot || !slot->pad) {
        return false;
    }
    return SDL_GameControllerGetButton(slot->pad, (SDL_GameControllerButton)button) != 0;
}

static void controller_rumble(void *ptr, omf_controller_id id, float magnitude, int duration_ms) {
    sdl_controller_slot *slot = get_slot(ptr, id);
    if(slot && slot->rumble_supported && slot->haptic) {
        SDL_HapticRumblePlay(slot->haptic, magnitude, duration_ms);
    }
}

void sdl_input_backend_set_callbacks(input_backend *sdl_backend) {
    sdl_backend->get_availability = get_availability;
    sdl_backend->get_description = get_description;
    sdl_backend->get_name = get_name;
    sdl_backend->create = create_backend;
    sdl_backend->destroy = destroy_backend;
    sdl_backend->setup_context = setup_backend_context;
    sdl_backend->close_context = close_backend_context;
    sdl_backend->poll_event = poll_event;
    sdl_backend->set_cursor_visible = set_cursor_visible;
    sdl_backend->set_text_input_active = set_text_input_active;
    sdl_backend->get_clipboard_text = get_clipboard_text;
    sdl_backend->get_keyboard_state = get_keyboard_state;
    sdl_backend->controller_count = controller_count;
    sdl_backend->controller_name = controller_name;
    sdl_backend->controller_open = controller_open;
    sdl_backend->controller_close = controller_close;
    sdl_backend->controller_instance_id = controller_instance_id;
    sdl_backend->controller_attached = controller_attached;
    sdl_backend->controller_get_axis = controller_get_axis;
    sdl_backend->controller_get_button = controller_get_button;
    sdl_backend->controller_rumble = controller_rumble;
}
