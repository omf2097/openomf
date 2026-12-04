#include <assert.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <time.h>

#include <SDL.h>

#include "controller/net_controller.h"
#include "game/game_state_type.h"
#include "game/protos/scene.h"
#include "game/scenes/arena.h"
#include "game/utils/serial.h"
#include "game/utils/settings.h"
#include "platform/time.h"
#include "utils/allocator.h"
#include "utils/list.h"
#include "utils/log.h"
#include "utils/miscmath.h"

typedef struct {
    ENetHost *host;
    ENetPeer *peer;
    ENetPeer *lobby;
    int id;
    uint32_t last_hb;
    uint32_t outstanding_hb;
    int disconnected;
    bool lobby_disconnected;
    bool opponent_disconnected;
    int rttbuf[100];
    int rttpos;
    int rttfilled;
    // tracks how far apart our and the peer's ticks are
    int tick_offset;
    // tracks the frame advantage we have, if any
    int frame_advantage;
    // have we synchronized our ticks with the peer
    bool synchronized;
    // how many times we've tried to guess the peer's tick
    int guesses;
    // how many ticks we've told the peer to adjust to align our clocks
    uint32_t peer_proposal;
    // how many ticks we're offsetting the local ticks by to align our clocks
    uint32_t local_proposal;
    // has the peer agreed to our alignment proposal
    bool confirmed;
    // the last tick we've seen
    uint32_t last_tick;
    uint32_t last_int_tick;
    // the last tick we've sent to the peer
    uint32_t last_sent_tick;
    list transcript;
    // the last tick we've received from the peer
    uint32_t last_received_tick;
    // the tick of the last event the peer has ACKed
    uint32_t last_acked_tick;
    int last_har_state;
    // the last tick we've written to a trace file or a REC
    uint32_t last_traced_tick;
    uint32_t peer_last_hash;
    // the tick of the last game state hash the peer sent us
    uint32_t peer_last_hash_tick;
    uint32_t last_hash;
    // the tick of our last game state hash
    uint32_t last_hash_tick;
    // the last (local) action we recorded
    uint8_t last_action;
    // the last tick we did a rewind/replay
    uint32_t last_rewind_tick;
    // the last tick the peer did input
    uint32_t last_peer_input_tick;
    // the last action the peer took
    uint8_t last_peer_action;
    SDL_RWops *trace_file;
    game_state *gs_bak;
    int winner;
} wtf;

#define EVENT_NAME_BUF_LEN (MAX_EVENTS_PER_TICK * 3 + 1)

typedef struct {
    uint32_t tick;
    uint8_t events[2][MAX_EVENTS_PER_TICK];
} tick_events;

// simple standard deviation calculation
float stddev(float average, int data[], int n) {
    float variance = 0.0f;
    for(int i = 0; i < n; i++) {
        variance += (data[i] - average) * (data[i] - average);
    }
    return sqrtf(variance / n);
}

// calculate average round trip time, ignoring outliers outside 2 standard deviations
int avg_rtt(wtf *data) {
    float average = 0.0f;
    float sum = 0.0f;
    float result = 0.0f;
    int j = 0;
    int n = data->rttpos;
    if(data->rttfilled) {
        n = 100;
    }
    for(int i = 0; i < n; i++) {
        sum += data->rttbuf[i];
    }
    average = sum / (n * 1.0);

    float sd = stddev(average, data->rttbuf, n);
    // log_debug("sum %f, stddev %f, average %f", sum, sd, average);
    for(int i = 0; i < n; i++) {
        if(fabsf(data->rttbuf[i] - average) <= sd * 2) {
            result += data->rttbuf[i];
            j++;
        }
    }
    if(j != 0) {
        return truncf(result / j);
    }
    return truncf(average);
}

// insert an event into the event trace
void insert_event(wtf *data, uint32_t tick, uint16_t action, int id) {

    iterator it;
    list *transcript = &data->transcript;
    list_iter_begin(transcript, &it);
    tick_events *ev = NULL;
    tick_events *nev = NULL;
    tick_events event;
    event.tick = tick;
    memset(event.events[id], 0, MAX_EVENTS_PER_TICK);
    memset(event.events[abs(id - 1)], 0, MAX_EVENTS_PER_TICK);
    event.events[id][0] = action;
    int i = 0;

    if(data->id == id && data->last_action == action) {
        // dedup inputs
        return;
    }

    if(data->id != id && tick >= data->last_peer_input_tick && data->last_peer_action == action) {
        // dedup inputs
        return;
    }

    if(id != data->id && tick >= data->last_peer_input_tick) {
        data->last_peer_action = action;
        data->last_peer_input_tick = tick;
    }

    foreach(it, ev) {
        if(i == 0 && ev->tick > tick) {
            list_prepend(transcript, &event, sizeof(tick_events));
            goto done;
        } else if(ev->tick == tick) {
            for(int j = 0; j < MAX_EVENTS_PER_TICK; j++) {
                if(ev->events[id][j] == 0) {
                    if(j > 0 && ev->events[id][j - 1] == action) {
                        // dedup
                        return;
                    }
                    ev->events[id][j] = action;
                    break;
                }
            }
            goto done;
        }
        nev = iter_peek(&it);
        if(ev->tick < tick && nev && nev->tick > tick) {
            list_iter_append(&it, &event, sizeof(tick_events));
            goto done;
        }
        i++;
    }
    // either the list is empty, or this tick is later than anything else
    list_append(transcript, &event, sizeof(tick_events));
done:
    if(id == data->id) {
        data->last_action = action;
    }
}

// check if we have any events to send
bool has_event(wtf *data, int delay) {

    iterator it;
    list_iter_begin(&data->transcript, &it);
    tick_events *ev = NULL;
    foreach(it, ev) {
        if(ev->tick < data->last_tick + delay && ev->tick > data->last_sent_tick && ev->events[data->id][0]) {
            return true;
        }
    }
    if(data->last_acked_tick + 50 < data->last_tick - data->local_proposal) {
        return true;
    }
    return false;
}

