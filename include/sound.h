#pragma once

#include <SDL3/SDL.h>

#include "fight.h"
#include "game.h"

/* Every sound is made from scratch when the game starts. No sound files. */

enum { SOUND_RATE = 48000, MAX_VOICES = 16 };

/* One for every kind of fight event, with the same number, then these. */
enum { SOUND_JUMP = EVENT_COUNT, SOUND_DOUBLE_JUMP, SOUND_LAND, SOUND_COUNT };

struct Voice {
    int id;
    int at; /* next sample; SOUND_RATE = finished */
    float volume;
};

struct Sound {
    SDL_AudioStream *stream; /* NULL = no sound */
    float volume;
    float samples[SOUND_COUNT][SOUND_RATE]; /* up to a second each */
    struct Voice voices[MAX_VOICES];
};

/* If there is no working sound device, the game just stays silent. */
void sound_open(struct Sound *const s, const float volume);
void sound_close(struct Sound *const s);

void sound_play(struct Sound *const s, const int id, const float volume);

/* Call after each game tick: plays whatever just happened. */
void sound_tick(struct Sound *const s, const struct Fight *const f);
