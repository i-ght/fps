#include "map.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const float MIN_WALL     = 0.05f;   /* metres */
static const float MIN_HEIGHT   = 2.4f;
static const float MAX_DISTANCE = 1000.0f; /* from 0,0; keeps the maths accurate */
static const float START_MARGIN = 0.01f;
static const float THING_MARGIN = 0.5f;    /* so things never reach into the next room */
enum { MAX_ITEM_SECONDS = 3600 };
static const float MAX_TARGET_SPEED = 20.0f;
static const float TOLERANCE    = 0.0001f;

const char *const item_names[ITEM_COUNT] = {
    [ITEM_SNIPER] = "sniper", [ITEM_LIGHTNING] = "lightning", [ITEM_ROCKETS] = "rockets",
    [ITEM_GRENADES] = "grenades", [ITEM_HEALTH] = "health", [ITEM_OVERSHIELD] = "overshield",
    [ITEM_CAMO] = "camo",
};

const char *const map_result_text[MAP_RESULT_COUNT] = {
    [MAP_OK]               = "OK",
    [MAP_TOO_MANY_ROOMS]   = "Too many rooms",
    [MAP_TOO_MANY_CORNERS] = "Too many corners in one room",
    [MAP_TOO_FEW_CORNERS]  = "A room needs at least 3 corners",
    [MAP_NOT_CONVEX]       = "Rooms can't have dents: split it into two rooms",
    [MAP_TOO_LOW]          = "A room must be at least 2.4 m high",
    [MAP_TOO_FAR]          = "Too far from the centre of the map",
    [MAP_BAD_PORTAL]       = "A portal has no matching wall on the other side",
    [MAP_START_OUTSIDE]    = "The player start must stay inside its room",
    [MAP_LAST_ROOM]        = "A map needs at least one room",
    [MAP_NO_MATCH]         = "No free wall with the same two corners to connect to",
    [MAP_NOT_ON_WALL]      = "No grid point on the wall there",
    [MAP_BAD_TELEPORTER]   = "Teleporters must stay inside their rooms, off the walls",
    [MAP_TOO_MANY_TELEPORTERS] = "Too many teleporters",
    [MAP_BAD_SPAWN]        = "Spawns must stay inside their room, off the walls",
    [MAP_TOO_MANY_SPAWNS]  = "Too many spawns",
    [MAP_BAD_ITEM]         = "Items must stay inside their room, off the walls",
    [MAP_TOO_MANY_ITEMS]   = "Too many items",
    [MAP_BAD_TARGET]       = "Targets must stay inside their room, off the walls",
    [MAP_TOO_MANY_TARGETS] = "Too many targets",
    [MAP_BAD_COURSE]       = "A timed course lists a room that doesn't exist",
    [MAP_IN_COURSE]        = "That room is part of a timed course",
    [MAP_FILE_MISSING]     = "Map file not found",
    [MAP_FILE_BAD]         = "Map file has a mistake in it",
    [MAP_NOT_SAVED]        = "COULD NOT SAVE the map file",
};

struct Vec2 wall_end(const struct Sector *const s, const int i)
{
    return s->walls[(i + 1) % s->wall_count].start;
}

int matching_wall(const struct Map *const map, const int s, const int i, const int other)
{
    const struct Vec2 a = map->sectors[s].walls[i].start, b = wall_end(&map->sectors[s], i);
    const struct Sector *const o = &map->sectors[other];
    for (int j = 0; j < o->wall_count; j++) {
        const struct Vec2 c = o->walls[j].start, d = wall_end(o, j);
        if (a.x == d.x && a.y == d.y && b.x == c.x && b.y == c.y) return j;
    }
    return NO_WALL;
}

/* The conditions are written so that a broken number (NaN) fails them. */
static enum MapResult check_shape(const struct Sector *const s)
{
    if (s->wall_count < 3) return MAP_TOO_FEW_CORNERS;
    if (s->wall_count > MAX_WALLS) return MAP_TOO_MANY_CORNERS;
    if (!(fabsf(s->floor) <= MAX_DISTANCE && fabsf(s->ceiling) <= MAX_DISTANCE)) return MAP_TOO_FAR;
    if (!(s->ceiling - s->floor >= MIN_HEIGHT - TOLERANCE)) return MAP_TOO_LOW;

