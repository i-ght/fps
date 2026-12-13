#pragma once

#include "geometry.h"
#include "map.h"

/* Game rules: fixed rate, as little randomness as possible, no drawing, no SDL. */

enum { TICK_RATE = 128 }; /* per second */

static const float EYE_HEIGHT = 1.6f;

struct Player {
    struct Vec2 pos;
    float angle;
    int sector;
};

/* What the player is asking for this tick. */
struct Input {
    float forward, right; /* -1 to 1 */
    float turn;           /* radians, positive = right */
};

/* A new player at the map's start. */
struct Player spawn(const struct Map *const map);

void tick(struct Player *const p, const struct Map *const map, const struct Input in);
