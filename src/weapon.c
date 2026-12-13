#include "weapon.h"

enum {
    RECHARGE_WAIT = 4 * TICK_RATE, /* after being hurt */
    TICKS_PER_POINT = 2            /* so a full shield takes 1.6 seconds */
};

/* 100 shield + 100 health. Pistol: two hits break the shield, then one to the
   head kills. Times are written as fractions of a second. */
const struct Weapon weapons[WEAPON_COUNT] = {
    [PISTOL] = {
        .name = "PISTOL", .magazine = 12, .spare = 36, .most_spare = 96,
        .fire_ticks = TICK_RATE * 3 / 10, .reload_ticks = TICK_RATE * 3 / 2,
        .damage = 50, .range = 2000, .head = HEAD_NO_SHIELD, .zoom = 2,
    },
    [SNIPER] = {
        .name = "SNIPER", .magazine = 4, .spare = 8, .most_spare = 20,
        .fire_ticks = TICK_RATE * 6 / 10, .reload_ticks = TICK_RATE * 22 / 10,
        .damage = 110, .range = 2000, .head = HEAD_NO_OVERSHIELD, .zoom = 4,
    },
    [LIGHTNING] = { /* 32 zaps a second while held; never reloads */
        .name = "LIGHTNING", .magazine = 150, .spare = 0, .most_spare = 0,
        .fire_ticks = TICK_RATE / 32, .reload_ticks = 0,
        .damage = 5, .range = 24, .head = HEAD_NORMAL, .zoom = 1,
    },
    [ROCKETS] = { /* a direct hit always kills; near misses are in rocket_blast */
        .name = "ROCKETS", .magazine = 2, .spare = 2, .most_spare = 4,
        .fire_ticks = TICK_RATE * 9 / 10, .reload_ticks = TICK_RATE * 2,
        .damage = 0, .range = 2000, .head = HEAD_NORMAL, .zoom = 2,
    },
};

const struct BlastSpec rocket_blast  = { 250, 1.0f, 4.5f, 10 };
/* Up close: the whole shield and 60 health, yours too. You live through one at
   full health, but not a second until you find a health pack. */
const struct BlastSpec grenade_blast = { 160, 1.2f, 5.5f, 12 };

enum Hurt hurt(struct Vitals *const v, const int damage)
{
    v->wait = RECHARGE_WAIT;
    if (v->shield > damage) {
        v->shield -= damage;
        return HURT_SHIELD;
    }
    const int had_shield = v->shield;
    v->health -= damage - v->shield;
    v->shield = 0;
    if (v->health <= 0) {
        v->health = 0;
        return HURT_DIED;
    }
    return had_shield > 0 ? HURT_SHIELD_BROKE : HURT_HEALTH;
}

enum Recharge recharge(struct Vitals *const v, const int tick)
{
    if (v->shield >= FULL_SHIELD) return RECHARGE_NONE;
    if (v->wait > 0) return --v->wait == 0 ? RECHARGE_STARTED : RECHARGE_NONE;
    if (tick % TICKS_PER_POINT == 0) v->shield++;
    return RECHARGE_GOING;
}

int shot_damage(const enum WeaponId weapon, const struct Vitals *const v, const enum Part part)
{
    const struct Weapon *const w = &weapons[weapon];
    const int most_shield = w->head == HEAD_NO_SHIELD ? 0 : FULL_SHIELD;
    if (part == HEAD && w->head != HEAD_NORMAL && v->shield <= most_shield)
        return v->shield + v->health;
    return w->damage;
}
