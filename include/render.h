#pragma once

#include <SDL3/SDL.h>

#include "fight.h"
#include "game.h"

enum { SCREEN_W = 960, SCREEN_H = 600 };

/* A line of text in the middle of the screen, y pixels down. */
void draw_text(SDL_Renderer *const r, const float y, const char *const text);

struct Scene {
    const struct Map *const map;
    const struct Player *const player;
    const struct Fight *const fight;
    const float time; /* in ticks, for moving things */
    const float zoom; /* 1 = normal */
    const float fov;  /* degrees, side to side, before zoom */
};

/* Draw everything the player sees, plus the corner map. */
void draw(SDL_Renderer *const r, const struct Scene *const scene);