void event_names(char *buf, uint8_t *actions) {

    for(int i = 0; i < MAX_EVENTS_PER_TICK; i++) {
        uint8_t action = actions[i];
        if(action == ACT_STOP) {
            buf[0] = '5';
            buf[1] = '\0';
            return;
        }

        if(action & ACT_STOP) {
            // should not appear with others
            assert(false);
        }

        if(action & ACT_DOWN && action & ACT_LEFT) {
            *buf++ = '1';
        } else if(action & ACT_DOWN && action & ACT_RIGHT) {
            *buf++ = '3';
        } else if(action & ACT_DOWN) {
            *buf++ = '2';
        } else if(action & ACT_UP && action & ACT_LEFT) {
            *buf++ = '7';
        } else if(action & ACT_UP && action & ACT_RIGHT) {
            *buf++ = '9';
        } else if(action & ACT_UP) {
            *buf++ = '8';
        } else if(action & ACT_LEFT) {
            *buf++ = '4';
        } else if(action & ACT_RIGHT) {
            *buf++ = '6';
        } else if(action & ACT_DOWN || action & ACT_LEFT || action & ACT_RIGHT || action & ACT_LEFT) {
            // invalid combination of arrow keys
            assert(false);
        }

        if(action & ACT_KICK) {
            *buf++ = 'k';
        }

        if(action & ACT_PUNCH) {
            *buf++ = 'p';
        }
    }

    *buf++ = '\0';
}

void print_transcript(list *transcript) {
    iterator it;
    list_iter_begin(transcript, &it);
    tick_events *ev = NULL;
    foreach(it, ev) {
        log_debug("tick %" PRIu32 " has events %" PRIu8 " -- %" PRIu8, ev->tick, ev->events[0][0], ev->events[1][0]);
    }
}

// send any events we've made that are older than the last acked event from the peer
void send_events(wtf *data, int delay) {
    serial ser;
    ENetPacket *packet;
    ENetPeer *peer = data->peer;
    ENetHost *host = data->host;
    list *transcript = &data->transcript;
    iterator it;
    list_iter_begin(transcript, &it);
    tick_events *ev = NULL;
    serial_create(&ser);
    // ACTION header
    serial_write_int8(&ser, EVENT_TYPE_ACTION);
    serial_write_uint32(&ser, data->last_received_tick);
    serial_write_uint32(&ser, data->last_hash_tick);
    serial_write_uint32(&ser, data->last_hash);
    // our tick
    serial_write_uint32(&ser, data->last_tick - data->local_proposal - 1);
    // the tick of our shared saved state
    serial_write_uint32(&ser, data->gs_bak->tick - data->local_proposal);
    serial_write_int8(&ser, data->frame_advantage);

    int last_sent_tick = 0;

    foreach(it, ev) {
        if(ev->events[data->id][0] != 0 && ev->tick > data->last_acked_tick &&
           ev->tick < data->last_tick - data->local_proposal + delay) {
            // each tick is written as the 32 bit tick value and a 0 terminated list of u8 actions on that tick
            serial_write_uint32(&ser, ev->tick);
            serial_write_bytes(&ser, ev->events[data->id], MAX_EVENTS_PER_TICK);
            last_sent_tick = ev->tick;
        }
    }

    data->last_sent_tick = max2(data->last_sent_tick, last_sent_tick);

    packet = enet_packet_create(ser.data, serial_len(&ser), ENET_PACKET_FLAG_UNSEQUENCED);
    enet_peer_send(peer, 2, packet);
    if(data->lobby && peer != data->lobby) {
        // CC the events to the lobby, unless the lobby is already the peer
        packet = enet_packet_create(ser.data, serial_len(&ser), ENET_PACKET_FLAG_UNSEQUENCED);
        enet_peer_send(data->lobby, 2, packet);
    }
    serial_free(&ser);
    enet_host_flush(host);
}

void send_game_information(wtf *data) {
    serial ser;
    ENetPacket *packet;
    ENetPeer *peer = data->peer;
    ENetHost *host = data->host;
    game_state *gs = data->gs_bak;
    game_player *player = game_state_get_player(gs, data->id);

    serial_create(&ser);
    // ACTION header
    serial_write_int8(&ser, EVENT_TYPE_GAME_INFO);
    // for now, just send the game info we absolutely need
    // the arena ID and the pilot info. All the other settings are locked.
    serial_write_int8(&ser, gs->this_id - SCENE_ARENA0);
    serial_write_int8(&ser, player->pilot->har_id);
    serial_write_int8(&ser, player->pilot->pilot_id);
    serial_write_int8(&ser, player->pilot->power);
    serial_write_int8(&ser, player->pilot->agility);
    serial_write_int8(&ser, player->pilot->endurance_level);
    serial_write_int8(&ser, sd_pilot_get_player_color(player->pilot, PRIMARY));
    serial_write_int8(&ser, sd_pilot_get_player_color(player->pilot, SECONDARY));
    serial_write_int8(&ser, sd_pilot_get_player_color(player->pilot, TERTIARY));
    serial_write_str(&ser, &player->pilot->name);

    packet = enet_packet_create(ser.data, serial_len(&ser), ENET_PACKET_FLAG_RELIABLE);
    enet_peer_send(peer, 2, packet);
    if(data->lobby && peer != data->lobby) {
        // CC the events to the lobby, unless the lobby is already the peer
        packet = enet_packet_create(ser.data, serial_len(&ser), ENET_PACKET_FLAG_RELIABLE);
        enet_peer_send(data->lobby, 2, packet);
    }
    serial_free(&ser);
    enet_host_flush(host);
}