    for (int i = 0; i < s->wall_count; i++) {
        const struct Vec2 p = s->walls[i].start;
        if (!(fabsf(p.x) <= MAX_DISTANCE && fabsf(p.y) <= MAX_DISTANCE)) return MAP_TOO_FAR;
    }
    float widest = 0;
    for (int i = 0; i < s->wall_count; i++) {
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        for (int j = 0; j < s->wall_count; j++) {
            const struct Vec2 p = s->walls[j].start;
            if (j != i && !(hypotf(p.x - a.x, p.y - a.y) >= MIN_WALL)) return MAP_NOT_CONVEX;
        }
        for (int j = 0; j < s->wall_count; j++) {
            const float inside = inside_distance(a, b, s->walls[j].start);
            if (!(inside >= -TOLERANCE)) return MAP_NOT_CONVEX;
            widest = fmaxf(widest, inside);
        }
    }
    return widest >= MIN_WALL ? MAP_OK : MAP_NOT_CONVEX;
}

enum Room { NO_ROOM_HERE, ROOM_HERE };

/* Is there room for a body-sized thing at this place? */
static enum Room check_place(const struct Map *const map, const struct Vec2 at, const int sector)
{
    if (sector < 0 || sector >= map->sector_count) return NO_ROOM_HERE;
    const struct Sector *const s = &map->sectors[sector];
    for (int i = 0; i < s->wall_count; i++)
        if (!(inside_distance(s->walls[i].start, wall_end(s, i), at) >= THING_MARGIN))
            return NO_ROOM_HERE;
    return ROOM_HERE;
}

static enum MapResult check_things(const struct Map *const map)
{
    for (int i = 0; i < map->teleporter_count; i++) {
        const struct Teleporter *const t = &map->teleporters[i];
        if (check_place(map, t->from, t->from_sector) == NO_ROOM_HERE ||
            check_place(map, t->to, t->to_sector) == NO_ROOM_HERE) return MAP_BAD_TELEPORTER;
    }
    for (int i = 0; i < map->spawn_count; i++)
        if (check_place(map, map->spawns[i].at, map->spawns[i].sector) == NO_ROOM_HERE)
            return MAP_BAD_SPAWN;
    for (int i = 0; i < map->item_count; i++)
        if (check_place(map, map->items[i].at, map->items[i].sector) == NO_ROOM_HERE ||
            map->items[i].seconds < 0 || map->items[i].seconds > MAX_ITEM_SECONDS)
            return MAP_BAD_ITEM;
    for (int i = 0; i < map->target_count; i++) {
        const struct Target *const t = &map->targets[i];
        if (!(t->speed >= 0 && t->speed <= MAX_TARGET_SPEED) ||
            check_place(map, t->a, t->sector) == NO_ROOM_HERE ||
            check_place(map, t->b, t->sector) == NO_ROOM_HERE) return MAP_BAD_TARGET;
    }
    return MAP_OK;
}

enum MapResult map_check(const struct Map *const map)
{
    if (map->sector_count < 1) return MAP_LAST_ROOM;
    if (map->sector_count > MAX_SECTORS) return MAP_TOO_MANY_ROOMS;

    for (int n = 0; n < map->sector_count; n++) {
        const enum MapResult result = check_shape(&map->sectors[n]);
        if (result != MAP_OK) return result;
    }
    for (int n = 0; n < map->sector_count; n++) {
        for (int i = 0; i < map->sectors[n].wall_count; i++) {
            const int other = map->sectors[n].walls[i].neighbour;
            if (other == SOLID) continue;
            if (other < 0 || other >= map->sector_count) return MAP_BAD_PORTAL;
            const int j = matching_wall(map, n, i, other);
            if (j == NO_WALL || map->sectors[other].walls[j].neighbour != n) return MAP_BAD_PORTAL;
        }
    }

    const enum MapResult things = check_things(map);
    if (things != MAP_OK) return things;
    for (int i = 0; i < map->course_count; i++) {
        const struct Course *const course = &map->courses[i];
        if (course->room_count < 1) return MAP_BAD_COURSE;
        for (int n = 0; n < course->room_count; n++)
            if (course->rooms[n] < 0 || course->rooms[n] >= map->sector_count) return MAP_BAD_COURSE;
    }

    if (map->start_sector < 0 || map->start_sector >= map->sector_count) return MAP_START_OUTSIDE;
    const struct Sector *const s = &map->sectors[map->start_sector];
    for (int i = 0; i < s->wall_count; i++) {
        const float inside = inside_distance(s->walls[i].start, wall_end(s, i), map->start);
        if (!(inside >= START_MARGIN)) return MAP_START_OUTSIDE;
    }
    return MAP_OK;
}

void map_new(struct Map *const map)
{
    *map = (struct Map){
        .start_degrees = 90,
        .sector_count = 1,
        .sectors = { { 0, 6, { 210, 200, 180 }, 4, {
            { { -8,  8 }, SOLID }, { {  8,  8 }, SOLID },
            { {  8, -8 }, SOLID }, { { -8, -8 }, SOLID },
        } } },
    };
}

