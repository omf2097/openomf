#include <assert.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "formats/chr.h"
#include "formats/error.h"
#include "formats/internal/memreader.h"
#include "formats/internal/memwriter.h"
#include "formats/internal/reader.h"
#include "formats/internal/writer.h"
#include "formats/pic.h"
#include "formats/tournament.h"
#include "game/scenes/mechlab/har_economy.h"
#include "game/scenes/mechlab/lab_menu_customize.h"
#include "resources/modmanager.h"
#include "resources/resource_files.h"
#include "resources/trnmanager.h"
#include "utils/allocator.h"
#include "utils/c_string_util.h"
#include "utils/log.h"
#include "utils/miscmath.h"

static void rebuild_enemy_rank_index(sd_chr_file *chr) {
    memset(chr->enemy_rank_to_index, -1, ENEMY_COUNT_TO_RANK_IDX_SIZE(chr->pilot.enemies_ex_unranked) * sizeof(int));
    for(int i = 0; i < chr->pilot.enemies_ex_unranked; i++) {
        chr->enemy_rank_to_index[chr->enemies[i]->pilot.rank] = i;
    }
}

void sd_chr_create(sd_chr_file *chr) {
    assert(chr != NULL);
    memset(chr, 0, sizeof(sd_chr_file));
    for(int i = 0; i < SD_CHR_CUTSCENE_TEXT_COUNT; i++) {
        str_create(&chr->cutscene_text[i]);
    }
}

void sd_chr_from_trn(sd_chr_file *chr, const sd_tournament_file *trn, const sd_pilot *pilot) {
    vga_palette_init(&chr->pal);
    strncpy_or_abort(chr->pilot.trn_name, trn->filename, sizeof(chr->pilot.trn_name));
    str_set(&chr->pilot.trn_desc, &trn->locales[0]->title);
    strncpy_or_abort(chr->pilot.trn_image, trn->pic_file, sizeof(chr->pilot.trn_image));
    chr->photo = omf_calloc(1, sizeof(sd_sprite));
    sd_sprite_copy(chr->photo, pilot->photo);

    int32_t pilot_total_value = calculate_upgrades_value(pilot) + pilot->money;
    int ranked = 0;
    for(uint32_t i = 0; i < trn->enemy_count; i++) {
        chr->enemies[i] = omf_calloc(1, sizeof(sd_chr_enemy));
        sd_pilot_create(&chr->enemies[i]->pilot);
        sd_pilot_clone(&chr->enemies[i]->pilot, trn->enemies[i]);
        chr->enemies[i]->pilot.money += pilot_total_value / 2;
        if(chr->enemies[i]->pilot.har_id == 255) {
            purchase_random_har(&chr->enemies[i]->pilot);
        }
        if(!trn->enemies[i]->secret) {
            ranked++;
            chr->enemies[i]->pilot.rank = ranked;
            chr->enemies[i]->trn_index = i;
        }
    }
    chr->pilot.enemies_inc_unranked = trn->enemy_count;
    chr->pilot.enemies_ex_unranked = ranked;
    chr->pilot.rank = ranked + 1;
    chr->enemy_rank_to_index =
        omf_calloc(ENEMY_COUNT_TO_RANK_IDX_SIZE(trn->enemy_count), sizeof(chr->enemy_rank_to_index[0]));
    rebuild_enemy_rank_index(chr);

    // Scale the tournament enemies depending on how rich or poor the pilot is
    // compared to trn->assumed_initial_value.
    int32_t pilot_surplus = (pilot_total_value - trn->assumed_initial_value) / 320;
    int32_t sim_rounds = clamp((pilot_surplus * 5) / 3, 0, 1500);

    for(int i = 0; i < sim_rounds; i++) {
        simulate_enemy_competition(chr, false);
    }
    for(int i = 0; i < 60; i++) {
        for(uint32_t j = 0; j < trn->enemy_count; j++) {
            enemy_handle_money(&chr->enemies[j]->pilot);
        }
    }
    for(uint32_t i = 0; i < trn->enemy_count; i++) {
        chr->enemies[i]->pilot.money = clamp(chr->enemies[i]->pilot.money, 0, 10000);
    }

    chr->pilot.trn_rank_money = (ranked + 10) * 0.5 + (sim_rounds / 15);
}