// replay the game state, using the input logs from both sides
int rewind_and_replay(wtf *data, controller *ctrl) {
    // first, find the last frame we have input from the other side
    // this will be our next checkpoint (as no events can come in before
    iterator it;
    game_state *gs_current = ctrl->gs;
    list *transcript = &data->transcript;
    list_iter_begin(transcript, &it);
    tick_events *ev = NULL;
    game_state *gs = data->gs_bak;
    game_state *gs_new = NULL;
    char buf[512];

    game_state *gs_old = omf_calloc(1, sizeof(game_state));
    game_state_clone(gs, gs_old);

    log_debug("current game ticks is %" PRIu32 ", stored game ticks are %" PRIu32 ", last tick is %" PRIu32,
              gs_current->tick - data->local_proposal, gs->tick - data->local_proposal,
              data->last_tick - data->local_proposal);

    // fix the game state pointers in the controllers
    for(int i = 0; i < game_state_num_players(gs); i++) {
        game_player *gp = game_state_get_player(gs, i);
        controller *c = game_player_get_ctrl(gp);
        if(c) {
            c->gs = gs;
        }
    }

    uint64_t replay_start = time_ms();
    int tick_count = 0;

    uint32_t arena_hash;

    uint32_t confirm_frame = data->last_acked_tick;

    ev = iter_next(&it);

    uint32_t start_tick = gs->tick - data->local_proposal;

    while(ev && ev->tick <= start_tick) {
        // tick too old to matter
        list_delete(transcript, &it);
        ev = iter_next(&it);
    }

    gs->offscreen = true;

    while(gs->tick < gs_current->tick) {
        if(ev && ev->tick == gs->tick - data->local_proposal) {
            // feed in the inputs
            for(int j = 0; j < 2; j++) {
                int player_id = j;
                game_player *player = game_state_get_player(gs, player_id);
                int k = 0;
                // send at least one event into the object, even if it's a ACT_NONE
                while((k == 0 || ev->events[j][k]) && k < MAX_EVENTS_PER_TICK) {
                    object_act(game_state_find_object(gs, game_player_get_har_obj_id(player)), ev->events[j][k]);
                    k++;
                }
            }

            // update arena hash now inputs have been done
            arena_hash = arena_state_hash(gs);

            if((ev->events[0][0] || ev->events[1][0]) && ev->tick <= confirm_frame &&
               ev->tick > data->last_traced_tick) {
                // this event has been agreed on by both sides
                sd_rec_move move;
                data->last_traced_tick = ev->tick;

                for(int j = 0; j < 2; j++) {
                    memset(&move, 0, sizeof(move));
                    move.tick = ev->tick;
                    move.player_id = j;

                    int k = 0;
                    while(ev->events[j][k] && k < MAX_EVENTS_PER_TICK) {
                        char *extra_data = sd_rec_set_lookup_id(&move, 2);
                        int action = 0;
                        if(ev->events[j][k] & ACT_PUNCH) {
                            action |= SD_ACT_PUNCH;
                        }

                        if(ev->events[j][k] & ACT_KICK) {
                            action |= SD_ACT_KICK;
                        }

                        switch(ev->events[j][k] & ACT_Mask_Dirs) {
                            case ACT_UP:
                                action |= SD_ACT_UPUP;
                                break;
                            case ACT_UP | ACT_RIGHT:
                                action |= SD_ACT_UPRIGHT;
                                break;
                            case ACT_RIGHT:
                                action |= SD_ACT_RIGHTRIGHT;
                                break;
                            case ACT_RIGHT | ACT_DOWN:
                                action |= SD_ACT_DOWNRIGHT;
                                break;
                            case ACT_DOWN:
                                action |= SD_ACT_DOWNDOWN;
                                break;
                            case ACT_DOWN | ACT_LEFT:
                                action |= SD_ACT_DOWNLEFT;
                                break;
                            case ACT_LEFT:
                                action |= SD_ACT_LEFTLEFT;
                                break;
                            case ACT_UP | ACT_LEFT:
                                action |= SD_ACT_UPLEFT;
                                break;
                        }

                        if(ev->events[j][k] == ACT_STOP) {
                            action = SD_ACT_NONE;
                        } else if(!action) {
                            log_warn("saw no action in %d", ev->events[j][k]);
                            // skip any ACT_NONEs
                            continue;
                        }

                        extra_data[0] = action;

                        sd_rec_insert_action(gs->rec, vector_size(&gs->rec->moves), &move);
                        k++;
                    }
                }

                if(data->trace_file) {
                    char buf0[EVENT_NAME_BUF_LEN];
                    char buf1[EVENT_NAME_BUF_LEN];

                    event_names(buf0, ev->events[0]);
                    event_names(buf1, ev->events[1]);

                    int sz = snprintf(buf, sizeof(buf),
                                      "tick %" PRIu32 " -- player 1 %s (%" PRIu8 ") -- player 2 %s (%" PRIu8
                                      ") -- hash %" PRIu32 "\n",
                                      ev->tick, buf0, ev->events[0][0], buf1, ev->events[1][0], arena_hash);
                    SDL_RWwrite(data->trace_file, buf, sz, 1);
                    arena_state_dump(gs, buf, sizeof(buf));
                    SDL_RWwrite(data->trace_file, buf, strlen(buf), 1);
                }
            }
            ev = iter_next(&it);
        } else {
            // only do this if we're not on the first tick of the replay
            if(gs->tick - data->local_proposal > start_tick) {
                // send dummy events to simulate the controllers being polled
                // this is needed because there's a bunch of logic chained off har_act and it expects to be called every
                // tick
                for(int i = 0; i < 2; i++) {
                    int player_id = i;
                    game_player *player = game_state_get_player(gs, player_id);
                    object_act(game_state_find_object(gs, game_player_get_har_obj_id(player)), ACT_NONE);
                }
            }

            // update arena hash now inputs have been done
            arena_hash = arena_state_hash(gs);

            if(data->trace_file && gs->tick - data->local_proposal <= confirm_frame &&
               gs->tick - data->local_proposal > data->last_traced_tick) {
                data->last_traced_tick = gs->tick - data->local_proposal;
                // no event, just write the hash
                int sz = snprintf(buf, sizeof(buf), "tick %" PRIu32 "  -- hash %" PRIu32 "\n",
                                  gs->tick - data->local_proposal, arena_hash);
                SDL_RWwrite(data->trace_file, buf, sz, 1);
                arena_state_dump(gs, buf, sizeof(buf));
                SDL_RWwrite(data->trace_file, buf, strlen(buf), 1);
            }
        }

        // The next tick is past when we have agreement, so we need to save the last known good game state
        // for future replays
        if(gs_new == NULL && gs->tick - data->local_proposal == confirm_frame && gs->tick > gs_old->tick) {
            log_debug("saving game state at last agreed on tick %" PRIu32 " with hash %" PRIu32,
                      gs->tick - data->local_proposal, arena_state_hash(gs));
            // save off the game state at the point we last agreed
            // on the state of the game
            gs_new = omf_calloc(1, sizeof(game_state));
            game_state_clone(gs, gs_new);
            gs_new->offscreen = false;
            data->gs_bak = gs_new;
            game_state_free(gs_old);
            omf_free(gs_old);
        }

        if(data->peer_last_hash_tick && gs->tick - data->local_proposal == data->peer_last_hash_tick &&
           data->peer_last_hash != arena_hash && gs->tick - data->local_proposal <= confirm_frame) {
            if(ev && data->trace_file) {
                int sz = snprintf(
                    buf, sizeof(buf), "---MISMATCH at %" PRIu32 " (%" PRIu32 ") got %" PRIu32 " expected %" PRIu32 "\n",
                    gs->tick - data->local_proposal, data->peer_last_hash_tick, data->peer_last_hash, arena_hash);
                SDL_RWwrite(data->trace_file, buf, sz, 1);

                char buf0[EVENT_NAME_BUF_LEN];
                char buf1[EVENT_NAME_BUF_LEN];

                event_names(buf0, ev->events[0]);
                event_names(buf1, ev->events[1]);

                sz = snprintf(buf, sizeof(buf),
                              "tick %" PRIu32 " -- player 1 %s (%" PRIu8 ") -- player 2 %s (%" PRIu8
                              ") -- hash %" PRIu32 "\n",
                              ev->tick, buf0, ev->events[0][0], buf1, ev->events[1][0], arena_hash);
                SDL_RWwrite(data->trace_file, buf, sz, 1);
                arena_state_dump(gs, buf, sizeof(buf));
                SDL_RWwrite(data->trace_file, buf, strlen(buf), 1);
            }

            log_debug("arena hash mismatch at %" PRIu32 " (%" PRIu32 ") -- got %" PRIu32 " expected %" PRIu32 "!",
                      gs->tick - data->local_proposal, data->peer_last_hash_tick, data->peer_last_hash, arena_hash);

            // Update our last hash to this mismatched one, and send the events to the peer.
            // This accomplishes two things:
            // * The peer will see the mismatch as well, and also terminate
            // * The lobby will see both sets of events, and both mismatches
            data->last_hash_tick = gs->tick - data->local_proposal;
            data->last_hash = arena_hash;
            send_events(data, NET_INPUT_DELAY);

            // reset the controller game states
            for(int i = 0; i < game_state_num_players(gs); i++) {
                game_player *gp = game_state_get_player(gs, i);
                controller *c = game_player_get_ctrl(gp);
                if(c) {
                    c->gs = gs_current;
                }
            }
            gs->offscreen = false;
            if(gs_old) {
                game_state_free(gs_old);
                omf_free(gs_old);
            }
            return 1;
        } else if(gs->tick - data->local_proposal == data->peer_last_hash_tick) {
            log_debug("arena hashes agree!");
        }

        if(gs->tick - data->local_proposal <= confirm_frame && data->last_hash_tick < gs->tick - data->local_proposal) {
            data->last_hash_tick = gs->tick - data->local_proposal;
            data->last_hash = arena_hash;
        }

        game_state_dynamic_tick(gs, true);
        tick_count++;
    }

    uint64_t replay_end = time_ms();

    if(gs_new == NULL) {
        // we weren't able to make a new state backup, so restore the old one
        data->gs_bak = gs_old;
    }

    log_debug("advanced game state to %" PRIu32 ", expected %" PRIu32, gs->tick - data->local_proposal,
              data->last_tick - data->local_proposal);

    log_debug("replayed %d ticks in %" PRIu64 " milliseconds", tick_count, replay_end - replay_start);

    // replace the game state with the replayed one
    gs->new_state = NULL;
    if(gs_current->new_state) {
        game_state_free(gs_current->new_state);
        omf_free(gs_current->new_state);
    }
    gs_current->new_state = gs;
    data->gs_bak->new_state = NULL;

    gs->offscreen = false;

    return 0;
}

