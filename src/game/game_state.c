#include "game/game_state.h"
#include "console/console.h"
#include "controller/joystick.h"
#include "controller/keyboard.h"
#include "controller/rec_controller.h"
#include "formats/error.h"
#include "formats/pilot.h"
#include "game/audio/sound_tracker.h"
#include "game/common_defines.h"
#include "game/netplay.h"
#include "game/protos/object.h"
#include "game/protos/scene.h"
#include "game/scenes/arena.h"
#include "game/scenes/credits.h"
#include "game/scenes/cutscene.h"
#include "game/scenes/intro.h"
#include "game/scenes/mainmenu.h"
#include "game/scenes/mechlab.h"
#include "game/scenes/melee.h"
#include "game/scenes/newsroom.h"
#include "game/scenes/openomf.h"
#include "game/scenes/scoreboard.h"
#include "game/scenes/vs.h"
#include "game/utils/serial.h"
#include "game/utils/settings.h"
#include "input/input.h"
#include "platform/time.h"
#include "resources/languages.h"
#include "resources/modmanager.h"
#include "resources/pilots.h"
#include "utils/allocator.h"
#include "utils/c_array_util.h"
#include "utils/c_string_util.h"
#include "utils/crash.h"
#include "utils/log.h"
#include "utils/miscmath.h"
#include "video/enums.h"
#include "video/vga_state.h"
#include "video/video.h"
#include <limits.h>
#include <stdlib.h>

// slowest dynamic tick, in ms
// 0x3c00 = 60
#define MS_PER_OMF_TICK_SLOWEST 0x3c00

static void _setup_rec_controller(game_state *gs, int player_id, sd_rec_file *rec);

// How long the scene waits after order to move to another scene
// Used for crossfades
#define FRAME_WAIT_TICKS 30

typedef struct {
    int layer;      ///< Object rendering layer
    int persistent; ///< 1 if the object should keep alive across scene boundaries
    int singleton;  ///< 1 if object should be the only representative of its animation ID
    object *obj;
} render_obj;

// 14 bytes of match settings
void game_state_encode_match_settings(serial *ser, match_settings *ms) {
    serial_write_int16(ser, ms->throw_range);
    serial_write_int16(ser, ms->hit_pause);
    serial_write_int16(ser, ms->block_damage);
    serial_write_int16(ser, ms->vitality);
    serial_write_int16(ser, ms->jump_height);
    uint32_t out = 0;
    out |= (ms->knock_down & 0x3) << 0;
    out |= (ms->rehit & 0x1) << 2;
    out |= (ms->defensive_throws & 0x1) << 3;
    out |= (ms->power1 & 0x1F) << 9;
    out |= (ms->power2 & 0x1F) << 14;
    out |= (ms->hazards & 0x1) << 19;
    out |= (ms->rounds & 0x3) << 20;
    out |= (ms->fight_mode & 0x1) << 24;

    serial_write_int32(ser, out);
}

// 14 bytes of match settings
void game_state_decode_match_settings(serial *ser, match_settings *ms) {
    ms->throw_range = serial_read_int16(ser);
    ms->hit_pause = serial_read_int16(ser);
    ms->block_damage = serial_read_int16(ser);
    ms->vitality = serial_read_int16(ser);
    ms->jump_height = serial_read_int16(ser);
    uint32_t in = serial_read_int32(ser);
    ms->knock_down = (in >> 0) & 0x03;       // 00000000 00000000 00000000 00000011 (2)
    ms->rehit = (in >> 2) & 0x01;            // 00000000 00000000 00000000 00000100 (1)
    ms->defensive_throws = (in >> 3) & 0x01; // 00000000 00000000 00000000 00001000 (1)
    ms->power1 = (in >> 9) & 0x1F;           // 00000000 00000000 00111110 00000000 (5)
    ms->power2 = (in >> 14) & 0x1F;          // 00000000 00000111 11000000 00000000 (5)
    ms->hazards = (in >> 19) & 0x01;         // 00000000 00001000 00000000 00000000 (1)
    ms->rounds = (in >> 20) & 0x03;          // 00000000 00110000 00000000 00000000 (2)
    ms->fight_mode = (in >> 24) & 0x01;      // 00000001 00000000 00000000 00000000 (1)
}

void game_state_set_pilot_name(game_state *gs, int pilot_id, const char *pilot_name) {
    str_set_c(&gs->players[pilot_id]->pilot->name, pilot_name);
}

int game_state_get_assertion_operand(const rec_assertion_operand *op, game_state *gs) {
    if(op->is_literal) {
        return op->value.literal;
    }

    const object *obj =
        game_state_find_object(gs, game_player_get_har_obj_id(game_state_get_player(gs, op->value.attr.har_id)));
    const har *har = object_get_userdata(obj);
    switch(op->value.attr.attribute) {
        case ATTR_X_POS:
            return fixedpt_toint(obj->pos.x);
        case ATTR_Y_POS:
            return fixedpt_toint(obj->pos.y);
        case ATTR_X_VEL:
            return fixedpt_toint(obj->vel.x);
        case ATTR_Y_VEL:
            return fixedpt_toint(obj->vel.y);
        case ATTR_STATE_ID:
            return har->state;
        case ATTR_ANIMATION_ID:
            return obj->cur_animation->id;
        case ATTR_HEALTH:
            return har->health;
        case ATTR_STAMINA:
            return fixedpt_toint(har->endurance);
        case ATTR_OPPONENT_DISTANCE: {
            object *obj_opp = game_state_find_object(
                gs, game_player_get_har_obj_id(game_state_get_player(gs, abs(op->value.attr.har_id - 1))));
            return fixedpt_toint(fixedpt_abs(obj->pos.x - obj_opp->pos.x));
        }
        case ATTR_DIRECTION:
            return object_get_direction(obj);
        case ATTR_RANDOM_SEED:
            return (int16_t)random_get_seed(&gs->rand);
        default:
            break;
    }
    crash("Unknown attr in REC file test assertion");
}

