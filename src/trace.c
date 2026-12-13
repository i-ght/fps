#include "trace.h"

#include <math.h>

static const float PARALLEL = 0.0000001f;

float approach(const struct Line *const line, const struct Vec2 a, const struct Vec2 b)
{
    const float dx = b.x - a.x, dy = b.y - a.y;
    return (dx * line->direction.y - dy * line->direction.x) / hypotf(dx, dy);
}

struct Vec2 line_at(const struct Line *const line, const float distance)
{
    return (struct Vec2){ line->from.x + line->direction.x * distance,
                          line->from.y + line->direction.y * distance };
}

/* The wall through which the line leaves a sector. at = the distance there. */
static int leave_sector(const struct Line *const line, const struct Sector *const sector,
                        float *const at)
{
    int best = NO_WALL;
    float best_miss = 0;
    for (int i = 0; i < sector->wall_count; i++) {
        const struct Vec2 a = sector->walls[i].start, b = wall_end(sector, i);
        const float speed = approach(line, a, b);
        if (speed < PARALLEL) continue;
        const float t = fmaxf(inside_distance(a, b, line->from), 0) / speed;
        const float u = along(a, b, line_at(line, t));
        const float miss = fmaxf(fmaxf(-u, u - 1), 0) * hypotf(b.x - a.x, b.y - a.y);
        if (best == NO_WALL || miss < best_miss) {
            best = i;
            best_miss = miss;
            *at = t;
        }
    }
    return best;
}

struct Trace trace(const struct Map *const map, const struct Line *const line, const float range)
{
    struct Trace t = { .sector = line->sector };
    float entered = 0;
    while (t.piece_count < MAX_SECTORS) {
        const struct Sector *const here = &map->sectors[t.sector];
        float wall_at = 0;
        const int wall = leave_sector(line, here, &wall_at);

        /* Whatever comes first: the end of the line, floor or ceiling, or the wall. */
        t.length = range;
        t.surface = SURFACE_NONE;
        const float level = line->climb < 0 ? here->floor : here->ceiling;
        if (fabsf(line->climb) >= PARALLEL) {
            const float at = fmaxf((level - line->height) / line->climb, entered);
            if (at < t.length) {
                t.length = at;
                t.surface = SURFACE_LEVEL;
            }
        }
        int next = SOLID;
        if (wall != NO_WALL && wall_at < t.length) {
            const struct Vec2 a = here->walls[wall].start, b = wall_end(here, wall);
            const float length = hypotf(b.x - a.x, b.y - a.y);
            t.length = fmaxf(wall_at, entered);
            t.surface = SURFACE_WALL;
            t.normal = (struct Vec2){ (b.y - a.y) / length, (a.x - b.x) / length };

            /* Through the doorway, or into the wall above or below it? */
            const float height = line->height + line->climb * t.length;
            next = here->walls[wall].neighbour;
            if (next != SOLID && (height <= map->sectors[next].floor ||
                                  height >= map->sectors[next].ceiling)) next = SOLID;
        }

        t.pieces[t.piece_count++] = (struct Piece){ t.sector, entered, t.length };
        if (next == SOLID) break;
        t.sector = next;
        entered = t.length;
    }
    return t;
}

enum Sight sight(const struct Map *const map, const struct Vec2 from, const float from_height,
                 const int from_sector, const struct Vec2 to, const float to_height,
                 const int to_sector)
{
    const float dx = to.x - from.x, dy = to.y - from.y, dz = to_height - from_height;
    const float distance = sqrtf(dx * dx + dy * dy + dz * dz);
    if (distance == 0) return from_sector == to_sector ? IN_SIGHT : HIDDEN_FROM;
    const struct Line line = { from, from_height, { dx / distance, dy / distance },
                               dz / distance, from_sector };
    const struct Trace t = trace(map, &line, distance);
    return t.surface == SURFACE_NONE && t.sector == to_sector ? IN_SIGHT : HIDDEN_FROM;
}
