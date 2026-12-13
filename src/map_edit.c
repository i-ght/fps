#include "map_edit.h"

#include <math.h>
#include <string.h>

enum Mark { UNMARKED, MARKED };

static int previous(const struct Sector *const s, const int i)
{
    return (i + s->wall_count - 1) % s->wall_count;
}

/* Make a wall solid, on both sides. */
static void disconnect(struct Map *const map, const int s, const int i)
{
    const int other = map->sectors[s].walls[i].neighbour;
    if (other == SOLID) return;
    map->sectors[other].walls[matching_wall(map, s, i, other)].neighbour = SOLID;
    map->sectors[s].walls[i].neighbour = SOLID;
}

/* Connect a wall to the first room, numbered from `first` up, with a free wall against it. */
static enum MapResult connect(struct Map *const map, const int s, const int i, const int first)
{
    for (int other = first; other < map->sector_count; other++) {
        if (other == s) continue;
        const int j = matching_wall(map, s, i, other);
        if (j == NO_WALL || map->sectors[other].walls[j].neighbour != SOLID) continue;
        map->sectors[s].walls[i].neighbour = other;
        map->sectors[other].walls[j].neighbour = s;
        return MAP_OK;
    }
    return MAP_NO_MATCH;
}

enum MapResult cycle_portal(struct Map *const map, const int s, const int i)
{
    const int now = map->sectors[s].walls[i].neighbour;
    disconnect(map, s, i);
    const enum MapResult result = connect(map, s, i, now + 1); /* SOLID + 1 is room 0 */
    return now == SOLID ? result : MAP_OK;
}

enum MapResult add_room(struct Map *const map, const struct Vec2 *const corners, const int count,
                        const struct Sector style)
{
    if (map->sector_count == MAX_SECTORS) return MAP_TOO_MANY_ROOMS;
    if (count < 3) return MAP_TOO_FEW_CORNERS;
    if (count > MAX_WALLS) return MAP_TOO_MANY_CORNERS;

    float area = 0; /* negative = clockwise */
    for (int i = 0; i < count; i++) {
        const struct Vec2 a = corners[i], b = corners[(i + 1) % count];
        area += a.x * b.y - b.x * a.y;
    }

    const int n = map->sector_count++;
    struct Sector *const s = &map->sectors[n];
    *s = (struct Sector){ .floor = style.floor, .ceiling = style.ceiling,
                          .colour = style.colour, .wall_count = count };
    for (int i = 0; i < count; i++)
        s->walls[i] = (struct Wall){ corners[area < 0 ? i : count - 1 - i], SOLID };
    for (int i = 0; i < count; i++) connect(map, n, i, 0);
    return MAP_OK;
}

enum MapResult add_teleporter(struct Map *const map, const struct Teleporter teleporter)
{
    if (map->teleporter_count == MAX_TELEPORTERS) return MAP_TOO_MANY_TELEPORTERS;
    map->teleporters[map->teleporter_count++] = teleporter;
    return MAP_OK;
}

void remove_teleporter(struct Map *const map, const int i)
{
    map->teleporter_count--;
    memmove(&map->teleporters[i], &map->teleporters[i + 1],
            (size_t)(map->teleporter_count - i) * sizeof map->teleporters[0]);
}

enum MapResult add_spawn(struct Map *const map, const struct Spawn spawn)
{
    if (map->spawn_count == MAX_SPAWNS) return MAP_TOO_MANY_SPAWNS;
    map->spawns[map->spawn_count++] = spawn;
    return MAP_OK;
}

void remove_spawn(struct Map *const map, const int i)
{
    map->spawn_count--;
    memmove(&map->spawns[i], &map->spawns[i + 1],
            (size_t)(map->spawn_count - i) * sizeof map->spawns[0]);
}

enum MapResult add_item(struct Map *const map, const enum ItemKind kind, const int s,
                        const struct Vec2 at)
{
    if (map->item_count == MAX_ITEMS) return MAP_TOO_MANY_ITEMS;
    map->items[map->item_count++] = (struct Item){ kind, at, s, 0 };
    return MAP_OK;
}

void remove_item(struct Map *const map, const int i)
{
    map->item_count--;
    memmove(&map->items[i], &map->items[i + 1], (size_t)(map->item_count - i) * sizeof map->items[0]);
}

enum MapResult add_target(struct Map *const map, const int s, const struct Vec2 at)
{
    if (map->target_count == MAX_TARGETS) return MAP_TOO_MANY_TARGETS;
    map->targets[map->target_count++] = (struct Target){ at, at, 0, s };
    return MAP_OK;
}

void remove_target(struct Map *const map, const int i)
{
    map->target_count--;
    memmove(&map->targets[i], &map->targets[i + 1],
            (size_t)(map->target_count - i) * sizeof map->targets[0]);
}

enum MapResult delete_room(struct Map *const map, const int s)
{
    if (map->sector_count == 1) return MAP_LAST_ROOM;
    if (map->start_sector == s) return MAP_START_OUTSIDE;
    for (int i = 0; i < map->course_count; i++)
        for (int n = 0; n < map->courses[i].room_count; n++)
            if (map->courses[i].rooms[n] == s) return MAP_IN_COURSE;