bool game_state_check_assertion_is_met(rec_assertion *ass, game_state *gs) {
    int16_t operand1 = game_state_get_assertion_operand(&ass->operand1, gs);
    int16_t operand2 = game_state_get_assertion_operand(&ass->operand2, gs);

    log_debug("operand 1 %d operand 2 %d", operand1, operand2);

    switch(ass->op) {
        case OP_EQ:
            if(operand1 != operand2) {
                log_error("%d != %d", operand1, operand2);
                return false;
            }
            break;
        case OP_LT:
            if(operand1 >= operand2) {
                log_error("%d !< %d", operand1, operand2);
                return false;
            }
            break;
        case OP_GT:
            if(operand1 <= operand2) {
                log_error("%d !> %d", operand1, operand2);
                return false;
            }
            break;
        case OP_SET: {
            object *obj = game_state_find_object(
                gs, game_player_get_har_obj_id(game_state_get_player(gs, ass->operand1.value.attr.har_id)));
            har *har = object_get_userdata(obj);

            switch(ass->operand1.value.attr.attribute) {
                case ATTR_X_POS:
                    obj->pos.x = fixedpt_fromint(operand2);
                    return true;
                case ATTR_Y_POS:
                    obj->pos.y = fixedpt_fromint(operand2);
                    return true;
                case ATTR_X_VEL:
                    obj->vel.x = fixedpt_fromint(operand2);
                    return true;
                case ATTR_Y_VEL:
                    obj->vel.y = fixedpt_fromint(operand2);
                    return true;
                case ATTR_HEALTH:
                    har->health = operand2;
                    return true;
                case ATTR_STAMINA:
                    har->endurance = fixedpt_fromint(operand2);
                    return true;
                default:
                    log_error("unsupported set");
                    return false;
            }
        }
        default:
            return false;
    }
    return true;
}

// reset the match settings to use all the settings. This is essentially 1/2 player mode & demo mode
void game_state_match_settings_reset(game_state *gs) {
    gs->match_settings.throw_range = settings_get()->advanced.throw_range;
    gs->match_settings.hit_pause = settings_get()->advanced.hit_pause;
    gs->match_settings.block_damage = settings_get()->advanced.block_damage;
    gs->match_settings.vitality = settings_get()->advanced.vitality;
    gs->match_settings.jump_height = settings_get()->advanced.jump_height;
    gs->match_settings.knock_down = settings_get()->advanced.knock_down;
    gs->match_settings.rehit = settings_get()->advanced.rehit_mode;
    gs->match_settings.defensive_throws = settings_get()->advanced.defensive_throws;
    gs->match_settings.power1 = settings_get()->gameplay.power1;
    gs->match_settings.power2 = settings_get()->gameplay.power2;
    gs->match_settings.hazards = settings_get()->gameplay.hazards_on;
    gs->match_settings.rounds = settings_get()->gameplay.rounds;
    gs->match_settings.fight_mode = settings_get()->gameplay.fight_mode;
    gs->match_settings.sim = false;
}

void game_state_copy_match_settings(game_state *gs, const match_settings *ms) {
    log_debug("Copying settings");
    gs->match_settings.throw_range = ms->throw_range;
    gs->match_settings.hit_pause = ms->hit_pause;
    gs->match_settings.block_damage = ms->block_damage;
    gs->match_settings.vitality = ms->vitality;
    gs->match_settings.jump_height = ms->jump_height;
    gs->match_settings.knock_down = ms->knock_down;
    gs->match_settings.rehit = ms->rehit;
    gs->match_settings.defensive_throws = ms->defensive_throws;
    gs->match_settings.power1 = ms->power1;
    gs->match_settings.power2 = ms->power2;
    gs->match_settings.hazards = ms->hazards;
    gs->match_settings.rounds = ms->rounds;
    gs->match_settings.fight_mode = ms->fight_mode;
    gs->match_settings.sim = false;
}

void game_state_match_settings_defaults(game_state *gs) {
    gs->match_settings.throw_range = 100;
    gs->match_settings.hit_pause = 4;
    gs->match_settings.block_damage = 0;
    gs->match_settings.vitality = 100;
    gs->match_settings.jump_height = 100;
    gs->match_settings.knock_down = KNOCK_DOWN_NONE;
    gs->match_settings.rehit = false;
    gs->match_settings.defensive_throws = false;
    gs->match_settings.power1 = 5;
    gs->match_settings.power2 = 5;
    gs->match_settings.hazards = true;
    gs->match_settings.rounds = 1;
    gs->match_settings.fight_mode = false;
    gs->match_settings.sim = false;
}

