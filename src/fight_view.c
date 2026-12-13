#include "fight_view.h"

#include "render.h"

enum { MARK_TICKS = TICK_RATE / 3, RELOAD_BAR = 60 };

static const float MID_X = SCREEN_W / 2.0f, MID_Y = SCREEN_H / 2.0f;

static void bar(SDL_Renderer *const r, const float x, const float y, const float w, const float h)
{
    const SDL_FRect rect = { MID_X + x, MID_Y + y, w, h };
    SDL_RenderFillRect(r, &rect);
}

/* Four lines around a gap, with a dot on the exact spot you hit. */
static void draw_crosshair(SDL_Renderer *const r)
{
    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    bar(r, -1, -1, 2, 2);
    bar(r, -14, -1, 8, 2);
    bar(r, 6, -1, 8, 2);
    bar(r, -1, -14, 2, 8);
    bar(r, -1, 6, 2, 8);
}

static void draw_hit_mark(SDL_Renderer *const r, const enum Hit hit)
{
    if (hit == HIT_HEAD) SDL_SetRenderDrawColor(r, 255, 220, 60, 255);
    else                 SDL_SetRenderDrawColor(r, 255, 80, 60, 255);
    for (int side = -1; side <= 1; side += 2) {
        const float s = (float)side;
        SDL_RenderLine(r, MID_X + 9 * s, MID_Y - 9, MID_X + 18 * s, MID_Y - 18);
        SDL_RenderLine(r, MID_X + 9 * s, MID_Y + 9, MID_X + 18 * s, MID_Y + 18);
    }
    if (hit == HIT_HEAD) draw_text(r, MID_Y - 48, "HEADSHOT");
}

void draw_fight(SDL_Renderer *const r, const struct Fight *const f, const struct Map *const map)
{
    draw_crosshair(r);
    if (f->reload > 0) {
        SDL_SetRenderDrawColor(r, 255, 255, 255, 160);
        bar(r, -RELOAD_BAR / 2.0f, 24,
            RELOAD_BAR * (1 - (float)f->reload / RELOAD_TICKS), 3);
    }
    if (f->shots == 0) return;
    if (f->shot.hit != HIT_NOTHING && f->ticks - f->shot_tick < MARK_TICKS)
        draw_hit_mark(r, f->shot.hit);
    if (map->target_count == 0) return;

    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    char text[80];
    SDL_snprintf(text, sizeof text, "shots %d  hit %d%%  heads %d  kills %d",
                 f->shots, f->hits * 100 / f->shots, f->heads, f->kills);
    const float width = (float)SDL_strlen(text) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    SDL_RenderDebugText(r, SCREEN_W - 12 - width, 12, text);
}