    for (int i = map->target_count - 1; i >= 0; i--)
        if (map->targets[i].sector == s) remove_target(map, i);
    for (int i = map->item_count - 1; i >= 0; i--)
        if (map->items[i].sector == s) remove_item(map, i);
    for (int i = map->spawn_count - 1; i >= 0; i--)
        if (map->spawns[i].sector == s) remove_spawn(map, i);
    for (int i = map->teleporter_count - 1; i >= 0; i--)
        if (map->teleporters[i].from_sector == s || map->teleporters[i].to_sector == s)
            remove_teleporter(map, i);

    for (int i = 0; i < map->sectors[s].wall_count; i++) disconnect(map, s, i);
    map->sector_count--;
    memmove(&map->sectors[s], &map->sectors[s + 1],
            (size_t)(map->sector_count - s) * sizeof map->sectors[0]);

    /* Later rooms moved down one number. */
    if (map->start_sector > s) map->start_sector--;
    for (int i = 0; i < map->target_count; i++)
        if (map->targets[i].sector > s) map->targets[i].sector--;
    for (int i = 0; i < map->item_count; i++)
        if (map->items[i].sector > s) map->items[i].sector--;
    for (int i = 0; i < map->spawn_count; i++)
        if (map->spawns[i].sector > s) map->spawns[i].sector--;
    for (int i = 0; i < map->teleporter_count; i++) {
        if (map->teleporters[i].from_sector > s) map->teleporters[i].from_sector--;
        if (map->teleporters[i].to_sector > s) map->teleporters[i].to_sector--;
    }
    for (int i = 0; i < map->course_count; i++)
        for (int n = 0; n < map->courses[i].room_count; n++)
            if (map->courses[i].rooms[n] > s) map->courses[i].rooms[n]--;
    for (int n = 0; n < map->sector_count; n++)
        for (int i = 0; i < map->sectors[n].wall_count; i++)
            if (map->sectors[n].walls[i].neighbour > s) map->sectors[n].walls[i].neighbour--;
    return MAP_OK;
}

/* Mark this corner, and the same corner in every room reached through its two walls. */
static void mark_corner(const struct Map *const map, const int s, const int i,
                        enum Mark marks[MAX_SECTORS][MAX_WALLS])
{
    if (marks[s][i] == MARKED) return;
    marks[s][i] = MARKED;

    const struct Sector *const sector = &map->sectors[s];
    const int before = previous(sector, i);
    const int next_room = sector->walls[i].neighbour;
    const int previous_room = sector->walls[before].neighbour;
    if (next_room != SOLID) {
        const int j = matching_wall(map, s, i, next_room);
        mark_corner(map, next_room, (j + 1) % map->sectors[next_room].wall_count, marks);
    }
    if (previous_room != SOLID)
        mark_corner(map, previous_room, matching_wall(map, s, before, previous_room), marks);
}

void move_corner(struct Map *const map, const int s, const int i, const struct Vec2 to)
{
    enum Mark marks[MAX_SECTORS][MAX_WALLS] = { 0 };
    mark_corner(map, s, i, marks);
    for (int n = 0; n < map->sector_count; n++)
        for (int j = 0; j < map->sectors[n].wall_count; j++)
            if (marks[n][j] == MARKED) map->sectors[n].walls[j].start = to;
}

static void split_wall(struct Sector *const s, const int i, const struct Vec2 at)
{
    memmove(&s->walls[i + 2], &s->walls[i + 1],
            (size_t)(s->wall_count - i - 1) * sizeof s->walls[0]);
    s->walls[i + 1] = (struct Wall){ at, s->walls[i].neighbour };
    s->wall_count++;
}

static void drop_corner(struct Sector *const s, const int i)
{
    s->wall_count--;
    memmove(&s->walls[i], &s->walls[i + 1], (size_t)(s->wall_count - i) * sizeof s->walls[0]);
}

enum MapResult insert_corner(struct Map *const map, const int s, const int i, const struct Vec2 at)
{
    struct Sector *const sector = &map->sectors[s];
    const struct Vec2 a = sector->walls[i].start, b = wall_end(sector, i);
    const float t = along(a, b, at);
    if (t <= 0 || t >= 1 || fabsf(inside_distance(a, b, at)) > 0.0001f) return MAP_NOT_ON_WALL;

    const int other = sector->walls[i].neighbour;
    if (sector->wall_count == MAX_WALLS) return MAP_TOO_MANY_CORNERS;
    if (other != SOLID) {
        if (map->sectors[other].wall_count == MAX_WALLS) return MAP_TOO_MANY_CORNERS;
        split_wall(&map->sectors[other], matching_wall(map, s, i, other), at);
    }
    split_wall(sector, i, at);
    return MAP_OK;
}

enum MapResult remove_corner(struct Map *const map, const int s, const int i)
{
    struct Sector *const sector = &map->sectors[s];
    if (sector->wall_count <= 3) return MAP_TOO_FEW_CORNERS;

    const int before = previous(sector, i);
    const int other = sector->walls[i].neighbour;
    if (other != SOLID && other == sector->walls[before].neighbour) {
        /* Both walls lead to the same room: join them up on both sides. */
        if (map->sectors[other].wall_count <= 3) return MAP_TOO_FEW_CORNERS;
        drop_corner(&map->sectors[other], matching_wall(map, s, before, other));
    } else {
        disconnect(map, s, i);
        disconnect(map, s, before);
    }
    drop_corner(sector, i);
    return MAP_OK;
}