ENetPeer *net_controller_get_lobby_connection(controller *ctrl) {
    wtf *data = ctrl->data;
    return data->lobby;
}

bool net_controller_lobby_connected(controller *ctrl) {
    wtf *data = ctrl->data;
    return data->lobby != NULL && !data->lobby_disconnected;
}

bool net_controller_opponent_disconnected(controller *ctrl) {
    wtf *data = ctrl->data;
    return data->opponent_disconnected;
}

ENetHost *net_controller_get_host(controller *ctrl) {
    wtf *data = ctrl->data;
    return data->host;
}

void net_controller_set_winner(controller *ctrl, int winner) {
    wtf *data = ctrl->data;
    data->winner = winner;
}

int net_controller_get_winner(controller *ctrl) {
    wtf *data = ctrl->data;
    if(data->winner < 0) {
        return -1;
    }
    if(data->winner != data->id) {
        return 0;
    }
    return 1;
}

bool net_controller_ready(controller *ctrl) {
    wtf *data = ctrl->data;
    return data->synchronized;
}

int net_controller_tick_offset(controller *ctrl) {
    wtf *data = ctrl->data;
    return data->tick_offset / 2;
}

static int net_controller_count_game_state_clones(controller *ctrl, game_state *clones_of) {
    wtf *data = ctrl->data;
    if(data->gs_bak && data->gs_bak != clones_of && data->gs_bak->clones == clones_of->clones) {
        // `data->gs_bak` is a clone of `clones_of`
        return 1;
    } else {
        return 0;
    }
}

void net_controller_free(controller *ctrl) {
    wtf *data = ctrl->data;

    if(data->trace_file) {
        char buf[255];
        int sz = snprintf(buf, sizeof(buf), "------BEGIN TRANSCRIPT-------\n");

        SDL_RWwrite(data->trace_file, buf, sz, 1);

        iterator it;
        list_iter_begin(&data->transcript, &it);
        tick_events *ev = NULL;
        foreach(it, ev) {
            log_debug("tick %" PRIu32 " has events %d -- %d", ev->tick, ev->events[0][0], ev->events[1][0]);
            char buf0[EVENT_NAME_BUF_LEN];
            char buf1[EVENT_NAME_BUF_LEN];

            event_names(buf0, ev->events[0]);
            event_names(buf1, ev->events[1]);
            sz = snprintf(buf, sizeof(buf), "tick %" PRIu32 " -- player 1 %s (%d) -- player 2 %s (%d)\n", ev->tick,
                          buf0, ev->events[0][0], buf1, ev->events[1][0]);
            SDL_RWwrite(data->trace_file, buf, sz, 1);
        }

        SDL_RWclose(data->trace_file);
    }
    controller_clear_hooks(ctrl->gs->menu_ctrl);
    ENetEvent event;
    if(!data->disconnected) {
        if(data->peer == data->lobby) {
            goto done;
        }
        log_debug("closing connection");
        enet_peer_disconnect_later(data->peer, 0);

        while(enet_host_service(data->host, &event, 3000) > 0) {
            switch(event.type) {
                case ENET_EVENT_TYPE_RECEIVE:
                    enet_packet_destroy(event.packet);
                    break;
                case ENET_EVENT_TYPE_DISCONNECT:
                    log_debug("got disconnect notice");
                    event.peer->data = NULL;
                    // peer has acknowledged the disconnect
                    goto done;
                    break;
                default:
                    break;
            }
        }
    }
done:
    if(data->host && !data->lobby) {
        enet_host_destroy(data->host);
        data->host = NULL;
    }
    list_free(&data->transcript);
    if(data->gs_bak) {
        game_state *gs_bak = data->gs_bak;
        data->gs_bak = NULL;
        game_state_free(gs_bak);
        omf_free(gs_bak);
    }
    if(ctrl->data) {
        omf_free(ctrl->data);
    }
}