int game_state_create(game_state *gs, const engine_init_flags *init_flags) {
    gs->run = 1;
    gs->paused = 0;
    gs->tick = 0;
    gs->int_tick = 0;
    gs->arena = 0;
    gs->fire_ice_progress = 0;
    gs->role = ROLE_CLIENT;
    gs->net_mode = init_flags->net_mode;
    gs->speed = settings_get()->gameplay.speed + 5;

    if(init_flags->speed >= 0) {
        gs->speed = clamp(init_flags->speed, 1, 10) + 5;
    }
    gs->init_flags = init_flags;
    gs->new_state = NULL;
    gs->offscreen = false;
    gs->hit_pause = 0;
    game_state_match_settings_reset(gs);
    vector_create(&gs->objects, sizeof(render_obj));
    sound_tracker_create(&gs->tracker);

    // For screen shake
    gs->screen_shake_horizontal = 0;
    gs->screen_shake_vertical = 0;

    // For momentary game speed switches
    gs->speed_slowdown_previous = 0;
    gs->speed_slowdown_time = -1;

    // Used for crossfades
    gs->next_wait_ticks = 0;
    gs->this_wait_ticks = 0;

    // Disable warp (debug) speed by default. This can be set in console.
    gs->warp_speed = init_flags->warpspeed;

    gs->hide_ui = false;
    gs->menu_ctrl = omf_calloc(1, sizeof(controller));
    controller_init(gs->menu_ctrl, gs);

    gs->sc = omf_calloc(1, sizeof(scene));
    gs->clones = omf_calloc(1, sizeof(int));

    // Set up players
    for(int i = 0; i < 2; i++) {
        gs->players[i] = omf_calloc(1, sizeof(game_player));
        game_player_create(gs->players[i]);
    }

    reconfigure_controller(gs);
    int nscene;
    if(is_rec_playback(gs)) {
        assert(gs->rec_playback_id < gs->init_flags->playback);
        assert(path_is_set(&init_flags->rec_files[gs->rec_playback_id]));
        path const *rec = &init_flags->rec_files[gs->rec_playback_id];
        gs->rec = omf_malloc(sizeof(sd_rec_file));
        sd_rec_create(gs->rec);
        int ret = sd_rec_load(gs->rec, rec);
        if(ret != SD_SUCCESS) {
            log_error("Unable to load recording %s.", path_c(rec));
            goto error_0;
        }

        nscene = SCENE_ARENA0 + gs->rec->arena_id;
        log_debug("playing recording file %s", path_c(rec));
        gs->this_id = nscene;
        gs->next_id = nscene;

        if(scene_create(gs->sc, gs, nscene)) {
            log_error("Error while loading scene %d.", nscene);
            goto error_0;
        }

        // set the HAR colors, pilot, har type and and pilot and HAR stats
        for(int i = 0; i < 2; i++) {
            sd_pilot_free(gs->players[i]->pilot);
            omf_free(gs->players[i]->pilot);
            gs->players[i]->pilot = &gs->rec->pilots[i].info;
            // this function alters the palette
            sd_pilot_set_player_color(gs->players[i]->pilot, PRIMARY, gs->rec->pilots[i].info.color_1);
            sd_pilot_set_player_color(gs->players[i]->pilot, SECONDARY, gs->rec->pilots[i].info.color_2);
            sd_pilot_set_player_color(gs->players[i]->pilot, TERTIARY, gs->rec->pilots[i].info.color_3);
        }

        // Adjust difficulty for tournament
        int difficulty = gs->players[0]->pilot->difficulty;
        if(gs->rec->game_mode == REC_GAMEMODE_TOURNAMENT) {
            difficulty = (difficulty == 0) ? 2 : clamp(difficulty + 3, 4, 6);
        }
        chr_score_set_difficulty(game_player_get_score(gs->players[0]), difficulty);

        gs->match_settings.throw_range = gs->rec->throw_range;
        gs->match_settings.hit_pause = gs->rec->hit_pause;
        gs->match_settings.block_damage = gs->rec->block_damage;
        gs->match_settings.vitality = gs->rec->vitality;
        gs->match_settings.jump_height = gs->rec->jump_height;
        gs->match_settings.knock_down = gs->rec->knock_down;
        gs->match_settings.rehit = gs->rec->rehit_mode;
        gs->match_settings.defensive_throws = gs->rec->def_throws;
        gs->match_settings.power1 = gs->rec->power[0];
        gs->match_settings.power2 = gs->rec->power[1];
        gs->match_settings.hazards = gs->rec->hazards;
        gs->match_settings.rounds = gs->rec->round_type;
        gs->match_settings.fight_mode = gs->rec->hyper_mode;
        gs->match_settings.sim = false;

        game_player_set_selectable(game_state_get_player(gs, 0), gs->rec->p1_controller != REC_CONTROLLER_AI);
        game_player_set_selectable(game_state_get_player(gs, 1), gs->rec->p2_controller != REC_CONTROLLER_AI);

        _setup_rec_controller(gs, 0, gs->rec);
        _setup_rec_controller(gs, 1, gs->rec);
        if(arena_create(gs->sc)) {
            log_error("Error while creating arena scene.");
            goto error_1;
        }
    } else {
        // Select correct starting scene and load resources
        nscene = (init_flags->net_mode == NET_MODE_NONE ? SCENE_OPENOMF : SCENE_MENU);
        gs->this_id = nscene;
        gs->next_id = nscene;

        if(scene_create(gs->sc, gs, nscene)) {
            log_error("Error while loading scene %d.", nscene);
            goto error_0;
        }
        if(init_flags->net_mode == NET_MODE_NONE) {
            if(openomf_create(gs->sc)) {
                log_error("Error while creating intro scene.");
                goto error_1;
            }
        } else {
            // if connecting to the server or listening, jump straight to the menu
            if(mainmenu_create(gs->sc)) {
                log_error("Error while creating menu scene.");
                goto error_1;
            }
        }
    }

    random_seed(&gs->rand, time(NULL));

    // Initialize scene
    scene_init(gs->sc);
    log_set_tick(scene_is_arena(gs->sc), 0);

    str_create(&gs->rectest_failures);

    // All done
    return 0;

error_1:
    scene_free(gs->sc);
error_0:
    omf_free(gs->sc);
    vector_free(&gs->objects);
    sound_tracker_free(&gs->tracker);
    return 1;
}

/*
 * \param game_state gs Game state object
 * \param obj Object to add
 * \param layer Object layer (top, middle, bottom)
 * \param singleton Should object be the lone representative of the animation ID ?
 * \param persistent Should object keep active across scene boundaries ?
 */
int game_state_add_object(game_state *gs, object *obj, int layer, int singleton, int persistent) {
    render_obj o;
    o.obj = obj;
    o.layer = layer;
    o.singleton = singleton;
    o.persistent = persistent;
    animation *new_ani = object_get_animation(obj);
    if(singleton) {
        iterator it;
        render_obj *robj;
        vector_iter_begin(&gs->objects, &it);
        foreach(it, robj) {
            animation *ani = object_get_animation(robj->obj);
            if(ani != NULL && ani->id == new_ani->id && robj->singleton) {
                return 1;
            }
        }
    }
    vector_append(&gs->objects, &o);

#ifdef DEBUGMODE_STFU
    animation *ani = object_get_animation(obj);
    log_debug("Added animation %i to game_state on layer %d.", ani->id, layer);
#endif
    return 0;
}

/*
 * Slows down the game for n ticks. Only allows slowdown if one isn't already ongoing.
 */
void game_state_slowdown(game_state *gs, int ticks, int rate) {
    if(gs->speed_slowdown_time < 0) {
        gs->speed_slowdown_previous = gs->speed;
        gs->speed_slowdown_time = ticks;
        gs->speed = max2(rate, 0);
    }
}

void game_state_hit_pause(game_state *gs) {
    gs->hit_pause = gs->match_settings.hit_pause;
}

void game_state_set_speed(game_state *gs, int rate) {
    gs->speed = max2(rate, 0);
    log_debug("game speed set to %u", gs->speed);
}

unsigned int game_state_get_speed(game_state *gs) {
    return gs->speed;
}

void game_state_del_animation(game_state *gs, int anim_id) {
    iterator it;
    render_obj *robj;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        animation *ani = object_get_animation(robj->obj);
        if(ani != NULL && ani->id == anim_id) {
            object_free(robj->obj);
            omf_free(robj->obj);
            vector_delete(&gs->objects, &it);
            log_debug("Deleted animation %i from game_state.", anim_id);
            return;
        }
    }
    log_debug("Attempted to delete animation %i from game_state, but no such animation was playing.", anim_id);
}

void game_state_del_object(game_state *gs, object *target) {
    iterator it;
    render_obj *robj;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        if(target == robj->obj) {
            object_free(robj->obj);
            omf_free(robj->obj);
            vector_delete(&gs->objects, &it);
            return;
        }
    }
}

void game_state_del_object_by_id(game_state *gs, uint32_t target) {
    iterator it;
    render_obj *robj;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        if(target == robj->obj->id) {
            object_free(robj->obj);
            omf_free(robj->obj);
            vector_delete(&gs->objects, &it);
            return;
        }
    }
}

