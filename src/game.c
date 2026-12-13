#include "game.h"

#include <math.h>

enum { COLLIDE_PASSES = 3, COLLIDE_REACH = 2, MAX_ROOMS_PER_TICK = 8 };

static const float DT            = 1.0f / TICK_RATE;
static const float MOVE_SPEED    = 5.0f; /* metres per second */
static const float PLAYER_RADIUS = 0.3f;
static const float PORTAL_GAP    = 0.0001f; /* never stand closer to a portal line */

/* Push the player out of a sector's solid walls. Only the part of the movement
   going into the wall is undone, so you slide along it. Walls just through a
   nearby portal count too, up to reach portals away. */
static void collide(struct Player *const p, const struct Map *const map, const int sector,
                    const int reach)
{
    const struct Sector *const s = &map->sectors[sector];
    for (int i = 0; i < s->wall_count; i++) {
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        const float t = fminf(fmaxf(along(a, b, p->pos), 0), 1);
        const struct Vec2 nearest = { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t };
        const float dx = p->pos.x - nearest.x, dy = p->pos.y - nearest.y;
        const float dist = sqrtf(dx * dx + dy * dy);
        if (dist >= PLAYER_RADIUS) continue;

        if (s->walls[i].neighbour != SOLID) {
            if (reach > 0) collide(p, map, s->walls[i].neighbour, reach - 1);
        } else if (dist > 0) {
            p->pos.x = nearest.x + dx / dist * PLAYER_RADIUS;
            p->pos.y = nearest.y + dy / dist * PLAYER_RADIUS;
        }
    }
}

/* The wall through which a straight line leaves a sector, or NO_WALL if it doesn't. */
static int exit_wall(const struct Sector *const s, const struct Vec2 from, const struct Vec2 to)
{
    int best = NO_WALL;
    float best_miss = 0;
    for (int i = 0; i < s->wall_count; i++) {
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        const float after = inside_distance(a, b, to);
        if (after >= -PORTAL_GAP) continue;

        /* Several walls can be behind us, so take the one we actually went through. */
        const float before = fmaxf(inside_distance(a, b, from), 0);
        const float u = before / (before - after);
        const struct Vec2 hit = { from.x + (to.x - from.x) * u, from.y + (to.y - from.y) * u };
        const float t = along(a, b, hit);
        const float miss = fmaxf(fmaxf(-t, t - 1), 0) * hypotf(b.x - a.x, b.y - a.y);
        if (best == NO_WALL || miss < best_miss) {
            best = i;
            best_miss = miss;
        }
    }
    return best;
}

/* Practically on a portal line: stay just inside the room we are already in, or
   we could flip between the two rooms every tick. */
static void keep_off_portals(struct Player *const p, const struct Sector *const s)
{
    for (int i = 0; i < s->wall_count; i++) {
        if (s->walls[i].neighbour == SOLID) continue;
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        const float dist = inside_distance(a, b, p->pos);
        if (dist >= PORTAL_GAP) continue;
        const float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
        p->pos.x += dy / len * (PORTAL_GAP - dist);
        p->pos.y -= dx / len * (PORTAL_GAP - dist);
    }
}

/* Follow the player's step through any portals. If it somehow ends up inside a
   solid wall, undo the step. */
static void change_rooms(struct Player *const p, const struct Map *const map,
                         const struct Vec2 from)
{
    int sector = p->sector;
    for (int n = 0; n < MAX_ROOMS_PER_TICK; n++) {
        const struct Sector *const s = &map->sectors[sector];
        const int i = exit_wall(s, from, p->pos);
        if (i == NO_WALL) {
            p->sector = sector;
            keep_off_portals(p, s);
            return;
        }
        if (s->walls[i].neighbour == SOLID) break;
        sector = s->walls[i].neighbour;
    }
    p->pos = from;
}

struct Player spawn(const struct Map *const map)
{
    const float degree = acosf(-1) / 180;
    return (struct Player){ map->start, (float)map->start_degrees * degree, map->start_sector };
}

void tick(struct Player *const p, const struct Map *const map, const struct Input in)
{
    const struct Vec2 from = p->pos;
    p->angle -= in.turn;

    /* Stop diagonal movement from being faster. */
    const float len = fmaxf(sqrtf(in.forward * in.forward + in.right * in.right), 1);
    const float forward = in.forward / len, right = in.right / len;

    const float c = cosf(p->angle), s = sinf(p->angle);
    p->pos.x += (c * forward + s * right) * MOVE_SPEED * DT;
    p->pos.y += (s * forward - c * right) * MOVE_SPEED * DT;

    for (int i = 0; i < COLLIDE_PASSES; i++) collide(p, map, p->sector, COLLIDE_REACH);
    change_rooms(p, map, from);
}
