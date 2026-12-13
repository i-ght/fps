#include "render.h"

#include <math.h>

/* Real 3D, without a depth buffer. A convex room can be drawn in any order, as
   none of its walls hide each other. So: draw the room, then draw each room
   behind it on top, cut to the shape of the doorway. Repeat from there. */

enum { MAX_PORTAL_DEPTH = 64, MAX_POINTS = 96 };

static const float FOCAL       = SCREEN_W / 2.0f; /* at 90 degrees, without zoom */
static const float EDGE_MARGIN = 0.01f;  /* draw slightly past the screen edges */
static const float OVERLAP     = 0.001f; /* half a pixel, so doorways have no seams */

static const struct Colour CEILING_COLOUR = { 70, 70, 75 };
static const struct Colour FLOOR_COLOUR   = { 35, 50, 90 };
static const struct Colour HEALTH_HIT     = { 255, 255, 255 };
static const struct Colour SHIELD_HIT     = { 90, 220, 255 };
static const struct Colour GRENADE_COLOUR = { 90, 200, 90 };
static const struct Colour ROCKET_COLOUR  = { 255, 150, 60 };
static const struct Colour BLAST_COLOUR   = { 255, 170, 70 };
static const struct Colour PART_COLOURS[PART_COUNT] = {
    [BODY] = { 225, 60, 130 }, [HEAD] = { 255, 215, 70 },
};
static const struct Colour FIGHTER_COLOURS[PART_COUNT] = {
    [BODY] = { 235, 95, 40 }, [HEAD] = { 255, 235, 190 },
};
static const struct Colour TELEPORT_COLOUR = { 190, 110, 255 };
static const struct Colour ITEM_COLOURS[ITEM_COUNT] = {
    [ITEM_SNIPER] = { 150, 255, 120 }, [ITEM_LIGHTNING] = { 120, 190, 255 },
    [ITEM_ROCKETS] = { 255, 130, 50 }, [ITEM_GRENADES] = { 90, 200, 90 },
    [ITEM_HEALTH] = { 255, 255, 255 }, [ITEM_OVERSHIELD] = { 255, 80, 80 },
    [ITEM_CAMO] = { 60, 90, 255 },
};

enum { HURT_TICKS = TICK_RATE / 10, BLAST_TICKS = TICK_RATE / 3 };
struct BeamStyle { struct Colour colour; float ticks, width; };
static const struct BeamStyle BEAMS[WEAPON_COUNT] = { /* width is half, in metres */
    [PISTOL]    = { { 255, 230, 160 }, TICK_RATE / 12.0f, 0.004f },
    [SNIPER]    = { { 150, 255, 120 }, TICK_RATE / 2.0f, 0.006f },
    [LIGHTNING] = { { 150, 210, 255 }, TICK_RATE / 12.0f, 0.02f },
};
static const float BEAM_PIXELS = 0.8f;  /* half, but never thinner than this on screen */
static const float BEAM_START = 1.0f;   /* metres in front of the eye */
static const float GUN_RIGHT = 0.15f, GUN_DOWN = 0.2f; /* where the beam leaves, from the eye */
static const float ITEM_RADIUS = 0.28f;

/* Things standing in rooms, as opposed to walls. */
enum ThingKind { THING_BODY, THING_WAY_IN, THING_WAY_OUT, THING_STAND, THING_ITEM, THING_PROJECTILE, THING_BLAST };
struct Thing { enum ThingKind kind; int index, sector; float distance; };
enum {
    MAX_THINGS = MAX_FIGHTERS * MAX_TOUCHING + MAX_TARGETS + 2 * MAX_TELEPORTERS + 2 * MAX_ITEMS +
                 MAX_PROJECTILES + MAX_BLASTS
};

/* Seen from the eye: x = right, y = up, z = straight ahead. */
struct Vec3 { float x, y, z; };

/* A flat convex shape. Each edge, from point i to the next, also has the plane
   through it and the eye, as the direction pointing inwards. Together those
   planes enclose everything you can see through the shape. */
