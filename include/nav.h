#pragma once

#include "map.h"

/* Finding the way through a map on foot, through doorways and teleporters. */

enum StepKind { STEP_NONE, STEP_DOOR, STEP_TELEPORT };

/* How to get from one sector into the next. */
struct Step {
    enum StepKind kind;
    int index; /* the wall, or the teleporter */
    int to;
};

struct Nav {
    int start;
    struct Vec2 start_at;
    float cost[MAX_SECTORS];        /* metres walked; negative = can't get there */
    struct Vec2 entry[MAX_SECTORS]; /* where you come in */
    int from[MAX_SECTORS];
    struct Step step[MAX_SECTORS];  /* the one leading in */
};

/* The cheapest ways from a place to everywhere else. */
void nav_search(struct Nav *const nav, const struct Map *const map, const struct Vec2 at,
                const int sector);

/* Metres to a place, or negative if it can't be reached. */
float nav_distance(const struct Nav *const nav, const struct Vec2 to, const int sector);

/* The first step towards a sector. STEP_NONE = already there, or no way. */
struct Step nav_first(const struct Nav *const nav, const int sector);

/* Where to walk to take a step from here. */
struct Vec2 nav_aim(const struct Map *const map, const struct Step *const step, const int sector,
                    const struct Vec2 at);
