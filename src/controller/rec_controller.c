#include "controller/rec_controller.h"
#include "formats/rec.h"
#include "formats/rec_assertion.h"
#include "game/game_player.h"
#include "game/game_state_type.h"
#include "game/protos/scene.h"
#include "utils/allocator.h"
#include "utils/compat.h"
#include "utils/crash.h"
#include "utils/log.h"

#include <stdlib.h>

typedef struct {
    int player_id;
    uint32_t last_tick;
    uint32_t max_tick;
    hashmap tick_lookup;
    vector game_states;
} rec_controller_data;

typedef struct {
    uint32_t tick;
    uint32_t index;
} rec_tick_key;

void rec_controller_free(controller *ctrl) {
    rec_controller_data *data = ctrl->data;
    if(data) {

        while(vector_size(&data->game_states) > 0) {
            game_state *gs = vector_back(&data->game_states);
            game_state_free(gs);
            vector_pop(&data->game_states);
        }
        vector_free(&data->game_states);

        hashmap_free(&data->tick_lookup);
        omf_free(data);
    }
}

static int rec_controller_count_game_state_clones(controller *ctrl, game_state *clones_of) {
    rec_controller_data *data = ctrl->data;
    int clone_count = 0;
    if(data) {
        iterator it;
        vector_iter_begin(&data->game_states, &it);
        game_state *gs = NULL;
        foreach(it, gs) {
            if(gs != clones_of && gs->clones == clones_of->clones) {
                clone_count++;
            }
        }
    }
    return clone_count;
}

static int unpack_sd_action(sd_action move_action) {
    if(move_action == SD_ACT_NONE) {
        return ACT_STOP;
    }

    int action = 0;
    switch(move_action & 0xF0) {
        case SD_ACT_UPUP:
            action |= ACT_UP;
            break;
        case SD_ACT_UPRIGHT:
            action |= ACT_UP | ACT_RIGHT;
            break;
        case SD_ACT_RIGHTRIGHT:
            action |= ACT_RIGHT;
            break;
        case SD_ACT_DOWNRIGHT:
            action |= ACT_DOWN | ACT_RIGHT;
            break;
        case SD_ACT_DOWNDOWN:
            action |= ACT_DOWN;
            break;
        case SD_ACT_DOWNLEFT:
            action |= ACT_DOWN | ACT_LEFT;
            break;
        case SD_ACT_LEFTLEFT:
            action |= ACT_LEFT;
            break;
        case SD_ACT_UPLEFT:
            action |= ACT_UP | ACT_LEFT;
            break;
    }
    if(move_action & SD_ACT_PUNCH) {
        action |= ACT_PUNCH;
    }
    if(move_action & SD_ACT_KICK) {
        action |= ACT_KICK;
    }

    return action;
}

int rec_controller_poll(controller *ctrl, ctrl_event **ev) {
    uint32_t ticks = ctrl->gs->tick;
    rec_controller_data *data = ctrl->data;
    sd_rec_move *move;
    unsigned int len;
    if(ticks > data->max_tick) {
        log_trace(TRACE_REC, "closing controller because tick %" PRIu32 " is higher than max_tick %" PRIu32, ticks,
                  data->max_tick);
        controller_close(ctrl, ev);
        return 0;
    }

    bool found_action = false;

    if(data->last_tick != ticks) {
        rec_tick_key key = {.tick = ticks, .index = 0};
        while(hashmap_get(&data->tick_lookup, &key, sizeof(key), (void **)(&move), &len) == 0) {
            char *extra_data = sd_rec_get_extra_data(move);
            if(move->lookup_id == 10 && extra_data[0] == REC_LOOKUP10_ASSERT_BYTE) {
                rec_assertion ass;
                if(parse_assertion((uint8_t const *)sd_rec_get_extra_data(move), &ass)) {
                    log_assertion(&ass);
                    if(!game_state_check_assertion_is_met(&ass, ctrl->gs)) {
                        const engine_init_flags *init_flags = ctrl->gs->init_flags;
                        const char *description = "<no rectest description>";
                        if(init_flags->rec_file_descriptions) {
                            description = str_c(&init_flags->rec_file_descriptions[ctrl->gs->rec_playback_id]);
                        }

                        if(init_flags->playback <= 1) {
                            if(init_flags->exit_rec_on_assert_fail) {
                                // no need to continue, we're only playing a single rec.
                                log_error("RECTEST Failed on tick %" PRIu32 " %s", ticks, description);
                                exit(1);
                            }
                            game_state_enter_debugger(ctrl->gs);
                            return 0;
                        }
                        // batch rectest
                        str ass_str;
                        rec_assertion_to_str(&ass_str, &ass);
                        const char *rec_filename = path_c(&init_flags->rec_files[ctrl->gs->rec_playback_id]);
                        str_append_format(&ctrl->gs->rectest_failures,
                                          "REC Assertion Failed!\n"
                                          "  File: %s\n"
                                          "  Description: %s\n"
                                          "  %s (tick %" PRIu32 ")\n",
                                          rec_filename, description, str_c(&ass_str), ticks);
                        str_free(&ass_str);
                        controller_close(ctrl, ev);
                        return 0;
                    }
                }
            } else if(move->lookup_id == 10 && extra_data[0] == REC_LOOKUP10_SETRANDOM_BYTE) {
                uint32_t seed;
                memcpy(&seed, extra_data + 4, sizeof(seed));
                log_trace(TRACE_REC, "setting random seed to %" PRIu32 " from REC file", seed);
                random_seed(&ctrl->gs->rand, seed);
            } else if(move->lookup_id == 2) {
                int action = unpack_sd_action(extra_data[0]);
                controller_cmd(ctrl, action, ev);
                ctrl->last = action;
                found_action = true;
            }
            key.index++;
        }
        if(!found_action) {
            controller_cmd(ctrl, ctrl->last, ev);
        }
    }
    if(data->last_tick == UINT32_MAX || ticks > data->last_tick) {
        // don't allow this to go backwards if we have an errant out of order event
        data->last_tick = ticks;
    }
    return 0;
}