int net_controller_tick(controller *ctrl, uint32_t ticks0, ctrl_event **ev) {
    ENetEvent event;
    wtf *data = ctrl->data;
    ENetHost *host = data->host;
    ENetPeer *peer = data->peer;
    serial ser;
    uint32_t ticks = ctrl->gs->tick;
    uint32_t int_ticks = ctrl->gs->int_tick;

    if(data->gs_bak && has_event(data, NET_INPUT_DELAY) && int_ticks > data->last_int_tick) {
        send_events(data, NET_INPUT_DELAY);
    }

    if(int_ticks > data->last_int_tick) {
        data->last_int_tick = int_ticks;
        data->last_tick = ticks;
    }

    ticks = data->last_tick;

    if(ticks == data->local_proposal && !data->synchronized) {
        if(data->confirmed) {
            log_debug("time to start match: %" PRIu32, ticks);
            data->synchronized = true;
        } else {
            // proposal expired
            data->local_proposal = 0;
            data->peer_proposal = 0;
        }
    }

    if(data->local_proposal && ticks > data->local_proposal && !data->synchronized) {
        log_debug("missed synchronize tick %" PRIu32 " -- @ %" PRIu32, data->local_proposal, ticks);
        data->local_proposal = 0;
        data->peer_proposal = 0;
        data->confirmed = false;
    }

    if(data->gs_bak == NULL && data->disconnected == 0 && scene_is_arena(game_state_get_scene(ctrl->gs)) &&
       game_state_find_object(ctrl->gs, game_player_get_har_obj_id(game_state_get_player(ctrl->gs, 1)))) {
        arena_reset(ctrl->gs->sc);

        data->gs_bak = omf_calloc(1, sizeof(game_state));
        game_state_clone(ctrl->gs, data->gs_bak);
        send_game_information(data);
        log_debug("cloned game state at arena tick %" PRIu32 " hash %" PRIu32,
                  data->gs_bak->tick - data->local_proposal, arena_state_hash(data->gs_bak));
        data->local_proposal = ticks; // reset the tick offset to the start of the match
        data->last_hash_tick = data->gs_bak->tick - data->local_proposal;
        data->last_hash = arena_state_hash(data->gs_bak);
    } else if(data->gs_bak != NULL && !scene_is_arena(game_state_get_scene(ctrl->gs))) {
        // changed scene and no longer need a game state backup, release it
        game_state_free(data->gs_bak);
        omf_free(data->gs_bak);
        data->last_action = ACT_NONE;
        data->last_peer_action = ACT_NONE;
        data->last_peer_input_tick = 0;
        data->synchronized = false;
        data->local_proposal = 0;
        data->peer_proposal = 0;
        data->confirmed = false;
        data->last_tick = 0;
        data->last_sent_tick = 0;
        data->gs_bak = NULL;
        data->last_received_tick = 0;
        data->last_acked_tick = 0;
        data->last_har_state = -1;
        data->last_traced_tick = 0;
        data->peer_last_hash = 0;
        data->peer_last_hash_tick = 0;
        data->last_hash = 0;
        data->last_hash_tick = 0;

        list_free(&data->transcript);
        list_create(&data->transcript);
    }

    bool has_received = false;
    bool rapid_rtt_change = false;

    while(enet_host_service(host, &event, 0) > 0) {
        switch(event.type) {
            case ENET_EVENT_TYPE_RECEIVE:
                serial_create_from(&ser, (const char *)event.packet->data, event.packet->dataLength);
                switch(serial_read_int8(&ser)) {
                    case EVENT_TYPE_ACTION: {
                        uint32_t last_acked = serial_read_uint32(&ser);
                        uint32_t peer_last_hash_tick = serial_read_uint32(&ser);
                        uint32_t peer_last_hash = serial_read_uint32(&ser);
                        uint32_t peerticks = serial_read_uint32(&ser);
                        serial_read_uint32(&ser);
                        int8_t peer_frame_advantage = serial_read_int8(&ser);

                        data->frame_advantage = (ticks - data->local_proposal) - (peerticks + (avg_rtt(data) / 2));

                        if(data->gs_bak && data->synchronized && data->frame_advantage > peer_frame_advantage + 1) {
                            log_debug("local ticks %" PRIu32 "  remote ticks %" PRIu32
                                      " (rtt %d) frame advantage %d > %d",
                                      ticks - data->local_proposal, peerticks, (avg_rtt(data) / 2),
                                      data->frame_advantage, peer_frame_advantage);
                            ctrl->gs->delay = (data->frame_advantage - peer_frame_advantage) * 2;
                            data->gs_bak->delay = (data->frame_advantage - peer_frame_advantage) * 2;
                        } else {
                            ctrl->gs->delay = 0;
                            if(data->gs_bak) {
                                data->gs_bak->delay = 0;
                            }
                        }

                        while(ser.rpos < ser.wpos) {
                            unsigned remote_tick = serial_read_uint32(&ser);
                            // read the 0 terminated action list for this tick
                            uint8_t actions[MAX_EVENTS_PER_TICK];
                            serial_read_bytes(&ser, actions, MAX_EVENTS_PER_TICK);
                            for(int k = 0; k < MAX_EVENTS_PER_TICK && actions[k]; k++) {
                                // dispatch keypress to scene
                                uint8_t action = actions[k];
                                if(data->synchronized && data->gs_bak) {
                                    if(remote_tick > data->last_received_tick) {
                                        has_received = true;
                                        insert_event(data, remote_tick, action, abs(data->id - 1));
                                    }
                                } else {
                                    if(action == ACT_ESC) {
                                        ctrl->gs->menu_ctrl->queued = action;
                                    } else {
                                        controller_cmd(ctrl, action, ev);
                                    }
                                }
                            }
                        }
                        if(data->synchronized && data->gs_bak) {
                            // the 20 is here to avoid doing blank replays too often
                            if(last_acked > data->last_acked_tick + 20) {
                                // the remote state has updated, so we may be able to advance our local state more
                                has_received = true;
                            }
                            // even if their tick is ahead of ours, keep last_received_tick below our local tick
                            data->last_received_tick = min2(ticks - data->local_proposal - 1 + NET_INPUT_DELAY,
                                                            max2(data->last_received_tick, peerticks));
                            data->last_acked_tick = max2(data->last_acked_tick, last_acked);

                            if(peer_last_hash_tick > data->peer_last_hash_tick) {
                                data->peer_last_hash_tick = peer_last_hash_tick;
                                data->peer_last_hash = peer_last_hash;
                                log_debug("peer last hash is %" PRIu32 " %" PRIu32 ", local is %" PRIu32 " %" PRIu32,
                                          data->peer_last_hash_tick, data->peer_last_hash,
                                          data->gs_bak->tick - data->local_proposal, arena_state_hash(data->gs_bak));
                            }
                        }
                    } break;
                    case EVENT_TYPE_HB: {
                        // got a tick
                        int id = serial_read_int8(&ser);
                        if(id == data->id) {
                            // this is a reply to our own heartbeat, analyze it
                            uint32_t start = serial_read_int32(&ser);
                            // these are in int_ticks
                            uint32_t peerticks = serial_read_int32(&ser);
                            uint32_t peerguess = serial_read_int32(&ser);

                            if(udist(peerguess, int_ticks) < 2) {
                                data->guesses++;
                            } else {
                                if(!data->synchronized) {
                                    log_debug("peer %d @ %" PRIu32 " guessed our ticks INcorrectly! %" PRIu32
                                              " %" PRIu32 " %" PRIu32 ", actually  %" PRIu32,
                                              id, peerticks, start, peerguess, peerguess - start, int_ticks - start);
                                }
                                data->guesses--;
                            }
                            int newrtt = udist(int_ticks, start);
                            if(data->guesses >= 10 &&
                               ((data->id == ROLE_SERVER && int_ticks % 37 == 0) ||
                                (data->id == ROLE_CLIENT && int_ticks % 73 == 0)) &&
                               !data->synchronized && data->peer_proposal == 0) {
                                // we're synchronized on a stable connection, propose a time to start the match
                                data->peer_proposal = peerticks + (newrtt / 2) + 100;
                                data->local_proposal = ticks + 100;
                                uint32_t seed = time(NULL);
                                random_seed(&ctrl->gs->rand, seed);
                                log_debug("proposing peer start game at their time %" PRIu32 ", my time %" PRIu32
                                          ", seed %" PRIu32,
                                          data->peer_proposal, data->local_proposal, seed);
                                ENetPacket *start_packet;
                                serial start_ser;
                                serial_create(&start_ser);

                                serial_write_int8(&start_ser, EVENT_TYPE_PROPOSE_START);
                                serial_write_uint32(&start_ser, data->peer_proposal);
                                serial_write_uint32(&start_ser, data->local_proposal);
                                serial_write_uint32(&start_ser, seed);

                                start_packet = enet_packet_create(start_ser.data, serial_len(&start_ser),
                                                                  ENET_PACKET_FLAG_RELIABLE);
                                enet_peer_send(peer, 1, start_packet);
                                if(data->lobby && peer != data->lobby) {
                                    // CC the events to the lobby, unless the lobby is already the peer
                                    start_packet = enet_packet_create(start_ser.data, serial_len(&start_ser),
                                                                      ENET_PACKET_FLAG_RELIABLE);
                                    enet_peer_send(data->lobby, 2, start_packet);
                                }
                                enet_host_flush(host);
                                serial_free(&start_ser);
                            }

                            int old_rtt = avg_rtt(data);
                            // log_debug("RTT was %d ticks", newrtt);
                            data->rttbuf[data->rttpos++] = newrtt;
                            data->tick_offset = newrtt;
                            if(data->rttpos >= 100) {
                                data->rttpos = 0;
                                data->rttfilled = 1;
                            }
                            float rtt_percent_delta = (float)newrtt / (float)old_rtt;
                            // check if the last RTT was more than 10% off the average
                            if(rtt_percent_delta > 1.1f || rtt_percent_delta < 0.9f) {
                                rapid_rtt_change = true;
                            }
                            if(data->peer != data->lobby) {
                                ctrl->rtt = peer->roundTripTime;
                            } else {
                                ctrl->rtt = avg_rtt(data) * game_state_ms_per_dyntick(ctrl->gs);
                            }
                            data->outstanding_hb = 0;
                            data->last_hb = ticks;
                        } else {
                            uint32_t peerticks = serial_read_uint32(&ser);

                            // a heartbeat from the peer, bounce it back with our tick and our prediction of the peer's
                            // tick
                            ENetPacket *packet;
                            // write our own ticks into it
                            if(peer) {
                                // log_debug("peer ticks are %d, adding guess of %d", peerticks, data->tick_offset * 2);
                                // send our main ticks here, the int_ticks are only used for RTT
                                serial_write_uint32(&ser, ticks);
                                serial_write_uint32(&ser, peerticks + data->tick_offset);
                                packet = enet_packet_create(ser.data, serial_len(&ser), ENET_PACKET_FLAG_UNSEQUENCED);
                                enet_peer_send(peer, 1, packet);
                                enet_host_flush(host);
                            }
                        }
                    } break;
                    case EVENT_TYPE_PROPOSE_START: {
                        uint32_t peer_proposal = serial_read_uint32(&ser);
                        uint32_t local_proposal = serial_read_uint32(&ser);
                        uint32_t seed = serial_read_uint32(&ser);
                        if(peer_proposal + data->tick_offset > ticks && data->peer_proposal == 0) {
                            log_debug("got peer proposal to start @ %" PRIu32 " (currently %" PRIu32 "), seed %" PRIu32,
                                      peer_proposal, ticks, seed);
                            data->local_proposal = peer_proposal;
                            data->peer_proposal = local_proposal;
                            data->confirmed = true;
                            random_seed(&ctrl->gs->rand, seed);

                            ENetPacket *start_packet;
                            serial start_ser;
                            serial_create(&start_ser);

                            log_debug("confirmed starting round at %" PRIu32 "", peer_proposal);
                            serial_write_int8(&start_ser, EVENT_TYPE_CONFIRM_START);
                            serial_write_uint32(&start_ser, peer_proposal);

                            start_packet =
                                enet_packet_create(start_ser.data, serial_len(&start_ser), ENET_PACKET_FLAG_RELIABLE);
                            enet_peer_send(peer, 1, start_packet);
                            if(data->lobby && peer != data->lobby) {
                                // CC the events to the lobby, unless the lobby is already the peer
                                start_packet = enet_packet_create(start_ser.data, serial_len(&start_ser),
                                                                  ENET_PACKET_FLAG_RELIABLE);
                                enet_peer_send(data->lobby, 2, start_packet);
                            }
                            enet_host_flush(host);
                            serial_free(&start_ser);
                        }
                    } break;
                    case EVENT_TYPE_CONFIRM_START: {
                        uint32_t peer_proposal = serial_read_uint32(&ser);
                        if(data->peer_proposal == peer_proposal) {
                            // peer has agreed to our proposal
                            log_debug("peer agreed to start at %" PRIu32 " (local %" PRIu32 "), currently %" PRIu32 "",
                                      peer_proposal, data->local_proposal, ticks);
                            data->confirmed = true;
                        }
                    } break;
                    case EVENT_TYPE_GAME_INFO: {
                        // cross-check the config with the peer
                        uint8_t val = serial_read_int8(&ser);
                        game_player *player = game_state_get_player(ctrl->gs, abs(data->id - 1));
                        if(data->gs_bak && ctrl->gs->this_id - SCENE_ARENA0 != val) {
                            log_error("Arena ID mismatch, we had %u they had %d", ctrl->gs->this_id - SCENE_ARENA0,
                                      val);
                            enet_peer_disconnect_later(data->peer, 0);
                            return 1;
                        }
                        val = serial_read_int8(&ser);
                        if(player->pilot->har_id != val) {
                            log_error("HAR ID mismatch, we had %d they had %d", player->pilot->har_id, val);
                            enet_peer_disconnect_later(data->peer, 0);
                            return 1;
                        }
                        val = serial_read_int8(&ser);
                        if(player->pilot->pilot_id != val) {
                            log_error("Pilot ID mismatch, we had %d they had %d", player->pilot->pilot_id, val);
                            enet_peer_disconnect_later(data->peer, 0);
                            return 1;
                        }
                        val = serial_read_int8(&ser);
                        if(player->pilot->power != val) {
                            log_error("Pilot power mismatch, we had %d they had %d", player->pilot->power, val);
                            enet_peer_disconnect_later(data->peer, 0);
                            return 1;
                        }
                        val = serial_read_int8(&ser);
                        if(player->pilot->agility != val) {
                            log_error("Pilot agility mismatch, we had %d they had %d", player->pilot->agility, val);
                            enet_peer_disconnect_later(data->peer, 0);
                            return 1;
                        }
                        val = serial_read_int8(&ser);
                        if(player->pilot->endurance_level != val) {
                            log_error("Pilot endurance mismatch, we had %d they had %d", player->pilot->endurance_level,
                                      val);
                            enet_peer_disconnect_later(data->peer, 0);
                            return 1;
                        }
                        val = serial_read_int8(&ser);
                        if(sd_pilot_get_player_color(player->pilot, PRIMARY) != val) {
                            log_error("Pilot primary color mismatch, we had %d they had %d",
                                      sd_pilot_get_player_color(player->pilot, PRIMARY), val);
                            enet_peer_disconnect_later(data->peer, 0);
                            return 1;
                        }
                        val = serial_read_int8(&ser);
                        if(sd_pilot_get_player_color(player->pilot, SECONDARY) != val) {
                            log_error("Pilot secondary color mismatch, we had %d they had %d",
                                      sd_pilot_get_player_color(player->pilot, SECONDARY), val);
                            enet_peer_disconnect_later(data->peer, 0);
                            return 1;
                        }
                        val = serial_read_int8(&ser);
                        if(sd_pilot_get_player_color(player->pilot, TERTIARY) != val) {
                            log_error("Pilot tertiary color mismatch, we had %d they had %d",
                                      sd_pilot_get_player_color(player->pilot, TERTIARY), val);
                            enet_peer_disconnect_later(data->peer, 0);
                            return 1;
                        }

                        str their_name;
                        str_create(&their_name);
                        serial_read_str(&ser, &their_name);
                        if(strncmp(str_c(&player->pilot->name), str_c(&their_name), str_size(&player->pilot->name)) !=
                           0) {
                            log_error("Pilot name mismatch, we had %s they had %s", str_c(&player->pilot->name),
                                      str_c(&their_name));
                            str_free(&their_name);
                            enet_peer_disconnect_later(data->peer, 0);
                            return 1;
                        }
                        str_free(&their_name);
                    } break;
                    default:
                        // Event type is unknown or we don't care about it
                        break;
                }
                serial_free(&ser);
                enet_packet_destroy(event.packet);
                break;
            case ENET_EVENT_TYPE_DISCONNECT:
                if(event.peer == data->peer) {
                    log_debug("opponent peer disconnected!");
                    data->disconnected = 1;
                    data->opponent_disconnected = true;
                    if(event.peer == data->lobby) {
                        data->lobby_disconnected = true;
                    }
                    data->synchronized = false;
                    data->winner = scene_is_arena(ctrl->gs->sc) ? arena_is_over(ctrl->gs->sc) : -1;
                    if(data->winner == -1 && data->gs_bak) {
                        // match did not end cleanly
                        // so force the game to playback ALL events to try to update the trace/rec files
                        data->last_received_tick = ctrl->gs->tick - data->local_proposal;
                        rewind_and_replay(data, ctrl);
                    }
                    if(ctrl->gs->new_state) {
                        game_state_free(ctrl->gs->new_state);
                        omf_free(ctrl->gs->new_state);
                        ctrl->gs->new_state = NULL;
                    }
                    if(data->gs_bak) {
                        game_state_free(data->gs_bak);
                        omf_free(data->gs_bak);
                        data->gs_bak = NULL;
                    }
                    if(ctrl->gs->rec) {
                        sd_rec_finish(ctrl->gs->rec, ticks - data->local_proposal);
                    }
                    if(data->lobby) {
                        // lobby will handle the controller
                        game_state_set_next(ctrl->gs, SCENE_LOBBY);
                    } else {
                        controller_close(ctrl, ev);
                        game_state_set_next(ctrl->gs, SCENE_MENU);
                    }
                    event.peer->data = NULL;
                    return 1; // bail the fuck out
                } else if(event.peer == data->lobby) {
                    // Keep an established direct match running if only the lobby server goes away. Remember the
                    // failure so the lobby scene can reconnect instead of reusing this disconnected peer later.
                    log_warn("lobby server disconnected during netplay; direct opponent connection remains active");
                    data->lobby_disconnected = true;
                    break;
                } else {
                    log_debug("unrelated peer disconnected, ignoring");
                }
                event.peer->data = NULL;
                break;
            default:
                break;
        }
    }

    // if the match is actually proceeding
    // AND we've received events then try a rewind/replay
    if((has_received && int_ticks > data->last_rewind_tick)) {
        // || (data->gs_bak && data->last_received_tick +
        // tick_drift > data->last_rewind_tick)) {
        log_debug("last received is now %" PRIu32, data->last_received_tick);
        if(rewind_and_replay(data, ctrl)) {
            if(ctrl->gs->rec) {
                sd_rec_finish(ctrl->gs->rec, ticks - data->local_proposal);
            }
            if(data->lobby == data->peer) {
                game_state_set_next(ctrl->gs, SCENE_LOBBY);
                return 1;
            }
            enet_peer_disconnect_later(data->peer, 0);
            return 0;
        }
        // at a minimum let the other side know we've handled their events
        send_events(data, NET_INPUT_DELAY);
        data->last_rewind_tick = int_ticks;
    }

    unsigned tick_interval = 5;
    // sample slower once we've filled the buffer and the ping seems stable
    if(data->rttfilled && !rapid_rtt_change) {
        tick_interval = 20;
    }

    if((data->last_hb == 0 || ticks - data->last_hb > tick_interval) || !data->outstanding_hb) {
        data->outstanding_hb = 1;
        if(peer) {
            ENetPacket *packet;
            serial hb_serial;
            serial_create(&hb_serial);

            serial_write_int8(&hb_serial, EVENT_TYPE_HB);
            serial_write_int8(&hb_serial, data->id);
            // send the int_tick to use as a higher quality timing source
            serial_write_uint32(&hb_serial, ctrl->gs->int_tick);

            packet = enet_packet_create(hb_serial.data, serial_len(&hb_serial), ENET_PACKET_FLAG_UNSEQUENCED);
            serial_free(&hb_serial);
            enet_peer_send(peer, 1, packet);
            enet_host_flush(host);
        } else {
            log_debug("peer is null~");
            data->disconnected = 1;
            controller_close(ctrl, ev);
        }
    }

    return 0;
}