void game_state_get_projectiles(game_state *gs, vector *obj_proj) {
    iterator it;
    render_obj *robj;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        if(object_get_layers(robj->obj) & LAYER_PROJECTILE) {
            vector_append(obj_proj, &robj->obj);
        }
    }
}

void game_state_clear_objects(game_state *gs, int mask) {
    iterator it;
    render_obj *robj;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        if(object_get_group(robj->obj) & mask) {
            object_free(robj->obj);
            omf_free(robj->obj);
            vector_delete(&gs->objects, &it);
        }
    }
}

void game_state_set_next(game_state *gs, unsigned int next_scene_id) {
    if(gs->next_wait_ticks <= 0) {
        gs->next_wait_ticks = FRAME_WAIT_TICKS;
        gs->next_next_id = SCENE_MENU;
        gs->next_id = next_scene_id;
    }
}

scene *game_state_get_scene(game_state *gs) {
    return gs->sc;
}

unsigned int game_state_is_running(game_state *gs) {
    return gs->run;
}

unsigned int game_state_is_paused(game_state *gs) {
    return gs->paused;
}

void game_state_set_paused(game_state *gs, unsigned int paused) {
    // don't pause netplay games
    if(is_netplay(gs)) {
        return;
    }

    gs->paused = paused;
}

bool game_state_handle_event(game_state *gs, omf_event *event) {
    if(event->type == OMF_EVENT_KEY_DOWN && is_demoplay(gs) && event->key.scancode == OMF_SCANCODE_ESCAPE) {
        // ESC during demo mode jumps you back to the main menu
        game_state_set_next(gs, SCENE_MENU);
        return true;
    } else if(event->type == OMF_EVENT_KEY_DOWN && is_demoplay(gs) && event->key.scancode == OMF_SCANCODE_RETURN) {
        // ENTER during demo mode skips menus
        if(gs->sc->id < SCENE_ARENA0 || gs->sc->id > SCENE_ARENA4) {
            if(gs->sc->id != SCENE_VS) {
                game_state_init_demo(gs);
            }
            game_state_set_next(gs, rand_arena());
            return true;
        }
    }
    return scene_event(gs->sc, event);
}

void cross_fade_transform(damage_tracker *damage, vga_palette *pal, void *userdata) {
    game_state *gs = userdata;
    int darkness = 0;

    if(gs->this_wait_ticks > 0) {
        darkness = gs->this_wait_ticks * 255 / FRAME_WAIT_TICKS;
    }
    if(gs->next_wait_ticks > 0) {
        darkness = 255 - gs->next_wait_ticks * 255 / FRAME_WAIT_TICKS;
    }

    // Set palette darkness value.
    vga_palette_darken_all(pal, darkness);

    damage_set_all(damage);
}

void game_state_render(game_state *gs) {
    iterator it;
    render_obj *robj;

    // Render scene background
    scene_render(gs->sc);

    // Get har objects
    object *har[2];
    har[0] = game_state_find_object(gs, game_state_get_player(gs, 0)->har_obj_id);
    har[1] = game_state_find_object(gs, game_state_get_player(gs, 1)->har_obj_id);

    // Render BOTTOM layer
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        if(robj->layer == RENDER_LAYER_BOTTOM) {
            if(robj->obj == har[0] || robj->obj == har[1]) {
                continue;
            }
            object_render(robj->obj);
        }
    }

    // cast object shadows (scrap, projectiles, etc)
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        object_render_shadow(robj->obj);
    }

    // Render passive HARs here
    for(int i = 0; i < 2; i++) {
        if(har[i] != NULL && !har_is_active(har[i])) {
            object_render(har[i]);
        }
    }

    // Render MIDDLE layer
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        if(robj->layer == RENDER_LAYER_MIDDLE) {
            if(robj->obj == har[0] || robj->obj == har[1]) {
                continue;
            }
            object_render(robj->obj);
        }
    }

    // Render active HARs here
    for(int i = 0; i < 2; i++) {
        if(har[i] != NULL && har_is_active(har[i])) {
            object_render(har[i]);
        }
    }

    // Render TOP layer
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        if(robj->layer == RENDER_LAYER_TOP) {
            if(robj->obj == har[0] || robj->obj == har[1]) {
                continue;
            }
            object_render(robj->obj);
        }
    }

    // Render scene overlay (menus, etc.)
    scene_render_overlay(gs->sc);
}

unsigned game_state_get_framebuffer_options(game_state *gs) {
    if(gs->this_id == SCENE_CREDITS) {
        return FBUFOPT_CREDITS;
    }

    return 0;
}

void game_state_palette_transform(game_state *gs) {
    // object transforms
    render_obj *robj;
    iterator it;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        object_palette_transform(robj->obj);
    }

    // Cross-fade effect
    if(gs->next_wait_ticks > 0 || gs->this_wait_ticks > 0) {
        vga_state_enable_palette_transform(cross_fade_transform, gs);
    }

    scene_palette_transform(gs->sc);
}

void game_state_debug(game_state *gs) {
    // If we are in debug mode, handle HAR debug layers
#ifdef DEBUGMODE
    render_obj *robj;
    iterator it;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        if(robj->obj != NULL) {
            object_debug(robj->obj);
        }
    }
    scene_debug(gs->sc);
#endif
}

void game_state_enter_debugger(game_state *gs) {
    gs->visual_debugger = true;
    gs->debugger_render = true;
    gs->warp_speed = 0;
}

