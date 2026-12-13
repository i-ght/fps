#include "editor.h"

#include <math.h>
#include <string.h>

#include "map_edit.h"
#include "render.h"

enum { NO_ROOM = -1 };

static const float GRAB_PIXELS = 10;
static const float MIN_ZOOM = 4, MAX_ZOOM = 200;
static const float KEY_ZOOM = 2; /* wheel steps per key press */
static const float WALK_SPEED = 7;  /* of targets; change it in the map file */
static const float HEIGHT_STEP = 0.1f; /* metres */

static const float GRIDS[] = { 0.25f, 0.5f, 1, 2 };
enum { GRID_COUNT = sizeof GRIDS / sizeof GRIDS[0] };

static const struct Colour PALETTE[] = {
    { 210, 200, 180 }, { 200, 110,  70 }, { 110, 170, 120 }, { 160, 110, 190 },
    {  90, 150, 200 }, { 210, 180,  80 }, { 190,  90, 110 }, { 130, 130, 135 },
};
enum { PALETTE_COUNT = sizeof PALETTE / sizeof PALETTE[0] };

static const char *const HELP[] = {
    "Tab         play from the start",
    "Ctrl+S      save",
    "Ctrl+Z      undo",
    "",
    "Left click  select room (again: room",
    "            in the same place)",
    "Left drag   move a corner",
    "Right click connect/disconnect a wall",
    "N           draw a new room",
    "I           add a corner to a wall",
    "X           remove a corner",
    "Delete      delete room",
    "PgUp/PgDn   floor up/down",
    "  + Shift   ceiling up/down",
    "C           room colour",
    "P           put player start here",
    "R           turn player start",
    "T           add/remove a target",
    "M           newest target in this room",
    "            walks to here",
    "O           add item; again: next kind,",
    "            then remove",
    "L           item spawn time",
    "U           add/remove a spawn",
    "J           teleporter: way in, then",
    "            way out (or remove)",
    "",
    "Wheel, + -  zoom",
    "Arrows, middle drag   move view",
    "G           grid size",
};
static const char *const DRAW_HELP[] = {
    "DRAWING A ROOM",
    "",
    "Left click  place a corner",
    "Enter, or click the first corner",
    "            finish",
    "Backspace   undo last corner",
    "Esc         cancel",
};
enum {
    HELP_COUNT = sizeof HELP / sizeof HELP[0],
    DRAW_HELP_COUNT = sizeof DRAW_HELP / sizeof DRAW_HELP[0]
};

/* ---- Helpers ---- */

static SDL_FPoint to_screen(const struct Editor *const e, const struct Vec2 v)
{
    return (SDL_FPoint){ SCREEN_W / 2.0f + (v.x - e->centre.x) * e->zoom,
                         SCREEN_H / 2.0f - (v.y - e->centre.y) * e->zoom };
}

static struct Vec2 mouse_world(const struct Editor *const e)
{
    return (struct Vec2){ e->centre.x + (e->mouse.x - SCREEN_W / 2.0f) / e->zoom,
                          e->centre.y - (e->mouse.y - SCREEN_H / 2.0f) / e->zoom };
}

static struct Vec2 mouse_snapped(const struct Editor *const e)
{
    const struct Vec2 m = mouse_world(e);
    return (struct Vec2){ roundf(m.x / e->grid) * e->grid, roundf(m.y / e->grid) * e->grid };
}

static void say(struct Editor *const e, const char *const text)
{
    SDL_strlcpy(e->status, text, sizeof e->status);
}

static void remember(struct Editor *const e)
{
    if (e->undo_count == UNDO_LEVELS) {
        e->undo_count--;
        memmove(&e->undo[0], &e->undo[1], UNDO_LEVELS * sizeof e->undo[0] - sizeof e->undo[0]);
    }
    e->undo[e->undo_count++] = e->map;
}

/* Use the changed map if the change worked and the map is still valid. */
static enum MapResult commit(struct Editor *const e, const struct Map *const changed,
                             const enum MapResult edit_result, const char *const done)
{
    const enum MapResult result = edit_result == MAP_OK ? map_check(changed) : edit_result;
    if (result != MAP_OK) {
        say(e, map_result_text[result]);
        return result;
    }
    remember(e);
    e->map = *changed;
    e->save_state = UNSAVED;
    say(e, done);
    return MAP_OK;
}

