#pragma once

#include "map.h"

/* Changes to a map. They don't check the result: run map_check afterwards and
   throw the changed map away if it fails. */

/* Add a room with these corners, in either direction. Floor, ceiling and colour
   come from style. Walls lying exactly against a free wall are connected. */
enum MapResult add_room(struct Map *const map, const struct Vec2 *const corners, const int count,
                        const struct Sector style);
enum MapResult delete_room(struct Map *const map, const int s);

enum MapResult add_item(struct Map *const map, const enum ItemKind kind, const int s,
                        const struct Vec2 at);
void remove_item(struct Map *const map, const int i);

enum MapResult add_teleporter(struct Map *const map, const struct Teleporter teleporter);
void remove_teleporter(struct Map *const map, const int i);
enum MapResult add_spawn(struct Map *const map, const struct Spawn spawn);
void remove_spawn(struct Map *const map, const int i);

/* A standing target. */
enum MapResult add_target(struct Map *const map, const int s, const struct Vec2 at);
void remove_target(struct Map *const map, const int i);

/* Move a corner, taking along the same corner of every room connected there. */
void move_corner(struct Map *const map, const int s, const int i, const struct Vec2 to);

/* Split wall i in two at a point on it. */
enum MapResult insert_corner(struct Map *const map, const int s, const int i, const struct Vec2 at);
enum MapResult remove_corner(struct Map *const map, const int s, const int i);

/* Step through what is behind a wall: solid, then each room that fits. */
enum MapResult cycle_portal(struct Map *const map, const int s, const int i);
