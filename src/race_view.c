#include "race_view.h"

#include "render.h"

static const float LINE_1 = 16, LINE_2 = 40;

static double seconds(const int ticks) { return (double)ticks / TICK_RATE; }

static void draw_best_times(SDL_Renderer *const r, const struct Race *const race,
                            const struct Map *const map)
{
    char text[128] = "Best:";
    for (int i = 0; i < map->course_count; i++) {
        char one[48];
        if (race->best[i] == NO_TIME) SDL_snprintf(one, sizeof one, "  %s --", map->courses[i].name);
        else SDL_snprintf(one, sizeof one, "  %s %.2f", map->courses[i].name, seconds(race->best[i]));
        SDL_strlcat(text, one, sizeof text);
    }
    draw_text(r, LINE_2, text);
}

void draw_race(SDL_Renderer *const r, const struct Race *const race, const struct Map *const map)
{
    if (map->course_count == 0) return;
    const char *const name = map->courses[race->course].name;
    const double time = seconds(race->ticks);
    char text[96];

    switch (race->state) {
    case RACE_READY:
        draw_text(r, LINE_1, "Go! The clock starts when you leave this room");
        draw_best_times(r, race, map);
        break;
    case RACE_RUNNING:
        SDL_snprintf(text, sizeof text, "%s  %.2f", name, time);
        draw_text(r, LINE_1, text);
        if (race->best[race->course] == NO_TIME) break;
        SDL_snprintf(text, sizeof text, "best %.2f", seconds(race->best[race->course]));
        draw_text(r, LINE_2, text);
        break;
    case RACE_FINISHED:
        if (race->previous_best == NO_TIME)
            SDL_snprintf(text, sizeof text, "%s  %.2f  FIRST TIME SET!", name, time);
        else
            SDL_snprintf(text, sizeof text, "%s  %.2f  (%+.2f)%s", name, time,
                         seconds(race->ticks - race->previous_best),
                         race->ticks < race->previous_best ? "  NEW BEST!" : "");
        draw_text(r, LINE_1, text);
        draw_text(r, LINE_2, "R to go again");
        break;
    case RACE_LEFT_COURSE:
        draw_text(r, LINE_1, "You left the course");
        draw_text(r, LINE_2, "R to go again");
        break;
    }
}