/* Corner of the selected room under the mouse, or NO_WALL. */
static int corner_at_mouse(const struct Editor *const e)
{
    const struct Sector *const s = &e->map.sectors[e->selected];
    int best = NO_WALL;
    float best_dist = GRAB_PIXELS;
    for (int i = 0; i < s->wall_count; i++) {
        const SDL_FPoint p = to_screen(e, s->walls[i].start);
        const float dist = hypotf(p.x - e->mouse.x, p.y - e->mouse.y);
        if (dist < best_dist) { best = i; best_dist = dist; }
    }
    return best;
}

/* Wall of the selected room under the mouse, or NO_WALL. */
static int wall_at_mouse(const struct Editor *const e)
{
    const struct Sector *const s = &e->map.sectors[e->selected];
    const struct Vec2 m = mouse_world(e);
    int best = NO_WALL;
    float best_dist = GRAB_PIXELS / e->zoom;
    for (int i = 0; i < s->wall_count; i++) {
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        const float t = fminf(fmaxf(along(a, b, m), 0), 1);
        const float dist = hypotf(a.x + (b.x - a.x) * t - m.x, a.y + (b.y - a.y) * t - m.y);
        if (dist < best_dist) { best = i; best_dist = dist; }
    }
    return best;
}

/* The room a click would select, or NO_ROOM. Rooms can share a place, so this is
   the next one there after the selected room. */
static int room_at_mouse(const struct Editor *const e)
{
    const struct Vec2 m = mouse_world(e);
    for (int n = 1; n <= e->map.sector_count; n++) {
        const int candidate = (e->selected + n) % e->map.sector_count;
        const struct Sector *const s = &e->map.sectors[candidate];
        int walls_inside = 0;
        for (int i = 0; i < s->wall_count; i++)
            if (inside_distance(s->walls[i].start, wall_end(s, i), m) >= 0) walls_inside++;
        if (walls_inside == s->wall_count) return candidate;
    }
    return NO_ROOM;
}

/* ---- Actions ---- */

static void select_room(struct Editor *const e)
{
    const int room = room_at_mouse(e);
    if (room == NO_ROOM) return;
    e->selected = room;
    say(e, "");
}

static void drag_corner(struct Editor *const e)
{
    const struct Vec2 to = mouse_snapped(e);
    const struct Vec2 now = e->map.sectors[e->selected].walls[e->corner].start;
    if (to.x == now.x && to.y == now.y) return;

    struct Map changed = e->map;
    move_corner(&changed, e->selected, e->corner, to);
    const enum MapResult result = map_check(&changed);
    if (result != MAP_OK) {
        say(e, map_result_text[result]);
        return;
    }
    if (e->tool == TOOL_GRAB) remember(e); /* one undo step for the whole drag */
    e->tool = TOOL_DRAG;
    e->map = changed;
    e->save_state = UNSAVED;
    say(e, "Moved corner");
}

static void cycle_wall(struct Editor *const e)
{
    const int i = wall_at_mouse(e);
    if (i == NO_WALL) {
        say(e, "Right click a wall of the selected room");
        return;
    }
    struct Map changed = e->map;
    const enum MapResult result = cycle_portal(&changed, e->selected, i);
    char done[64] = "Wall is now solid";
    const int other = changed.sectors[e->selected].walls[i].neighbour;
    if (other != SOLID) SDL_snprintf(done, sizeof done, "Wall now leads to room %d", other);
    commit(e, &changed, result, done);
}

static void finish_room(struct Editor *const e)
{
    struct Map changed = e->map;
    const enum MapResult result = add_room(&changed, e->points, e->point_count,
                                           e->map.sectors[e->selected]);
    if (commit(e, &changed, result, "Added room") != MAP_OK) return; /* keep drawing */
    e->selected = e->map.sector_count - 1;
    e->tool = TOOL_SELECT;
}

static void place_point(struct Editor *const e)
{
    const struct Vec2 p = mouse_snapped(e);
    if (e->point_count > 0 && p.x == e->points[0].x && p.y == e->points[0].y) {
        finish_room(e);
    } else if (e->point_count == MAX_WALLS) {
        say(e, map_result_text[MAP_TOO_MANY_CORNERS]);
    } else {
        e->points[e->point_count++] = p;
    }
}

