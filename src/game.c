#include "game.h"

#include <math.h>

enum { DOUBLE_JUMP_TICKS = TICK_RATE / 2 };
enum { COLLIDE_PASSES = 3, TOUCH_REACH = 3, MAX_ROOMS_PER_TICK = 8 };
enum Fit { BLOCKED, FITS };

static const float DT = 1.0f / TICK_RATE;

/* ---- Tune the feel here. Metres and seconds. ---- */
static const float RUN_SPEED     = 10.0f;
static const float GROUND_ACCEL  = 10.0f; /* higher = reach full speed sooner */
static const float AIR_ACCEL     = 1.0f;  /* higher = more steering in the air */
static const float MAX_SPEED     = 40.0f; /* a safety limit: strafe jumping rarely gets near it */
static const float FRICTION      = 6.0f;  /* higher = stop sooner */
static const float STOP_SPEED    = 3.0f;  /* below this, friction stops fading */
static const float GRAVITY       = 25.0f;
static const float JUMP_SPEED    = 8.4f;  /* jump height = this squared / 2 / GRAVITY */
/* static const float DOUBLE_JUMP   = 2.5f;  extra JUMP_SPEED for a quick second jump off a ledge or stairs */
static const float STEP_HEIGHT   = 0.45f; /* walk up this without jumping */
static const float EYE_CATCH_UP  = 14.0f; /* higher = stairs feel sharper */

static const float PLAYER_RADIUS = 0.3f;
static const float PLAYER_HEIGHT = 1.8f;

static const float MAX_MOVE      = 0.1f;  /* longer moves are checked in several steps */
static const float MAX_FALL      = 40.0f;
static const float MAX_EYE_LAG   = 0.5f;
static const float EYE_MARGIN    = 0.05f; /* keep the eye off floors and ceilings */

static const float PORTAL_GAP    = 0.0001f; /* never stand closer to a portal line */
static const float SKIN          = 0.001f;  /* closer than this to the edge isn't touching */

/* The heights the player's body has room in. */
struct Space { float floor, ceiling; };

static struct Space space_in(const struct Sector *const s)
{
    return (struct Space){ s->floor, s->ceiling };
}

static struct Space narrow(const struct Space space, const struct Sector *const s)
{
    return (struct Space){ fmaxf(space.floor, s->floor), fminf(space.ceiling, s->ceiling) };
}

/* Can a player in this space also reach into this sector? Their body is then in
   both at once, so there must be headroom for both together. */
static enum Fit fits(const struct Player *const p, const struct Space space,
                     const struct Sector *const s)
{
    const struct Space both = narrow(space, s);
    if (s->floor - p->z > STEP_HEIGHT + SKIN) return BLOCKED;
    return both.ceiling - fmaxf(p->z, both.floor) >= PLAYER_HEIGHT - SKIN ? FITS : BLOCKED;
}

/* Skimming: will the jump carry the player up over this ledge? Then bumping into
   its face on the way costs no speed. */
static enum Fit will_clear(const struct Player *const p, const struct Space space,
                           const struct Sector *const ledge)
{
    if (p->ground == ON_GROUND || p->climb <= 0) return BLOCKED;
    const float top = p->z + p->climb * p->climb / (2 * GRAVITY);
    if (ledge->floor - top > STEP_HEIGHT) return BLOCKED;
    const struct Space both = narrow(space, ledge);
    return both.ceiling - both.floor >= PLAYER_HEIGHT ? FITS : BLOCKED;
}

static struct Vec2 nearest_point(const struct Vec2 a, const struct Vec2 b, const struct Vec2 p)
{
    const float t = fminf(fmaxf(along(a, b, p), 0), 1);
    return (struct Vec2){ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t };
}

/* Push the player out of walls, ledges too high to step on and gaps too low to
   enter. Only the movement going into the wall is lost, so you slide along it.
   Walls just through a nearby portal count too, up to reach portals away. */
