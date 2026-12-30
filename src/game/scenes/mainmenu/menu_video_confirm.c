#include <stdio.h>

#include "game/gui/gui.h"
#include "game/scenes/mainmenu/menu_video_confirm.h"
#include "game/utils/settings.h"
#include "platform/time.h"
#include "utils/allocator.h"
#include "utils/log.h"
#include "video/video.h"

typedef struct {
    time_t video_accept_timer;
    settings_video *old_video_settings;
    int video_accept_secs;
    component *timeout_label;
} video_menu_confirm_data;

static void video_confirm_ok_clicked(component *c, void *userdata) {
    menu_finish(component_get_parent(c));

    video_menu_confirm_data *local = userdata;
    *local->old_video_settings = settings_get()->video;
}

static void video_confirm_cancel_clicked(component *c, void *userdata) {
    const video_menu_confirm_data *local = userdata;
    settings_video *v = &settings_get()->video;
    const bool render_plugin_changed = strcmp(v->renderer, local->old_video_settings->renderer) != 0;
    *v = *local->old_video_settings;
    const video_mode mode = video_mode_from_settings(v);
    if(render_plugin_changed) {
        video_close();
        video_init(v->renderer, &mode);
    } else {
        video_reinit(&mode);
    }

    // Finish the menu
    menu_finish(component_get_parent(c));
}

static void menu_video_confirm_free(component *c) {
    video_menu_confirm_data *local = menu_get_userdata(c);
    omf_free(local);
    menu_set_userdata(c, local);
}

static void menu_video_confirm_update(component *c) {
    video_menu_confirm_data *local = menu_get_userdata(c);
    char buf[32];
    snprintf(buf, 32, "CANCELLING IN %d", local->video_accept_secs);
    label_set_text(local->timeout_label, buf);
}

static void menu_video_confirm_tick(component *c) {
    video_menu_confirm_data *local = menu_get_userdata(c);
    if(difftime(time(NULL), local->video_accept_timer) >= 1.0) {
        time(&local->video_accept_timer);
        local->video_accept_secs--;
        menu_video_confirm_update(c);
    }
    if(local->video_accept_secs == 0) {
        video_confirm_cancel_clicked(c, local);
    }
}

component *menu_video_confirm_create(scene *s, settings_video *old_settings) {
    video_menu_confirm_data *local = omf_calloc(1, sizeof(video_menu_confirm_data));
    local->video_accept_secs = 20;
    local->old_video_settings = old_settings;
    time(&local->video_accept_timer);

    component *menu = menu_create();
    menu_attach(menu, label_create_title("ACCEPT RESOLUTION?"));
    menu_attach(menu, filler_create());
    local->timeout_label = label_create("");
    label_set_text_horizontal_align(local->timeout_label, TEXT_ALIGN_CENTER);
    menu_attach(menu, local->timeout_label);
    menu_attach(menu, filler_create());
    menu_attach(menu, button_create("OK", NULL, false, false, video_confirm_ok_clicked, local));
    menu_attach(menu, button_create("CANCEL", NULL, false, false, video_confirm_cancel_clicked, local));

    menu_set_userdata(menu, local);
    menu_set_free_cb(menu, menu_video_confirm_free);
    menu_set_tick_cb(menu, menu_video_confirm_tick);

    menu_video_confirm_update(menu);
    return menu;
}

void menu_video_confirm_apply(component *menu, scene *s, settings_video *old_settings) {
    const settings_video *v = &settings_get()->video;
    const bool render_plugin_changed = strcmp(v->renderer, old_settings->renderer) != 0;
    const video_mode old_mode = video_mode_from_settings(old_settings);
    const video_mode new_mode = video_mode_from_settings(v);
    if(render_plugin_changed) {
        video_close();
        video_init(v->renderer, &new_mode);
        menu_set_submenu(menu, menu_video_confirm_create(s, old_settings));
    } else if(!video_mode_equal(&old_mode, &new_mode)) {
        if(!video_reinit(&new_mode)) {
            // Still ask; cancelling or letting the dialog time out goes back to the old settings.
            log_warn("Some video settings could not be applied.");
        }
        menu_set_submenu(menu, menu_video_confirm_create(s, old_settings));
    } else {
        menu_finish(menu);
    }
}
