#include "guide.h"

#include <math.h>

#include "render.h"

enum { BAR_W = 720, BAR_H = 22, BAR_Y = SCREEN_H / 2 + 70, GAIN_W = 240 };

static const float BAR_DEGREES = 90;  /* the whole ruler, side to side */
static const float SLOW        = 9;   /* m/s: below this, just run */
static const float LANDING     = -4;  /* falling this fast = about to land */

static const struct Colour GREEN  = { 60, 210, 90 };
static const struct Colour YELLOW = { 190, 160, 40 };

static float degrees(const float radians) { return radians * 180 / acosf(-1); }

static void box(SDL_Renderer *const r, const float x, const float y, const float w, const float h,
                const struct Colour c, const Uint8 opacity)
{
    const SDL_FRect rect = { x, y, w, h };
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, opacity);
    SDL_RenderFillRect(r, &rect);
}

/* Part of the ruler, between two angles to the right of where you aim. */
static void band(SDL_Renderer *const r, const float from, const float to, const struct Colour c)
{
    const float half = BAR_DEGREES / 2, scale = BAR_W / BAR_DEGREES;
    const float left = fmaxf(fminf(degrees(from), degrees(to)), -half);
    const float right = fminf(fmaxf(degrees(from), degrees(to)), half);
    if (left < right)
        box(r, SCREEN_W / 2.0f + left * scale, BAR_Y, (right - left) * scale, BAR_H, c, 230);
}

static void draw_ruler(SDL_Renderer *const r)
{
    const float scale = BAR_W / BAR_DEGREES;
    for (int d = -40; d <= 40; d += 10)
        box(r, SCREEN_W / 2.0f + (float)d * scale - 1, BAR_Y + BAR_H - 6, 2, 6,
            (struct Colour){ 150, 150, 150 }, 255);
    box(r, SCREEN_W / 2.0f - 2, BAR_Y - 8, 4, BAR_H + 16, (struct Colour){ 255, 255, 255 }, 255);
}

static void draw_gain(SDL_Renderer *const r, const float gain)
{
    const float y = BAR_Y + BAR_H + 34, x = (SCREEN_W - GAIN_W) / 2.0f;
    const float full = fminf(fmaxf(gain, 0), 1);
    box(r, x, y, GAIN_W, 10, (struct Colour){ 0, 0, 0 }, 150);
    box(r, x, y, GAIN_W * full, 10, gain >= STRAFE_GOOD ? GREEN : YELLOW, 255);
    draw_text(r, y + 16, "speed gain");
}

void draw_guide(SDL_Renderer *const r, const struct Player *const p, const struct Input in)
{
    const float speed = hypotf(p->velocity.x, p->velocity.y);
    if (speed < SLOW) {
        draw_text(r, BAR_Y, "Run forward with W, then hold jump");
        return;
    }

    /* All angles from here on are measured to the right of where you aim. */
    const float flying = remainderf(p->angle - atan2f(p->velocity.y, p->velocity.x),
                                    2 * acosf(-1));
    const float keys = atan2f(in.right, in.forward);
    const struct StrafeZone zone = strafe_zone(speed);

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    box(r, (SCREEN_W - BAR_W) / 2.0f, BAR_Y, BAR_W, BAR_H, (struct Colour){ 0, 0, 0 }, 150);

    /* With A or D held, show that side. With neither, show both. */
    for (int side = -1; side <= 1; side += 2) {
        if (in.right * (float)side < 0) continue;
        const float s = (float)side, zero = flying - keys;
        band(r, zero + s * zone.good, zero + s * zone.most, YELLOW);
        band(r, zero + s * zone.best, zero + s * zone.good, GREEN);
    }
    draw_ruler(r);

    if (in.right == 0) {
        draw_text(r, BAR_Y - 36, "Hold W + D and turn right, or W + A and turn left");
        return;
    }

    const float side = in.right > 0 ? 1 : -1;
    const float angle = side * remainderf(keys - flying, 2 * acosf(-1));
    char text[64] = "GOOD - keep following the green";
    if (angle < zone.best)
        SDL_snprintf(text, sizeof text, "turn %s %.0f deg", side > 0 ? "RIGHT" : "LEFT",
                     ceilf(degrees(zone.best - angle)));
    else if (angle > zone.good)
        SDL_snprintf(text, sizeof text, "too far: %s %.0f deg", side > 0 ? "LEFT" : "RIGHT",
                     ceilf(degrees(angle - zone.good)));
    draw_text(r, BAR_Y - 36, text);
    draw_gain(r, strafe_gain(speed, angle));

    if (p->ground == ON_GROUND && in.jump == RELEASED)
        draw_text(r, BAR_Y - 64, "Hold jump!");
    else if (p->ground == IN_AIR && p->climb < LANDING)
        draw_text(r, BAR_Y - 64, side > 0 ? "Next jump: W + A, turn left"
                                          : "Next jump: W + D, turn right");
}