static void collide(struct Player *const p, const struct Map *const map, const int sector,
                    const int reach, const struct Space space)
{
    const struct Sector *const s = &map->sectors[sector];
    for (int i = 0; i < s->wall_count; i++) {
        const struct Vec2 near = nearest_point(s->walls[i].start, wall_end(s, i), p->pos);
        const float dx = p->pos.x - near.x, dy = p->pos.y - near.y;
        const float dist = hypotf(dx, dy);
        if (dist >= PLAYER_RADIUS) continue;

        const int other = s->walls[i].neighbour;
        if (other != SOLID && fits(p, space, &map->sectors[other]) == FITS) {
            if (reach > 0)
                collide(p, map, other, reach - 1, narrow(space, &map->sectors[other]));
        } else if (dist > 0) {
            const float nx = dx / dist, ny = dy / dist;
            p->pos.x = near.x + nx * PLAYER_RADIUS;
            p->pos.y = near.y + ny * PLAYER_RADIUS;
            if (other != SOLID && will_clear(p, space, &map->sectors[other]) == FITS) continue;
            const float into = fminf(p->velocity.x * nx + p->velocity.y * ny, 0);
            p->velocity.x -= nx * into;
            p->velocity.y -= ny * into;
        }
    }
}

/* Narrow space down to what every sector touching the player's body allows. You
   stand on the highest floor under any part of you. */
static void touch(const struct Player *const p, const struct Map *const map, const int sector,
                  const int reach, struct Space *const space)
{
    const struct Sector *const s = &map->sectors[sector];
    *space = narrow(*space, s);
    if (reach == 0) return;

    for (int i = 0; i < s->wall_count; i++) {
        const int other = s->walls[i].neighbour;
        if (other == SOLID || fits(p, *space, &map->sectors[other]) == BLOCKED) continue;
        const struct Vec2 near = nearest_point(s->walls[i].start, wall_end(s, i), p->pos);
        if (hypotf(p->pos.x - near.x, p->pos.y - near.y) < PLAYER_RADIUS - SKIN)
            touch(p, map, other, reach - 1, space);
    }
}

/* The wall through which a straight line leaves a sector, or NO_WALL if it doesn't. */
static int exit_wall(const struct Sector *const s, const struct Vec2 from, const struct Vec2 to)
{
    int best = NO_WALL;
    float best_miss = 0;
    for (int i = 0; i < s->wall_count; i++) {
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        const float after = inside_distance(a, b, to);
        if (after >= -PORTAL_GAP) continue;

        /* Several walls can be behind us, so take the one we actually went through. */
        const float before = fmaxf(inside_distance(a, b, from), 0);
        const float u = before / (before - after);
        const struct Vec2 hit = { from.x + (to.x - from.x) * u, from.y + (to.y - from.y) * u };
        const float t = along(a, b, hit);
        const float miss = fmaxf(fmaxf(-t, t - 1), 0) * hypotf(b.x - a.x, b.y - a.y);
        if (best == NO_WALL || miss < best_miss) {
            best = i;
            best_miss = miss;
        }
    }
    return best;
}

/* Practically on a portal line: stay just inside the room we are already in, or
   we could flip between the two rooms every tick. */
static void keep_off_portals(struct Player *const p, const struct Sector *const s)
{
    for (int i = 0; i < s->wall_count; i++) {
        if (s->walls[i].neighbour == SOLID) continue;
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        const float dist = inside_distance(a, b, p->pos);
        if (dist >= PORTAL_GAP) continue;
        const float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
        p->pos.x += dy / len * (PORTAL_GAP - dist);
        p->pos.y -= dx / len * (PORTAL_GAP - dist);
    }
}

/* Follow the player's step through any portals. BLOCKED = it ended in a wall. */
static enum Fit change_rooms(struct Player *const p, const struct Map *const map,
                             const struct Vec2 from)
{
    int sector = p->sector;
    for (int n = 0; n < MAX_ROOMS_PER_TICK; n++) {
        const struct Sector *const s = &map->sectors[sector];
        const int i = exit_wall(s, from, p->pos);
        if (i == NO_WALL) {
            p->sector = sector;
            keep_off_portals(p, s);
            return FITS;
        }
        sector = s->walls[i].neighbour;
        if (sector == SOLID || fits(p, space_in(s), &map->sectors[sector]) == BLOCKED) return BLOCKED;
    }
    return BLOCKED;
}

