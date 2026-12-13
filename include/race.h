#pragma once

#include "game.h"
#include "map.h"

/* Times runs through the map's courses. No drawing, no SDL. */

enum RaceState { RACE_READY, RACE_RUNNING, RACE_FINISHED, RACE_LEFT_COURSE };
enum { NO_TIME = 0 };

struct Race {
    enum RaceState state;
    int course;             /* being run, or just finished */
    int ticks;              /* so far, or the final time */
    int previous_best;      /* before the run that just finished */
    int best[MAX_COURSES];  /* ticks, or NO_TIME */
};

enum RaceEvent { RACE_NOTHING, RACE_NEW_BEST };

/* Back to the start. Keeps the best times. */
void race_restart(struct Race *const race);

/* Call after every game tick, with the room the player was in before it. */
enum RaceEvent race_tick(struct Race *const race, const struct Map *const map,
                         const int sector_before, const struct Player *const p);

/* Best times are kept next to the map, in <map file>.best */
void race_load(struct Race *const race, const struct Map *const map, const char *const map_path);
enum MapResult race_save(const struct Race *const race, const struct Map *const map,
                         const char *const map_path);
