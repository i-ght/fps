#include "render.h"

#include <math.h>

enum { MAX_PORTAL_DEPTH = 64 };
enum Visibility { HIDDEN, VISIBLE };

static const float FOCAL = SCREEN_W / 2.0f; /* 90 degree view; clip_to_view relies on it */

static const struct Colour CEILING_COLOUR = { 70, 70, 75 };
static const struct Colour FLOOR_COLOUR   = { 35, 50, 90 };

struct View {
    SDL_Renderer *const renderer;
    const struct Map *const map;
    const struct Player *const player;
    const float eye;
    /* The window still open for drawing in each screen column.
       Every portal we look through makes it smaller. */
    int top[SCREEN_W], bottom[SCREEN_W];
};

/* Move the world so the player is at 0,0: x = distance right, y = distance ahead. */
static struct Vec2 to_view(const struct Player *const p, const struct Vec2 v)
{
    const float c = cosf(p->angle), s = sinf(p->angle);
    const float dx = v.x - p->pos.x, dy = v.y - p->pos.y;
    return (struct Vec2){ s * dx - c * dy, c * dx + s * dy };
}

/* Cut the line a-b down to the part inside the 90 degree view. */
static enum Visibility clip_to_view(struct Vec2 *const a, struct Vec2 *const b)
{
    for (int side = -1; side <= 1; side += 2) { /* left edge, then right edge */
        const float da = a->y - (float)side * a->x;
        const float db = b->y - (float)side * b->x;
        if (da <= 0 && db <= 0) return HIDDEN;
        if (da >= 0 && db >= 0) continue; /* nothing to cut */
        const float y = a->y + (b->y - a->y) * da / (da - db);
        const struct Vec2 cut = { (float)side * y, y }; /* exactly on the screen edge */
        if (da < 0) *a = cut;
        else *b = cut;
    }
    return a->y > 0 && b->y > 0 ? VISIBLE : HIDDEN;
}

/* Screen row of a height in the world, kept between rows lo and hi. */
static int screen_row(const struct View *const v, const float height, const float scale,
                      const int lo, const int hi)
{
    const float y = SCREEN_H / 2.0f - (height - v->eye) * scale;
    return (int)fminf(fmaxf(y, (float)lo), (float)hi);
}

static void draw_column(const struct View *const v, const int x, const int y0, const int y1,
                        const struct Colour c)
{
    if (y0 >= y1) return;
    const SDL_FRect column = { (float)x, (float)y0, 1, (float)(y1 - y0) };
    SDL_SetRenderDrawColor(v->renderer, c.r, c.g, c.b, 255);
    SDL_RenderFillRect(v->renderer, &column);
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

/* Draw a sector inside screen columns x0 to x1, then whatever its portals show. */
static void draw_sector(struct View *const v, const int sector,
                        const int x0, const int x1, const int depth)
{
    if (depth >= MAX_PORTAL_DEPTH) return;
    const struct Sector *const s = &v->map->sectors[sector];

    for (int i = 0; i < s->wall_count; i++) {
        const struct Vec2 start = s->walls[i].start, end = wall_end(s, i);
        struct Vec2 a = to_view(v->player, start), b = to_view(v->player, end);
        if (clip_to_view(&a, &b) == HIDDEN) continue;

        /* Perspective: farther away = smaller. */
        const float scale_a = FOCAL / a.y, scale_b = FOCAL / b.y;
        const float xa = SCREEN_W / 2.0f + a.x * scale_a;
        const float xb = SCREEN_W / 2.0f + b.x * scale_b;
        if (xa >= xb) continue; /* facing away, like the portal we came through */

        const int first = (int)ceilf(fmaxf(xa - 0.5f, (float)x0));
        const int last  = (int)ceilf(fminf(xb - 0.5f, (float)x1));
        if (first >= last) continue;

        const int neighbour = s->walls[i].neighbour;
        const struct Colour colour = wall_colour(s->colour, start, end);

        for (int x = first; x < last; x++) {
            const float scale = scale_a + (scale_b - scale_a) * ((float)x + 0.5f - xa) / (xb - xa);
            const int top  = screen_row(v, s->ceiling, scale, v->top[x], v->bottom[x]);
            const int base = screen_row(v, s->floor, scale, top, v->bottom[x]);

            draw_column(v, x, v->top[x], top, CEILING_COLOUR);
            draw_column(v, x, base, v->bottom[x], FLOOR_COLOUR);

            if (neighbour == SOLID) {
                draw_column(v, x, top, base, colour);
            } else {
                /* Wall above the opening, wall below it, and the opening itself. */
                const struct Sector *const n = &v->map->sectors[neighbour];
                const int open_top  = screen_row(v, n->ceiling, scale, top, base);
                const int open_base = screen_row(v, n->floor, scale, open_top, base);
                draw_column(v, x, top, open_top, colour);
                draw_column(v, x, open_base, base, colour);
                v->top[x] = open_top;
                v->bottom[x] = open_base;
            }
        }
        if (neighbour != SOLID) draw_sector(v, neighbour, first, last, depth + 1);
    }
}

enum { MAP_SIZE = 160, MAP_MID = MAP_SIZE / 2 }; /* pixels */
static const float MAP_ZOOM = 8;                /* pixels per metre */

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

void draw(SDL_Renderer *const r, const struct Map *const map, const struct Player *const p)
{
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);

    struct View v = { .renderer = r, .map = map, .player = p,
                      .eye = map->sectors[p->sector].floor + EYE_HEIGHT };
    for (int x = 0; x < SCREEN_W; x++) v.bottom[x] = SCREEN_H;
    draw_sector(&v, p->sector, 0, SCREEN_W, 0);
    draw_map(r, map, p);
}
