#include <stdio.h>

#include "game/scenes/mainmenu/menu_video.h"
#include "game/scenes/mainmenu/menu_video_confirm.h"

#include "game/gui/gui.h"
#include "game/utils/settings.h"
#include "utils/allocator.h"
#include "utils/vector.h"
#include "video/video.h"

typedef struct {
    component *res_selector;
    component *fs_selector;
    vector res_options; ///< video_display_mode for each resolution option; 0x0 is the native resolution
    fullscreen_mode active_fs_mode;
    settings_video old_video_settings;
} video_menu_data;

static bool is_native_resolution(int w, int h) {
    return w <= 0 || h <= 0;
}

static bool same_resolution(const video_display_mode *a, const video_display_mode *b) {
    const bool a_native = is_native_resolution(a->w, a->h);
    const bool b_native = is_native_resolution(b->w, b->h);
    if(a_native != b_native) {
        return false;
    }
    if(!a_native && (a->w != b->w || a->h != b->h)) {
        return false;
    }
    return a->refresh_rate == b->refresh_rate;
}

static void fill_resolutions(video_menu_data *local) {
    const settings_video *v = &settings_get()->video;
    const bool exclusive = v->fs_mode == FULLSCREEN_EXCLUSIVE;
    const video_display_mode current = {
        .w = v->screen_w, .h = v->screen_h, .refresh_rate = exclusive ? v->refresh_rate : 0};

    vector modes;
    vector_create(&modes, sizeof(video_display_mode));
    video_get_display_modes(v->display, &modes);

    vector_clear(&local->res_options);
    const video_display_mode native = {.w = 0, .h = 0, .refresh_rate = 0};
    vector_append(&local->res_options, &native);
    for(unsigned i = 0; i < vector_size(&modes); i++) {
        video_display_mode mode = *(video_display_mode *)vector_get(&modes, i);
        if(!exclusive) {
            // A window cannot choose its refresh rate, so list each size once.
            mode.refresh_rate = 0;
            if(same_resolution(vector_back(&local->res_options), &mode)) {
                continue;
            }
        }
        vector_append(&local->res_options, &mode);
    }
    vector_free(&modes);

    int selected = -1;
    for(unsigned i = 0; i < vector_size(&local->res_options); i++) {
        if(same_resolution(vector_get(&local->res_options, i), &current)) {
            selected = i;
        }
    }
    if(selected < 0) {
        vector_insert_at(&local->res_options, 1, &current);
        selected = 1;
    }

    textselector_clear_options(local->res_selector);
    char label[48];
    for(unsigned i = 0; i < vector_size(&local->res_options); i++) {
        const video_display_mode *option = vector_get(&local->res_options, i);
        if(is_native_resolution(option->w, option->h) && option->refresh_rate > 0) {
            snprintf(label, sizeof(label), "NATIVEx%d", option->refresh_rate);
        } else if(is_native_resolution(option->w, option->h)) {
            snprintf(label, sizeof(label), "NATIVE");
        } else if(option->refresh_rate > 0) {
            snprintf(label, sizeof(label), "%dx%dx%d", option->w, option->h, option->refresh_rate);
        } else {
            snprintf(label, sizeof(label), "%dx%d", option->w, option->h);
        }
        textselector_add_option(local->res_selector, label);
    }
    textselector_set_pos(local->res_selector, selected);
}

static void resolution_toggled(component *c, void *userdata, int pos) {
    const video_menu_data *local = userdata;
    settings_video *v = &settings_get()->video;
    const video_display_mode *option = vector_get(&local->res_options, pos);
    v->screen_w = option->w;
    v->screen_h = option->h;
    if(v->fs_mode == FULLSCREEN_EXCLUSIVE) {
        v->refresh_rate = option->refresh_rate;
    }
}

static void set_display_help_text(component *c, int display) {
    char help[128];
    snprintf(help, sizeof(help), "Choose the display to run the game on. Selected: %s",
             video_get_display_name(display));
    component_set_help_text(c, help);
}

static void display_toggled(component *c, void *userdata, int pos) {
    video_menu_data *local = userdata;
    settings_get()->video.display = pos;
    set_display_help_text(c, pos);
    fill_resolutions(local);
}

