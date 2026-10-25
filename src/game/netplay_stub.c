#include "game/netplay.h"
#include "utils/log.h"

bool netplay_enabled(void) {
    return false;
}

bool netplay_init(void) {
    return true;
}

void netplay_quit(void) {
}

int netplay_lobby_create(scene *scene) {
    (void)scene;
    log_error("Network play is not available in this build.");
    return 1;
}

component *netplay_menu_connect_create(scene *s) {
    (void)s;
    return NULL;
}

component *netplay_menu_listen_create(scene *s) {
    (void)s;
    return NULL;
}

void netplay_set_winner(controller *ctrl, int winner) {
    (void)ctrl;
    (void)winner;
}

void netplay_menu_hook(controller *ctrl, int action) {
    (void)ctrl;
    (void)action;
}
