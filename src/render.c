#include "render.h"

#include <math.h>

/* Real 3D, without a depth buffer. A convex room can be drawn in any order, as
   none of its walls hide each other. So: draw the room, then draw each room
   behind it on top, cut to the shape of the doorway. Repeat from there. */

enum { MAX_PORTAL_DEPTH = 64, MAX_POINTS = 96 };

static const float FOCAL       = SCREEN_W / 2.0f; /* 90 degree view, before zoom */
static const float EDGE_MARGIN = 0.01f;  /* draw slightly past the screen edges */
static const float OVERLAP     = 0.001f; /* half a pixel, so doorways have no seams */

static const struct Colour CEILING_COLOUR = { 70, 70, 75 };
static const struct Colour FLOOR_COLOUR   = { 35, 50, 90 };
static const struct Colour BEAM_COLOUR    = { 150, 255, 120 };
static const struct Colour HURT_COLOUR    = { 255, 255, 255 };
static const struct Colour PART_COLOURS[PART_COUNT] = {
    [BODY] = { 225, 60, 130 }, [HEAD] = { 255, 215, 70 },
};

enum { BEAM_TICKS = TICK_RATE / 2, HURT_TICKS = TICK_RATE / 10 };
static const float BEAM_WIDTH = 0.006f; /* half, metres */
static const float BEAM_PIXELS = 0.8f;  /* half, but never thinner than this on screen */
static const float BEAM_START = 1.0f;   /* metres in front of the eye */
static const float GUN_RIGHT = 0.15f, GUN_DOWN = 0.2f; /* where the beam leaves, from the eye */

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
    int targets[MAX_TARGETS];     /* farthest first */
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