void controller_hook(controller *ctrl, int action) {
    wtf *data = ctrl->data;
    ENetPeer *peer = data->peer;
    ENetHost *host = data->host;

    game_player *player = game_state_get_player(ctrl->gs, data->id);
    object *har_obj = game_state_find_object(ctrl->gs, game_player_get_har_obj_id(player));
    if(har_obj) {
        har *har = object_get_userdata(har_obj);
        data->last_har_state = har->state;
    }

    if(peer) {
        // log_debug("Local event %d at %d", action, data->last_tick - data->local_proposal);
        if(data->synchronized && data->gs_bak) {
            insert_event(data, ctrl->gs->tick - data->local_proposal + NET_INPUT_DELAY /*+ (ctrl->rtt / 2)*/, action,
                         data->id);
        } else {
            serial ser;
            ENetPacket *packet;
            serial_create(&ser);
            serial_write_int8(&ser, EVENT_TYPE_ACTION);
            // blank header
            serial_write_uint32(&ser, 0);
            serial_write_uint32(&ser, 0);
            serial_write_uint32(&ser, 0);
            serial_write_uint32(&ser, 0);
            serial_write_uint32(&ser, 0);
            serial_write_int8(&ser, 0);
            // write the action as a tick and the 0 terminated action list
            serial_write_uint32(&ser, udist(data->last_tick, data->local_proposal));
            serial_write_int8(&ser, action);
            serial_write_int8(&ser, 0);
            // non gameplay events are not repeated, so they need to be reliable
            packet = enet_packet_create(ser.data, serial_len(&ser), ENET_PACKET_FLAG_RELIABLE);
            serial_free(&ser);
            enet_peer_send(peer, 1, packet);
            enet_host_flush(host);
        }
    } else {
        log_debug("peer is null~");
    }
}

