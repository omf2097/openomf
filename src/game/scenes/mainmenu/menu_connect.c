#include <time.h>

#include "controller/net_controller.h"
#include "game/scenes/mainmenu/menu_connect.h"
#include "game/scenes/mainmenu/menu_widget_ids.h"

#include "game/game_state.h"
#include "game/gui/gui.h"
#include "game/protos/scene.h"
#include "game/utils/settings.h"
#include "utils/allocator.h"
#include "utils/c_string_util.h"
#include "utils/log.h"
#include "vendored/enet/enet.h"

typedef struct {
    time_t connect_start;
    int controllers_created;
    ENetHost *host;
    component *addr_input;
    component *port_input;
    component *connect_button;
    component *cancel_button;
    scene *s;
} connect_menu_data;

enum
{
    lowest_port = 1025,
    highest_port = 65535,
    highest_port_digits = 5, // 65535 is 5 digits long
};

static void menu_connect_reset_port_input(connect_menu_data *local) {
    char port_s[highest_port_digits + 1];
    snprintf(port_s, sizeof(port_s), "%d", settings_get()->net.net_connect_port);
    port_s[highest_port_digits] = '\0';
    textinput_set_text(local->port_input, port_s);
}

void menu_connect_free(component *c) {
    connect_menu_data *local = menu_get_userdata(c);
    if(local->host && !local->controllers_created) {
        enet_host_destroy(local->host);
    }
    local->controllers_created = 0;
    local->host = NULL;
    omf_free(local);
    menu_set_userdata(c, local);
}

void menu_connect_start(component *c, void *userdata) {
    scene *s = userdata;
    connect_menu_data *local = menu_get_userdata(component_get_parent(c));
    ENetAddress address;
    const char *addr = textinput_value(local->addr_input);
    s->gs->role = ROLE_CLIENT;

    // Free old saved address, and set new
    omf_free(settings_get()->net.net_connect_ip);
    settings_get()->net.net_connect_ip = omf_strdup(addr);

    { // parse port
        int port = 0;
        const char *port_s = textinput_value(local->port_input);
        if(sscanf(port_s, "%d", &port) == 1 && lowest_port <= port && port <= highest_port) {
            settings_get()->net.net_connect_port = port;
        } else {
            port = settings_get()->net.net_connect_port;
            log_debug("Invalid port '%s', falling back to previous value of %d", port_s, port);
            menu_connect_reset_port_input(local);
            return;
        }
    }

    // Set up enet host
    local->host = enet_host_create(NULL, 1, 3, 0, 0);
    if(local->host == NULL) {
        log_debug("Failed to initialize ENet client");
        return;
    }

    // Disable connect button and address input field
    component_disable(local->connect_button, 1);
    component_disable(local->addr_input, 1);
    component_disable(local->port_input, 1);
    menu_select(component_get_parent(c), local->cancel_button);

    // Set address
    enet_address_set_host(&address, addr);
    address.port = settings_get()->net.net_connect_port;

    ENetPeer *peer = enet_host_connect(local->host, &address, 3, 0);
    if(peer == NULL) {
        log_debug("Unable to connect to %s", addr);
        enet_host_destroy(local->host);
        local->host = NULL;
    }
    time(&local->connect_start);
}

void menu_connect_cancel(component *c, void *userdata) {

    connect_menu_data *local = menu_get_userdata(component_get_parent(c));
    if(local->connect_start && difftime(time(NULL), local->connect_start) < 0.1) {
        return;
    }

    // Finish menu
    menu_finish(component_get_parent(c));

    // Clean up host
    if(local->host && !local->controllers_created) {
        enet_host_destroy(local->host);
    }
    local->controllers_created = 0;
    local->host = NULL;
}

