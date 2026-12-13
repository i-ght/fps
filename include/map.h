#pragma once

#include "geometry.h"

enum { MAX_WALLS = 16, MAX_SECTORS = 256 };
enum { MAX_TARGETS = 32 };
enum { MAX_COURSES = 4, MAX_COURSE_ROOMS = 32, COURSE_NAME_SIZE = 16 };
enum { SOLID = -1, NO_WALL = -1 };

struct Colour { unsigned char r, g, b; };

struct Wall {
    struct Vec2 start;
    int neighbour; /* SOLID, or the sector its portal leads to */
};

/* A sector is a convex room. Its walls run clockwise seen from above, and each
   wall ends where the next one starts. */
struct Sector {
    float floor, ceiling;
    struct Colour colour;
    int wall_count;
    struct Wall walls[MAX_WALLS];
};

/* Show the strafe jumping trainer? */
enum Guide { GUIDE_OFF, GUIDE_ON };

/* A timed run. The clock starts on going from the player start's room into the
   first room, and stops in the last. Going into a room not listed ends the run. */
struct Course {
    char name[COURSE_NAME_SIZE];
    int room_count;
    int rooms[MAX_COURSE_ROOMS];
};

/* Something to shoot. Walks back and forth between a and b, or stands at a. */
struct Target {
    struct Vec2 a, b;
    float speed; /* metres per second; 0 = standing */
    int sector;
};

struct Map {
    int target_count;
    struct Target targets[MAX_TARGETS];
    int course_count;
    struct Course courses[MAX_COURSES];
    enum Guide guide;
    struct Vec2 start; /* where the player begins */
    int start_degrees; /* 0 = east, 90 = north */
    int start_sector;
    int sector_count;
    struct Sector sectors[MAX_SECTORS];
};

enum MapResult {
    MAP_OK,
    MAP_TOO_MANY_ROOMS, MAP_TOO_MANY_CORNERS, MAP_TOO_FEW_CORNERS,
    MAP_NOT_CONVEX, MAP_TOO_LOW, MAP_TOO_FAR, MAP_BAD_PORTAL,
    MAP_START_OUTSIDE, MAP_LAST_ROOM, MAP_NO_MATCH, MAP_NOT_ON_WALL, MAP_BAD_TARGET, MAP_TOO_MANY_TARGETS, MAP_BAD_COURSE, MAP_IN_COURSE,
    MAP_FILE_MISSING, MAP_FILE_BAD, MAP_NOT_SAVED,
    MAP_RESULT_COUNT
};

extern const char *const map_result_text[MAP_RESULT_COUNT];

struct Vec2 wall_end(const struct Sector *const s, const int i);

/* The wall of sector `other` that lies exactly against wall i of sector s, or NO_WALL. */
int matching_wall(const struct Map *const map, const int s, const int i, const int other);

/* Is this map safe to play? Everything loaded or edited must pass. */
enum MapResult map_check(const struct Map *const map);

/* One square room. */
void map_new(struct Map *const map);

/* On MAP_FILE_BAD, line says where. 0 = the file reads fine but map_check failed. */
enum MapResult map_load(struct Map *const map, const char *const path, int *const line);
enum MapResult map_save(const struct Map *const map, const char *const path);