static void add_corner(struct Editor *const e)
{
    const int i = wall_at_mouse(e);
    struct Map changed = e->map;
    commit(e, &changed, i == NO_WALL ? MAP_NOT_ON_WALL
                                     : insert_corner(&changed, e->selected, i, mouse_snapped(e)),
           "Added corner");
}

static void delete_corner(struct Editor *const e)
{
    const int i = corner_at_mouse(e);
    if (i == NO_WALL) {
        say(e, "Point at a corner of the selected room");
        return;
    }
    struct Map changed = e->map;
    commit(e, &changed, remove_corner(&changed, e->selected, i), "Removed corner");
}

static void delete_selected(struct Editor *const e)
{
    struct Map changed = e->map;
    if (commit(e, &changed, delete_room(&changed, e->selected), "Deleted room") == MAP_OK)
        e->selected = e->selected < e->map.sector_count ? e->selected : e->map.sector_count - 1;
}

static void change_height(struct Editor *const e, const float direction, const SDL_Keymod mod)
{
    struct Map changed = e->map;
    struct Sector *const s = &changed.sectors[e->selected];
    float *const height = mod & SDL_KMOD_SHIFT ? &s->ceiling : &s->floor;
    *height = (roundf(*height / HEIGHT_STEP) + direction) / 10;
    commit(e, &changed, MAP_OK, mod & SDL_KMOD_SHIFT ? "Moved ceiling" : "Moved floor");
}

static void change_colour(struct Editor *const e)
{
    struct Map changed = e->map;
    struct Colour *const c = &changed.sectors[e->selected].colour;
    int next = 0;
    for (int i = 0; i < PALETTE_COUNT; i++)
        if (PALETTE[i].r == c->r && PALETTE[i].g == c->g && PALETTE[i].b == c->b)
            next = (i + 1) % PALETTE_COUNT;
    *c = PALETTE[next];
    commit(e, &changed, MAP_OK, "Changed colour");
}

static void move_start(struct Editor *const e)
{
    struct Map changed = e->map;
    changed.start = mouse_snapped(e);
    changed.start_sector = e->selected;
    commit(e, &changed, MAP_OK, "Moved player start");
}

static void turn_start(struct Editor *const e)
{
    struct Map changed = e->map;
    changed.start_degrees = (changed.start_degrees + 315) % 360;
    commit(e, &changed, MAP_OK, "Turned player start");
}

/* Facing the middle of a room, to the nearest 45 degrees. */
static int facing_middle(const struct Sector *const s, const struct Vec2 at)
{
    struct Vec2 sum = { 0, 0 };
    for (int i = 0; i < s->wall_count; i++) {
        sum.x += s->walls[i].start.x / (float)s->wall_count;
        sum.y += s->walls[i].start.y / (float)s->wall_count;
    }
    const float angle = atan2f(sum.y - at.y, sum.x - at.x) * 4 / acosf(-1);
    return ((int)roundf(angle) * 45 + 360) % 360;
}

static void toggle_spawn(struct Editor *const e)
{
    const struct Vec2 at = mouse_snapped(e);
    struct Map changed = e->map;
    for (int i = 0; i < changed.spawn_count; i++) {
        const struct Spawn *const s = &changed.spawns[i];
        if (s->sector != e->selected || s->at.x != at.x || s->at.y != at.y) continue;
        remove_spawn(&changed, i);
        commit(e, &changed, MAP_OK, "Removed spawn");
        return;
    }
    const int degrees = facing_middle(&changed.sectors[e->selected], at);
    commit(e, &changed, add_spawn(&changed, (struct Spawn){ at, degrees, e->selected }), "Added spawn");
}