int game_state_swap_scene(game_state *gs, int scene_id) {
    // Remove old objects
    render_obj *robj;
    iterator it;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        if(!robj->persistent) {
            object_free(robj->obj);
            omf_free(robj->obj);
            vector_delete(&gs->objects, &it);
        }
    }

    // Free texture items, we are going to create new ones.
    video_signal_scene_change();

    gs->this_id = scene_id;
    gs->next_id = scene_id;

    // Disable gameplay mods during netplay arena to prevent desyncs
    if(scene_id >= SCENE_ARENA0 && scene_id <= SCENE_ARENA4) {
        modmanager_set_allowed(game_state_get_player(gs, 0)->ctrl->type != CTRL_TYPE_NETWORK &&
                               game_state_get_player(gs, 1)->ctrl->type != CTRL_TYPE_NETWORK);
    } else {
        modmanager_set_allowed(true);
    }

    // Initialize new scene with BK data etc.
    gs->sc = omf_calloc(1, sizeof(scene));
    if(scene_create(gs->sc, gs, scene_id)) {
        log_error("Error while loading scene %d.", scene_id);
        goto error_0;
    }

    // Load scene specifics
    switch(scene_id) {
        case SCENE_OPENOMF:
            if(openomf_create(gs->sc)) {
                log_error("Error while creating openomf-intro scene.");
                goto error_1;
            }
            break;
        case SCENE_INTRO:
            if(intro_create(gs->sc)) {
                log_error("Error while creating intro scene.");
                goto error_1;
            }
            break;
        case SCENE_MENU:
            if(mainmenu_create(gs->sc)) {
                log_error("Error while creating mainmenu scene.");
                goto error_1;
            }
            break;
        case SCENE_SCOREBOARD:
            if(scoreboard_create(gs->sc)) {
                log_error("Error while creating scoreboard scene.");
                goto error_1;
            }
            break;
        case SCENE_CREDITS:
            if(credits_create(gs->sc)) {
                log_error("Error while creating credits scene.");
                goto error_1;
            }
            break;
        case SCENE_MELEE:
            if(melee_create(gs->sc)) {
                log_error("Error while creating melee scene.");
                goto error_1;
            }
            break;
        case SCENE_VS:
            if(vs_create(gs->sc)) {
                log_error("Error while creating VS scene.");
                goto error_1;
            }
            break;
        case SCENE_MECHLAB:
            if(mechlab_create(gs->sc)) {
                log_error("Error while creating Mechlab scene.");
                goto error_1;
            }
            break;
        case SCENE_NEWSROOM:
            if(newsroom_create(gs->sc)) {
                log_error("Error while creating Newsroom scene.");
                goto error_1;
            }
            break;
        case SCENE_LOBBY:
            if(netplay_lobby_create(gs->sc)) {
                log_error("Error creating Lobby scene.");
                goto error_1;
            }
            break;
        case SCENE_ARENA0:
        case SCENE_ARENA1:
        case SCENE_ARENA2:
        case SCENE_ARENA3:
        case SCENE_ARENA4:
            if(arena_create(gs->sc)) {
                log_error("Error while creating arena scene.");
                goto error_1;
            }
            break;
        default:
            if(cutscene_create(gs->sc)) {
                log_error("Error while creating cut scene.");
                goto error_1;
            }
            break;
    }

    // Zap scene to produce objects & background
    scene_init(gs->sc);

    // All done.
    gs->tick = 0;
    log_set_tick(scene_is_arena(gs->sc), 0);
    return 0;

error_1:
    scene_free(gs->sc);
error_0:
    omf_free(gs->sc);
    return 1;
}

int game_load_new(game_state *gs, int scene_id) {
    scene_free(gs->sc);
    omf_free(gs->sc);
    return game_state_swap_scene(gs, scene_id);
}

void game_state_call_collide(game_state *gs) {
    object *a, *b;
    unsigned int size = vector_size(&gs->objects);
    for(unsigned i = 0; i < size; i++) {
        a = ((render_obj *)vector_get(&gs->objects, i))->obj;
        for(unsigned k = i + 1; k < size; k++) {
            b = ((render_obj *)vector_get(&gs->objects, k))->obj;
            if(a->group != b->group || a->group == GROUP_UNKNOWN || b->group == GROUP_UNKNOWN ||
               (a->group == GROUP_HAR && b->group == GROUP_HAR)) {
                if(a->layers & b->layers) {
                    object_collide(a, b);
                }
            }
        }
    }
}

void game_state_cleanup(game_state *gs) {
    render_obj *robj;
    iterator it;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        if(object_is_finished(robj->obj)) {
            /*log_debug("Animation object %d is finished, removing.", robj->obj->cur_animation->id);*/
            object_free(robj->obj);
            omf_free(robj->obj);
            vector_delete(&gs->objects, &it);
        }
    }
}

void game_state_call_move(game_state *gs) {
    render_obj *robj;
    iterator it;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        object_move(robj->obj);
    }
}

void game_state_tick_controllers(game_state *gs) {
    controller_tick(gs->menu_ctrl, gs->tick, &gs->menu_ctrl->extra_events);
    for(int i = 0; i < game_state_num_players(gs); i++) {
        game_player *gp = game_state_get_player(gs, i);
        controller *c = game_player_get_ctrl(gp);
        if(c) {
            controller_tick(c, gs->tick, &c->extra_events);
        }
    }
}

void game_state_dyntick_controllers(game_state *gs) {
    for(int i = 0; i < game_state_num_players(gs); i++) {
        game_player *gp = game_state_get_player(gs, i);
        controller *c = game_player_get_ctrl(gp);
        if(c) {
            controller_dyntick(c, gs->tick, &c->extra_events);
        }
    }
}

void game_state_ctrl_events_free(game_state *gs) {
    for(int i = 0; i < game_state_num_players(gs); i++) {
        game_player *gp = game_state_get_player(gs, i);
        controller *c = game_player_get_ctrl(gp);
        if(c) {
            controller_free_chain(c->extra_events);
            c->extra_events = NULL;
        }
    }
}

static int sound_pan_lookup_object(void *ctx, uint32_t object_id) {
    game_state *gs = ctx;
    const object *obj = game_state_find_object(gs, object_id);
    if(obj == NULL) {
        return INT_MIN;
    }
    const vec2i pos = object_get_pos(obj);
    return clamp((pos.x - 160) * 100 / 160, -100, 100);
}

void game_state_call_dynamic_tick_advance(game_state *gs) {
    render_obj *robj;
    iterator it;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        object_dynamic_tick_advance(robj->obj);
    }
}

void game_state_call_dynamic_tick_apply(game_state *gs) {
    render_obj *robj;
    iterator it;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        object_dynamic_tick_apply(robj->obj);
    }

    const int delta = game_state_ms_per_dyntick(gs);
    sound_tracker_tick(&gs->tracker, delta, sound_pan_lookup_object, gs);
}

void game_state_call_static_tick(game_state *gs) {
    render_obj *robj;
    iterator it;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        object_static_tick(robj->obj);
    }
}

void game_state_merge_sounds(game_state *old, game_state *new) {
    sound_tracker_merge(&old->tracker, &new->tracker);
}

