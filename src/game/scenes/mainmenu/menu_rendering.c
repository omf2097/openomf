#include <stdio.h>

#include "game/scenes/mainmenu/menu_rendering.h"
#include "game/scenes/mainmenu/menu_video_confirm.h"

#include "game/gui/gui.h"
#include "game/utils/settings.h"
#include "utils/allocator.h"
#include "utils/c_array_util.h"
#include "utils/c_string_util.h"
#include "video/video.h"

static struct framerate_t {
    int rate;
    const char *name;
    // TODO: Add 160, 240, 360 when we have a more precise delay method.
} _framerates[] = {
    {0,   "None"   },
    {30,  "30 fps" },
    {60,  "60 fps" },
    {75,  "75 fps" },
    {90,  "90 fps" },
    {120, "120 fps"},
    {144, "144 fps"},
};

static struct framebuffer_scale_t {
    int factor;
    const char *name;
} _framebuffer_scaling_factors[] = {
    {1, "1x"},
    {2, "2x"},
    {4, "4x"},
    {8, "8x"},
};

typedef struct framerate_t framerate;
typedef struct framebuffer_scale_t framebuffer_scale;

typedef struct {
    int custom_framerate_limit;
    bool is_custom_framerate_limit;
    settings_video old_video_settings;
} rendering_menu_data;

static framerate *find_framerate_by_settings(settings *s) {
    int rate = s->video.framerate_limit;
    for(unsigned i = 0; i < N_ELEMENTS(_framerates); i++) {
        if(rate == _framerates[i].rate) {
            return &_framerates[i];
        }
    }
    return NULL;
}

static framebuffer_scale *find_framebuffer_scale_by_settings(settings *s) {
    int fb_scale = s->video.fb_scale;
    for(unsigned i = 0; i < N_ELEMENTS(_framebuffer_scaling_factors); i++) {
        if(fb_scale == _framebuffer_scaling_factors[i].factor) {
            return &_framebuffer_scaling_factors[i];
        }
    }
    return NULL;
}

static void framerate_toggled(component *c, void *userdata, int pos) {
    const rendering_menu_data *local = userdata;
    settings_video *v = &settings_get()->video;
    if(local->is_custom_framerate_limit) {
        if(pos == 0) {
            v->framerate_limit = local->custom_framerate_limit;
        } else {
            v->framerate_limit = _framerates[pos - 1].rate;
        }
    } else {
        v->framerate_limit = _framerates[pos].rate;
    }
}

static void fb_scaling_toggled(component *c, void *userdata, int pos) {
    settings_video *v = &settings_get()->video;
    v->fb_scale = _framebuffer_scaling_factors[pos].factor;
}

static void renderer_toggled(component *c, void *userdata, int pos) {
    settings_video *v = &settings_get()->video;
    const char *renderer;
    video_get_renderer_info(pos, &renderer, NULL);
    strncpy_or_abort(v->renderer, renderer, sizeof(v->renderer));
}

static void menu_rendering_done(component *c, void *u) {
    component *menu = component_get_parent(c);
    rendering_menu_data *local = menu_get_userdata(menu);
    menu_video_confirm_apply(menu, u, &local->old_video_settings);
}

static void menu_rendering_submenu_done(component *c, component *submenu) {
    menu_finish(c);
}

static void menu_rendering_free(component *c) {
    rendering_menu_data *local = menu_get_userdata(c);
    omf_free(local);
    menu_set_userdata(c, local);
}

component *menu_rendering_create(scene *s) {
    rendering_menu_data *local = omf_calloc(1, sizeof(rendering_menu_data));
    local->old_video_settings = settings_get()->video;
    settings *setting = settings_get();

    component *menu = menu_create();
    menu_attach(menu, label_create_title("RENDERING"));
    menu_attach(menu, filler_create());

    // Renderer selector
    component *renderer_selector =
        textselector_create("API:", "Choose the video renderer API to use", renderer_toggled, NULL);
    menu_attach(menu, renderer_selector);

    // Add available renderers and make sure correct one is selected by default.
    const char *r_name;
    for(int r = 0; r < video_get_renderer_count(); r++) {
        video_get_renderer_info(r, &r_name, NULL);
        if(strcmp(r_name, "NULL") == 0) {
            continue;
        }
        textselector_add_option(renderer_selector, r_name);
        if(strcmp(r_name, setting->video.renderer) == 0) {
            textselector_set_pos(renderer_selector, r);
        }
    }

    // Framerate limiter selector
    component *framerate_limit_selector = textselector_create(
        "FPS:", "Limit framerate to a given value. This is useful for e.g. power saving.", framerate_toggled, local);
    menu_attach(menu, framerate_limit_selector);

    // If custom framerate is set, add it as first selection
    framerate *limit = find_framerate_by_settings(setting);
    if(!limit) {
        char tmp_label[32];
        snprintf(tmp_label, 32, "%d Hz", setting->video.framerate_limit);
        textselector_add_option(framerate_limit_selector, tmp_label);
        local->custom_framerate_limit = setting->video.framerate_limit;
        local->is_custom_framerate_limit = true;
    }

    // Add standard framerates
    for(unsigned i = 0; i < N_ELEMENTS(_framerates); i++) {
        textselector_add_option(framerate_limit_selector, _framerates[i].name);
        if(!local->is_custom_framerate_limit && limit != NULL && _framerates[i].rate == limit->rate) {
            textselector_set_pos(framerate_limit_selector, i);
        }
    }

    // Framebuffer scaling selector
    component *fb_scaling = textselector_create("FB SCALE:",
                                                "Set internal framebuffer scaling factor. You need to bump this if you "
                                                "are using higher resolution sprites from mods.",
                                                fb_scaling_toggled, NULL);
    menu_attach(menu, fb_scaling);

    // Add standard framebuffer scaling factors
    framebuffer_scale *scale = find_framebuffer_scale_by_settings(setting);
    for(unsigned i = 0; i < N_ELEMENTS(_framebuffer_scaling_factors); i++) {
        textselector_add_option(fb_scaling, _framebuffer_scaling_factors[i].name);
        if(scale != NULL && _framebuffer_scaling_factors[i].factor == scale->factor) {
            textselector_set_pos(fb_scaling, i);
        }
    }

    // Scaling mode selector
    const char *scaling_opts[] = {"NEAREST", "BILINEAR", "TRINITRON", "VGA"};
    menu_attach(menu, textselector_create_bind_opts("SCALING:",
                                                    "Sets output scaling mode. Nearest=crisp, Bilinear=smooth, "
                                                    "Trinitron=aperture grille CRT, VGA=shadow mask CRT.",
                                                    NULL, NULL, &setting->video.scaling_mode, scaling_opts, 4));

    menu_attach(menu, button_create("DONE", "Return to the configuration menu.", false, false, menu_rendering_done, s));

    menu_set_userdata(menu, local);
    menu_set_free_cb(menu, menu_rendering_free);
    menu_set_submenu_done_cb(menu, menu_rendering_submenu_done);
    return menu;
}