static void place_teleporter(struct Editor *const e)
{
    const struct Vec2 at = mouse_snapped(e);
    struct Map changed = e->map;
    if (e->teleport == HAS_ENTRANCE) {
        e->teleport = NO_ENTRANCE;
        if (e->entrance_sector >= changed.sector_count) return;
        commit(e, &changed, add_teleporter(&changed, (struct Teleporter){
            e->entrance, at, e->entrance_sector, e->selected,
            facing_middle(&changed.sectors[e->selected], at) }), "Added teleporter");
        return;
    }
    for (int i = 0; i < changed.teleporter_count; i++) {
        const struct Teleporter *const t = &changed.teleporters[i];
        if (t->from_sector != e->selected || t->from.x != at.x || t->from.y != at.y) continue;
        remove_teleporter(&changed, i);
        commit(e, &changed, MAP_OK, "Removed teleporter");
        return;
    }
    e->teleport = HAS_ENTRANCE;
    e->entrance = at;
    e->entrance_sector = e->selected;
    say(e, "Way in placed. Select the other room and press J for the way out");
}

static void cycle_item_time(struct Editor *const e)
{
    static const int TIMES[] = { 0, 30, 60, 90, 120, 180 };
    enum { TIME_COUNT = sizeof TIMES / sizeof TIMES[0] };
    const struct Vec2 at = mouse_snapped(e);
    struct Map changed = e->map;
    for (int i = 0; i < changed.item_count; i++) {
        struct Item *const item = &changed.items[i];
        if (item->sector != e->selected || item->at.x != at.x || item->at.y != at.y) continue;
        int next = 0;
        for (int k = 0; k < TIME_COUNT; k++)
            if (TIMES[k] == item->seconds) next = (k + 1) % TIME_COUNT;
        item->seconds = TIMES[next];
        char done[64] = "Spawns at the usual time for its kind";
        if (item->seconds > 0) SDL_snprintf(done, sizeof done, "Spawns every %d seconds", item->seconds);
        commit(e, &changed, MAP_OK, done);
        return;
    }
    say(e, "Point at an item in the selected room");
}

/* Each press on the same place gives the next kind of item, then none. */
static void cycle_item(struct Editor *const e)
{
    const struct Vec2 at = mouse_snapped(e);
    struct Map changed = e->map;
    for (int i = 0; i < changed.item_count; i++) {
        struct Item *const item = &changed.items[i];
        if (item->sector != e->selected || item->at.x != at.x || item->at.y != at.y) continue;
        if (item->kind + 1 < ITEM_COUNT) {
            item->kind++;
            commit(e, &changed, MAP_OK, item_names[item->kind]);
        } else {
            remove_item(&changed, i);
            commit(e, &changed, MAP_OK, "Removed item");
        }
        return;
    }
    commit(e, &changed, add_item(&changed, ITEM_SNIPER, e->selected, at), item_names[ITEM_SNIPER]);
}

static void toggle_target(struct Editor *const e)
{
    const struct Vec2 at = mouse_snapped(e);
    struct Map changed = e->map;
    for (int i = 0; i < changed.target_count; i++) {
        const struct Target *const t = &changed.targets[i];
        if (t->sector != e->selected || t->a.x != at.x || t->a.y != at.y) continue;
        remove_target(&changed, i);
        commit(e, &changed, MAP_OK, "Removed target");
        return;
    }
    commit(e, &changed, add_target(&changed, e->selected, at), "Added target");
}

static void walk_target(struct Editor *const e)
{
    struct Map changed = e->map;
    for (int i = changed.target_count - 1; i >= 0; i--) {
        struct Target *const t = &changed.targets[i];
        if (t->sector != e->selected) continue;
        t->b = mouse_snapped(e);
        t->speed = t->a.x == t->b.x && t->a.y == t->b.y ? 0 : WALK_SPEED;
        commit(e, &changed, MAP_OK, t->speed > 0 ? "Target walks to here and back" : "Target stands still");
        return;
    }
    say(e, "No target in the selected room: add one with T");
}

static void undo(struct Editor *const e)
{
    if (e->undo_count == 0) {
        say(e, "Nothing to undo");
        return;
    }
    e->map = e->undo[--e->undo_count];
    if (e->selected >= e->map.sector_count) e->selected = e->map.sector_count - 1;
    e->save_state = UNSAVED;
    say(e, "Undone");
}

static void save(struct Editor *const e)
{
    const enum MapResult result = map_save(&e->map, e->path);
    if (result == MAP_OK) {
        e->save_state = SAVED;
        SDL_snprintf(e->status, sizeof e->status, "Saved %s", e->path);
    } else {
        say(e, map_result_text[result]);
    }
}