void menu_connect_tick(component *c) {
    connect_menu_data *local = menu_get_userdata(c);
    game_state *gs = local->s->gs;
    if(local->host) {
        ENetEvent event;
        while(!local->controllers_created && enet_host_service(local->host, &event, 0) > 0) {
            if(event.type != ENET_EVENT_TYPE_CONNECT) {
                continue;
            }

            ENetPacket *packet = enet_packet_create("0", 2, ENET_PACKET_FLAG_RELIABLE);
            enet_peer_send(event.peer, 0, packet);
            enet_host_flush(local->host);

            log_debug("connected to server!");
            controller *player1_ctrl, *player2_ctrl;
            game_player *p1 = game_state_get_player(gs, 0);
            game_player *p2 = game_state_get_player(gs, 1);

            // force the speed to 3
            game_state_set_speed(gs, 10);

            p1->pilot->har_id = HAR_JAGUAR;
            p1->pilot->pilot_id = 0;
            str_set_c(&p1->pilot->name, "");
            p2->pilot->har_id = HAR_JAGUAR;
            p2->pilot->pilot_id = 0;
            str_set_c(&p2->pilot->name, "");

            player1_ctrl = omf_calloc(1, sizeof(controller));
            controller_init(player1_ctrl, gs);
            player1_ctrl->har_obj_id = p1->har_obj_id;
            player2_ctrl = omf_calloc(1, sizeof(controller));
            controller_init(player2_ctrl, gs);
            player2_ctrl->har_obj_id = p2->har_obj_id;

            // Player 1 controller -- Network
            net_controller_create(player1_ctrl, local->host, event.peer, NULL, ROLE_CLIENT);
            game_player_set_ctrl(p1, player1_ctrl);

            // Player 2 controller -- Local
            settings_keyboard *k = &settings_get()->keys;
            if(k->ctrl_type1 == CTRL_TYPE_KEYBOARD) {
                _setup_keyboard(gs, 1, 0);
            } else if(k->ctrl_type1 == CTRL_TYPE_GAMEPAD) {
                _setup_joystick(gs, 1, k->joy_name1, k->joy_offset1);
            }
            if(!controller_set_delay(game_player_get_ctrl(game_state_get_player(gs, 1)), NET_INPUT_DELAY)) {
                log_error("unable to set network controller delay");
            }
            game_player_set_selectable(p2, 1);

            chr_score_set_difficulty(game_player_get_score(game_state_get_player(gs, 0)), AI_DIFFICULTY_CHAMPION);
            chr_score_set_difficulty(game_player_get_score(game_state_get_player(gs, 1)), AI_DIFFICULTY_CHAMPION);

            local->controllers_created = 1;
            break;
        }

        if(!local->controllers_created && difftime(time(NULL), local->connect_start) > 5.0) {
            log_debug("connection timed out");
            menu_connect_cancel(local->cancel_button, local->s);
        }

        game_player *p1 = game_state_get_player(gs, 0);
        controller *c1 = game_player_get_ctrl(p1);
        if(c1->type == CTRL_TYPE_NETWORK && net_controller_ready(c1)) {
            log_debug("network peer is ready, tick offset is %d and rtt is %d", net_controller_tick_offset(c1),
                      c1->rtt);

            // force the match to use reasonable defaults
            game_state_match_settings_defaults(gs);

            game_state_set_next(gs, SCENE_MELEE);
        }
    }
}

component *menu_connect_create(scene *s) {
    connect_menu_data *local = omf_calloc(1, sizeof(connect_menu_data));
    local->s = s;

    component *menu = menu_create();
    menu_attach(menu, label_create_title("CONNECT TO SERVER"));
    menu_attach(menu, filler_create());

    local->controllers_created = 0;
    local->connect_start = 0;

    local->addr_input = textinput_create(40, "Enter an IP address or hostname you wish to connect to.",
                                         settings_get()->net.net_connect_ip);
    local->port_input = textinput_create(highest_port_digits + 1, "Enter the remote port you wish to connect to.", "");
    textinput_set_font(local->addr_input, FONT_BIG);
    textinput_set_font(local->port_input, FONT_BIG);
    menu_connect_reset_port_input(local);
    textinput_set_wheel_charset(local->addr_input, " 0123456789.-ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    textinput_set_wheel_charset(local->port_input, " 0123456789");

    local->connect_button =
        button_create("CONNECT", "Connect to the provided IP address.", false, false, menu_connect_start, s);
    local->cancel_button = button_create("CANCEL", "Exit from this menu.", false, false, menu_connect_cancel, s);
    component_set_id(local->connect_button, NETWORK_CONNECT_IP_BUTTON_ID);
    menu_attach(menu, local->addr_input);
    menu_attach(menu, local->port_input);
    menu_attach(menu, local->connect_button);
    menu_attach(menu, local->cancel_button);

    menu_set_userdata(menu, local);
    menu_set_free_cb(menu, menu_connect_free);
    menu_set_tick_cb(menu, menu_connect_tick);

    return menu;
}