void menu_controller_hook(controller *ctrl, int action) {

    if(action != ACT_ESC) {
        return;
    }

    if(ctrl->gs->menu_ctrl->queued == ACT_ESC) {
        return;
    }

    wtf *data = ctrl->data;
    ENetPeer *peer = data->peer;
    ENetHost *host = data->host;

    if(peer) {
        serial ser;
        ENetPacket *packet;
        serial_create(&ser);
        serial_write_int8(&ser, EVENT_TYPE_ACTION);
        // blank header
        serial_write_uint32(&ser, 0);
        serial_write_uint32(&ser, 0);
        serial_write_uint32(&ser, 0);
        serial_write_uint32(&ser, 0);
        serial_write_uint32(&ser, 0);
        serial_write_int8(&ser, 0);
        // write the action as a tick and the 0 terminated action list
        serial_write_uint32(&ser, udist(data->last_tick, data->local_proposal));
        serial_write_int8(&ser, action);
        serial_write_int8(&ser, 0);
        // non gameplay events are not repeated, so they need to be reliable
        packet = enet_packet_create(ser.data, serial_len(&ser), ENET_PACKET_FLAG_RELIABLE);
        serial_free(&ser);
        enet_peer_send(peer, 1, packet);
        enet_host_flush(host);
    } else {
        log_debug("peer is null~");
    }
}