static void update_resolution_selector(video_menu_data *local) {
    component_disable(local->res_selector, settings_get()->video.fs_mode == FULLSCREEN_BORDERLESS);
    fill_resolutions(local);
}

static void fs_mode_toggled(component *c, void *userdata, int pos) {
    update_resolution_selector(userdata);
}

static void menu_video_done(component *c, void *u) {
    component *menu = component_get_parent(c);
    video_menu_data *local = menu_get_userdata(menu);
    menu_video_confirm_apply(menu, u, &local->old_video_settings);
}

static void menu_video_tick(component *c) {
    video_menu_data *local = menu_get_userdata(c);
    const fullscreen_mode fs_mode = video_get_mode()->fs_mode;
    if(menu_is_finished(c) || fs_mode == local->active_fs_mode) {
        // Bail if fullscreen was already toggled via hotkey
        return;
    }
    local->active_fs_mode = fs_mode;
    local->old_video_settings.fs_mode = fs_mode;
    textselector_set_pos(local->fs_selector, fs_mode);
    update_resolution_selector(local);
}

static void menu_video_free(component *c) {
    video_menu_data *local = menu_get_userdata(c);
    vector_free(&local->res_options);
    omf_free(local);
    menu_set_userdata(c, local);
}

static void menu_video_submenu_done(component *c, component *submenu) {
    menu_finish(c);
}

component *menu_video_create(scene *s) {
    settings *setting = settings_get();
    setting->video.fs_mode = fullscreen_mode_from_int(setting->video.fs_mode);
    const int display_count = video_get_display_count();
    if(setting->video.display < 0 || setting->video.display >= display_count) {
        setting->video.display = 0;
    }

    // Menu userdata
    video_menu_data *local = omf_calloc(1, sizeof(video_menu_data));
    local->old_video_settings = settings_get()->video;
    local->active_fs_mode = video_get_mode()->fs_mode;
    vector_create(&local->res_options, sizeof(video_display_mode));

    // Load settings etc.
    const char *offon_opts[] = {"OFF", "ON"};
    const char *aspect_opts[] = {"4:3", "STRETCH"};
    const char *fs_mode_opts[] = {"OFF", "BORDERLESS", "EXCLUSIVE"};

    // Create menu and its header
    component *menu = menu_create();
    menu_attach(menu, label_create_title("VIDEO"));
    menu_attach(menu, filler_create());

    // Display selector
    component *display_selector = textselector_create("DISPLAY:", "", display_toggled, local);
    menu_attach(menu, display_selector);
    char display_label[16];
    for(int i = 0; i < display_count; i++) {
        snprintf(display_label, sizeof(display_label), "%d", i + 1);
        textselector_add_option(display_selector, display_label);
    }
    textselector_set_pos(display_selector, setting->video.display);
    set_display_help_text(display_selector, setting->video.display);

    // Fullscreen mode selector
    local->fs_selector = textselector_create_bind_opts(
        "FS:",
        "Off runs the game in a window. Borderless covers the display at its native resolution. Exclusive switches "
        "the display to the chosen resolution and refresh rate.",
        fs_mode_toggled, local, &setting->video.fs_mode, fs_mode_opts, 3);
    menu_attach(menu, local->fs_selector);

    // Resolution selector; window size, or the display mode in exclusive fullscreen.
    local->res_selector = textselector_create(
        "", "Choose the window size, or the display mode for exclusive fullscreen.", resolution_toggled, local);
    menu_attach(menu, local->res_selector);
    update_resolution_selector(local);

    // vsync and aspect
    menu_attach(menu, textselector_create_bind_opts("VSYNC", "Toggle vertical sync on or off.", NULL, NULL,
                                                    &setting->video.vsync, offon_opts, 2));
    menu_attach(menu, textselector_create_bind_opts("ASPECT", "Video aspect ratio. Original game is 4:3.", NULL, NULL,
                                                    &setting->video.aspect, aspect_opts, 2));

    // Done button
    menu_attach(menu, button_create("DONE", "Return to the main menu.", false, false, menu_video_done, s));

    // Userdata & free function for it
    menu_set_userdata(menu, local);
    menu_set_free_cb(menu, menu_video_free);
    menu_set_submenu_done_cb(menu, menu_video_submenu_done);
    menu_set_tick_cb(menu, menu_video_tick);
    return menu;
}
