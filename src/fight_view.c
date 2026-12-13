#include "fight_view.h"

#include <math.h>

#include "render.h"

enum { MARK_TICKS = TICK_RATE / 3, WAIT_BAR = 60, BAR_W = 220, GUNS_W = 270, TARGET_BAR_W = 100 };
enum { TARGET_BARS_TICKS = 2 * TICK_RATE, STRONG_SECONDS = 60 };

static const float MID_X = SCREEN_W / 2.0f, MID_Y = SCREEN_H / 2.0f, EDGE = 14;
static const struct Colour WHITE = { 255, 255, 255 }, BLACK = { 0, 0, 0 };
static const struct Colour SHIELD = { 90, 200, 255 }, OVER = { 120, 255, 140 };
static const struct Colour HEALTH = { 240, 80, 70 };

static void box(SDL_Renderer *const r, const float x, const float y, const float w, const float h,
                const struct Colour c, const Uint8 opacity)
{
    const SDL_FRect rect = { x, y, w, h };
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, opacity);
    SDL_RenderFillRect(r, &rect);
}

/* Text twice the normal size. right: x is where it ends. */
enum Side { FROM_LEFT, FROM_RIGHT };
static void text(SDL_Renderer *const r, const float x, const float y, const enum Side side,
                 const char *const words)
{
    const float width = (float)SDL_strlen(words) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    SDL_SetRenderScale(r, 2, 2);
    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    SDL_RenderDebugText(r, x / 2 - (side == FROM_RIGHT ? width : 0), y / 2, words);
    SDL_SetRenderScale(r, 1, 1);
}

/* Shield on top, health under it. Overshield is drawn over the shield. */
static void draw_vitals(SDL_Renderer *const r, const struct Vitals *const v, const float x,
                        const float y, const float w, const float h)
{
    const float shield = fminf((float)v->shield / FULL_SHIELD, 1);
    const float over = (float)(v->shield - FULL_SHIELD) / (OVERSHIELD - FULL_SHIELD);
    box(r, x, y, w, h, BLACK, 150);
    box(r, x, y, w * shield, h, SHIELD, 255);
    if (over > 0) box(r, x, y, w * over, h, OVER, 255);
    box(r, x, y + h + 3, w, h / 2, BLACK, 150);
    box(r, x, y + h + 3, w * (float)v->health / FULL_HEALTH, h / 2, HEALTH, 255);
}

/* Four lines around a gap, with a dot on the exact spot you hit. */
static void draw_crosshair(SDL_Renderer *const r)
{
    box(r, MID_X - 1, MID_Y - 1, 2, 2, WHITE, 255);
    box(r, MID_X - 14, MID_Y - 1, 8, 2, WHITE, 255);
    box(r, MID_X + 6, MID_Y - 1, 8, 2, WHITE, 255);
    box(r, MID_X - 1, MID_Y - 14, 2, 8, WHITE, 255);
    box(r, MID_X - 1, MID_Y + 6, 2, 8, WHITE, 255);
}

static void draw_hit(SDL_Renderer *const r, const struct Fight *const f)
{
    const struct Fighter *const me = &f->fighters[ME];
    if (me->last_hurt == NO_BODY) return;
    const struct Body *const b = body_state(f, me->last_hurt);
    const int age = f->ticks - me->last_hurt_tick;
    if (age < MARK_TICKS) {
        if (b->hurt == HURT_DIED) SDL_SetRenderDrawColor(r, 255, 220, 60, 255);
        else if (b->vitals.shield > 0) SDL_SetRenderDrawColor(r, 90, 220, 255, 255);
        else SDL_SetRenderDrawColor(r, 255, 80, 60, 255);
        for (int side = -1; side <= 1; side += 2) {
            const float s = (float)side;
            SDL_RenderLine(r, MID_X + 9 * s, MID_Y - 9, MID_X + 18 * s, MID_Y - 18);
            SDL_RenderLine(r, MID_X + 9 * s, MID_Y + 9, MID_X + 18 * s, MID_Y + 18);
        }
    }
    /* Practice targets show what is left of them. Opponents don't. */
    if (me->last_hurt >= FIRST_TARGET && age < TARGET_BARS_TICKS && b->respawn == 0)
        draw_vitals(r, &b->vitals, MID_X - TARGET_BAR_W / 2.0f, MID_Y - 64, TARGET_BAR_W, 6);
}

static void draw_wait(SDL_Renderer *const r, const struct Fighter *const me)
{
    const struct Weapon *const w = &weapons[me->held];
    const float left = me->reload > 0 ? (float)me->reload / (float)w->reload_ticks
                     : w->fire_ticks > TICK_RATE / 4 ? (float)me->wait / (float)w->fire_ticks : 0;
    if (left > 0)
        box(r, MID_X - WAIT_BAR / 2.0f, MID_Y + 24, WAIT_BAR * fmaxf(1 - left, 0), 3, WHITE, 160);
    if (me->reload > 0) draw_text(r, MID_Y + 34, "reloading");
}

