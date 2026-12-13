#include "nav.h"

#include <math.h>

#include "game.h"

static const float ELBOW_ROOM  = 0.1f;
static const float STEP_UP     = 0.45f; /* walked up without jumping */
static const float JUMP_UP     = 1.2f;  /* comfortably jumped */
static const float JUMP_COST   = 4;     /* metres it is worth walking to avoid a jump */
static const float DOOR_MARGIN = 0.65f; /* keep off the sides */
static const float THROUGH     = 0.4f;  /* aim this far past the doorway */
static const float NO_WAY      = -1;

enum Passable { IMPASSABLE, PASSABLE };
enum Done { WAITING, DONE };

/* The nearest point of a doorway that leaves room for shoulders. */
static struct Vec2 door_point(const struct Vec2 a, const struct Vec2 b, const struct Vec2 at)
{
    const float length = hypotf(b.x - a.x, b.y - a.y);
    const float margin = fminf(DOOR_MARGIN / length, 0.5f);
    const float u = fminf(fmaxf(along(a, b, at), margin), 1 - margin);
    return (struct Vec2){ a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u };
}

static enum Passable passable(const struct Map *const map, const int sector, const int wall)
{
    const struct Sector *const s = &map->sectors[sector];
    const int other = s->walls[wall].neighbour;
    if (other == SOLID) return IMPASSABLE;
    const struct Sector *const n = &map->sectors[other];
    const struct Vec2 a = s->walls[wall].start, b = wall_end(s, wall);
    if (hypotf(b.x - a.x, b.y - a.y) < 2 * PLAYER_RADIUS + ELBOW_ROOM || n->floor - s->floor > JUMP_UP) return IMPASSABLE;
    return fminf(s->ceiling, n->ceiling) - fmaxf(s->floor, n->floor) >= PLAYER_HEIGHT ? PASSABLE
                                                                                  : IMPASSABLE;
}

static void offer(struct Nav *const nav, const int from, const struct Step step, const float cost,
                  const struct Vec2 entry)
{
    if (nav->cost[step.to] >= 0 && nav->cost[step.to] <= cost) return;
    nav->cost[step.to] = cost;
    nav->entry[step.to] = entry;
    nav->from[step.to] = from;
    nav->step[step.to] = step;
}

void nav_search(struct Nav *const nav, const struct Map *const map, const struct Vec2 at,
                const int sector)
{
    enum Done done[MAX_SECTORS] = { WAITING };
    for (int i = 0; i < map->sector_count; i++) nav->cost[i] = NO_WAY;
    nav->start = sector;
    nav->start_at = at;
    nav->cost[sector] = 0;
    nav->entry[sector] = at;
    nav->step[sector] = (struct Step){ STEP_NONE, 0, sector };

    for (;;) {
        int here = NO_WALL; /* the nearest one not looked at yet */
        for (int i = 0; i < map->sector_count; i++)
            if (done[i] == WAITING && nav->cost[i] >= 0 &&
                (here == NO_WALL || nav->cost[i] < nav->cost[here])) here = i;
        if (here == NO_WALL) return;
        done[here] = DONE;

        const struct Sector *const s = &map->sectors[here];
        const struct Vec2 in = nav->entry[here];
        for (int i = 0; i < s->wall_count; i++) {
            if (passable(map, here, i) == IMPASSABLE) continue;
            const struct Vec2 door = door_point(s->walls[i].start, wall_end(s, i), in);
            const int to = s->walls[i].neighbour;
            const float jump = map->sectors[to].floor - s->floor > STEP_UP ? JUMP_COST : 0;
            offer(nav, here, (struct Step){ STEP_DOOR, i, to },
                  nav->cost[here] + hypotf(door.x - in.x, door.y - in.y) + jump, door);
        }
        for (int i = 0; i < map->teleporter_count; i++) {
            const struct Teleporter *const t = &map->teleporters[i];
            if (t->from_sector != here) continue;
            offer(nav, here, (struct Step){ STEP_TELEPORT, i, t->to_sector },
                  nav->cost[here] + hypotf(t->from.x - in.x, t->from.y - in.y), t->to);
        }
    }
}

float nav_distance(const struct Nav *const nav, const struct Vec2 to, const int sector)
{
    if (nav->cost[sector] < 0) return NO_WAY;
    return nav->cost[sector] + hypotf(to.x - nav->entry[sector].x, to.y - nav->entry[sector].y);
}

struct Step nav_first(const struct Nav *const nav, const int sector)
{
    const struct Step none = { STEP_NONE, 0, sector };
    if (nav->cost[sector] < 0 || sector == nav->start) return none;
    int at = sector;
    for (int i = 0; i < MAX_SECTORS && nav->from[at] != nav->start; i++) at = nav->from[at];
    return nav->step[at];
}

struct Vec2 nav_aim(const struct Map *const map, const struct Step *const step, const int sector,
                    const struct Vec2 at)
{
    if (step->kind == STEP_TELEPORT) return map->teleporters[step->index].from;
    const struct Vec2 a = map->sectors[sector].walls[step->index].start;
    const struct Vec2 b = wall_end(&map->sectors[sector], step->index);
    const float length = hypotf(b.x - a.x, b.y - a.y);
    const struct Vec2 door = door_point(a, b, at);
    return (struct Vec2){ door.x - (b.y - a.y) / length * THROUGH,
                          door.y + (b.x - a.x) / length * THROUGH };
}