struct Shape {
    int count;
    struct Vec3 points[MAX_POINTS];
    struct Vec3 planes[MAX_POINTS];
};

struct Camera {
    SDL_Renderer *const renderer;
    const struct Map *const map;
    const struct Fight *const fight;
    const float time;
    const float focal;
    const struct Vec2 pos;
    const float eye; /* height */
    const struct Vec2 turn, tilt; /* cosine and sine of angle and pitch */
    struct Thing things[MAX_THINGS]; /* farthest first */
    int thing_count;
};

static float dot(const struct Vec3 a, const struct Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static struct Vec3 to_view(const struct Camera *const c, const struct Vec2 at, const float height)
{
    const float dx = at.x - c->pos.x, dy = at.y - c->pos.y, up = height - c->eye;
    const float ahead = c->turn.x * dx + c->turn.y * dy;
    return (struct Vec3){ c->turn.y * dx - c->turn.x * dy,
                          c->tilt.x * up - c->tilt.y * ahead,
                          c->tilt.x * ahead + c->tilt.y * up };
}

/* Cut off the part of a shape outside a plane. away = how far inside it the eye is. */
static struct Shape cut(const struct Shape *const s, const struct Vec3 plane, const float away)
{
    struct Shape out;
    out.count = 0;
    for (int i = 0; i < s->count; i++) {
        const struct Vec3 a = s->points[i], b = s->points[(i + 1) % s->count];
        const float da = dot(plane, a) + away, db = dot(plane, b) + away;
        if (out.count + 2 > MAX_POINTS) break;
        if (da >= 0) {
            out.points[out.count] = a;
            out.planes[out.count++] = s->planes[i];
        }
        if ((da >= 0) != (db >= 0)) {
            /* Always measure from the inside end. The surface next to this one has
               the same edge the other way round, and must get the exact same point. */
            const struct Vec3 in = da >= 0 ? a : b, off = da >= 0 ? b : a;
            const float d_in = da >= 0 ? da : db, d_off = da >= 0 ? db : da;
            const float t = d_in / (d_in - d_off);
            out.points[out.count] = (struct Vec3){ in.x + (off.x - in.x) * t,
                                                   in.y + (off.y - in.y) * t,
                                                   in.z + (off.z - in.z) * t };
            /* Leaving: the new edge runs along the cut. Entering: along the old edge. */
            out.planes[out.count++] = da >= 0 ? plane : s->planes[i];
        }
    }
    return out;
}

/* The part of a shape visible through a window. Fewer than 3 points = nothing. */
static struct Shape cut_to_window(const struct Shape *const s, const struct Shape *const window)
{
    struct Shape out = *s;
    for (int i = 0; i < window->count && out.count >= 3; i++) out = cut(&out, window->planes[i], 0);
    return out;
}

static void draw_shape(const struct Camera *const c, const struct Shape *const s,
                       const struct Shape *const window, const struct Colour colour,
                       const float opacity)
{
    const struct Shape visible = cut_to_window(s, window);
    if (visible.count < 3) return;

    SDL_Vertex corners[MAX_POINTS];
    int triangles[MAX_POINTS * 3];
    int count = 0;
    for (int i = 0; i < visible.count; i++) {
        const struct Vec3 p = visible.points[i];
        if (p.z <= 0) return;
        /* Perspective: farther away = smaller. */
        corners[i] = (SDL_Vertex){
            .position = { SCREEN_W / 2.0f + p.x / p.z * c->focal,
                          SCREEN_H / 2.0f - p.y / p.z * c->focal },
            .color = { (float)colour.r / 255, (float)colour.g / 255, (float)colour.b / 255,
                       opacity },
        };
        if (i < 2) continue;
        triangles[count++] = 0;
        triangles[count++] = i - 1;
        triangles[count++] = i;
    }
    SDL_RenderGeometry(c->renderer, NULL, corners, visible.count, triangles, count);
}

/* An upright rectangle above the line a-b. */
static struct Shape upright(const struct Camera *const c, const struct Vec2 a, const struct Vec2 b,
                            const float low, const float high)
{
    return (struct Shape){ .count = 4, .points = {
        to_view(c, a, low), to_view(c, a, high), to_view(c, b, high), to_view(c, b, low),
    } };
}

/* A sector's floor or ceiling. */
static struct Shape level(const struct Camera *const c, const struct Sector *const s,
                          const float height)
{
    struct Shape out = { .count = s->wall_count };
    for (int i = 0; i < s->wall_count; i++) out.points[i] = to_view(c, s->walls[i].start, height);
    return out;
}

/* Work out the planes of a doorway, so it can be used as a window. The points
   must run clockwise as seen from the eye. */
static void make_window(const struct Camera *const c, struct Shape *const s)
{
    for (int i = 0; i < s->count; i++) {
        const struct Vec3 a = s->points[i], b = s->points[(i + 1) % s->count];
        const struct Vec3 n = { b.y * a.z - b.z * a.y, b.z * a.x - b.x * a.z,
                                b.x * a.y - b.y * a.x };
        const float length = sqrtf(dot(n, n));
        s->planes[i] = length > 0
            ? (struct Vec3){ n.x / length, n.y / length, n.z / length + OVERLAP * FOCAL / c->focal }
            : (struct Vec3){ 0, 0, 1 };
    }
}

/* Walls facing different ways get different brightness, so corners show. */
static struct Colour wall_colour(const struct Colour c, const struct Vec2 a, const struct Vec2 b)
{
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float light = 0.8f + (0.15f * dx + 0.05f * dy) / sqrtf(dx * dx + dy * dy);
    return (struct Colour){ (unsigned char)((float)c.r * light),
                            (unsigned char)((float)c.g * light),
                            (unsigned char)((float)c.b * light) };
}

/* The part of a body that is inside a room. The rest is drawn with the next room. */
static struct Shape cut_to_room(const struct Camera *const c, const struct Shape *const shape,
                                const int sector)
{
    const struct Sector *const s = &c->map->sectors[sector];
    struct Shape out = *shape;
    for (int i = 0; i < s->wall_count && out.count >= 3; i++) {
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        const float length = hypotf(b.x - a.x, b.y - a.y);
        const struct Vec2 in = { (b.y - a.y) / length, (a.x - b.x) / length };
        const float ahead = c->turn.x * in.x + c->turn.y * in.y;
        const struct Vec3 plane = { c->turn.y * in.x - c->turn.x * in.y, -c->tilt.y * ahead,
                                    c->tilt.x * ahead };
        out = cut(&out, plane, inside_distance(a, b, c->pos));
    }
    return out;
}

/* An upright eight-sided shape, or the part of it in one room. */
static void draw_post(const struct Camera *const c, const struct Shape *const window,
                      const int room,
                      const struct Vec2 at, const float radius, const float low, const float high,
                      const struct Colour colour, const float opacity)
{
    struct Shape top = { .count = BODY_SIDES }, bottom = { .count = BODY_SIDES };
    for (int i = 0; i < BODY_SIDES; i++) {
        const struct Vec2 a = side_corner(at, radius, i), b = side_corner(at, radius, i + 1);
        top.points[i] = to_view(c, a, high);
        bottom.points[i] = to_view(c, a, low);
        if (inside_distance(a, b, c->pos) >= 0) continue; /* the far side */
        const struct Shape whole = upright(c, a, b, low, high);
        const struct Shape side = cut_to_room(c, &whole, room);
        if (side.count >= 3) draw_shape(c, &side, window, wall_colour(colour, b, a), opacity);
    }
    const struct Shape top_part = cut_to_room(c, &top, room), bottom_part = cut_to_room(c, &bottom, room);
    if (c->eye > high && top_part.count >= 3) draw_shape(c, &top_part, window, colour, opacity);
    if (c->eye < low && bottom_part.count >= 3) draw_shape(c, &bottom_part, window, colour, opacity);
}

/* A flat circle that always faces the eye. */
static void draw_disc(const struct Camera *const c, const struct Shape *const window,
                      const struct Vec2 at, const float height, const float radius,
                      const struct Colour colour, const float opacity)
{
    const struct Vec3 middle = to_view(c, at, height);
    struct Shape disc = { .count = 2 * BODY_SIDES };
    for (int i = 0; i < disc.count; i++) {
        const float angle = (float)i * acosf(-1) / BODY_SIDES;
        disc.points[i] = (struct Vec3){ middle.x + cosf(angle) * radius,
                                        middle.y + sinf(angle) * radius, middle.z };
    }
    draw_shape(c, &disc, window, colour, opacity);
}

/* A fighter or a target. */
static void draw_body(const struct Camera *const c, const struct Shape *const window, const int room,
                      const int body)
{
    const struct Place place = body_place(c->fight, c->map, body, c->time);
    const struct Body *const state = body_state(c->fight, body);
    const int hurt = state->hurt_tick > 0 && c->fight->ticks - state->hurt_tick < HURT_TICKS;
    const struct Colour flash = state->hurt == HURT_SHIELD || state->hurt == HURT_SHIELD_BROKE
                              ? SHIELD_HIT : HEALTH_HIT;
    const struct Colour *const colours = body < FIRST_TARGET ? FIGHTER_COLOURS : PART_COLOURS;
    const float opacity = body < FIRST_TARGET ? fighter_visibility(&c->fight->fighters[body]) : 1;

    /* Far part first: from above the neck that is the body. */
    const enum Part first = c->eye > place.feet + part_shapes[HEAD].low ? BODY : HEAD;
    const enum Part order[PART_COUNT] = { first, first == BODY ? HEAD : BODY };
    for (int k = 0; k < PART_COUNT; k++) {
        const struct PartShape *const shape = &part_shapes[order[k]];
        draw_post(c, window, room, place.at, shape->radius, place.feet + shape->low,
                  place.feet + shape->high, hurt ? flash : colours[order[k]], opacity);
    }
}

/* A glowing ring to step on, or a dim one where you come out. */
static void draw_teleporter(const struct Camera *const c, const struct Shape *const window,
                            const int room, const struct Vec2 at, const float floor,
                            const float height)
{
    draw_post(c, window, room, at, 0.75f, floor, floor + 0.04f, TELEPORT_COLOUR, 0.7f);
    if (height == 0) return;
    const float pulse = 0.22f + 0.08f * sinf(c->time / TICK_RATE * 5);
    draw_post(c, window, room, at, 0.6f, floor + 0.04f, floor + height, TELEPORT_COLOUR, pulse);
}

/* Grenades lie about one by one, so they are small. */
static float item_size(const enum ItemKind kind) { return kind == ITEM_GRENADES ? 0.45f : 1; }

static void draw_thing(const struct Camera *const c, const struct Shape *const window,
                       const struct Thing *const thing)
{
    const struct Fight *const f = c->fight;
    const int i = thing->index;
    const float floor = c->map->sectors[thing->sector].floor;
    switch (thing->kind) {
    case THING_BODY:
        draw_body(c, window, thing->sector, i);
        break;
    case THING_WAY_IN:
        draw_teleporter(c, window, thing->sector, c->map->teleporters[i].from, floor, 2.2f);
        break;
    case THING_WAY_OUT:
        draw_teleporter(c, window, thing->sector, c->map->teleporters[i].to, floor, 0);
        break;
    case THING_STAND: /* marks where an item belongs, even when it's gone */
        draw_post(c, window, thing->sector, c->map->items[i].at,
                  ITEM_RADIUS * 1.5f * item_size(c->map->items[i].kind), floor,
                  floor + 0.05f, ITEM_COLOURS[c->map->items[i].kind], 0.6f);
        break;
    case THING_ITEM: {
        const struct Projectile *const p = &f->loose[i];
        const float t = fminf(fmaxf(c->time - (float)(f->ticks - 1), 0), 1);
        const struct Vec2 at = { p->was.x + (p->pos.x - p->was.x) * t,
                                 p->was.y + (p->pos.y - p->was.y) * t };
        const float low = p->z_was + (p->z - p->z_was) * t + 0.43f
                        + 0.06f * sinf(c->time / TICK_RATE * 3);
        const float size = item_size(c->map->items[i].kind);
        draw_post(c, window, thing->sector, at, ITEM_RADIUS * size, low, low + 0.5f * size,
                  ITEM_COLOURS[c->map->items[i].kind], 1);
        break;
    }
    case THING_PROJECTILE: {
        const struct Projectile *const p = &f->projectiles[i];
        const float t = fminf(fmaxf(c->time - (float)(f->ticks - 1), 0), 1);
        const struct Vec2 at = { p->was.x + (p->pos.x - p->was.x) * t,
                                 p->was.y + (p->pos.y - p->was.y) * t };
        draw_disc(c, window, at, p->z_was + (p->z - p->z_was) * t + 0.08f,
                  p->kind == ROCKET ? 0.14f : 0.1f,
                  p->kind == ROCKET ? ROCKET_COLOUR : GRENADE_COLOUR, 1);
        break;
    }
    case THING_BLAST: {
        const struct Blast *const b = &f->blasts[i];
        const float age = (float)(f->ticks - b->tick) / BLAST_TICKS;
        draw_disc(c, window, b->pos, b->z, b->radius * (0.3f + 0.5f * age), BLAST_COLOUR,
                  0.8f * (1 - age));
        break;
    }
    }
}

/* A place on the drawn beam. It starts at the gun and ends exactly where you aimed. */
static struct Vec3 beam_point(const struct Camera *const c, const struct Shot *const s,
                              const float distance)
{
    const struct Vec2 d = s->line.direction, at = line_at(&s->line, distance);
    const float gun = 1 - distance / s->path.length; /* 1 at the gun, 0 at the end */
    const float flat = fmaxf(hypotf(d.x, d.y), 0.001f);
    return to_view(c, (struct Vec2){ at.x + d.y / flat * GUN_RIGHT * gun,
                                     at.y - d.x / flat * GUN_RIGHT * gun },
                   s->line.height + s->line.climb * distance - GUN_DOWN * gun);
}

static void draw_beam(const struct Camera *const c, const int sector,
                      const struct Shape *const window, const struct Fighter *const fighter)
{
    const struct Shot *const s = &fighter->shot;
    const struct BeamStyle *const style = &BEAMS[s->weapon];
    const float age = (float)(c->fight->ticks - fighter->shot_tick);
    if (s->path.piece_count == 0 || age >= style->ticks) return;

    for (int i = 0; i < s->path.piece_count; i++) {
        const struct Piece *const piece = &s->path.pieces[i];
        const float from = fmaxf(piece->from, BEAM_START), to = piece->to;
        if (piece->sector != sector || from >= to) continue;
        const struct Vec3 a = beam_point(c, s, from), b = beam_point(c, s, to);

        /* A flat strip that always faces the eye. */
        const struct Vec3 n = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
                                a.x * b.y - a.y * b.x };
        const float length = sqrtf(dot(n, n));
        if (length == 0) continue;
        const float wa = fmaxf(style->width, a.z * BEAM_PIXELS / c->focal) / length;
        const float wb = fmaxf(style->width, b.z * BEAM_PIXELS / c->focal) / length;
        const struct Shape strip = { .count = 4, .points = {
            { a.x - n.x * wa, a.y - n.y * wa, a.z - n.z * wa },
            { a.x + n.x * wa, a.y + n.y * wa, a.z + n.z * wa },
            { b.x + n.x * wb, b.y + n.y * wb, b.z + n.z * wb },
            { b.x - n.x * wb, b.y - n.y * wb, b.z - n.z * wb },
        } };
        draw_shape(c, &strip, window, style->colour, 1 - age / style->ticks);
    }
}

