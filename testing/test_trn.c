#include "common.h"
#include "formats/chr.h"
#include "formats/error.h"
#include "formats/tournament.h"
#include "utils/allocator.h"
#include <stdio.h>
#include <stdlib.h>

sd_tournament_file trn;

static void test_sd_trn_create(void) {
    sd_tournament_create(&trn);
}

static void test_sd_trn_roundtripping(void) {
    sd_tournament_file n_trn;
    sd_tournament_file l_trn;

    sd_tournament_create(&n_trn);
    sd_tournament_create(&l_trn);

    // Set values
    n_trn.enemy_count = 0;
    n_trn.winnings_multiplier = 0;
    n_trn.unknown_a = 0;
    n_trn.registration_fee = 1000;
    n_trn.assumed_initial_value = 2000;
    n_trn.tournament_id = 1;
    sd_tournament_set_bk_name(&n_trn, "test.bk");
    sd_tournament_set_pic_name(&n_trn, "pilots.pic");

    memset(&n_trn.pal, 64, sizeof(n_trn.pal));

    for(int i = 0; i < 3; i++) {
        n_trn.enemies[i] = omf_calloc(1, sizeof(sd_pilot));
        sd_pilot_create(n_trn.enemies[i]);
    }
    n_trn.enemy_count = 3;
    str_set_c(&n_trn.enemies[0]->name, "test_pilot");

    path filename;
    path_from_c(&filename, "test.trn");
    CU_ASSERT(sd_tournament_save(&n_trn, &filename) == SD_SUCCESS);
    CU_ASSERT(sd_tournament_load(&l_trn, &filename) == SD_SUCCESS);

    CU_ASSERT(n_trn.enemy_count == l_trn.enemy_count);
    CU_ASSERT(n_trn.winnings_multiplier == l_trn.winnings_multiplier);
    CU_ASSERT(n_trn.unknown_a == l_trn.unknown_a);
    CU_ASSERT(n_trn.registration_fee == l_trn.registration_fee);
    CU_ASSERT(n_trn.assumed_initial_value == l_trn.assumed_initial_value);
    CU_ASSERT(n_trn.tournament_id == l_trn.tournament_id);

    CU_ASSERT_STRING_EQUAL(n_trn.bk_name, l_trn.bk_name);
    CU_ASSERT_STRING_EQUAL(n_trn.pic_file, l_trn.pic_file);

    CU_ASSERT_STRING_EQUAL(str_c(&n_trn.enemies[0]->name), str_c(&l_trn.enemies[0]->name));

    sd_tournament_free(&n_trn);
    sd_tournament_free(&l_trn);
}

static void test_reset_enemy_ranks_preserves_order(void) {
    path filename;
    path_from_c(&filename, "test.trn");
    CU_ASSERT(sd_tournament_load(&trn, &filename) == SD_SUCCESS);

    sd_pilot player;
    sd_pilot_create(&player);
    player.photo = omf_calloc(1, sizeof(sd_sprite));
    sd_sprite_create(player.photo);

    sd_chr_file chr;
    sd_chr_create(&chr);
    sd_chr_from_trn(&chr, &trn, &player);

    // Move player to rank 3 -> enemies shift to [1, 2, 4]
    chr.pilot.rank = 3;
    reset_enemy_ranks(&chr);
    CU_ASSERT(chr.enemies[0]->pilot.rank == 1);
    CU_ASSERT(chr.enemies[1]->pilot.rank == 2);
    CU_ASSERT(chr.enemies[2]->pilot.rank == 4);

    // Player beats rank 2 and moves up to rank 2 -> enemies shift to [1, 3, 4]
    chr.pilot.rank = 2;
    reset_enemy_ranks(&chr);
    CU_ASSERT(chr.enemies[0]->pilot.rank == 1);
    CU_ASSERT(chr.enemies[1]->pilot.rank == 3);
    CU_ASSERT(chr.enemies[2]->pilot.rank == 4);

    sd_chr_free(&chr);
    sd_pilot_free(&player);
}

static void test_sd_trn_free(void) {
    sd_tournament_free(&trn);
}

void trn_test_suite(CU_pSuite suite) {
    ADD_TEST("test of sd_trn_create", test_sd_trn_create);
    ADD_TEST("test roundtripping", test_sd_trn_roundtripping);
    ADD_TEST("test of reset_enemy_ranks", test_reset_enemy_ranks_preserves_order);
    ADD_TEST("test of sd_trn_free", test_sd_trn_free);
}