int net_controller_poll(controller *ctrl, ctrl_event **ev) {
    wtf *data = ctrl->data;
    // if we're replaying don't do this
    if(ctrl->gs->offscreen) {
        return 0;
    }
    iterator it;
    list *transcript = &data->transcript;
    list_iter_begin(transcript, &it);
    tick_events *e = NULL;
    int id = abs(data->id - 1);
    uint32_t current_tick = ctrl->gs->tick - data->local_proposal;
    // last peer input may be from before, so start with that
    uint8_t last = data->last_peer_action;

    foreach(it, e) {
        if(e->events[id][0] != 0 && e->tick == current_tick) {
            // events for the current tick, send em all
            int i = 0;
            while(i < MAX_EVENTS_PER_TICK && e->events[id][i]) {
                controller_cmd(ctrl, e->events[id][i], ev);
                i++;
            }
            return 0;
        } else if(e->events[id][0] != 0 && e->tick < current_tick) {
            int i = 0;
            while(i < MAX_EVENTS_PER_TICK && e->events[id][i]) {
                last = e->events[id][i];
                i++;
            }
        }
    }
    // return the last input we've gotten from the peer
    controller_cmd(ctrl, last, ev);
    return 0;
}

void net_controller_create(controller *ctrl, ENetHost *host, ENetPeer *peer, ENetPeer *lobby, int id) {
    wtf *data = omf_calloc(1, sizeof(wtf));
    data->id = id;
    data->host = host;
    data->peer = peer;
    data->lobby = lobby; // this is null in a peer-to-peer game
    data->last_hb = 0;
    data->outstanding_hb = 0;
    data->disconnected = 0;
    data->rttpos = 0;
    data->tick_offset = 0;
    data->rttfilled = 0;
    data->synchronized = false;
    data->local_proposal = 0;
    data->peer_proposal = 0;
    data->confirmed = false;
    data->last_tick = 0;
    data->last_sent_tick = 0;
    data->gs_bak = NULL;
    data->last_received_tick = 0;
    data->last_acked_tick = 0;
    data->last_har_state = -1;
    data->trace_file = NULL;
    data->last_traced_tick = 0;
    data->winner = -1;
    data->last_action = ACT_NONE;
    data->last_peer_action = ACT_NONE;
    data->last_peer_input_tick = 0;
    char *trace_file = settings_get()->net.trace_file;
    if(trace_file) {
        data->trace_file = SDL_RWFromFile(trace_file, "w");
        if(!data->trace_file) {
            log_debug("failed to open trace file");
        }
    }
    list_create(&data->transcript);
    ctrl->data = data;
    ctrl->type = CTRL_TYPE_NETWORK;
    ctrl->tick_fun = &net_controller_tick;
    ctrl->controller_hook = &controller_hook;
    ctrl->count_game_state_clones = &net_controller_count_game_state_clones;
    ctrl->free_fun = &net_controller_free;
    ctrl->poll_fun = &net_controller_poll;
}
