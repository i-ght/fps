#pragma once

#include <SDL3/SDL.h>

#include "fight.h"

/* Crosshair, reload bar, hit marks and score. The 3D parts are in render.c. */
void draw_fight(SDL_Renderer *const r, const struct Fight *const f, const struct Map *const map);
