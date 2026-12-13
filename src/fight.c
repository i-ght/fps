#include "fight.h"

#include <math.h>

const struct PartShape part_shapes[PART_COUNT] = {
    [BODY] = { 0.32f, 0.0f, 1.45f },
    [HEAD] = { 0.17f, 1.45f, 1.8f },
};

static const float PARALLEL = 0.0000001f;

struct Vec2 part_corner(const enum Part part, const struct Vec2 centre, const int i)
{
    const float angle = -(float)(i % TARGET_SIDES) * 2 * acosf(-1) / TARGET_SIDES;
    const float radius = part_shapes[part].radius;
    return (struct Vec2){ centre.x + cosf(angle) * radius, centre.y + sinf(angle) * radius };
}

struct Vec2 target_position(const struct Target *const t, const float time)
{
    const float length = hypotf(t->b.x - t->a.x, t->b.y - t->a.y);
    if (t->speed <= 0 || length <= 0) return t->a;
    /* Back and forth between a and b. */
    const float walked = fmodf(fmaxf(time, 0) / TICK_RATE * t->speed, 2 * length);
    const float u = (walked < length ? walked : 2 * length - walked) / length;
    return (struct Vec2){ t->a.x + (t->b.x - t->a.x) * u, t->a.y + (t->b.y - t->a.y) * u };
}

/* How fast the shot approaches the line a-b from its inside. */
static float approach(const struct Shot *const s, const struct Vec2 a, const struct Vec2 b)
{
    const float dx = b.x - a.x, dy = b.y - a.y;
    return (dx * s->direction.y - dy * s->direction.x) / hypotf(dx, dy);
}

/* Distance at which the shot enters a part of a target, or -1. */
static float hit_part(const struct Shot *const s, const enum Part part,
                      const struct Vec2 centre, const float floor)
{
    float enter = 0, leave = s->length;
    for (int i = 0; i < TARGET_SIDES; i++) {
        const struct Vec2 a = part_corner(part, centre, i), b = part_corner(part, centre, i + 1);
        const float inside = inside_distance(a, b, s->eye), speed = approach(s, a, b);
        if (fabsf(speed) < PARALLEL) {
            if (inside < 0) return -1;
        } else if (speed < 0) {
            enter = fmaxf(enter, inside / speed);
        } else {
            leave = fminf(leave, inside / speed);
        }
    }
    const float low = floor + part_shapes[part].low - s->eye_height;
    const float high = floor + part_shapes[part].high - s->eye_height;
    if (fabsf(s->climb) < PARALLEL) {
        if (low > 0 || high < 0) return -1;
    } else {
        enter = fmaxf(enter, fminf(low / s->climb, high / s->climb));
        leave = fminf(leave, fmaxf(low / s->climb, high / s->climb));
    }
    return enter > 0 && enter <= leave ? enter : -1;
}

static void hit_targets(struct Shot *const s, const struct Fight *const f,
                        const struct Map *const map, const int sector, const float time)
{
    for (int i = 0; i < map->target_count; i++) {
        const struct Target *const t = &map->targets[i];
        if (t->sector != sector || f->targets[i].respawn > 0) continue;
        for (int part = 0; part < PART_COUNT; part++) {
            const float at = hit_part(s, part, target_position(t, time),
                                      map->sectors[sector].floor);
            if (at < 0) continue;
            s->length = at;
            s->hit = part == HEAD ? HIT_HEAD : HIT_BODY;
            s->target = i;
        }
    }
}