/* Draw what can be seen of a sector through a window, then the rooms behind it. */
static void draw_sector(const struct Camera *const c, const int sector,
                        const struct Shape *const window, const int depth)
{
    if (depth >= MAX_PORTAL_DEPTH) return;
    const struct Sector *const s = &c->map->sectors[sector];

    if (c->eye > s->floor) {
        const struct Shape floor = level(c, s, s->floor);
        draw_shape(c, &floor, window, FLOOR_COLOUR, 1);
    }
    if (c->eye < s->ceiling) {
        const struct Shape ceiling = level(c, s, s->ceiling);
        draw_shape(c, &ceiling, window, CEILING_COLOUR, 1);
    }
    for (int i = 0; i < s->wall_count; i++) {
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        if (inside_distance(a, b, c->pos) <= 0) continue; /* facing away */
        const struct Shape wall = upright(c, a, b, s->floor, s->ceiling);
        draw_shape(c, &wall, window, wall_colour(s->colour, a, b), 1);
    }

    /* Doorways are drawn as whole walls above. Now open them up. */
    for (int i = 0; i < s->wall_count; i++) {
        if (s->walls[i].neighbour == SOLID) continue;
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        const struct Sector *const n = &c->map->sectors[s->walls[i].neighbour];
        const float low = fmaxf(s->floor, n->floor), high = fminf(s->ceiling, n->ceiling);
        if (low >= high || inside_distance(a, b, c->pos) <= 0) continue;

        struct Shape doorway = upright(c, a, b, low, high);
        make_window(c, &doorway);
        const struct Shape opening = cut_to_window(&doorway, window);
        if (opening.count >= 3) draw_sector(c, s->walls[i].neighbour, &opening, depth + 1);
    }

    /* Things standing in this room are in front of its walls and doorways. */
    for (int i = 0; i < c->thing_count; i++)
        if (c->things[i].sector == sector) draw_thing(c, window, &c->things[i]);
    for (int i = 0; i < MAX_FIGHTERS; i++) draw_beam(c, sector, window, &c->fight->fighters[i]);
}