/* Map files are text, one thing per line:
     start <x> <y> <degrees> <room>
     guide                    (optional: show the strafe jumping trainer)
     item <what> <x> <y> <room> [seconds between spawns]   (see item_names)
     spawn <x> <y> <degrees> <room>
     teleport <x> <y> <room> <to x> <to y> <to room> <degrees>
     target <x> <y> <room> <x2> <y2> <speed>   (optional: walks between two places)
     course <name> <room> <room> ...   (optional: a timed run, see struct Course)
     room <floor> <ceiling> <red> <green> <blue>
     wall <x> <y> <solid, or number of the room behind it>
   Walls belong to the room above them. Rooms are numbered from 0 in file order. */
static enum MapResult read_course(struct Map *const map, const char *const text)
{
    if (map->course_count == MAX_COURSES) return MAP_FILE_BAD;
    struct Course *const course = &map->courses[map->course_count++];
    int at = 0, used = 0;
    if (sscanf(text, "%*s %15s%n", course->name, &at) != 1) return MAP_FILE_BAD;
    while (course->room_count < MAX_COURSE_ROOMS &&
           sscanf(text + at, "%d%n", &course->rooms[course->room_count], &used) == 1) {
        course->room_count++;
        at += used;
    }
    char extra[2];
    return sscanf(text + at, "%1s", extra) == 1 ? MAP_FILE_BAD : MAP_OK;
}

static enum MapResult read_line(struct Map *const map, const char *const text)
{
    char word[16] = "", extra[2] = "", target[16] = "";
    if (sscanf(text, "%15s", word) != 1 || word[0] == '#') return MAP_OK;

    if (strcmp(word, "start") == 0) {
        return sscanf(text, "%*s %f %f %d %d %1s", &map->start.x, &map->start.y,
                      &map->start_degrees, &map->start_sector, extra) == 4 ? MAP_OK : MAP_FILE_BAD;
    }
    if (strcmp(word, "guide") == 0) {
        map->guide = GUIDE_ON;
        return sscanf(text, "%*s %1s", extra) == 1 ? MAP_FILE_BAD : MAP_OK;
    }
    if (strcmp(word, "spawn") == 0) {
        if (map->spawn_count == MAX_SPAWNS) return MAP_TOO_MANY_SPAWNS;
        struct Spawn *const spawn = &map->spawns[map->spawn_count++];
        return sscanf(text, "%*s %f %f %d %d %1s", &spawn->at.x, &spawn->at.y, &spawn->degrees,
                      &spawn->sector, extra) == 4 ? MAP_OK : MAP_FILE_BAD;
    }
    if (strcmp(word, "teleport") == 0) {
        if (map->teleporter_count == MAX_TELEPORTERS) return MAP_TOO_MANY_TELEPORTERS;
        struct Teleporter *const t = &map->teleporters[map->teleporter_count++];
        return sscanf(text, "%*s %f %f %d %f %f %d %d %1s", &t->from.x, &t->from.y,
                      &t->from_sector, &t->to.x, &t->to.y, &t->to_sector, &t->degrees,
                      extra) == 7 ? MAP_OK : MAP_FILE_BAD;
    }
    if (strcmp(word, "item") == 0) {
        if (map->item_count == MAX_ITEMS) return MAP_TOO_MANY_ITEMS;
        struct Item *const item = &map->items[map->item_count++];
        const int read = sscanf(text, "%*s %15s %f %f %d %d %1s", target, &item->at.x,
                                &item->at.y, &item->sector, &item->seconds, extra);
        if (read != 4 && read != 5) return MAP_FILE_BAD;
        for (int i = 0; i < ITEM_COUNT; i++) {
            if (strcmp(target, item_names[i]) != 0) continue;
            item->kind = (enum ItemKind)i;
            return MAP_OK;
        }
        return MAP_FILE_BAD;
    }
    if (strcmp(word, "target") == 0) {
        if (map->target_count == MAX_TARGETS) return MAP_TOO_MANY_TARGETS;
        struct Target *const t = &map->targets[map->target_count++];
        return sscanf(text, "%*s %f %f %d %f %f %f %1s", &t->a.x, &t->a.y, &t->sector,
                      &t->b.x, &t->b.y, &t->speed, extra) == 6 ? MAP_OK : MAP_FILE_BAD;
    }
    if (strcmp(word, "course") == 0) return read_course(map, text);
    if (strcmp(word, "room") == 0) {
        if (map->sector_count == MAX_SECTORS) return MAP_TOO_MANY_ROOMS;
        struct Sector *const s = &map->sectors[map->sector_count++];
        int r, g, b;
        if (sscanf(text, "%*s %f %f %d %d %d %1s", &s->floor, &s->ceiling, &r, &g, &b, extra) != 5 ||
            r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) return MAP_FILE_BAD;
        s->colour = (struct Colour){ (unsigned char)r, (unsigned char)g, (unsigned char)b };
        return MAP_OK;
    }
    if (strcmp(word, "wall") == 0 && map->sector_count > 0) {
        struct Sector *const s = &map->sectors[map->sector_count - 1];
        if (s->wall_count == MAX_WALLS) return MAP_TOO_MANY_CORNERS;
        struct Wall *const w = &s->walls[s->wall_count++];
        if (sscanf(text, "%*s %f %f %15s %1s", &w->start.x, &w->start.y, target, extra) != 3)
            return MAP_FILE_BAD;
        if (strcmp(target, "solid") == 0) {
            w->neighbour = SOLID;
            return MAP_OK;
        }
        return sscanf(target, "%d%1s", &w->neighbour, extra) == 1 && w->neighbour >= 0
             ? MAP_OK : MAP_FILE_BAD;
    }
    return MAP_FILE_BAD;
}

