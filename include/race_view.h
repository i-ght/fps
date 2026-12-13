#pragma once

#include <SDL3/SDL.h>

#include "race.h"

/* The timer at the top of the screen. Nothing on maps without courses. */
void draw_race(SDL_Renderer *const r, const struct Race *const race, const struct Map *const map);
