#include "game/scenes/mechlab/har_economy.h"
#include "formats/pilot.h"
#include "game/protos/fight_stats.h"
#include "utils/c_array_util.h"
#include "utils/log.h"
#include "utils/miscmath.h"
#include "utils/random.h"

uint16_t calculate_available_trades(const sd_pilot *pilot) {
    // generate a new HAR trade list based on your HAR's value
    // and your money
    int trade_value = calculate_trade_value(pilot);
    int8_t trades[10];
    memset(trades, -1, sizeof(trades));
    uint8_t tradecount = 0;

    // collect all the HARs we can afford that are
    // not the current model
    for(int i = 0; i < 11; i++) {
        if(i == pilot->har_id) {
            // don't trade for the current HAR
            continue;
        }
        if(har_prices[i] <= trade_value + pilot->money) {
            trades[tradecount] = i;
            tradecount++;
        }
    }

    // choose 5 random ones and pack them into the bitmask
    uint16_t new_trades = 0;
    for(int i = 0; i < min2(5, tradecount);) {
        uint8_t choice = rand_int(tradecount);
        if(trades[choice] != -1) {
            new_trades |= 1 << trades[choice];
            trades[choice] = -1;
            i++;
        }
    }
    return new_trades;
}

bool har_can_upgrade(sd_pilot *pilot, enum HAR_UPGRADE upgrade) {
    switch(upgrade) {
        case ARM_POWER:
            return pilot->arm_power < max_arm_power[pilot->har_id];
        case ARM_SPEED:
            return pilot->arm_speed < max_arm_speed[pilot->har_id];
        case LEG_POWER:
            return pilot->leg_power < max_leg_power[pilot->har_id];
        case LEG_SPEED:
            return pilot->leg_speed < max_leg_speed[pilot->har_id];
        case ARMOR:
            return pilot->armor < max_armor[pilot->har_id];
        case STUN_RES:
            return pilot->stun_resistance < max_stun_res[pilot->har_id];
        default:
            abort();
    }
}

void purchase_random_har(sd_pilot *pilot) {
    int32_t possible_purchases[10];
    size_t n = 0;
    for(int32_t i = 0; i < 10; ++i) {
        if(pilot->money >= har_prices[i]) {
            possible_purchases[n] = i;
            ++n;
        }
    }
    assert(n > 0 && "Pilot does not have enough money to purchase any HAR");
    pilot->har_id = possible_purchases[rand_int(n)];
    pilot->money -= har_prices[pilot->har_id];
    log_debug("Pilot %s purchased HAR %" PRIu8 " and has %" PRIi32 " money left", str_c(&pilot->name), pilot->har_id,
              pilot->money);
}

int32_t upgrade_price(sd_pilot *pilot, enum HAR_UPGRADE upgrade) {
    int32_t price = har_upgrade_price[pilot->har_id];
    switch(upgrade) {
        case ARM_POWER:
            price *= upgrade_level_multiplier[pilot->arm_power + 1] * arm_leg_multiplier;
            break;
        case ARM_SPEED:
            price *= upgrade_level_multiplier[pilot->arm_speed + 1] * arm_leg_multiplier;
            break;
        case LEG_POWER:
            price *= upgrade_level_multiplier[pilot->leg_power + 1] * arm_leg_multiplier;
            break;
        case LEG_SPEED:
            price *= upgrade_level_multiplier[pilot->leg_speed + 1] * arm_leg_multiplier;
            break;
        case ARMOR:
            price *= upgrade_level_multiplier[pilot->armor + 1] * armor_multiplier;
            break;
        case STUN_RES:
            price *= upgrade_level_multiplier[pilot->stun_resistance + 1] * stun_res_multiplier;
            break;
        default:
            abort();
    }
    return price;
}

void upgrade_har(sd_pilot *pilot, enum HAR_UPGRADE upgrade) {
    int32_t price = upgrade_price(pilot, upgrade);
    assert(pilot->money >= price);
    assert(har_can_upgrade(pilot, upgrade));

    pilot->money -= price;
    switch(upgrade) {
        case ARM_POWER:
            pilot->arm_power++;
            break;
        case ARM_SPEED:
            pilot->arm_speed++;
            break;
        case LEG_POWER:
            pilot->leg_power++;
            break;
        case LEG_SPEED:
            pilot->leg_speed++;
            break;
        case ARMOR:
            pilot->armor++;
            break;
        case STUN_RES:
            pilot->stun_resistance++;
            break;
        default:
            abort();
    }
}

