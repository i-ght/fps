#pragma once

#include "geometry.h"
#include "map.h"

/* Game rules: fixed rate, as little randomness as possible, no drawing, no SDL. */

enum { TICK_RATE = 128 }; /* per second */

/* The size of a player, in metres: for moving, for being seen and for being hit. */
static const float PLAYER_RADIUS = 0.45f;
static const float PLAYER_HEIGHT = 2.2f;
static const float NECK_HEIGHT   = 1.75f; /* the head starts here */
static const float HEAD_RADIUS   = 0.26f;
static const float EYE_HEIGHT    = 1.95f;

static const float MAX_PITCH  = 1.55f; /* radians, almost straight up or down */

enum Ground { IN_AIR, ON_GROUND };
enum Button { RELEASED, HELD };

struct Player {
    struct Vec2 pos;
    float z;             /* height of the feet */
    struct Vec2 velocity;
    float climb;         /* upward speed */
    float angle, pitch;  /* pitch: positive = up */
    float eye_lag;       /* smooths the view on stairs; doesn't affect the rules */
    enum Ground ground;
    int double_jump;     /* ticks left in which a second jump goes higher; 0 = none */
    float jumped_from;   /* height of the last jump */
    int sector;
};

/* What the player is asking for this tick. */
struct Input {
    float forward, right; /* -1 to 1 */
    float turn, look;     /* radians, positive = right, up */
    enum Button jump;

    enum Button fire;
    float fire_turn, fire_look; /* the part of turn and look made before the click */
    enum Button reload, melee, grenade;
    int cycle_gun;              /* 1 = next, -1 = previous */
    int pick_gun;               /* 1 = the first weapon, and so on; 0 = none */
    float fire_time;            /* how far between the last two ticks the screen was, 0 to 1 */
};

void turn_player(struct Player *const p, const float turn, const float look);

/* Throw the player, as a blast does. */
void push_player(struct Player *const p, const struct Vec2 push, const float up);

/* Height of the player's eye in the world. */
float eye_height(const struct Map *const map, const struct Player *const p);

/* A new player standing at a place. */
struct Player player_at(const struct Map *const map, const struct Vec2 at, const int degrees,
                        const int sector);

/* A new player at the map's start. */
struct Player spawn(const struct Map *const map);

void tick(struct Player *const p, const struct Map *const map, const struct Input in);

/* Strafe jumping. Angles are between the direction you fly and the direction your
   keys push, in radians. */
struct StrafeZone {
    float best; /* gains the most; any less and the gain drops off sharply */
    float good; /* from best to here gains at least STRAFE_GOOD of that */
    float most; /* from here on you slow down */
};
static const float STRAFE_GOOD = 0.75f;

struct StrafeZone strafe_zone(const float speed);

/* Speed gained in the air at this angle. 1 = as much as possible, negative = slowing. */
float strafe_gain(const float speed, const float angle);

/* The player part-way between two ticks, for smooth drawing. t = 0 to 1. */
struct Player player_between(const struct Map *const map, const struct Player before,
                             const struct Player after, const float t);
