#ifndef ARENA_H
#define ARENA_H

#include "game/protos/scene.h"

enum
{
    ARENA_STATE_STARTING,
    ARENA_STATE_FIGHTING,
    ARENA_STATE_ENDING
};

static const uint8_t wall_slam_tolerance_default = 7;
static const uint8_t wall_slam_tolerance_powerplant = 5;

int arena_create(scene *scene);
int arena_get_state(scene *scene);
void arena_set_state(scene *scene, int state);
vga_palette *arena_get_player_palette(scene *scene, int player);
void arena_toggle_rein(scene *scene);
void maybe_install_har_hooks(scene *scene);
uint32_t arena_state_hash(game_state *gs);
void arena_state_dump(game_state *gs, char *buf, size_t bufsize);
void arena_reset(scene *sc);
int arena_is_over(scene *sc);
int arena_get_wall_slam_tolerance(game_state *gs);
void arena_destroy_pit_grate(scene *scene);
void arena_trigger_fire_ice(scene *scene);
bool arena_pit_grate_destroyed(const scene *scene);
bool arena_can_perform_fire_ice(const scene *scene);

#endif // ARENA_H