// This function is always called with the same interval, and game speed does not affect it
void game_state_static_tick(game_state *gs, bool replay) {
    // Set scene crossfade values
    if(gs->this_wait_ticks > 0) {
        gs->this_wait_ticks--;
    }
    if(gs->next_wait_ticks > 0) {
        gs->next_wait_ticks--;
    }

    bool crossfade_out = settings_get()->video.crossfade_on && !scene_is_arena(gs->sc);

    // We want to load another scene
    if(gs->this_id != gs->next_id && (gs->next_wait_ticks <= 1 || !crossfade_out)) {
        // If this is the end, set run to 0 so that engine knows to close here
        if(gs->next_id == SCENE_NONE) {
            log_debug("Next ID is SCENE_NONE! bailing.");
            gs->run = 0;
            if(str_size(&gs->rectest_failures) > 0) {
                log_error("RECTEST(s) FAILED:\n%s", str_c(&gs->rectest_failures));
                exit(1);
            }
            return;
        }

        // Load up new scene
        if(game_load_new(gs, gs->next_id)) {
            log_error("Error while loading new scene! bailing.");
            gs->run = 0;
            return;
        }
        bool crossfade_in = settings_get()->video.crossfade_on && !scene_is_arena(gs->sc);
        if(crossfade_in) {
            gs->this_wait_ticks = FRAME_WAIT_TICKS;
            gs->next_wait_ticks = 0;
        } else {
            gs->this_wait_ticks = 0;
            gs->next_wait_ticks = 0;
        }
    }

    // Tick controllers
    game_state_tick_controllers(gs);

    if(gs->new_state) {
        // merge the sounds
        game_state_merge_sounds(gs, gs->new_state);
        gs = gs->new_state;
    }

    // Call static ticks for scene
    scene_static_tick(gs->sc, game_state_is_paused(gs));

    // Call static tick functions
    game_state_call_static_tick(gs);
}

// This function is called when the game speed requires it
void game_state_dynamic_tick(game_state *gs, bool replay) {
    log_set_tick(scene_is_arena(gs->sc), gs->tick);

    if(replay) {
        // hit pause is meaningless when replaying
        gs->hit_pause = 0;
    }

    if(gs->hit_pause > 0) {
        gs->hit_pause--;
        gs->int_tick++;
        return;
    }

    // Change the screen shake value downwards
    if(gs->screen_shake_horizontal > 0 && !gs->paused) {
        gs->screen_shake_horizontal--;
    }

    if(gs->screen_shake_vertical > 0 && !gs->paused) {
        gs->screen_shake_vertical--;
    }

    if((gs->screen_shake_horizontal > 0 || gs->screen_shake_vertical > 0) && !replay) {
        float shake_x = fixedpt_tofloat(fixedpt_sin(fixedpt_fromint(gs->screen_shake_horizontal))) * 5 *
                        ((float)gs->screen_shake_horizontal / 15);
        float shake_y = fixedpt_tofloat(fixedpt_sin(fixedpt_fromint(gs->screen_shake_vertical))) * 5 *
                        ((float)gs->screen_shake_vertical / 15);
        video_move_target((int)shake_x, (int)shake_y);
        for(int i = 0; i < game_state_num_players(gs); i++) {
            game_player *gp = game_state_get_player(gs, i);
            controller *c = game_player_get_ctrl(gp);
            // TODO, like audio rumble needs to be reworked to be done in slices
            if(c && !replay) {
                controller_rumble(c, max2(gs->screen_shake_horizontal, gs->screen_shake_vertical) / 12.0f,
                                  max2(gs->screen_shake_horizontal, gs->screen_shake_vertical) *
                                      game_state_ms_per_dyntick(gs));
            }
        }
    } else {
        // XXX Occasionally the screen does not return back to normal position
        if(!replay) {
            video_move_target(0, 0);
        }
    }

    if(!replay) {
        game_state_dyntick_controllers(gs);
    }

    // Tick scene
    scene_dynamic_tick(gs->sc, game_state_is_paused(gs));

    // Poll input. If console is opened, do not poll the controllers.
    if((!console_window_is_open() || gs->init_flags->playback) && !replay) {
        bool initial_debugger_on = gs->visual_debugger;
        scene_input_poll(gs->sc);
        if(!initial_debugger_on && gs->visual_debugger) {
            return;
        }
    }

    if(!game_state_is_paused(gs)) {
        // Clean up objects
        game_state_cleanup(gs);

        // Advance animations first so movement and collision see the current tick's frames
        game_state_call_dynamic_tick_advance(gs);

        // Call object_move for all objects
        game_state_call_move(gs);

        // Handle physics for all pairs of objects
        game_state_call_collide(gs);

        // Tick all objects
        game_state_call_dynamic_tick_apply(gs);

        // Increment tick
        gs->tick++;
    }

    if(!replay) {
        // Free extra controller events
        game_state_ctrl_events_free(gs);
    }

    // Speed back up
    if(gs->speed_slowdown_time == 0) {
        log_debug("Slowdown: Speed back up from %u to %d.", gs->speed, gs->speed_slowdown_previous);
        gs->speed = gs->speed_slowdown_previous;
    }
    if(gs->speed_slowdown_time >= 0) {
        gs->speed_slowdown_time--;
    }

    // int_tick is used for ping calculation so it shouldn't be touched
    gs->int_tick++;
}

uint32_t game_state_get_tick(game_state *gs) {
    return gs->tick;
}

game_player *game_state_get_player(const game_state *gs, int player_id) {
    return gs->players[player_id];
}

int game_state_num_players(game_state *gs) {
    return N_ELEMENTS(gs->players);
}

void _setup_keyboard(game_state *gs, int player_id, int control_id) {
    settings_keyboard *k = &settings_get()->keys;
    // Set up controller
    controller *ctrl = omf_calloc(1, sizeof(controller));
    game_player *player = game_state_get_player(gs, player_id);
    controller_init(ctrl, gs);

    // Set up keyboards
    keyboard_keys *keys = omf_calloc(1, sizeof(keyboard_keys));
    if(control_id == 0) {
        keys->jump_up = input_scancode_from_name(k->key1_jump_up);
        keys->jump_right = input_scancode_from_name(k->key1_jump_right);
        keys->walk_right = input_scancode_from_name(k->key1_walk_right);
        keys->duck_forward = input_scancode_from_name(k->key1_duck_forward);
        keys->duck = input_scancode_from_name(k->key1_duck);
        keys->duck_back = input_scancode_from_name(k->key1_duck_back);
        keys->walk_back = input_scancode_from_name(k->key1_walk_back);
        keys->jump_left = input_scancode_from_name(k->key1_jump_left);
        keys->punch = input_scancode_from_name(k->key1_punch);
        keys->kick = input_scancode_from_name(k->key1_kick);
    } else {
        keys->jump_up = input_scancode_from_name(k->key2_jump_up);
        keys->jump_right = input_scancode_from_name(k->key2_jump_right);
        keys->walk_right = input_scancode_from_name(k->key2_walk_right);
        keys->duck_forward = input_scancode_from_name(k->key2_duck_forward);
        keys->duck = input_scancode_from_name(k->key2_duck);
        keys->duck_back = input_scancode_from_name(k->key2_duck_back);
        keys->walk_back = input_scancode_from_name(k->key2_walk_back);
        keys->jump_left = input_scancode_from_name(k->key2_jump_left);
        keys->punch = input_scancode_from_name(k->key2_punch);
        keys->kick = input_scancode_from_name(k->key2_kick);
    }

    keyboard_create(ctrl, keys);

    if(control_id == 0) {
        controller_set_delay(ctrl, k->input1_delay);
    } else {
        controller_set_delay(ctrl, k->input2_delay);
    }

    // Set up player controller
    game_player_set_ctrl(player, ctrl);
    game_player_set_selectable(player, 1);
}

