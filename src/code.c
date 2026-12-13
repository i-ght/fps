#include <SDL3/SDL.h>

#include "editor.h"
#include "fight.h"
#include "fight_view.h"
#include "game.h"
#include "guide.h"
#include "race.h"
#include "race_view.h"
#include "render.h"

enum Mode { PLAYING, EDITING, QUITTING };

static const float MOUSE_SENS = 0.0025f; /* radians per mouse count */
static const float ZOOM       = 3;

/* Mouse input not yet used by a tick. Angles in radians, right and up. */
struct Mouse {
    float turn, look;
    enum Button clicked;
    float click_turn, click_look; /* turn and look at the moment of the click */
    float click_time;             /* see fire_time in struct Input */
};

static void capture_mouse(SDL_Window *const window, const enum Mode mode)
{
    if (!SDL_SetWindowRelativeMouseMode(window, mode == PLAYING))
        SDL_Log("mouse capture: %s", SDL_GetError());
}

static float read_zoom(void)
{
    const bool *const key = SDL_GetKeyboardState(NULL);
    const SDL_MouseButtonFlags buttons = SDL_GetMouseState(NULL, NULL);
    return key[SDL_SCANCODE_LSHIFT] || (buttons & SDL_BUTTON_MMASK) ? ZOOM : 1;
}

/* screen_time: how far between the last two ticks the latest picture was. */
static struct Input read_input(const struct Mouse *const mouse, const float screen_time)
{
    const bool *const key = SDL_GetKeyboardState(NULL);
    const SDL_MouseButtonFlags buttons = SDL_GetMouseState(NULL, NULL);
    struct Input in = {
        .forward = (float)(key[SDL_SCANCODE_W] - key[SDL_SCANCODE_S]),
        .right   = (float)(key[SDL_SCANCODE_D] - key[SDL_SCANCODE_A]),
        .turn    = mouse->turn,
        .look    = mouse->look,
        .jump    = key[SDL_SCANCODE_SPACE] || (buttons & SDL_BUTTON_RMASK) ? HELD : RELEASED,
        .fire    = buttons & SDL_BUTTON_LMASK ? HELD : RELEASED,
        .fire_turn = mouse->turn,
        .fire_look = mouse->look,
        .fire_time = screen_time,
    };
    if (mouse->clicked == HELD) {
        in.fire = HELD;
        in.fire_turn = mouse->click_turn;
        in.fire_look = mouse->click_look;
        in.fire_time = mouse->click_time;
    }
    return in;
}

static void mouse_event(struct Mouse *const mouse, const SDL_Event *const event,
                        const float screen_time)
{
    if (event->type == SDL_EVENT_MOUSE_MOTION) {
        /* Zoomed in, the mouse turns you less, so aiming feels the same. */
        const float scale = MOUSE_SENS / read_zoom();
        mouse->turn += event->motion.xrel * scale;
        mouse->look -= event->motion.yrel * scale;
    }
    if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT &&
        mouse->clicked == RELEASED) {
        mouse->clicked = HELD;
        mouse->click_turn = mouse->turn;
        mouse->click_look = mouse->look;
        mouse->click_time = screen_time;
    }
}