enum MapResult map_load(struct Map *const map, const char *const path, int *const line)
{
    *line = 0;
    *map = (struct Map){ 0 };
    FILE *const f = fopen(path, "r");
    if (!f) return errno == ENOENT ? MAP_FILE_MISSING : MAP_FILE_BAD;

    char text[1024];
    enum MapResult result = MAP_OK;
    while (result == MAP_OK && fgets(text, sizeof text, f)) {
        ++*line;
        result = read_line(map, text);
    }
    if (result == MAP_OK && ferror(f)) result = MAP_FILE_BAD;
    fclose(f);
    if (result != MAP_OK) return result;

    *line = 0;
    return map_check(map);
}

enum MapResult map_save(const struct Map *const map, const char *const path)
{
    /* Write a new file, then swap it in, so a failed save can't ruin the old one. */
    char temporary[1100];
    const int length = snprintf(temporary, sizeof temporary, "%s.new", path);
    if (length < 0 || length >= (int)sizeof temporary) return MAP_NOT_SAVED;
    FILE *const f = fopen(temporary, "w");
    if (!f) return MAP_NOT_SAVED;

    fprintf(f, "start %.7g %.7g %d %d\n", map->start.x, map->start.y,
            map->start_degrees, map->start_sector);
    if (map->guide == GUIDE_ON) fprintf(f, "guide\n");
    for (int i = 0; i < map->spawn_count; i++) {
        const struct Spawn *const spawn = &map->spawns[i];
        fprintf(f, "spawn %.7g %.7g %d %d\n", spawn->at.x, spawn->at.y, spawn->degrees,
                spawn->sector);
    }
    for (int i = 0; i < map->teleporter_count; i++) {
        const struct Teleporter *const t = &map->teleporters[i];
        fprintf(f, "teleport %.7g %.7g %d %.7g %.7g %d %d\n", t->from.x, t->from.y,
                t->from_sector, t->to.x, t->to.y, t->to_sector, t->degrees);
    }
    for (int i = 0; i < map->item_count; i++) {
        const struct Item *const item = &map->items[i];
        fprintf(f, "item %s %.7g %.7g %d", item_names[item->kind], item->at.x, item->at.y,
                item->sector);
        if (item->seconds > 0) fprintf(f, " %d", item->seconds);
        fprintf(f, "\n");
    }
    for (int i = 0; i < map->target_count; i++) {
        const struct Target *const t = &map->targets[i];
        fprintf(f, "target %.7g %.7g %d %.7g %.7g %.7g\n", t->a.x, t->a.y, t->sector,
                t->b.x, t->b.y, t->speed);
    }
    for (int i = 0; i < map->course_count; i++) {
        const struct Course *const course = &map->courses[i];
        fprintf(f, "course %s", course->name);
        for (int n = 0; n < course->room_count; n++) fprintf(f, " %d", course->rooms[n]);
        fprintf(f, "\n");
    }
    for (int n = 0; n < map->sector_count; n++) {
        const struct Sector *const s = &map->sectors[n];
        fprintf(f, "\n# room %d\nroom %.7g %.7g %d %d %d\n", n, s->floor, s->ceiling,
                s->colour.r, s->colour.g, s->colour.b);
        for (int i = 0; i < s->wall_count; i++) {
            const struct Wall *const w = &s->walls[i];
            fprintf(f, "wall %.7g %.7g ", w->start.x, w->start.y);
            if (w->neighbour == SOLID) fprintf(f, "solid\n");
            else                       fprintf(f, "%d\n", w->neighbour);
        }
    }

    const int write_error = ferror(f);
    if (fclose(f) != 0 || write_error || rename(temporary, path) != 0) {
        remove(temporary);
        return MAP_NOT_SAVED;
    }
    return MAP_OK;
}