static void next_grid(struct Editor *const e)
{
    int next = 0;
    for (int i = 0; i < GRID_COUNT; i++)
        if (GRIDS[i] == e->grid) next = (i + 1) % GRID_COUNT;
    e->grid = GRIDS[next];
}

static void zoom(struct Editor *const e, const float steps)
{
    /* Keep the place under the mouse where it is. */
    const struct Vec2 before = mouse_world(e);
    e->zoom = fminf(fmaxf(e->zoom * powf(1.15f, steps), MIN_ZOOM), MAX_ZOOM);
    const struct Vec2 after = mouse_world(e);
    e->centre.x += before.x - after.x;
    e->centre.y += before.y - after.y;
}

/* ---- Input ---- */

static void key_view(struct Editor *const e, const SDL_Keycode key)
{
    const float step = 60 / e->zoom;
    switch (key) {
    case SDLK_LEFT:  e->centre.x -= step; break;
    case SDLK_RIGHT: e->centre.x += step; break;
    case SDLK_UP:    e->centre.y += step; break;
    case SDLK_DOWN:  e->centre.y -= step; break;
    case SDLK_G:     next_grid(e); break;
    case SDLK_EQUALS: /* + without Shift */
    case SDLK_PLUS:
    case SDLK_KP_PLUS:  zoom(e, KEY_ZOOM); break;
    case SDLK_MINUS:
    case SDLK_KP_MINUS: zoom(e, -KEY_ZOOM); break;
    default: break;
    }
}

static void key_drawing(struct Editor *const e, const SDL_Keycode key)
{
    switch (key) {
    case SDLK_RETURN:
    case SDLK_KP_ENTER:  finish_room(e); break;
    case SDLK_BACKSPACE: if (e->point_count > 0) e->point_count--; break;
    case SDLK_ESCAPE:    e->tool = TOOL_SELECT; say(e, "Cancelled"); break;
    default: break;
    }
}

static void key_select(struct Editor *const e, const SDL_Keycode key, const SDL_Keymod mod)
{
    if (mod & SDL_KMOD_CTRL) {
        if (key == SDLK_S) save(e);
        if (key == SDLK_Z) undo(e);
        return;
    }
    switch (key) {
    case SDLK_N: e->tool = TOOL_DRAW; e->point_count = 0; say(e, ""); break;
    case SDLK_I: add_corner(e); break;
    case SDLK_X: delete_corner(e); break;
    case SDLK_C: change_colour(e); break;
    case SDLK_P: move_start(e); break;
    case SDLK_R: turn_start(e); break;
    case SDLK_T: toggle_target(e); break;
    case SDLK_O: cycle_item(e); break;
    case SDLK_L: cycle_item_time(e); break;
    case SDLK_U: toggle_spawn(e); break;
    case SDLK_J: place_teleporter(e); break;
    case SDLK_M: walk_target(e); break;
    case SDLK_DELETE:   delete_selected(e); break;
    case SDLK_PAGEUP:   change_height(e, 1, mod); break;
    case SDLK_PAGEDOWN: change_height(e, -1, mod); break;
    default: break;
    }
}

static void button_down(struct Editor *const e, const int button)
{
    if (e->tool == TOOL_DRAW) {
        if (button == SDL_BUTTON_LEFT) place_point(e);
        return;
    }
    if (e->tool != TOOL_SELECT) return;

    if (button == SDL_BUTTON_LEFT) {
        e->corner = corner_at_mouse(e);
        if (e->corner == NO_WALL) select_room(e);
        else e->tool = TOOL_GRAB;
    }
    if (button == SDL_BUTTON_RIGHT) cycle_wall(e);
    if (button == SDL_BUTTON_MIDDLE) e->tool = TOOL_PAN;
}