/* Every gun you have, by number key. The one in your hands has a box. */
static void draw_guns(SDL_Renderer *const r, const struct Fighter *const me)
{
    char words[48];
    float y = SCREEN_H - 30;
    for (int id = WEAPON_COUNT - 1; id >= 0; id--) {
        const struct Gun *const gun = &me->guns[id];
        if (gun->owned == NOT_OWNED) continue;
        if (id == (int)me->held)
            box(r, SCREEN_W - GUNS_W, y - 4, GUNS_W, 23, (struct Colour){ 60, 110, 170 }, 200);
        if (weapons[id].most_spare > 0)
            SDL_snprintf(words, sizeof words, "%d %s %d/%d", id + 1, weapons[id].name, gun->loaded,
                         gun->spare);
        else
            SDL_snprintf(words, sizeof words, "%d %s %d", id + 1, weapons[id].name, gun->loaded);
        text(r, SCREEN_W - EDGE, y, FROM_RIGHT, words);
        if (gun->backpack > 0) /* reloading while put away */
            box(r, SCREEN_W - GUNS_W, y + 17, GUNS_W * (1 - (float)gun->backpack /
                (float)weapons[id].reload_ticks), 3, WHITE, 220);
        y -= 24;
    }
    SDL_snprintf(words, sizeof words, "grenades %d", me->grenades);
    text(r, SCREEN_W - EDGE, y, FROM_RIGHT, words);
}

/* The match clock, and when the strong items next spawn. It doesn't say whether
   they are there now: go and look. */
static void draw_clock(SDL_Renderer *const r, const struct Fight *const f,
                       const struct Map *const map)
{
    const int seconds = f->ticks / TICK_RATE;
    char words[128];
    SDL_snprintf(words, sizeof words, "%d:%02d", seconds / 60, seconds % 60);
    draw_text(r, 16, words);

    words[0] = '\0';
    for (int kind = 0; kind < ITEM_COUNT; kind++) {
        const struct Item *item = NULL;
        for (int i = 0; i < map->item_count; i++)
            if ((int)map->items[i].kind == kind) item = &map->items[i];
        if (!item || item_seconds[kind] < STRONG_SECONDS) continue;
        const int wait = (item_wait(f, item) + TICK_RATE - 1) / TICK_RATE;
        char one[32];
        SDL_snprintf(one, sizeof one, "%s%s %d:%02d", words[0] ? "   " : "", item_names[kind],
                     wait / 60, wait % 60);
        SDL_strlcat(words, one, sizeof words);
    }
    const float width = (float)SDL_strlen(words) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    SDL_RenderDebugText(r, MID_X - width / 2, 40, words);
}

static void draw_score(SDL_Renderer *const r, const struct Fight *const f)
{
    char words[48];
    if (f->fighters[BOT].present == ABSENT) return;
    SDL_snprintf(words, sizeof words, "YOU %d", f->fighters[ME].score);
    text(r, SCREEN_W - EDGE, 14, FROM_RIGHT, words);
    SDL_snprintf(words, sizeof words, "BOT %d", f->fighters[BOT].score);
    text(r, SCREEN_W - EDGE, 38, FROM_RIGHT, words);
}

void draw_fight(SDL_Renderer *const r, const struct Fight *const f, const struct Map *const map)
{
    const struct Fighter *const me = &f->fighters[ME];
    char words[80];
    draw_vitals(r, &me->body.vitals, EDGE, SCREEN_H - 36, BAR_W, 14);
    draw_guns(r, me);
    draw_score(r, f);
    if (map->course_count == 0) draw_clock(r, f, map); /* courses have their own timer */
    if (f->winner != NOBODY) {
        draw_text(r, MID_Y - 60, f->winner == ME ? "YOU WIN!" : "THE BOT WINS");
        draw_text(r, MID_Y - 36, "Backspace for a new match");
        return;
    }
    if (me->body.respawn > 0) {
        draw_text(r, MID_Y - 40, "YOU DIED");
        return;
    }
    draw_crosshair(r);
    draw_hit(r, f);
    draw_wait(r, me);
    if (me->camo > 0) {
        SDL_snprintf(words, sizeof words, "camo %d%s", me->camo / TICK_RATE + 1,
                     me->seen > 0 ? "  SEEN" : "");
        text(r, EDGE, SCREEN_H - 62, FROM_LEFT, words);
    }
    if (me->shots == 0 || map->target_count == 0) return;

    SDL_snprintf(words, sizeof words, "shots %d  hit %d%%  heads %d  kills %d",
                 me->shots, me->hits * 100 / me->shots, me->heads, me->kills);
    const float width = (float)SDL_strlen(words) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    SDL_RenderDebugText(r, SCREEN_W - 12 - width, 66, words);
}
