#include <SDL3/SDL.h>

#include "editor.h"
#include "game.h"
#include "render.h"

enum Mode { PLAYING, EDITING, QUITTING };

static const float MOUSE_SENS = 0.0025f; /* radians per mouse count */

static void capture_mouse(SDL_Window *const window, const enum Mode mode)
{
    if (!SDL_SetWindowRelativeMouseMode(window, mode == PLAYING))
        SDL_Log("mouse capture: %s", SDL_GetError());
}

static struct Input read_input(const float mouse)
{
    const bool *const key = SDL_GetKeyboardState(NULL);
    return (struct Input){
        .forward = (float)(key[SDL_SCANCODE_W] - key[SDL_SCANCODE_S]),
        .right   = (float)(key[SDL_SCANCODE_D] - key[SDL_SCANCODE_A]),
        .turn    = mouse * MOUSE_SENS,
    };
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
    struct Player player = spawn(&editor.map);
    Uint64 last = SDL_GetTicksNS(), pending = 0;
    float mouse = 0;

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
            } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
                mouse += event.motion.xrel;
            }

            if (mode == before) continue;
            if (before == PLAYING) editor_open(&editor, player.sector, player.pos);
            if (mode == PLAYING) player = spawn(&editor.map);
            if (mode == QUITTING && editor_warn_unsaved(&editor) == UNSAVED) mode = EDITING;
            capture_mouse(window, mode);
            mouse = 0;
        }

        /* Run however many ticks of game time have passed, whatever the frame rate. */
        const Uint64 now = SDL_GetTicksNS();
        const Uint64 elapsed = now - last;
        last = now;
        if (mode == PLAYING) {
            pending += elapsed < max_frame_ns ? elapsed : max_frame_ns;
            for (; pending >= tick_ns; pending -= tick_ns) {
                tick(&player, &editor.map, read_input(mouse));
                mouse = 0;
            }
            draw(renderer, &editor.map, &player);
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