void editor_event(struct Editor *const e, const SDL_Event *const event)
{
    switch (event->type) {
    case SDL_EVENT_MOUSE_MOTION:
        if (e->tool == TOOL_PAN) {
            e->centre.x -= (event->motion.x - e->mouse.x) / e->zoom;
            e->centre.y += (event->motion.y - e->mouse.y) / e->zoom;
        }
        e->mouse = (SDL_FPoint){ event->motion.x, event->motion.y };
        if (e->tool == TOOL_GRAB || e->tool == TOOL_DRAG) drag_corner(e);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        e->mouse = (SDL_FPoint){ event->button.x, event->button.y };
        button_down(e, event->button.button);
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if ((event->button.button == SDL_BUTTON_LEFT && (e->tool == TOOL_GRAB || e->tool == TOOL_DRAG)) ||
            (event->button.button == SDL_BUTTON_MIDDLE && e->tool == TOOL_PAN))
            e->tool = TOOL_SELECT;
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        zoom(e, event->wheel.y);
        break;
    case SDL_EVENT_KEY_DOWN:
        key_view(e, event->key.key);
        if (e->tool == TOOL_DRAW) key_drawing(e, event->key.key);
        else if (e->tool == TOOL_SELECT) key_select(e, event->key.key, event->key.mod);
        break;
    default:
        break;
    }
}

/* ---- Drawing ---- */

static void line(const struct Editor *const e, SDL_Renderer *const r,
                 const struct Vec2 a, const struct Vec2 b)
{
    const SDL_FPoint p = to_screen(e, a), q = to_screen(e, b);
    SDL_RenderLine(r, p.x, p.y, q.x, q.y);
}

static void square(const struct Editor *const e, SDL_Renderer *const r,
                   const struct Vec2 at, const float size)
{
    const SDL_FPoint p = to_screen(e, at);
    const SDL_FRect box = { p.x - size / 2, p.y - size / 2, size, size };
    SDL_RenderFillRect(r, &box);
}

static void draw_grid(const struct Editor *const e, SDL_Renderer *const r)
{
    float step = e->grid;
    while (step * e->zoom < 8) step *= 2; /* too fine to see when zoomed out */

    const float half_w = SCREEN_W / 2.0f / e->zoom, half_h = SCREEN_H / 2.0f / e->zoom;
    const int x0 = (int)floorf((e->centre.x - half_w) / step);
    const int x1 = (int)ceilf((e->centre.x + half_w) / step);
    const int y0 = (int)floorf((e->centre.y - half_h) / step);
    const int y1 = (int)ceilf((e->centre.y + half_h) / step);
    for (int i = x0; i <= x1; i++) {
        const Uint8 light = i == 0 ? 70 : 34;
        const float x = to_screen(e, (struct Vec2){ (float)i * step, 0 }).x;
        SDL_SetRenderDrawColor(r, light, light, light, 255);
        SDL_RenderLine(r, x, 0, x, SCREEN_H);
    }
    for (int i = y0; i <= y1; i++) {
        const Uint8 light = i == 0 ? 70 : 34;
        const float y = to_screen(e, (struct Vec2){ 0, (float)i * step }).y;
        SDL_SetRenderDrawColor(r, light, light, light, 255);
        SDL_RenderLine(r, 0, y, SCREEN_W, y);
    }
}

static void fill_room(const struct Editor *const e, SDL_Renderer *const r,
                      const struct Sector *const s, const float opacity)
{
    SDL_Vertex corners[MAX_WALLS];
    int triangles[MAX_WALLS * 3];
    int count = 0;
    for (int i = 0; i < s->wall_count; i++) {
        corners[i] = (SDL_Vertex){
            .position = to_screen(e, s->walls[i].start),
            .color = { (float)s->colour.r / 255, (float)s->colour.g / 255,
                       (float)s->colour.b / 255, opacity },
        };
        if (i < 2) continue;
        triangles[count++] = 0;
        triangles[count++] = i - 1;
        triangles[count++] = i;
    }
    SDL_RenderGeometry(r, NULL, corners, s->wall_count, triangles, count);
}

static void outline_room(const struct Editor *const e, SDL_Renderer *const r,
                         const struct Sector *const s, const float light)
{
    for (int i = 0; i < s->wall_count; i++) {
        const float green = s->walls[i].neighbour == SOLID ? 0.85f : 0.15f;
        SDL_SetRenderDrawColorFloat(r, light, green * light, 0, 1);
        line(e, r, s->walls[i].start, wall_end(s, i));
    }
}