int calculate_upgrades_value(const sd_pilot *pilot) {
    int value = 0;
    for(int i = 1; i <= pilot->arm_power; i++) {
        value += har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[i] * arm_leg_multiplier;
    }

    for(int i = 1; i <= pilot->arm_speed; i++) {
        value += har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[i] * arm_leg_multiplier;
    }

    for(int i = 1; i <= pilot->leg_power; i++) {
        value += har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[i] * arm_leg_multiplier;
    }

    for(int i = 1; i <= pilot->leg_speed; i++) {
        value += har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[i] * arm_leg_multiplier;
    }

    for(int i = 1; i <= pilot->armor; i++) {
        value += har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[i] * armor_multiplier;
    }

    for(int i = 1; i <= pilot->stun_resistance; i++) {
        value += har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[i] * stun_res_multiplier;
    }

    return (value * 85) / 100;
}

int calculate_trade_value(const sd_pilot *pilot) {
    return (har_prices[pilot->har_id] * 85) / 100;
}

static void update_total_value(sd_pilot *pilot) {
    pilot->total_value = calculate_trade_value(pilot) + calculate_upgrades_value(pilot);
}

static int rank_additions[] = {
    500, 200, 160, 120, 100, 90, 80, 70, 60, 55, 50, 45, 40, 35, 30, 25, 20,
    17,  15,  14,  13,  12,  11, 11, 10, 9,  8,  8,  7,  7,  6,  6,  5,  0,
};

static float rank_scale(unsigned rank) {
    assert(rank >= 1);
    rank -= 1;
    float a = rank * 0.1 + 1.0;
    float b = rank * 0.2 + 1.0;
    return b * a * a;
}

static float rank_bonus(unsigned rank) {
    assert(rank >= 1);
    rank -= 1;
    if(rank < N_ELEMENTS(rank_additions)) {
        return rank_additions[rank];
    }
    return 5.0;
}

static const float repair_cost_multipliers[] = {
    1.05f, 1.1f, 1.0f, 1.25f, 1.12f, 1.14f, 1.05f, 1.1f, 1.2f, 1.27f, 1.42f,
};

int calculate_repair_cost(const sd_pilot *pilot, int damage) {
    int upgrade_weight = (pilot->arm_power * 8) + (pilot->arm_speed * 8) + (pilot->leg_power * 8) +
                         (pilot->leg_speed * 8) + (pilot->armor * 4) + (pilot->stun_resistance * 10);
    float t = ((upgrade_weight * (1.0f / 37.0f) + 0.77) * repair_cost_multipliers[pilot->har_id]);
    return t * (damage * 0.55f);
}

int calculate_winnings(sd_pilot *winner, sd_pilot *loser, float winnings_multiplier) {
    update_total_value(winner);
    update_total_value(loser);

    int adjusted_value = winner->total_value - (har_prices[0] * 85) / 100 - 500;
    int loser_value = (loser->total_value + loser->money) / 45 + loser->winnings;
    int winnings = loser_value + (adjusted_value / rank_scale(winner->rank) / 30.0);

    winnings += winner->trn_rank_money * rank_bonus(winner->rank);
    winnings *= 0.7f;
    winnings *= winnings_multiplier;
    return winnings;
}