/* Cut off the part of a shape outside a plane through the eye. */
static struct Shape cut(const struct Shape *const s, const struct Vec3 plane)
{
    struct Shape out;
    out.count = 0;
    for (int i = 0; i < s->count; i++) {
        const struct Vec3 a = s->points[i], b = s->points[(i + 1) % s->count];
        const float da = dot(plane, a), db = dot(plane, b);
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
    for (int i = 0; i < window->count && out.count >= 3; i++) out = cut(&out, window->planes[i]);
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

static void draw_part(const struct Camera *const c, const struct Shape *const window,
                      const enum Part part, const struct Vec2 at, const float floor,
                      const struct Colour colour)
{
    const float low = floor + part_shapes[part].low, high = floor + part_shapes[part].high;
    struct Shape top = { .count = TARGET_SIDES }, bottom = { .count = TARGET_SIDES };
    for (int i = 0; i < TARGET_SIDES; i++) {
        const struct Vec2 a = part_corner(part, at, i), b = part_corner(part, at, i + 1);
        top.points[i] = to_view(c, a, high);
        bottom.points[i] = to_view(c, a, low);
        if (inside_distance(a, b, c->pos) >= 0) continue; /* the far side */
        const struct Shape side = upright(c, a, b, low, high);
        draw_shape(c, &side, window, wall_colour(colour, b, a), 1);
    }
    if (c->eye > high) draw_shape(c, &top, window, colour, 1);
    if (c->eye < low) draw_shape(c, &bottom, window, colour, 1);
}

static void draw_targets(const struct Camera *const c, const int sector,
                         const struct Shape *const window)
{
    const struct Fight *const f = c->fight;
    const float floor = c->map->sectors[sector].floor;
    for (int n = 0; n < c->map->target_count; n++) {
        const int i = c->targets[n];
        if (c->map->targets[i].sector != sector || f->targets[i].respawn > 0) continue;
        const struct Vec2 at = target_position(&c->map->targets[i], c->time);
        const enum Hit hurt = f->shots > 0 && f->shot.target == i &&
                              f->ticks - f->shot_tick < HURT_TICKS ? f->shot.hit : HIT_NOTHING;

        /* Far part first: from above the neck that is the body. */
        const enum Part first = c->eye > floor + part_shapes[HEAD].low ? BODY : HEAD;
        const enum Part order[PART_COUNT] = { first, first == BODY ? HEAD : BODY };
        for (int k = 0; k < PART_COUNT; k++)
            draw_part(c, window, order[k], at, floor,
                      hurt == HIT_NOTHING ? PART_COLOURS[order[k]] : HURT_COLOUR);
    }
}

/* A place on the drawn beam. It starts at the gun and ends exactly where you aimed. */
static struct Vec3 beam_point(const struct Camera *const c, const struct Shot *const s,
                              const float distance)
{
    const float gun = 1 - distance / s->length; /* 1 at the gun, 0 at the end */
    const float flat = fmaxf(hypotf(s->direction.x, s->direction.y), 0.001f);
    const struct Vec2 at = {
        s->eye.x + s->direction.x * distance + s->direction.y / flat * GUN_RIGHT * gun,
        s->eye.y + s->direction.y * distance - s->direction.x / flat * GUN_RIGHT * gun,
    };
    return to_view(c, at, s->eye_height + s->climb * distance - GUN_DOWN * gun);
}

static void draw_beam(const struct Camera *const c, const int sector,
                      const struct Shape *const window)
{
    const struct Shot *const s = &c->fight->shot;
    const int age = c->fight->ticks - c->fight->shot_tick;
    if (c->fight->shots == 0 || age >= BEAM_TICKS) return;

    for (int i = 0; i < s->piece_count; i++) {
        const float from = fmaxf(s->pieces[i].from, BEAM_START), to = s->pieces[i].to;
        if (s->pieces[i].sector != sector || from >= to) continue;
        const struct Vec3 a = beam_point(c, s, from), b = beam_point(c, s, to);

        /* A flat strip that always faces the eye. */
        const struct Vec3 n = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
                                a.x * b.y - a.y * b.x };
        const float length = sqrtf(dot(n, n));
        if (length == 0) continue;
        const float wa = fmaxf(BEAM_WIDTH, a.z * BEAM_PIXELS / c->focal) / length;
        const float wb = fmaxf(BEAM_WIDTH, b.z * BEAM_PIXELS / c->focal) / length;
        const struct Shape strip = { .count = 4, .points = {
            { a.x - n.x * wa, a.y - n.y * wa, a.z - n.z * wa },
            { a.x + n.x * wa, a.y + n.y * wa, a.z + n.z * wa },
            { b.x + n.x * wb, b.y + n.y * wb, b.z + n.z * wb },
            { b.x - n.x * wb, b.y - n.y * wb, b.z - n.z * wb },
        } };
        draw_shape(c, &strip, window, BEAM_COLOUR, 1 - (float)age / BEAM_TICKS);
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
    draw_targets(c, sector, window);
    draw_beam(c, sector, window);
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

static void sort_targets(struct Camera *const c)
{
    float distances[MAX_TARGETS];
    for (int i = 0; i < c->map->target_count; i++) {
        const struct Vec2 at = target_position(&c->map->targets[i], c->time);
        const float distance = hypotf(at.x - c->pos.x, at.y - c->pos.y);
        int n = i;
        for (; n > 0 && distances[n - 1] < distance; n--) {
            distances[n] = distances[n - 1];
            c->targets[n] = c->targets[n - 1];
        }
        distances[n] = distance;
        c->targets[n] = i;
    }
}

void draw(SDL_Renderer *const r, const struct Scene *const scene)
{
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);

    const struct Player *const p = scene->player;
    struct Camera camera = {
        .renderer = r, .map = scene->map, .fight = scene->fight, .time = scene->time,
        .focal = FOCAL * scene->zoom,
        .pos = p->pos,
        .eye = eye_height(scene->map, p),
        .turn = { cosf(p->angle), sinf(p->angle) },
        .tilt = { cosf(p->pitch), sinf(p->pitch) },
    };
    sort_targets(&camera);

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