enum { MAP_SIZE = 160, MAP_MID = MAP_SIZE / 2 }; /* pixels */
static const float MAP_ZOOM = 4;                /* pixels per metre */

/* Outline of one sector: walls yellow, portals red. */
static void draw_map_sector(SDL_Renderer *const r, const struct Player *const p,
                            const struct Sector *const s, const float light)
{
    for (int i = 0; i < s->wall_count; i++) {
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        const float green = s->walls[i].neighbour == SOLID ? 0.85f : 0.15f;
        SDL_SetRenderDrawColorFloat(r, light, green * light, 0, 1);
        SDL_RenderLine(r, MAP_MID + (a.x - p->pos.x) * MAP_ZOOM, MAP_MID - (a.y - p->pos.y) * MAP_ZOOM,
                          MAP_MID + (b.x - p->pos.x) * MAP_ZOOM, MAP_MID - (b.y - p->pos.y) * MAP_ZOOM);
    }
}

/* Top-down view in the corner: north up, player in the middle. Rooms can share
   the same spot, so the player's room is drawn last and brightest, and the
   player's dot has that room's colour. */
static void draw_map(SDL_Renderer *const r, const struct Map *const map,
                     const struct Player *const p)
{
    const SDL_Rect box = { 10, 10, MAP_SIZE, MAP_SIZE };
    const struct Sector *const here = &map->sectors[p->sector];

    SDL_SetRenderViewport(r, &box);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderFillRect(r, NULL);

    for (int n = 0; n < map->sector_count; n++) draw_map_sector(r, p, &map->sectors[n], 0.45f);
    draw_map_sector(r, p, here, 1);

    const SDL_FRect dot = { MAP_MID - 3, MAP_MID - 3, 7, 7 };
    SDL_SetRenderDrawColor(r, here->colour.r, here->colour.g, here->colour.b, 255);
    SDL_RenderFillRect(r, &dot);
    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    SDL_RenderLine(r, MAP_MID, MAP_MID, MAP_MID + cosf(p->angle) * 12, MAP_MID - sinf(p->angle) * 12);
    SDL_SetRenderViewport(r, NULL);
}