int sd_chr_load(sd_chr_file *chr, const path *filename) {
    assert(chr != NULL);
    assert(filename != NULL);

    sd_reader *r = sd_reader_open(filename);
    if(!r) {
        return SD_FILE_OPEN_ERROR;
    }

    // Read up pilot block and the unknown data
    memreader *mr = memreader_open_from_reader(r, 448);
    memreader_xor(mr, 0xAC);
    sd_pilot_create(&chr->pilot);
    sd_pilot_load_from_mem(mr, &chr->pilot);
    memreader_close(mr);

    int ret = SD_FILE_PARSE_ERROR;
    if(*chr->pilot.trn_name == '\0') {
        log_error("CHR file has no tournament name");
        goto error_2;
    }

    sd_tournament_file trn;
    if(trn_load(&trn, chr->pilot.trn_name) != SD_SUCCESS) {
        log_error("failed to load tournament %s", chr->pilot.trn_name);
        ret = SD_FILE_OPEN_ERROR;
        goto error_2;
    }

    path image_path = get_resource_filename(chr->pilot.trn_image);
    path_dossify_filename(&image_path);
    log_debug("loading tournament image from %s", path_c(&image_path));
    sd_pic_file pic, players;
    sd_pic_create(&pic);
    if(sd_pic_load(&pic, &image_path) != SD_SUCCESS) {
        log_error("failed to load tournament image from %s", path_c(&image_path));
        sd_tournament_free(&trn);
        ret = SD_FILE_OPEN_ERROR;
        goto error_2;
    }

    for(int i = 0; i < SD_CHR_CUTSCENE_TEXT_COUNT; i++) {
        if(str_size(&trn.locales[0]->end_texts[chr->pilot.har_id][i]) > 0) {
            str_set(&chr->cutscene_text[i], &trn.locales[0]->end_texts[chr->pilot.har_id][i]);
        }
    }
    static_assert(sizeof(chr->bk_name) == sizeof(trn.bk_name), "must match");
    memcpy(chr->bk_name, trn.bk_name, sizeof(trn.bk_name));
    chr->tournament_id = trn.tournament_id;
    chr->winnings_multiplier = trn.winnings_multiplier;

    // Read enemies block
    mr = memreader_open_from_reader(r, 68 * chr->pilot.enemies_inc_unranked);
    memreader_xor(mr, (chr->pilot.enemies_inc_unranked * 68) & 0xFF);

    // Handle enemy data
    for(int i = 0; i < chr->pilot.enemies_inc_unranked; i++) {
        // Reserve & zero out
        chr->enemies[i] = omf_calloc(1, sizeof(sd_chr_enemy));
        sd_pilot_create(&chr->enemies[i]->pilot);
        sd_pilot_load_player_from_mem(mr, &chr->enemies[i]->pilot);
        memcpy(&chr->enemies[i]->pilot.palette, &sd_pic_get(&pic, trn.enemies[i]->photo_id)->pal, sizeof(vga_palette));
        chr->enemies[i]->pilot.photo = omf_calloc(1, sizeof(sd_sprite));
        if(trn.enemies[i]->photo) {
            log_info("using pilot photo %d from tournament", i);
            sd_sprite_copy(chr->enemies[i]->pilot.photo, trn.enemies[i]->photo);
        } else {
            sd_sprite_copy(chr->enemies[i]->pilot.photo, sd_pic_get(&pic, trn.enemies[i]->photo_id)->sprite);
        }
        // copy all the "pilot" fields (eg. winnings) over from the tournament file
        chr->enemies[i]->pilot.trn_rank_money = trn.enemies[i]->trn_rank_money;
        chr->enemies[i]->pilot.trn_winnings_mult = trn.enemies[i]->trn_winnings_mult;
        chr->enemies[i]->pilot.pilot_id = trn.enemies[i]->pilot_id;
        chr->enemies[i]->pilot.unknown_k = trn.enemies[i]->unknown_k;
        chr->enemies[i]->pilot.force_arena = trn.enemies[i]->force_arena;
        chr->enemies[i]->pilot.difficulty = trn.enemies[i]->difficulty;
        chr->enemies[i]->pilot.movement = trn.enemies[i]->movement;
        // chr->enemies[i]->pilot.unk_block_c = trn.enemies[i]->unk_block_c;
        memcpy(chr->enemies[i]->pilot.enhancements, trn.enemies[i]->enhancements,
               sizeof(chr->enemies[i]->pilot.enhancements));
        chr->enemies[i]->pilot.secret = trn.enemies[i]->secret;
        chr->enemies[i]->pilot.only_fight_once = trn.enemies[i]->only_fight_once;
        chr->enemies[i]->pilot.req_rank = trn.enemies[i]->req_rank;
        chr->enemies[i]->pilot.req_max_rank = trn.enemies[i]->req_max_rank;
        chr->enemies[i]->pilot.req_fighter = trn.enemies[i]->req_fighter;
        chr->enemies[i]->pilot.req_difficulty = trn.enemies[i]->req_difficulty;
        chr->enemies[i]->pilot.req_enemy = trn.enemies[i]->req_enemy;
        chr->enemies[i]->pilot.req_vitality = trn.enemies[i]->req_vitality;
        chr->enemies[i]->pilot.req_accuracy = trn.enemies[i]->req_accuracy;
        chr->enemies[i]->pilot.req_avg_dmg = trn.enemies[i]->req_avg_dmg;
        chr->enemies[i]->pilot.req_scrap = trn.enemies[i]->req_scrap;
        chr->enemies[i]->pilot.req_destroy = trn.enemies[i]->req_destroy;
        chr->enemies[i]->pilot.att_normal = trn.enemies[i]->att_normal;
        chr->enemies[i]->pilot.att_hyper = trn.enemies[i]->att_hyper;
        chr->enemies[i]->pilot.att_def = trn.enemies[i]->att_def;
        chr->enemies[i]->pilot.att_sniper = trn.enemies[i]->att_sniper;
        chr->enemies[i]->pilot.ap_throw = trn.enemies[i]->ap_throw;
        chr->enemies[i]->pilot.ap_special = trn.enemies[i]->ap_special;
        chr->enemies[i]->pilot.ap_jump = trn.enemies[i]->ap_jump;
        chr->enemies[i]->pilot.ap_high = trn.enemies[i]->ap_high;
        chr->enemies[i]->pilot.ap_low = trn.enemies[i]->ap_low;
        chr->enemies[i]->pilot.ap_middle = trn.enemies[i]->ap_middle;
        chr->enemies[i]->pilot.pref_jump = trn.enemies[i]->pref_jump;
        chr->enemies[i]->pilot.pref_fwd = trn.enemies[i]->pref_fwd;
        chr->enemies[i]->pilot.pref_back = trn.enemies[i]->pref_back;
        chr->enemies[i]->pilot.unknown_e = trn.enemies[i]->unknown_e;
        chr->enemies[i]->pilot.learning = trn.enemies[i]->learning;
        chr->enemies[i]->pilot.forget = trn.enemies[i]->forget;
        // chr->enemies[i]->pilot.unk_block_f = trn.enemies[i]->unk_block_f;
        chr->enemies[i]->pilot.winnings = trn.enemies[i]->winnings;
        chr->enemies[i]->pilot.total_value = trn.enemies[i]->total_value;
        chr->enemies[i]->pilot.photo_id = trn.enemies[i]->photo_id;
        chr->enemies[i]->pilot.sex = sd_pic_get(&pic, trn.enemies[i]->photo_id)->sex;

        memread_buf(mr, chr->enemies[i]->unknown_a, 9);
        chr->enemies[i]->trn_index = memread_ubyte(mr);
        memread_buf(mr, chr->enemies[i]->unknown_b, 15);

        for(int m = 0; m < SD_PILOT_QUOTE_COUNT; m++) {
            if(str_size(&trn.enemies[i]->quotes[m]) > 0) {
                str_set(&chr->enemies[i]->pilot.quotes[m], &trn.enemies[i]->quotes[m]);
            }
        }
    }
    chr->enemy_rank_to_index =
        omf_calloc(ENEMY_COUNT_TO_RANK_IDX_SIZE(trn.enemy_count), sizeof(chr->enemy_rank_to_index[0]));
    rebuild_enemy_rank_index(chr);

    sd_pic_free(&pic);
    sd_tournament_free(&trn);

    // Close memory reader for enemy data block
    memreader_close(mr);

    // Read HAR palette
    vga_palette_init(&chr->pal);
    palette_load_range(r, &chr->pal, 0, 48);

    // No idea what this is.
    // TODO: Find out.
    chr->unknown_b = sd_read_udword(r);

    // Load sprite
    chr->photo = omf_calloc(1, sizeof(sd_sprite));
    sd_sprite_create(chr->photo);
    if(sd_sprite_load(r, chr->photo) != SD_SUCCESS) {
        goto error_1;
    }

    // Fix photo size
    chr->photo->width++;
    chr->photo->height++;

    chr->pilot.photo = chr->photo;

    // Load PIC file and make a surface
    const path players_path = get_resource_filename("PLAYERS.PIC");
    sd_pic_create(&players);
    if(sd_pic_load(&players, &players_path) == SD_SUCCESS) {
        modmanager_get_player_pics(&players);
        // Load player gender from PLAYERS.PIC
        const sd_pic_photo *photo = sd_pic_get(&players, chr->pilot.photo_id);
        chr->pilot.sex = photo->sex;
        chr->pilot.photo->render_width = photo->sprite->render_width;
        chr->pilot.photo->render_height = photo->sprite->render_height;
        sd_pic_free(&players);
    }

    // Load colors from other files
    sd_pilot_set_player_color(&chr->pilot, PRIMARY, chr->pilot.color_1);
    sd_pilot_set_player_color(&chr->pilot, SECONDARY, chr->pilot.color_2);
    sd_pilot_set_player_color(&chr->pilot, TERTIARY, chr->pilot.color_3);

    // Close & return
    sd_reader_close(r);

    return SD_SUCCESS;

error_1:
    for(int i = 0; i < chr->pilot.enemies_inc_unranked; i++) {
        if(chr->enemies[i] != NULL) {
            sd_pilot_free(&chr->enemies[i]->pilot);
            omf_free(chr->enemies[i]);
        }
    }
    omf_free(chr->enemy_rank_to_index);
    sd_sprite_free(chr->photo);
    omf_free(chr->photo);
error_2:
    sd_pilot_free(&chr->pilot);
    sd_reader_close(r);
    return ret;
}