int sell_highest_value_upgrade(sd_pilot *pilot, char *sold) {
    int32_t prices[] = {
        har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[pilot->arm_power] * arm_leg_multiplier,
        har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[pilot->arm_speed] * arm_leg_multiplier,
        har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[pilot->leg_power] * arm_leg_multiplier,
        har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[pilot->leg_speed] * arm_leg_multiplier,
        har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[pilot->stun_resistance] * stun_res_multiplier,
        har_upgrade_price[pilot->har_id] * upgrade_level_multiplier[pilot->armor] * armor_multiplier,
    };
    int max_idx = -1;
    int32_t max_price = 0;
    for(unsigned i = 0; i < N_ELEMENTS(prices); ++i) {
        if(prices[i] > max_price) {
            max_price = prices[i];
            max_idx = i;
        }
    }
    switch(max_idx) {
        case 0:
            pilot->money += (prices[max_idx] * 70) / 100;
            if(sold != NULL) {
                snprintf(sold, SOLD_BUF_SIZE, "LEVEL %d ARM POWER", pilot->arm_power + 1);
            }
            pilot->arm_power--;
            break;
        case 1:
            pilot->money += (prices[max_idx] * 70) / 100;
            if(sold != NULL) {
                snprintf(sold, SOLD_BUF_SIZE, "LEVEL %d ARM SPEED", pilot->arm_speed + 1);
            }
            pilot->arm_speed--;
            break;
        case 2:
            pilot->money += (prices[max_idx] * 70) / 100;
            if(sold != NULL) {
                snprintf(sold, SOLD_BUF_SIZE, "LEVEL %d LEG POWER", pilot->leg_power + 1);
            }
            pilot->leg_power--;
            break;
        case 3:
            pilot->money += (prices[max_idx] * 70) / 100;
            if(sold != NULL) {
                snprintf(sold, SOLD_BUF_SIZE, "LEVEL %d LEG SPEED", pilot->leg_speed + 1);
            }
            pilot->leg_speed--;
            break;
        case 4:
            pilot->money += (prices[max_idx] * 70) / 100;
            if(sold != NULL) {
                snprintf(sold, SOLD_BUF_SIZE, "LEVEL %d STUN RES.", pilot->stun_resistance + 1);
            }
            pilot->stun_resistance--;
            break;
        case 5:
            pilot->money += (prices[max_idx] * 70) / 100;
            if(sold != NULL) {
                snprintf(sold, SOLD_BUF_SIZE, "LEVEL %d ARMOR PLATE", pilot->armor + 1);
            }
            pilot->armor--;
            break;
        default:
            return 0;
    }
    return 1;
}

void enemy_handle_money(sd_pilot *pilot) {
    int32_t arm_speed_cost = upgrade_price(pilot, ARM_SPEED);
    int32_t leg_speed_cost = upgrade_price(pilot, LEG_SPEED);
    int32_t arm_power_cost = upgrade_price(pilot, ARM_POWER);
    int32_t leg_power_cost = upgrade_price(pilot, LEG_POWER);
    int32_t armor_cost = upgrade_price(pilot, ARMOR);
    int32_t stun_res_cost = upgrade_price(pilot, STUN_RES);

    if(har_can_upgrade(pilot, ARM_SPEED) && rand_int(6) == 0 && arm_speed_cost < pilot->money) {
        pilot->arm_speed++;
        pilot->money -= arm_speed_cost;
    }
    if(har_can_upgrade(pilot, LEG_SPEED) && rand_int(6) == 0 && leg_speed_cost < pilot->money) {
        pilot->leg_speed++;
        pilot->money -= leg_speed_cost;
    }
    if(har_can_upgrade(pilot, ARM_POWER) && rand_int(6) == 0 && arm_power_cost < pilot->money) {
        pilot->arm_power++;
        pilot->money -= arm_power_cost;
    }
    if(har_can_upgrade(pilot, LEG_POWER) && rand_int(6) == 0 && leg_power_cost < pilot->money) {
        pilot->leg_power++;
        pilot->money -= leg_power_cost;
    }
    if(har_can_upgrade(pilot, ARMOR) && rand_int(10) == 0 && armor_cost < pilot->money) {
        pilot->armor++;
        pilot->money -= armor_cost;
    }
    if(har_can_upgrade(pilot, STUN_RES) && rand_int(8) == 0 && stun_res_cost < pilot->money) {
        pilot->stun_resistance++;
        pilot->money -= stun_res_cost;
    }

    if(pilot->power < 24 && rand_int(3) == 0 && training_prices[pilot->power] < pilot->money) {
        pilot->power++;
        pilot->money -= training_prices[pilot->power];
    }
    if(pilot->agility < 24 && rand_int(3) == 0 && training_prices[pilot->agility] < pilot->money) {
        pilot->agility++;
        pilot->money -= training_prices[pilot->agility];
    }
    if(pilot->endurance_level < 24 && rand_int(3) == 0 && training_prices[pilot->endurance_level] < pilot->money) {
        pilot->endurance_level++;
        pilot->money -= training_prices[pilot->endurance_level];
    }

    // Sell highest-value HAR part if in debt
    if(pilot->money < 0) {
        sell_highest_value_upgrade(pilot, NULL);
    }
}