int rec_controller_dyntick(controller *ctrl, uint32_t ticks, ctrl_event **ev) {
    rec_controller_data *data = ctrl->data;
    if(data->player_id == 0 && ticks % 10 == 0) {
        if(scene_is_arena(game_state_get_scene(ctrl->gs)) &&
           game_state_find_object(ctrl->gs, game_player_get_har_obj_id(game_state_get_player(ctrl->gs, 1)))) {
            game_state *gs_bak = vector_append_ptr(&data->game_states);
            game_state_clone(ctrl->gs, gs_bak);
        }
    }
    return 0;
}

void rec_controller_find_old_last_action(controller *ctrl) {
    rec_controller_data *data = ctrl->data;
    uint32_t ticks = ctrl->gs->tick;

    while(ticks-- != 0) {
        bool found_action = false;
        sd_rec_move *move;
        unsigned int len;
        rec_tick_key key = {.tick = ticks, .index = 0};
        while(hashmap_get(&data->tick_lookup, &key, sizeof(key), (void **)(&move), &len) == 0) {
            if(move->lookup_id == 2) {
                found_action = true;
                ctrl->last = unpack_sd_action(sd_rec_get_extra_data(move)[0]);
            }
            key.index++;
        }
        if(found_action) {
            return;
        }
    }

    // no action found
    ctrl->last = ACT_STOP;
}

void rec_controller_step_back(controller *ctrl) {
    rec_controller_data *data = ctrl->data;
    if(data->player_id != 0) {
        // first player already handles/handled rewinding, so all we the second
        // player have to do is reset our last_action controller state.
        rec_controller_find_old_last_action(ctrl);
        data->last_tick = ctrl->gs->tick;
        return;
    }
    game_state *gs_bak = vector_back(&data->game_states);
    while(vector_size(&data->game_states) > 1 && gs_bak->tick >= ctrl->gs->tick) {
        game_state_free(gs_bak);
        vector_pop(&data->game_states);
        gs_bak = vector_back(&data->game_states);
    }

    game_state *gs_new = omf_calloc(1, sizeof(game_state));
    game_state_clone(gs_bak, gs_new);
    // Keep debugger on even if moving back in time
    gs_new->visual_debugger = ctrl->gs->visual_debugger;
    gs_new->debugger_render = ctrl->gs->debugger_render;
    ctrl->gs->new_state = gs_new;

    data->last_tick = ctrl->gs->tick;

    log_trace(TRACE_REC, "REWOUND game state from %" PRIu32 " to %" PRIu32, ctrl->gs->tick, gs_new->tick);

    // fix the game state pointers in the controllers
    for(int i = 0; i < game_state_num_players(gs_new); i++) {
        game_player *gp = game_state_get_player(gs_new, i);
        controller *c = game_player_get_ctrl(gp);
        if(c) {
            c->gs = gs_new;
        }
    }

    // reset first player controller's last_action state
    rec_controller_find_old_last_action(ctrl);
}

void rec_controller_create(controller *ctrl, int player, sd_rec_file *rec) {
    rec_controller_data *data = omf_calloc(1, sizeof(rec_controller_data));
    data->last_tick = UINT32_MAX;
    data->max_tick = 0;
    data->player_id = player;
    hashmap_create(&data->tick_lookup);
    vector_create(&data->game_states, sizeof(game_state));
    rec_tick_key key = {.tick = UINT32_MAX, .index = 0};
    iterator it;
    sd_rec_move *rec_move;
    vector_iter_begin(&rec->moves, &it);
    foreach(it, rec_move) {
        if(rec_move->player_id == player && (rec_move->lookup_id == 2 || rec_move->lookup_id == 10)) {
            if(key.tick == rec_move->tick) {
                key.index++;
            } else {
                key.tick = rec_move->tick;
                key.index = 0;
            }
            hashmap_put(&data->tick_lookup, &key, sizeof(key), rec_move, sizeof(sd_rec_move));
        }
        if((rec_move->lookup_id == 2 || rec_move->lookup_id == 10) && rec_move->tick > data->max_tick) {
            data->max_tick = rec_move->tick;
        }
    }
    log_trace(TRACE_REC, "max tick is %" PRIu32, data->max_tick);
    ctrl->data = data;
    ctrl->type = CTRL_TYPE_REC;
    ctrl->poll_fun = &rec_controller_poll;
    ctrl->count_game_state_clones = &rec_controller_count_game_state_clones;
    ctrl->free_fun = &rec_controller_free;
    ctrl->dyntick_fun = &rec_controller_dyntick;
    ctrl->rewind_fun = &rec_controller_step_back;
}
