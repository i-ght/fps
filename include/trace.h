#pragma once

#include "map.h"

/* Follow a straight line through the rooms, as a bullet or a glance would go. */

enum Surface { SURFACE_NONE, SURFACE_WALL, SURFACE_LEVEL }; /* level = floor or ceiling */

struct Line {
    struct Vec2 from;
    float height;
    struct Vec2 direction; /* with climb, 1 metre long */
    float climb;
    int sector;
};

/* The part of a line inside one sector, in metres from its start. */
struct Piece { int sector; float from, to; };

struct Trace {
    enum Surface surface;  /* what stopped it; NONE = it went the whole way */
    float length;
    int sector;            /* where it ended */
    struct Vec2 normal;    /* out of the wall it hit */
    int piece_count;
    struct Piece pieces[MAX_SECTORS];
};

struct Trace trace(const struct Map *const map, const struct Line *const line, const float range);

/* How fast a line approaches the line a-b from its inside. */
float approach(const struct Line *const line, const struct Vec2 a, const struct Vec2 b);

struct Vec2 line_at(const struct Line *const line, const float distance);

/* Can one point see another? The rooms matter: places can overlap. */
enum Sight { HIDDEN_FROM, IN_SIGHT };
enum Sight sight(const struct Map *const map, const struct Vec2 from, const float from_height,
                 const int from_sector, const struct Vec2 to, const float to_height,
                 const int to_sector);
