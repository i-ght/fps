#pragma once

#include "game.h"
#include "map.h"
#include "trace.h"
#include "weapon.h"

/* The fighters, the targets, and everything flying around. Every fighter follows
   the same rules, whoever steers it. No drawing, no SDL, no randomness. */

enum { BODY_SIDES = 8, MAX_PROJECTILES = 16, MAX_BLASTS = 8, MAX_EVENTS = 32 };
enum { MAX_FIGHTERS = 2, ME = 0, BOT = 1, MAX_TOUCHING = 8 };
enum { NO_BODY = -1, FIRST_TARGET = MAX_FIGHTERS, MAX_BODIES = MAX_FIGHTERS + MAX_TARGETS };
enum { RESPAWN_TICKS = 2 * TICK_RATE, SCORE_TO_WIN = 15, NOBODY = -1 };
enum { START_GRENADES = 4, MOST_GRENADES = 4 };

/* Bodies are drawn and hit as exactly the same shape: upright, eight-sided. */
struct PartShape { float radius, low, high; };
extern const struct PartShape part_shapes[PART_COUNT];

/* Corner i of an upright eight-sided shape, clockwise seen from above. */
struct Vec2 side_corner(const struct Vec2 centre, const float radius, const int i);

enum Owned { NOT_OWNED, OWNED };
struct Gun {
    enum Owned owned;
    int loaded, spare;
    int backpack; /* ticks until reloaded while put away; 0 = not reloading */
};

/* A shot, or a look along the gun. */
struct Shot {
    enum WeaponId weapon;
    struct Line line;
    struct Trace path;
    int body;         /* what it hit, or NO_BODY */
    enum Part part;
};

/* Anything that can be hurt: a fighter, or a target. */
struct Body {
    struct Vitals vitals;
    int respawn;      /* ticks until alive again; 0 = alive */
    int hurt_tick;    /* when last hurt */
    enum Hurt hurt;
};

/* Where a body is. Near a doorway it is in several rooms at once. */
struct Place {
    struct Vec2 at;
    float feet;
    int sector;
    int touching_count;
    int touching[MAX_TOUCHING]; /* sectors, the first is its own */
};

enum Present { ABSENT, PRESENT };

struct Fighter {
    enum Present present;
    struct Player player, before; /* now, and a tick ago */
    struct Body body;
    struct Gun guns[WEAPON_COUNT];
    enum WeaponId held;
    int wait;         /* ticks until the gun can fire */
    int reload;       /* ticks until reloaded; 0 = not reloading */
    int reload_later; /* 1 = asked for during a throw; starts after it */
    int tapped, double_tapped; /* ticks left since reload was pressed once, twice */
    int grenades;
    int throw_wait, melee_wait;
    int camo;         /* ticks left */
    int seen;         /* ticks for which firing or being hurt still spoils the camo */

    struct Shot shot; /* the last one */
    int shot_tick;
    int last_hurt, last_hurt_tick; /* the body it last hurt, or NO_BODY */
    int score, deaths;
    int shots, hits, heads, kills;
};

enum ProjectileKind { NO_PROJECTILE, ROCKET, GRENADE, LOOSE_ITEM };

struct Projectile {
    enum ProjectileKind kind;
    int owner;            /* the fighter who fired it */
    struct Vec2 pos, was; /* now, and a tick ago */
    float z, z_was;
    struct Vec2 velocity;
    float climb;
    int sector;
    int fuse;             /* ticks; a grenade's gets short once it lands */
    enum Ground landed;
};

struct Blast { struct Vec2 pos; float z; int sector; int tick; float radius; };

/* What just happened, as fighter ME hears it. The first ones are in weapon order. */
enum EventKind {
    EVENT_PISTOL, EVENT_SNIPER, EVENT_LIGHTNING, EVENT_ROCKETS,
    EVENT_EMPTY, EVENT_RELOAD, EVENT_READY, EVENT_SWITCH,
    EVENT_HIT, EVENT_HEADSHOT, EVENT_SHIELD_BROKE, EVENT_KILL,
    EVENT_MELEE, EVENT_MELEE_HIT, EVENT_THROW, EVENT_BOUNCE, EVENT_BLAST,
    EVENT_PICKUP, EVENT_POWERUP, EVENT_TELEPORT, EVENT_HURT, EVENT_MY_SHIELD_BROKE, EVENT_RECHARGE, EVENT_DIED,
    EVENT_WON, EVENT_LOST,
    EVENT_COUNT
};
struct Event { enum EventKind kind; float distance; };

struct Fight {
    int ticks;            /* the match clock */
    int winner;           /* or NOBODY */
    struct Fighter fighters[MAX_FIGHTERS];
    struct Body targets[MAX_TARGETS];
    int items[MAX_ITEMS]; /* ticks until each is back; 0 = there */
    struct Projectile loose[MAX_ITEMS]; /* where each one is: blasts throw them around */
    struct Projectile projectiles[MAX_PROJECTILES];
    struct Blast blasts[MAX_BLASTS];
    int blast_count;      /* ever; the list wraps round */
    struct Event events[MAX_EVENTS]; /* of this tick */
    int event_count;
};

/* Start a match, with or without a second fighter. */
void fight_reset(struct Fight *const f, const struct Map *const map, const enum Present bot);

/* One tick of everything: actions, flying things, then movement. */
void fight_tick(struct Fight *const f, const struct Map *const map,
                const struct Input inputs[MAX_FIGHTERS]);

extern const int item_seconds[ITEM_COUNT]; /* usual time between spawns */

/* Ticks until an item next spawns on the match clock, taken or not. */
int item_period(const struct Item *const item);
int item_wait(const struct Fight *const f, const struct Item *const item);

/* Where a target stands at a time, in ticks. */
struct Vec2 target_position(const struct Target *const t, const float time);

/* Where any body is at a time, and what condition it is in. */
struct Place body_place(const struct Fight *const f, const struct Map *const map, const int body,
                        const float time);
const struct Body *body_state(const struct Fight *const f, const int body);

/* How well others can see a fighter: 1 = fully, near 0 = camouflaged. */
float fighter_visibility(const struct Fighter *const fighter);

/* Follow a straight line from a fighter's eye to the first thing it hits. The
   fighter's own body is ignored. */
struct Shot aim(const struct Fight *const f, const struct Map *const map, const int who,
                const struct Player *const p, const float time, const float range);