static void slow_down(struct Player *const p)
{
    const float speed = hypotf(p->velocity.x, p->velocity.y);
    if (speed == 0) return;
    const float left = fmaxf(speed - fmaxf(speed, STOP_SPEED) * FRICTION * DT, 0);
    p->velocity.x *= left / speed;
    p->velocity.y *= left / speed;
}

/* Speed up in the wanted direction, until moving fast enough in that direction.
   Speed in other directions is kept, and that is what makes strafe jumping work:
   aim a little to the side of where you are flying, and you get faster. */
static void speed_up(struct Player *const p, const struct Input in, const float accel)
{
    /* Stop diagonal movement from being faster. */
    const float len = fmaxf(hypotf(in.forward, in.right), 1);
    const float forward = in.forward / len, right = in.right / len;
    const float amount = hypotf(forward, right);
    if (amount == 0) return;

    const float c = cosf(p->angle), s = sinf(p->angle);
    const struct Vec2 want = { (c * forward + s * right) / amount,
                               (s * forward - c * right) / amount };
    const float missing = RUN_SPEED * amount - (p->velocity.x * want.x + p->velocity.y * want.y);
    const float gain = fminf(fmaxf(missing, 0), accel * RUN_SPEED * amount * DT);
    p->velocity.x += want.x * gain;
    p->velocity.y += want.y * gain;

    const float speed = hypotf(p->velocity.x, p->velocity.y);
    if (speed > MAX_SPEED) {
        p->velocity.x *= MAX_SPEED / speed;
        p->velocity.y *= MAX_SPEED / speed;
    }
}

static float speed_change(const float speed, const float angle)
{
    const float missing = RUN_SPEED - speed * cosf(angle);
    const float gain = fminf(fmaxf(missing, 0), AIR_ACCEL * RUN_SPEED * DT);
    return hypotf(speed + gain * cosf(angle), gain * sinf(angle)) - speed;
}

struct StrafeZone strafe_zone(const float speed)
{
    const float push = AIR_ACCEL * RUN_SPEED * DT;
    const float best = fminf((RUN_SPEED - push) / speed, 1);
    return (struct StrafeZone){ acosf(best), acosf(best * STRAFE_GOOD),
                                acosf(-push / (2 * speed)) };
}

float strafe_gain(const float speed, const float angle)
{
    return speed_change(speed, angle) / speed_change(speed, strafe_zone(speed).best);
}

static void move_sideways(struct Player *const p, const struct Map *const map)
{
    const float distance = hypotf(p->velocity.x, p->velocity.y) * DT;
    const int steps = 1 + (int)(distance / MAX_MOVE);
    const float time = DT / (float)steps;

    for (int n = 0; n < steps; n++) {
        const struct Vec2 from = p->pos;
        p->pos.x += p->velocity.x * time;
        p->pos.y += p->velocity.y * time;
        const struct Sector *const here = &map->sectors[p->sector];
        for (int i = 0; i < COLLIDE_PASSES; i++)
            collide(p, map, p->sector, TOUCH_REACH, space_in(here));
        if (change_rooms(p, map, from) == BLOCKED) {
            p->pos = from;
            p->velocity = (struct Vec2){ 0, 0 };
            return;
        }
    }
}