void _setup_ai(game_state *gs, int player_id) {
    controller *ctrl = omf_calloc(1, sizeof(controller));
    game_player *player = game_state_get_player(gs, player_id);
    controller_init(ctrl, gs);

    sd_pilot *pilot = game_player_get_pilot(player);
    ai_controller_create(ctrl, settings_get()->gameplay.difficulty, pilot, player->pilot->pilot_id);

    game_player_set_ctrl(player, ctrl);
    game_player_set_selectable(player, 0);
}

int _setup_joystick(game_state *gs, int player_id, const char *joyname, int offset) {
    controller *ctrl = omf_calloc(1, sizeof(controller));
    game_player *player = game_state_get_player(gs, player_id);
    controller_init(ctrl, gs);

    int res = joystick_create(ctrl, joystick_name_to_id(joyname, offset));
    if(player_id == 0) {
        controller_set_delay(ctrl, settings_get()->keys.input1_delay);
    } else {
        controller_set_delay(ctrl, settings_get()->keys.input2_delay);
    }
    game_player_set_ctrl(player, ctrl);
    game_player_set_selectable(player, 1);
    return res;
}

static void _setup_rec_controller(game_state *gs, int player_id, sd_rec_file *rec) {
    controller *ctrl = omf_calloc(1, sizeof(controller));
    game_player *player = game_state_get_player(gs, player_id);
    controller_init(ctrl, gs);

    rec_controller_create(ctrl, player_id, rec);
    game_player_set_ctrl(player, ctrl);
}

void reconfigure_controller(game_state *gs) {
    settings_keyboard *k = &settings_get()->keys;
    if(k->ctrl_type1 == CTRL_TYPE_KEYBOARD) {
        _setup_keyboard(gs, 0, 0);
    } else if(k->ctrl_type1 == CTRL_TYPE_GAMEPAD) {
        if(!_setup_joystick(gs, 0, k->joy_name1, k->joy_offset1)) {
            // fallback on the good old keyboard
            k->ctrl_type1 = CTRL_TYPE_KEYBOARD;
            reconfigure_controller(gs);
        }
    }

    // Set up second player keyboard to be available in menu
    _setup_keyboard(gs, 1, 1);
}

void game_state_init_demo(game_state *gs) {
    // Set up player controller
    for(int i = 0; i < game_state_num_players(gs); i++) {
        game_player *player = game_state_get_player(gs, i);
        controller *ctrl = omf_calloc(1, sizeof(controller));
        controller_init(ctrl, gs);
        sd_pilot *pl = game_player_get_pilot(player);
        ai_controller_create(ctrl, 4, pl, player->pilot->pilot_id);
        game_player_set_ctrl(player, ctrl);
        game_player_set_selectable(player, 0);

        // select random pilot and har
        player->pilot->pilot_id = rand_int(NUMBER_OF_PLAYABLE_PILOT_TYPES);
        player->pilot->har_id = rand_int(NUMBER_OF_HAR_TYPES);
        chr_score_reset(&player->score, 1);

        // set proper color
        pilot pilot_info;
        pilot_get_info(&pilot_info, player->pilot->pilot_id);
        sd_pilot_set_player_color(player->pilot, PRIMARY, pilot_info.color_1);
        sd_pilot_set_player_color(player->pilot, SECONDARY, pilot_info.color_2);
        sd_pilot_set_player_color(player->pilot, TERTIARY, pilot_info.color_3);

        str_set_c(&player->pilot->name, lang_get(player->pilot->pilot_id + 20));
    }
}

void game_state_menu_poll(game_state *gs, ctrl_event **ev) {
    gs->menu_ctrl->last = gs->menu_ctrl->current;
    gs->menu_ctrl->current = 0;
    gs->menu_ctrl->type = CTRL_TYPE_KEYBOARD;
    keyboard_menu_poll(gs->menu_ctrl, ev);
    gs->menu_ctrl->type = CTRL_TYPE_GAMEPAD;
    joystick_menu_poll_all(gs->menu_ctrl, ev);
}

void game_state_free(game_state *gs) {
    int contained = 0;
    // count how many game_state clones are contained within the controllers
    for(int i = 0; i < game_state_num_players(gs); i++) {
        game_player *gp = game_state_get_player(gs, i);
        controller *ctrl = game_player_get_ctrl(gp);
        contained += controller_count_game_state_clones(ctrl, gs);
    }

    bool clone = *gs->clones > contained;

    // Free objects
    render_obj *robj;
    iterator it;
    vector_iter_begin(&gs->objects, &it);
    foreach(it, robj) {
        if(clone) {
            object_clone_free(robj->obj);
        } else {
            object_free(robj->obj);
        }
        omf_free(robj->obj);
        vector_delete(&gs->objects, &it);
    }
    vector_free(&gs->objects);
    sound_tracker_free(&gs->tracker);

    // Free scene
    if(gs->sc) {
        if(clone) {
            scene_clone_free(gs->sc);
        } else {
            scene_free(gs->sc);
            omf_free(gs->sc);
        }
    }

    if(gs->rec) {
        for(int i = 0; i < 2; i++) {
            if(gs->players[i]->pilot == &gs->rec->pilots[i].info) {
                gs->players[i]->pilot = NULL;
            }
        }
    }

    // Free players
    for(int i = 0; i < 2; i++) {
        if(clone) {
            game_player_clone_free(gs->players[i]);
        } else {
            game_player_free(gs->players[i]);
            game_player_set_ctrl(gs->players[i], NULL);
        }
        omf_free(gs->players[i]);
    }
    str_free(&gs->rectest_failures);

    // Clone check
    (*gs->clones)--;
    if(clone) {
        // don't free the rest, a clone is still using it
        return;
    }
    log_set_tick(false, 0);

    omf_free(gs->clones);

    if(gs->rec) {
        sd_rec_free(gs->rec);
        omf_free(gs->rec);
    }
    omf_free(gs->menu_ctrl);
}