void draw_text(SDL_Renderer *const r, const float y, const char *const text)
{
    const float scale = 2, width = (float)SDL_strlen(text) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    SDL_SetRenderScale(r, scale, scale);
    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    SDL_RenderDebugText(r, (SCREEN_W / scale - width) / 2, y / scale, text);
    SDL_SetRenderScale(r, 1, 1);
}

static void draw_speed(SDL_Renderer *const r, const struct Player *const p)
{
    char text[32];
    SDL_snprintf(text, sizeof text, "%.1f m/s", hypotf(p->velocity.x, p->velocity.y));
    draw_text(r, SCREEN_H - 40, text);
}

static void add_thing(struct Camera *const c, const enum ThingKind kind, const int index,
                      const int sector, const struct Vec2 at)
{
    const float distance = hypotf(at.x - c->pos.x, at.y - c->pos.y);
    int n = c->thing_count++;
    for (; n > 0 && c->things[n - 1].distance < distance; n--) c->things[n] = c->things[n - 1];
    c->things[n] = (struct Thing){ kind, index, sector, distance };
}

static void gather_things(struct Camera *const c)
{
    const struct Fight *const f = c->fight;
    for (int body = 0; body < FIRST_TARGET + c->map->target_count; body++) {
        if (body == ME || body_state(f, body)->respawn > 0) continue;
        if (body < FIRST_TARGET && f->fighters[body].present == ABSENT) continue;
        /* In a doorway, a body is drawn once in each room. */
        const struct Place place = body_place(f, c->map, body, c->time);
        const int rooms = body < FIRST_TARGET ? place.touching_count : 1;
        for (int n = 0; n < rooms; n++) add_thing(c, THING_BODY, body, place.touching[n], place.at);
    }
    for (int i = 0; i < c->map->teleporter_count; i++) {
        const struct Teleporter *const t = &c->map->teleporters[i];
        add_thing(c, THING_WAY_IN, i, t->from_sector, t->from);
        add_thing(c, THING_WAY_OUT, i, t->to_sector, t->to);
    }
    for (int i = 0; i < c->map->item_count; i++) {
        add_thing(c, THING_STAND, i, c->map->items[i].sector, c->map->items[i].at);
        if (f->items[i] == 0) add_thing(c, THING_ITEM, i, f->loose[i].sector, f->loose[i].pos);
    }
    for (int i = 0; i < MAX_PROJECTILES; i++)
        if (f->projectiles[i].kind != NO_PROJECTILE)
            add_thing(c, THING_PROJECTILE, i, f->projectiles[i].sector, f->projectiles[i].pos);
    for (int i = 0; i < MAX_BLASTS && i < f->blast_count; i++)
        if (f->ticks - f->blasts[i].tick < BLAST_TICKS)
            add_thing(c, THING_BLAST, i, f->blasts[i].sector, f->blasts[i].pos);
}

void draw(SDL_Renderer *const r, const struct Scene *const scene)
{
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);

    const struct Player *const p = scene->player;
    struct Camera camera = {
        .renderer = r, .map = scene->map, .fight = scene->fight, .time = scene->time,
        .focal = FOCAL / tanf(scene->fov / 2 * acosf(-1) / 180) * scene->zoom,
        .pos = p->pos,
        .eye = eye_height(scene->map, p),
        .turn = { cosf(p->angle), sinf(p->angle) },
        .tilt = { cosf(p->pitch), sinf(p->pitch) },
    };
    gather_things(&camera);

    /* The first window is the screen itself. Only its planes are used. */
    const float side = SCREEN_W / 2.0f / camera.focal + EDGE_MARGIN;
    const float top = SCREEN_H / 2.0f / camera.focal + EDGE_MARGIN;
    const struct Shape screen = { .count = 4, .planes = {
        { 1, 0, side }, { -1, 0, side }, { 0, 1, top }, { 0, -1, top },
    } };
    draw_sector(&camera, p->sector, &screen, 0);
    draw_map(r, scene->map, p);
    draw_speed(r, p);
}