static void move_up_down(struct Player *const p, const struct Map *const map)
{
    struct Space space = space_in(&map->sectors[p->sector]);
    touch(p, map, p->sector, TOUCH_REACH, &space);

    float z = p->z;
    if (p->ground == IN_AIR) {
        z += p->climb * DT - GRAVITY * DT * DT / 2;
        p->climb = fmaxf(p->climb - GRAVITY * DT, -MAX_FALL);
    }
    if (z > space.ceiling - PLAYER_HEIGHT) {
        z = space.ceiling - PLAYER_HEIGHT;
        p->climb = fminf(p->climb, 0);
    }

    /* On the ground, follow stairs down instead of flying off every step. */
    const float reach_down = p->ground == ON_GROUND ? STEP_HEIGHT : 0;
    p->z = z;
    if (p->climb <= 0 && z <= space.floor + reach_down) {
        p->z = space.floor;
        p->climb = 0;
        p->ground = ON_GROUND;
    } else {
        p->z = fmaxf(z, space.floor);
        p->ground = IN_AIR;
    }

    /* The feet jump from step to step. The eyes glide after them. */
    const float lag = (p->eye_lag - (p->z - z)) * (1 - EYE_CATCH_UP * DT);
    p->eye_lag = fminf(fmaxf(lag, -MAX_EYE_LAG), MAX_EYE_LAG);
}

void turn_player(struct Player *const p, const float turn, const float look)
{
    p->angle -= turn;
    p->pitch = fminf(fmaxf(p->pitch + look, -MAX_PITCH), MAX_PITCH);
}

void push_player(struct Player *const p, const struct Vec2 push, const float up)
{
    p->velocity.x += push.x;
    p->velocity.y += push.y;
    const float speed = hypotf(p->velocity.x, p->velocity.y);
    if (speed > MAX_SPEED) {
        p->velocity.x *= MAX_SPEED / speed;
        p->velocity.y *= MAX_SPEED / speed;
    }
    p->climb = fminf(p->climb + up, MAX_FALL);
    if (p->climb > 0) p->ground = IN_AIR;
}

float eye_height(const struct Map *const map, const struct Player *const p)
{
    const struct Sector *const here = &map->sectors[p->sector];
    return fmaxf(fminf(p->z + EYE_HEIGHT + p->eye_lag, here->ceiling - EYE_MARGIN),
                 here->floor + EYE_MARGIN);
}

struct Player player_at(const struct Map *const map, const struct Vec2 at, const int degrees,
                        const int sector)
{
    return (struct Player){
        .pos = at,
        .z = map->sectors[sector].floor,
        .angle = (float)degrees * acosf(-1) / 180,
        .ground = ON_GROUND,
        .sector = sector,
    };
}

struct Player spawn(const struct Map *const map)
{
    return player_at(map, map->start, map->start_degrees, map->start_sector);
}

/* A second jump soon after the first, from higher ground, goes higher. Then the
   next one is normal again. */
static void jump(struct Player *const p)
{
    p->climb = JUMP_SPEED;
    if (p->double_jump > 0 && p->z - p->jumped_from > STEP_HEIGHT) {
        /* p->climb += DOUBLE_JUMP;
        p->double_jump = 0; */
    } else {
        p->double_jump = DOUBLE_JUMP_TICKS;
    }
    p->jumped_from = p->z;
    p->ground = IN_AIR;
}

void tick(struct Player *const p, const struct Map *const map, const struct Input in)
{
    turn_player(p, in.turn, in.look);

    /* Jump before friction: jumping the moment you land keeps all your speed. */
    if (p->ground == ON_GROUND && in.jump == HELD) {
        jump(p);
    } else if (p->double_jump > 0) {
        p->double_jump--;
    }
    if (p->ground == ON_GROUND) slow_down(p);
    speed_up(p, in, p->ground == ON_GROUND ? GROUND_ACCEL : AIR_ACCEL);

    move_sideways(p, map);
    move_up_down(p, map);
}

struct Player player_between(const struct Map *const map, const struct Player before,
                             const struct Player after, const float t)
{
    struct Player p = after;
    p.sector = before.sector;
    p.pos.x = before.pos.x + (after.pos.x - before.pos.x) * t;
    p.pos.y = before.pos.y + (after.pos.y - before.pos.y) * t;
    if (change_rooms(&p, map, before.pos) == BLOCKED) return after;
    p.z = before.z + (after.z - before.z) * t;
    p.eye_lag = before.eye_lag + (after.eye_lag - before.eye_lag) * t;
    return p;
}