int sd_chr_save(const sd_chr_file *chr, const path *filename) {
    assert(chr != NULL);
    assert(filename != NULL);

    sd_writer *w = sd_writer_open(filename);
    if(!w) {
        return SD_FILE_OPEN_ERROR;
    }

    // Save pilot and unknown
    memwriter *mw = memwriter_open();
    sd_pilot_save_to_mem(mw, &chr->pilot);
    memwriter_xor(mw, 0xAC);
    memwriter_save(mw, w);
    memwriter_close(mw);

    // TODO why did I have to add this
    sd_writer_seek_cur(w, 20);

    mw = memwriter_open();
    for(int i = 0; i < chr->pilot.enemies_inc_unranked; i++) {
        sd_pilot_save_player_to_mem(mw, &chr->enemies[i]->pilot);
        memwrite_buf(mw, chr->enemies[i]->unknown_a, 9);
        memwrite_ubyte(mw, chr->enemies[i]->trn_index);
        memwrite_buf(mw, chr->enemies[i]->unknown_b, 15);
    }
    memwriter_xor(mw, (chr->pilot.enemies_inc_unranked * 68) & 0xFF);
    memwriter_save(mw, w);
    memwriter_close(mw);

    // Save palette
    palette_save_range(w, &chr->pal, 0, 48);

    // Save this, whatever this is.
    sd_write_udword(w, chr->unknown_b);

    // Save photo. Hacky size fix.
    chr->photo->width--;
    chr->photo->height--;

    if(SD_SUCCESS != sd_sprite_save(w, chr->photo)) {
        return SD_FILE_WRITE_ERROR;
    }
    chr->photo->width++;
    chr->photo->height++;

    // Close & return
    sd_writer_close(w);
    return SD_SUCCESS;
}