int game_state_ms_per_dyntick(game_state *gs) {
    fixedpt tmp;

    switch(gs->this_id) {
        case SCENE_ARENA0:
        case SCENE_ARENA1:
        case SCENE_ARENA2:
        case SCENE_ARENA3:
        case SCENE_ARENA4:
            if(gs->warp_speed) {
                // If warp speed (for debugging) is turned on, go fast.
                return 1;
            }
            // 0x800 = 8, 0xf00 = 15
            tmp = 0x800 + MS_PER_OMF_TICK_SLOWEST -
                  fixedpt_xdiv(fixedpt_mul(fixedpt_fromint(gs->speed), MS_PER_OMF_TICK_SLOWEST), 0xf00);
            return fixedpt_toint(tmp);
    }
    return STATIC_TICKS;
}

int render_obj_clone(render_obj *src, render_obj *dst, game_state *gs) {
    memcpy(dst, src, sizeof(render_obj));
    dst->obj = omf_calloc(1, sizeof(object));
    return object_clone(src->obj, dst->obj, gs);
}

object *game_state_find_object(game_state *gs, uint32_t object_id) {
    iterator it;
    vector_iter_begin(&gs->objects, &it);
    render_obj *robj;
    foreach(it, robj) {
        if(robj->obj->id == object_id) {
            return robj->obj;
        }
    }
    return NULL;
}

int game_state_find_objects(game_state *gs, vector *out, bool (*predicate)(const object *obj, void *user_data),
                            void *ud) {
    int r = 0;
    iterator it;
    vector_iter_begin(&gs->objects, &it);
    render_obj *robj;
    foreach(it, robj) {
        if(predicate(robj->obj, ud)) {
            vector_append(out, &robj->obj);
            r++;
        }
    }
    return r;
}

void game_state_play_sound(game_state *gs, int sound_id, const sound_opts *opts) {
    sound_tracker_play(&gs->tracker, gs->tick, gs->offscreen, sound_id, opts);
}

int game_state_clone(game_state *src, game_state *dst) {
    // copy all the static fields
    memcpy(dst, src, sizeof(game_state));
    // fix any pointers to volatile data
    vector_create(&dst->objects, sizeof(render_obj));
    sound_tracker_create(&dst->tracker);

    dst->next_wait_ticks = 0;
    dst->this_wait_ticks = 0;

    iterator it;
    vector_iter_begin(&src->objects, &it);
    render_obj *robj;
    foreach(it, robj) {
        render_obj d;
        render_obj_clone(robj, &d, dst);
        vector_append(&dst->objects, &d);
    }

    sound_tracker_clone(&dst->tracker, &src->tracker);

    for(int i = 0; i < 2; i++) {
        dst->players[i] = omf_calloc(1, sizeof(game_player));
        game_player_clone(src->players[i], dst->players[i]);
        // update HAR object pointers
        // dst->players[i]->har_obj_id = src->players[i]->har_obj_id;
    }

    dst->sc = omf_calloc(1, sizeof(scene));
    scene_clone(src->sc, dst->sc, dst);

    str_from(&dst->rectest_failures, &src->rectest_failures);

    dst->new_state = NULL;

    (*dst->clones)++;

    return 0;
}

void game_state_advance_secret(game_state *gs) {
    gs->fire_ice_progress++;
}

void game_state_reset_secret(game_state *gs) {
    gs->fire_ice_progress = 0;
    gs->players[0]->score.secret_multiplier = 1;
}

int game_state_get_secret(const game_state *gs) {
    return gs->fire_ice_progress;
}

void game_state_set_fire_defeated(game_state *gs) {
    gs->fire_defeated = true;
}

bool game_state_hars_are_alive(game_state *gs) {
    har *h1 = object_get_userdata(game_state_find_object(gs, game_state_get_player(gs, 0)->har_obj_id));
    har *h2 = object_get_userdata(game_state_find_object(gs, game_state_get_player(gs, 1)->har_obj_id));
    return (h1->health >= 0) && (h2->health >= 0);
}

void game_state_rec_finished(game_state *gs) {
    assert(is_rec_playback(gs));

    unsigned int const next_rec_id = gs->rec_playback_id + 1;
    if(next_rec_id >= gs->init_flags->playback) {
        if(gs->next_wait_ticks <= 0) {
            log_warn("Finished playing %u RECs.", gs->init_flags->playback);
        }
        game_state_set_next(gs, SCENE_NONE);
        return;
    }

    if(gs->new_state != NULL) {
        return;
    }

    game_state *new_gs = omf_calloc(1, sizeof(game_state));
    new_gs->rec_playback_id = next_rec_id;
    if(game_state_create(new_gs, gs->init_flags) != 0) {
        omf_free(new_gs);
        log_warn("Failed to create game_state for %uth (nth) rec\n", next_rec_id + 1);
        game_state_set_next(gs, SCENE_NONE);
        return;
    }

    // move str rectest_failures to new_gs
    str_free(&new_gs->rectest_failures);
    memcpy(&new_gs->rectest_failures, &gs->rectest_failures, sizeof(str));
    str_create(&gs->rectest_failures);

    gs->new_state = new_gs;
}

bool is_netplay(const game_state *gs) {
    return game_state_get_player(gs, 0)->ctrl->type == CTRL_TYPE_NETWORK ||
           game_state_get_player(gs, 1)->ctrl->type == CTRL_TYPE_NETWORK;
}

bool is_singleplayer(const game_state *gs) {
    if(gs->rec && is_rec_playback(gs) && gs->rec->p2_controller == REC_CONTROLLER_AI) {
        return true;
    }
    return game_state_get_player(gs, 1)->ctrl->type == CTRL_TYPE_AI;
}

bool is_tournament(const game_state *gs) {
    return (game_state_get_player(gs, 0)->chr != NULL) ||
           (is_rec_playback(gs) && gs->rec->game_mode == REC_GAMEMODE_TOURNAMENT);
}

bool is_spectator(const game_state *gs) {
    if(game_state_get_player(gs, 0)->ctrl->type == CTRL_TYPE_SPECTATOR) {
        return 1;
    }
    return 0;
}

bool is_demoplay(const game_state *gs) {
    return game_state_get_player(gs, 0)->ctrl->type == CTRL_TYPE_AI &&
           game_state_get_player(gs, 1)->ctrl->type == CTRL_TYPE_AI;
}

bool is_twoplayer(const game_state *gs) {
    return !is_demoplay(gs) && !is_netplay(gs) && !is_singleplayer(gs);
}

bool is_rec_playback(const game_state *gs) {
    return gs->rec_playback_id < gs->init_flags->playback &&
           path_is_set(&gs->init_flags->rec_files[gs->rec_playback_id]);
}
