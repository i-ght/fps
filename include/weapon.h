#pragma once

#include "game.h"

/* All the numbers for weapons and health. Tune the fight in weapon.c. */

enum WeaponId { PISTOL, SNIPER, LIGHTNING, ROCKETS, WEAPON_COUNT };

enum Part { BODY, HEAD, PART_COUNT };

/* What a head hit does. Otherwise it counts as a body hit. */
enum HeadRule {
    HEAD_NORMAL,       /* nothing special */
    HEAD_NO_SHIELD,    /* kills once the shield is gone */
    HEAD_NO_OVERSHIELD /* kills through a normal shield */
};

struct Weapon {
    const char *name;
    int magazine;       /* shots before reloading */
    int spare, most_spare; /* extra shots when picked up, and at most */
    int fire_ticks, reload_ticks;
    int damage;
    float range;        /* metres */
    enum HeadRule head;
    float zoom;         /* 1 = can't */
};
extern const struct Weapon weapons[WEAPON_COUNT];

/* Full damage up to `inner` metres away, fading to none at `outer`. The same for
   everyone, including whoever fired it. */
struct BlastSpec { int damage; float inner, outer, push; };
extern const struct BlastSpec rocket_blast, grenade_blast;

/* ---- Health ---- */

enum { FULL_SHIELD = 100, FULL_HEALTH = 100, OVERSHIELD = 300 };

struct Vitals {
    int shield, health;
    int wait; /* ticks until the shield starts to recharge */
};

enum Hurt { HURT_SHIELD, HURT_SHIELD_BROKE, HURT_HEALTH, HURT_DIED };
enum Recharge { RECHARGE_NONE, RECHARGE_STARTED, RECHARGE_GOING };

/* The shield takes damage first, and the rest goes to health. */
enum Hurt hurt(struct Vitals *const v, const int damage);

/* Once per tick. The shield comes back by itself. Health doesn't. */
enum Recharge recharge(struct Vitals *const v, const int tick);

/* Damage of one shot, given where it hits. */
int shot_damage(const enum WeaponId weapon, const struct Vitals *const v, const enum Part part);