static void draw_start(const struct Editor *const e, SDL_Renderer *const r)
{
    const float radians = (float)e->map.start_degrees * acosf(-1) / 180;
    const SDL_FPoint p = to_screen(e, e->map.start);
    SDL_SetRenderDrawColor(r, 80, 220, 255, 255);
    square(e, r, e->map.start, 9);
    SDL_RenderLine(r, p.x, p.y, p.x + cosf(radians) * 18, p.y - sinf(radians) * 18);
}

static void draw_items(const struct Editor *const e, SDL_Renderer *const r)
{
    SDL_SetRenderDrawColor(r, 120, 255, 220, 255);
    for (int i = 0; i < e->map.item_count; i++) {
        const SDL_FPoint p = to_screen(e, e->map.items[i].at);
        square(e, r, e->map.items[i].at, 7);
        SDL_RenderDebugText(r, p.x + 7, p.y - 4, item_names[e->map.items[i].kind]);
    }
}

static void draw_spawns(const struct Editor *const e, SDL_Renderer *const r)
{
    SDL_SetRenderDrawColor(r, 80, 160, 255, 255);
    for (int i = 0; i < e->map.spawn_count; i++) {
        const SDL_FPoint p = to_screen(e, e->map.spawns[i].at);
        const float radians = (float)e->map.spawns[i].degrees * acosf(-1) / 180;
        square(e, r, e->map.spawns[i].at, 7);
        SDL_RenderLine(r, p.x, p.y, p.x + cosf(radians) * 14, p.y - sinf(radians) * 14);
    }
}

static void draw_teleporters(const struct Editor *const e, SDL_Renderer *const r)
{
    SDL_SetRenderDrawColor(r, 200, 120, 255, 255);
    for (int i = 0; i < e->map.teleporter_count; i++) {
        square(e, r, e->map.teleporters[i].from, 11);
        square(e, r, e->map.teleporters[i].to, 5);
        line(e, r, e->map.teleporters[i].from, e->map.teleporters[i].to);
    }
    if (e->teleport == NO_ENTRANCE) return;
    square(e, r, e->entrance, 11);
    line(e, r, e->entrance, mouse_snapped(e));
}

static void draw_targets(const struct Editor *const e, SDL_Renderer *const r)
{
    SDL_SetRenderDrawColor(r, 255, 90, 200, 255);
    for (int i = 0; i < e->map.target_count; i++) {
        const struct Target *const t = &e->map.targets[i];
        line(e, r, t->a, t->b);
        square(e, r, t->a, 9);
        square(e, r, t->b, 5);
    }
}

/* The room a click would select. Nothing if the click would grab a corner. */
static void draw_hovered(const struct Editor *const e, SDL_Renderer *const r)
{
    const int room = room_at_mouse(e);
    if (e->tool != TOOL_SELECT || room == NO_ROOM || room == e->selected ||
        corner_at_mouse(e) != NO_WALL) return;
    const struct Sector *const s = &e->map.sectors[room];
    fill_room(e, r, s, 0.2f);
    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    for (int i = 0; i < s->wall_count; i++) line(e, r, s->walls[i].start, wall_end(s, i));
    SDL_RenderDebugTextFormat(r, e->mouse.x + 14, e->mouse.y + 14, "room %d", room);
}

/* The selected room, and where the wall under the mouse leads. */
static void draw_selected(const struct Editor *const e, SDL_Renderer *const r)
{
    const struct Sector *const s = &e->map.sectors[e->selected];
    const int wall = wall_at_mouse(e), corner = corner_at_mouse(e);

    fill_room(e, r, s, 0.35f);
    if (wall != NO_WALL && s->walls[wall].neighbour != SOLID)
        fill_room(e, r, &e->map.sectors[s->walls[wall].neighbour], 0.35f);
    outline_room(e, r, s, 1);
    if (wall != NO_WALL && corner == NO_WALL) {
        SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
        line(e, r, s->walls[wall].start, wall_end(s, wall));
    }
    for (int i = 0; i < s->wall_count; i++) {
        if (i == corner) SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
        else             SDL_SetRenderDrawColor(r, 255, 220, 0, 255);
        square(e, r, s->walls[i].start, i == corner ? 9 : 5);
    }
}

