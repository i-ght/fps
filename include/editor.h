#pragma once

#include <SDL3/SDL.h>

#include "map.h"

/* Top-down grid map editor. No playing, no 3D. */

enum { UNDO_LEVELS = 64 };
enum EditorTool { TOOL_SELECT, TOOL_DRAW, TOOL_GRAB, TOOL_DRAG, TOOL_PAN };
enum SaveState { SAVED, UNSAVED, UNSAVED_WARNED };

struct Editor {
    struct Map map;
    const char *path;
    enum SaveState save_state;

    struct Map undo[UNDO_LEVELS];
    int undo_count;

    struct Vec2 centre; /* what the middle of the screen looks at */
    float zoom;         /* pixels per metre */
    float grid;         /* metres */
    SDL_FPoint mouse;   /* pixels */

    enum EditorTool tool;
    int selected; /* room */
    int corner;   /* being dragged */
    struct Vec2 points[MAX_WALLS]; /* of the room being drawn */
    int point_count;

    enum { NO_ENTRANCE, HAS_ENTRANCE } teleport; /* first half of a teleporter placed? */
    struct Vec2 entrance;
    int entrance_sector;

    char status[160];
};

/* Load the map, or start a new one if there is no such file. */
enum MapResult editor_init(struct Editor *const e, const char *const path);

/* Start editing, looking at this room and place. */
void editor_open(struct Editor *const e, const int sector, const struct Vec2 at);

/* Mouse positions must already be in SCREEN_W x SCREEN_H coordinates. */
void editor_event(struct Editor *const e, const SDL_Event *const event);
void editor_draw(const struct Editor *const e, SDL_Renderer *const r);

/* Unsaved changes: the first time, warn. The second time, don't. */
enum SaveState editor_warn_unsaved(struct Editor *const e);