void sd_chr_append_sanitized_filename(str *dst, const char *pilot_name) {
    size_t len = strlen(pilot_name);
    for(size_t i = 0; i < len; ++i) {
        unsigned char c = pilot_name[i];
        str_append_char(dst, isalpha(c) || isdigit(c) ? toupper(c) : '_');
    }
    str_append_c(dst, ".CHR");
}

void sd_chr_append_unsanitized_filename(str *dst, const char *pilot_name) {
    str_append_c(dst, pilot_name);
    str_append_c(dst, ".CHR");
}

void sd_chr_free(sd_chr_file *chr) {
    for(int i = 0; i < chr->pilot.enemies_inc_unranked; i++) {
        if(chr->enemies[i] != NULL) {
            sd_pilot_free(&chr->enemies[i]->pilot);
            omf_free(chr->enemies[i]);
        }
    }
    omf_free(chr->enemy_rank_to_index);
    for(int i = 0; i < SD_CHR_CUTSCENE_TEXT_COUNT; i++) {
        str_free(&chr->cutscene_text[i]);
    }
    sd_sprite_free(chr->photo);
    omf_free(chr->photo);
}

const sd_chr_enemy *sd_chr_get_enemy(const sd_chr_file *chr, int enemy_num) {
    if(chr == NULL || enemy_num < 0 || enemy_num >= chr->pilot.enemies_inc_unranked) {
        return NULL;
    }
    return chr->enemies[enemy_num];
}

static int32_t enemy_strength_rating(const sd_pilot *pilot) {
    return pilot->power * 2 + pilot->endurance_level * 2 + pilot->agility * 2 + pilot->arm_speed * 8 +
           pilot->leg_speed * 8 + pilot->arm_power * 8 + pilot->leg_power * 8 + pilot->armor * 14 +
           pilot->stun_resistance * 10 + pilot->winnings / 50;
}

