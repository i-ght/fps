#pragma once

#include "game.h"
#include "map.h"

/* The gun and the targets. No drawing, no SDL, no randomness. */

enum { TARGET_SIDES = 8, MAX_BEAM_PIECES = 64 };
enum { RELOAD_TICKS = 5 * TICK_RATE / 4, RESPAWN_TICKS = 2 * TICK_RATE };
enum { FULL_HEALTH = 100, BODY_DAMAGE = 60, HEAD_DAMAGE = 100 };

enum Part { BODY, HEAD, PART_COUNT };
enum Hit { HIT_NOTHING, HIT_BODY, HIT_HEAD };

/* Targets are drawn and hit as exactly the same shape: upright, eight-sided. */
struct PartShape { float radius, low, high; };
extern const struct PartShape part_shapes[PART_COUNT];

/* Corner i of a part, clockwise seen from above. */
struct Vec2 part_corner(const enum Part part, const struct Vec2 centre, const int i);

struct TargetState {
    int health;
    int respawn; /* ticks until it is back; 0 = standing */
};

/* The part of a shot inside one sector, in metres from the eye. */
struct BeamPiece { int sector; float from, to; };

struct Shot {
    struct Vec2 eye;
    float eye_height;
    struct Vec2 direction; /* with climb, 1 metre long */
    float climb;
    float length;
    enum Hit hit;
    int target;
    int piece_count;
    struct BeamPiece pieces[MAX_BEAM_PIECES];
};

struct Fight {
    int ticks;
    int reload; /* ticks until the gun can fire */
    struct TargetState targets[MAX_TARGETS];
    struct Shot shot; /* the last one */
    int shot_tick;
    int shots, hits, heads, kills;
};

void fight_reset(struct Fight *const f, const struct Map *const map);

/* Call just before each game tick, with the player's last two states. */
void fight_tick(struct Fight *const f, const struct Map *const map, const struct Player before,
                const struct Player now, const struct Input in);

/* Where a target stands at a time, in ticks. */
struct Vec2 target_position(const struct Target *const t, const float time);

/* Follow a straight line from the player's eye to the first thing it hits. */
struct Shot aim(const struct Fight *const f, const struct Map *const map,
                const struct Player *const p, const float time);
