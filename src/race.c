#include "race.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum { PATH_SIZE = 1100 };
enum Place { OFF_COURSE, ON_COURSE };

static const float LONGEST_TIME = 86400; /* seconds; anything more in a file is a mistake */

void race_restart(struct Race *const race)
{
    race->state = RACE_READY;
    race->ticks = 0;
}

static enum Place place_in(const struct Course *const course, const int sector)
{
    for (int i = 0; i < course->room_count; i++)
        if (course->rooms[i] == sector) return ON_COURSE;
    return OFF_COURSE;
}

enum RaceEvent race_tick(struct Race *const race, const struct Map *const map,
                         const int sector_before, const struct Player *const p)
{
    if (p->sector == map->start_sector) {
        race_restart(race);
        return RACE_NOTHING;
    }
    if (race->state == RACE_READY && sector_before == map->start_sector) {
        for (int i = 0; i < map->course_count; i++) {
            if (map->courses[i].rooms[0] != p->sector) continue;
            race->state = RACE_RUNNING;
            race->course = i;
            race->ticks = 0;
            return RACE_NOTHING;
        }
    }
    if (race->state != RACE_RUNNING) return RACE_NOTHING;

    race->ticks++;
    const struct Course *const course = &map->courses[race->course];
    if (place_in(course, p->sector) == OFF_COURSE) {
        race->state = RACE_LEFT_COURSE;
        return RACE_NOTHING;
    }
    if (p->sector != course->rooms[course->room_count - 1]) return RACE_NOTHING;

    int *const best = &race->best[race->course];
    race->state = RACE_FINISHED;
    race->previous_best = *best;
    if (*best != NO_TIME && race->ticks >= *best) return RACE_NOTHING;
    *best = race->ticks;
    return RACE_NEW_BEST;
}

void race_load(struct Race *const race, const struct Map *const map, const char *const map_path)
{
    *race = (struct Race){ 0 };
    char path[PATH_SIZE], text[128], name[COURSE_NAME_SIZE];
    snprintf(path, sizeof path, "%s.best", map_path);
    FILE *const f = fopen(path, "r");
    if (!f) return; /* no times yet */

    while (fgets(text, sizeof text, f)) {
        float seconds;
        if (sscanf(text, "%15s %f", name, &seconds) != 2) continue;
        if (!(seconds > 0 && seconds < LONGEST_TIME)) continue;
        for (int i = 0; i < map->course_count; i++)
            if (strcmp(map->courses[i].name, name) == 0)
                race->best[i] = (int)lroundf(seconds * TICK_RATE);
    }
    fclose(f);
}

enum MapResult race_save(const struct Race *const race, const struct Map *const map,
                         const char *const map_path)
{
    char path[PATH_SIZE], temporary[PATH_SIZE];
    const int length = snprintf(temporary, sizeof temporary, "%s.best.new", map_path);
    if (length < 0 || length >= PATH_SIZE) return MAP_NOT_SAVED;
    snprintf(path, sizeof path, "%s.best", map_path);

    FILE *const f = fopen(temporary, "w");
    if (!f) return MAP_NOT_SAVED;
    for (int i = 0; i < map->course_count; i++)
        if (race->best[i] != NO_TIME)
            fprintf(f, "%s %.7f\n", map->courses[i].name, (double)race->best[i] / TICK_RATE);

    const int write_error = ferror(f);
    if (fclose(f) != 0 || write_error || rename(temporary, path) != 0) {
        remove(temporary);
        return MAP_NOT_SAVED;
    }
    return MAP_OK;
}