/* The wall through which the shot leaves a sector. at = the distance there. */
static int leave_sector(const struct Shot *const s, const struct Sector *const sector,
                        float *const at)
{
    int best = NO_WALL;
    float best_miss = 0;
    for (int i = 0; i < sector->wall_count; i++) {
        const struct Vec2 a = sector->walls[i].start, b = wall_end(sector, i);
        const float speed = approach(s, a, b);
        if (speed < PARALLEL) continue;
        const float t = fmaxf(inside_distance(a, b, s->eye), 0) / speed;
        const struct Vec2 hit = { s->eye.x + s->direction.x * t, s->eye.y + s->direction.y * t };
        const float u = along(a, b, hit);
        const float miss = fmaxf(fmaxf(-u, u - 1), 0) * hypotf(b.x - a.x, b.y - a.y);
        if (best == NO_WALL || miss < best_miss) {
            best = i;
            best_miss = miss;
            *at = t;
        }
    }
    return best;
}

struct Shot aim(const struct Fight *const f, const struct Map *const map,
                const struct Player *const p, const float time)
{
    struct Shot s = {
        .eye = p->pos,
        .eye_height = eye_height(map, p),
        .direction = { cosf(p->angle) * cosf(p->pitch), sinf(p->angle) * cosf(p->pitch) },
        .climb = sinf(p->pitch),
    };

    int sector = p->sector;
    float entered = 0;
    for (int n = 0; n < map->sector_count; n++) {
        const struct Sector *const here = &map->sectors[sector];
        float wall_at = 0;
        const int wall = leave_sector(&s, here, &wall_at);

        /* Does it reach the floor or ceiling before the wall? */
        const float level = s.climb < 0 ? here->floor : here->ceiling;
        const float level_at = fabsf(s.climb) < PARALLEL ? -1 : (level - s.eye_height) / s.climb;
        int next = wall == NO_WALL ? SOLID : here->walls[wall].neighbour;
        s.length = wall_at;
        if (level_at >= 0 && (wall == NO_WALL || level_at < wall_at)) {
            s.length = level_at;
            next = SOLID;
        }

        hit_targets(&s, f, map, sector, time);
        if (s.piece_count < MAX_BEAM_PIECES)
            s.pieces[s.piece_count++] = (struct BeamPiece){ sector, entered, s.length };
        if (s.hit != HIT_NOTHING || next == SOLID) break;

        /* Through the doorway, or into the wall above or below it? */
        const float height = s.eye_height + s.climb * wall_at;
        if (height <= map->sectors[next].floor || height >= map->sectors[next].ceiling) break;
        sector = next;
        entered = wall_at;
    }
    return s;
}

void fight_reset(struct Fight *const f, const struct Map *const map)
{
    *f = (struct Fight){ 0 };
    for (int i = 0; i < map->target_count; i++) f->targets[i].health = FULL_HEALTH;
}

/* Fire from exactly what was on screen at the click: the player and the targets
   part-way between two ticks, and the mouse where it was then. */
static void fire(struct Fight *const f, const struct Map *const map, const struct Player before,
                 const struct Player now, const struct Input in)
{
    struct Player shooter = player_between(map, before, now, in.fire_time);
    turn_player(&shooter, in.fire_turn, in.fire_look);
    f->shot = aim(f, map, &shooter, (float)(f->ticks - 1) + in.fire_time);
    f->shot_tick = f->ticks;
    f->reload = RELOAD_TICKS;
    f->shots++;
    if (f->shot.hit == HIT_NOTHING) return;

    struct TargetState *const t = &f->targets[f->shot.target];
    f->hits++;
    if (f->shot.hit == HIT_HEAD) f->heads++;
    t->health -= f->shot.hit == HIT_HEAD ? HEAD_DAMAGE : BODY_DAMAGE;
    if (t->health > 0) return;
    t->respawn = RESPAWN_TICKS;
    f->kills++;
}

void fight_tick(struct Fight *const f, const struct Map *const map, const struct Player before,
                const struct Player now, const struct Input in)
{
    for (int i = 0; i < map->target_count; i++) {
        struct TargetState *const t = &f->targets[i];
        if (t->respawn > 0 && --t->respawn == 0) t->health = FULL_HEALTH;
    }
    if (f->reload > 0) f->reload--;
    if (in.fire == HELD && f->reload == 0) fire(f, map, before, now, in);
    f->ticks++;
}