static void draw_new_room(const struct Editor *const e, SDL_Renderer *const r)
{
    SDL_SetRenderDrawColor(r, 120, 255, 120, 255);
    for (int i = 0; i < e->point_count; i++) {
        square(e, r, e->points[i], i == 0 ? 9 : 5);
        line(e, r, e->points[i], i + 1 < e->point_count ? e->points[i + 1] : mouse_snapped(e));
    }
}

static void draw_panels(const struct Editor *const e, SDL_Renderer *const r)
{
    const char *const *const help = e->tool == TOOL_DRAW ? DRAW_HELP : HELP;
    const int count = e->tool == TOOL_DRAW ? DRAW_HELP_COUNT : HELP_COUNT;
    const struct Sector *const s = &e->map.sectors[e->selected];
    const struct Vec2 m = mouse_snapped(e);
    const int wall = wall_at_mouse(e);

    const SDL_FRect help_box = { 0, 0, 312, (float)count * 12 + 16 };
    const SDL_FRect info_box = { 0, SCREEN_H - 44, SCREEN_W, 44 };
    SDL_SetRenderDrawColor(r, 0, 0, 0, 200);
    SDL_RenderFillRect(r, &help_box);
    SDL_RenderFillRect(r, &info_box);

    SDL_SetRenderDrawColor(r, 170, 170, 170, 255);
    for (int i = 0; i < count; i++) SDL_RenderDebugText(r, 8, 8 + (float)i * 12, help[i]);

    char behind[32] = "";
    if (wall != NO_WALL && s->walls[wall].neighbour == SOLID) SDL_strlcpy(behind, "solid wall", sizeof behind);
    else if (wall != NO_WALL) SDL_snprintf(behind, sizeof behind, "leads to room %d", s->walls[wall].neighbour);
    SDL_RenderDebugTextFormat(r, 8, SCREEN_H - 34, "Room %d of %d   floor %.1f   ceiling %.1f   grid %g   at %g, %g   %s",
                              e->selected, e->map.sector_count, s->floor, s->ceiling, e->grid, m.x, m.y, behind);

    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    SDL_RenderDebugTextFormat(r, 8, SCREEN_H - 18, "%s%s", e->save_state == SAVED ? "" : "[unsaved] ", e->status);
}

void editor_draw(const struct Editor *const e, SDL_Renderer *const r)
{
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 16, 16, 20, 255);
    SDL_RenderClear(r);

    draw_grid(e, r);
    for (int n = 0; n < e->map.sector_count; n++) outline_room(e, r, &e->map.sectors[n], 0.5f);
    draw_hovered(e, r);
    if (e->tool != TOOL_DRAW) draw_selected(e, r);
    draw_teleporters(e, r);
    draw_spawns(e, r);
    draw_items(e, r);
    draw_targets(e, r);
    draw_start(e, r);
    if (e->tool == TOOL_DRAW) draw_new_room(e, r);

    SDL_SetRenderDrawColor(r, 120, 255, 120, 255);
    square(e, r, mouse_snapped(e), 3);
    draw_panels(e, r);
}

/* ---- Setup ---- */

enum MapResult editor_init(struct Editor *const e, const char *const path)
{
    e->path = path;
    e->zoom = 12;
    e->grid = 1;
    e->save_state = SAVED;

    int bad_line;
    const enum MapResult result = map_load(&e->map, path, &bad_line);
    if (result == MAP_FILE_MISSING) {
        map_new(&e->map);
        SDL_Log("%s does not exist: starting a new map", path);
        return MAP_OK;
    }
    if (result != MAP_OK && bad_line > 0) SDL_Log("%s, line %d: %s", path, bad_line, map_result_text[result]);
    else if (result != MAP_OK)            SDL_Log("%s: %s", path, map_result_text[result]);
    return result;
}

void editor_open(struct Editor *const e, const int sector, const struct Vec2 at)
{
    e->tool = TOOL_SELECT;
    e->teleport = NO_ENTRANCE;
    e->selected = sector;
    e->centre = at;
    say(e, "");
}

enum SaveState editor_warn_unsaved(struct Editor *const e)
{
    const enum SaveState before = e->save_state;
    if (before == UNSAVED) {
        e->save_state = UNSAVED_WARNED;
        say(e, "You have unsaved changes! Ctrl+S saves. Quit again to lose them.");
    }
    return before;
}
