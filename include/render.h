#pragma once

#include <SDL3/SDL.h>

#include "game.h"

enum { SCREEN_W = 960, SCREEN_H = 600 };

/* Draw everything the player sees, plus the corner map. */
void draw(SDL_Renderer *const r, const struct Map *const map, const struct Player *const p);
