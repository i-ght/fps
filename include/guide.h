#pragma once

#include <SDL3/SDL.h>

#include "game.h"

/* Strafe jumping trainer, drawn over the game: where to aim, which way to turn,
   and how much speed you are gaining. */
void draw_guide(SDL_Renderer *const r, const struct Player *const p, const struct Input in);