void simulate_enemy_competition(sd_chr_file *chr, bool init) {
    int ranked_count = chr->pilot.enemies_ex_unranked;
    bool excluded[MAX_TRN_ENEMIES] = {false};

    // Exclude the opponent the player just fought (runs before player rank adjustment)
    if(init && chr->pilot.rank >= 2) {
        int next_idx = chr->enemy_rank_to_index[chr->pilot.rank - 1];
        log_debug("Excluded rank %d (idx %d) from background fights", chr->pilot.rank - 1, next_idx);
        excluded[next_idx] = true;
    }

    // Iterate non-secret pilots from lowest rank to highest
    for(int r = ranked_count + 1; r >= 2; r--) {
        int idx_a = chr->enemy_rank_to_index[r];
        int idx_b = chr->enemy_rank_to_index[r - 1];
        if(idx_a < 0 || idx_b < 0) {
            continue;
        }
        sd_chr_enemy *enemy_a = chr->enemies[idx_a];
        sd_chr_enemy *enemy_b = chr->enemies[idx_b];
        if(rand_int(100) < 65) {
            if(enemy_a->pilot.movement && !excluded[idx_a] && !excluded[idx_b]) {
                excluded[idx_a] = true;
                excluded[idx_b] = true;
                int32_t a_rand = enemy_strength_rating(&enemy_a->pilot);
                int32_t b_rand = enemy_strength_rating(&enemy_b->pilot);
                int16_t a_chance = (a_rand * 17) / 10 + rand_int(max2(1, (a_rand * 3) / 2));
                int16_t b_chance = (b_rand * 12) / 10 + rand_int(max2(1, (b_rand * 13) / 10));
                if((b_chance < a_chance || rand_int(10) == 0) && enemy_b->pilot.movement) {
                    log_debug("Lower ranked %s won %s", str_c(&enemy_a->pilot.name), str_c(&enemy_b->pilot.name));
                    int32_t loser_strength = enemy_strength_rating(&enemy_b->pilot);
                    float mult = fixedpt_tofloat(fixedpt_sqrt((fixedpt)(chr->winnings_multiplier * FIXEDPT_ONE)));
                    float purse = (loser_strength * 6 + enemy_b->pilot.winnings) * mult;
                    enemy_a->pilot.money += (purse * 3) / 5;
                    enemy_b->pilot.money -= (loser_strength * 3) / 5;
                    enemy_a->pilot.wins++;
                    enemy_b->pilot.losses++;

                    uint8_t tmp_rank = chr->enemies[idx_a]->pilot.rank;
                    chr->enemies[idx_a]->pilot.rank = chr->enemies[idx_b]->pilot.rank;
                    chr->enemies[idx_b]->pilot.rank = tmp_rank;
                    chr->enemy_rank_to_index[r] = idx_b;
                    chr->enemy_rank_to_index[r - 1] = idx_a;
                } else {
                    log_debug("Higher ranked %s defended against %s", str_c(&enemy_b->pilot.name),
                              str_c(&enemy_a->pilot.name));
                    int32_t loser_strength = enemy_strength_rating(&enemy_a->pilot);
                    float purse = loser_strength * 6 + enemy_a->pilot.winnings;
                    enemy_b->pilot.money += purse * 6;
                    enemy_a->pilot.money -= loser_strength * 6;
                    enemy_b->pilot.wins++;
                    enemy_a->pilot.losses++;
                }
                // Both opponents spend money or sell parts
                enemy_handle_money(&enemy_a->pilot);
                enemy_handle_money(&enemy_b->pilot);
            }
            // This is just faithful to the original
            if(!enemy_b->pilot.movement && !excluded[idx_b] && rand_int(5) == 0) {
                enemy_b->pilot.losses++;
            }
        }
    }

    // Universal basic income (+800) and shopping for non-secret pilots
    for(int i = 0; i < chr->pilot.enemies_ex_unranked; i++) {
        chr->enemies[i]->pilot.money += 800;
        enemy_handle_money(&chr->enemies[i]->pilot);
    }
}

void reset_enemy_ranks(sd_chr_file *chr) {
    int rank = 1;
    for(int r = 1; r <= chr->pilot.enemies_ex_unranked + 1; r++) {
        int idx = chr->enemy_rank_to_index[r];
        if(idx < 0) {
            continue;
        } else if(rank == chr->pilot.rank) {
            rank++;
        }
        chr->enemies[idx]->pilot.rank = rank++;
    }
    rebuild_enemy_rank_index(chr);
}