/* Usage: fps [map file] */
int main(const int argc, char *const argv[])
{
    static struct Editor editor; /* owns the map; too big for the stack */
    char default_path[1024];
    const char *const base = SDL_GetBasePath(); /* bin/ */
    SDL_snprintf(default_path, sizeof default_path, "%s../maps/loop.map", base ? base : "");
    if (editor_init(&editor, argc > 1 ? argv[1] : default_path) != MAP_OK) return 1;

    SDL_Window *window;
    SDL_Renderer *renderer;
    if (!SDL_Init(SDL_INIT_VIDEO) ||
        !SDL_CreateWindowAndRenderer("fps - Tab: play / edit map", SCREEN_W, SCREEN_H,
                                     SDL_WINDOW_RESIZABLE, &window, &renderer)) {
        SDL_Log("SDL: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderLogicalPresentation(renderer, SCREEN_W, SCREEN_H,
                                     SDL_LOGICAL_PRESENTATION_LETTERBOX);
    SDL_SetRenderVSync(renderer, 1);

    const Uint64 tick_ns = SDL_NS_PER_SECOND / TICK_RATE;
    const Uint64 max_frame_ns = SDL_NS_PER_SECOND / 4; /* don't leap after a stall */
    struct Player player = spawn(&editor.map), previous = player;
    Uint64 last = SDL_GetTicksNS(), pending = 0;
    struct Mouse mouse = { 0 };
    float screen_time = 1;
    static struct Fight fight;
    fight_reset(&fight, &editor.map);

    struct Race race;
    race_load(&race, &editor.map, editor.path);

    enum Guide guide = editor.map.guide; /* G switches it */
    enum Mode mode = PLAYING;
    capture_mouse(window, mode);
    while (mode != QUITTING) {
        SDL_Event event;
        while (mode != QUITTING && SDL_PollEvent(&event)) {
            const enum Mode before = mode;
            const SDL_Keycode key = event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat
                                  ? event.key.key : SDLK_UNKNOWN;
            if (event.type == SDL_EVENT_QUIT ||
                (key == SDLK_ESCAPE && !(mode == EDITING && editor.tool == TOOL_DRAW))) {
                mode = QUITTING;
            } else if (key == SDLK_TAB && !(event.key.mod & SDL_KMOD_ALT)) {
                mode = mode == PLAYING ? EDITING : PLAYING;
            } else if (mode == EDITING) {
                SDL_ConvertEventToRenderCoordinates(renderer, &event);
                editor_event(&editor, &event);
            } else if (key == SDLK_R) {
                previous = player = spawn(&editor.map);
                race_restart(&race);
                fight_reset(&fight, &editor.map);
            } else if (key == SDLK_G) {
                guide = guide == GUIDE_ON ? GUIDE_OFF : GUIDE_ON;
            } else {
                mouse_event(&mouse, &event, screen_time);
            }

            if (mode == before) continue;
            if (before == PLAYING) editor_open(&editor, player.sector, player.pos);
            if (mode == PLAYING) {
                previous = player = spawn(&editor.map);
                race_restart(&race);
                fight_reset(&fight, &editor.map);
            }
            if (mode == QUITTING && editor_warn_unsaved(&editor) == UNSAVED) mode = EDITING;
            capture_mouse(window, mode);
            mouse = (struct Mouse){ 0 };
        }

        /* Run however many ticks of game time have passed, whatever the frame rate. */
        const Uint64 now = SDL_GetTicksNS();
        const Uint64 elapsed = now - last;
        last = now;
        if (mode == PLAYING) {
            pending += elapsed < max_frame_ns ? elapsed : max_frame_ns;
            for (; pending >= tick_ns; pending -= tick_ns) {
                const struct Input in = read_input(&mouse, screen_time);
                fight_tick(&fight, &editor.map, previous, player, in);
                previous = player;
                tick(&player, &editor.map, in);
                mouse = (struct Mouse){ 0 };
                /* Times on a map with unsaved changes last only until you quit. */
                if (race_tick(&race, &editor.map, previous.sector, &player) == RACE_NEW_BEST &&
                    editor.save_state == SAVED &&
                    race_save(&race, &editor.map, editor.path) != MAP_OK)
                    SDL_Log("could not save your best time");
            }

            /* Blend positions between ticks, but aim with the very latest mouse. */
            screen_time = (float)pending / (float)tick_ns;
            struct Player seen = player_between(&editor.map, previous, player, screen_time);
            turn_player(&seen, mouse.turn, mouse.look);
            const struct Scene scene = {
                .map = &editor.map, .player = &seen, .fight = &fight,
                .time = (float)(fight.ticks - 1) + screen_time, .zoom = read_zoom(),
            };
            draw(renderer, &scene);
            if (guide == GUIDE_ON) draw_guide(renderer, &seen, read_input(&mouse, screen_time));
            draw_race(renderer, &race, &editor.map);
            draw_fight(renderer, &fight, &editor.map);
        } else if (mode == EDITING) {
            editor_draw(&editor, renderer);
        }
        SDL_RenderPresent(renderer);
    }

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
