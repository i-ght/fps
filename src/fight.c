#include "fight.h"

#include <math.h>

const struct PartShape part_shapes[PART_COUNT] = {
    [BODY] = { 0.3f, 0.0f, 1.45f }, /* as wide as a player is kept off walls */
    [HEAD] = { 0.17f, 1.45f, 1.8f },
};

static const float DT = 1.0f / TICK_RATE;
static const float PARALLEL = 0.0000001f;

/* ---- Tune here. Metres and seconds. Weapons are in weapon.c. ---- */
enum {
    MELEE_DAMAGE  = 100,               /* a whole shield */
    MELEE_TICKS   = TICK_RATE * 8 / 10,
    SWITCH_TICKS  = TICK_RATE * 4 / 10,
    THROW_TICKS   = TICK_RATE,         /* between grenades */
    THROW_BUSY    = TICK_RATE * 4 / 10, /* no shooting just after throwing */
    /* Grenade reload: press reload this soon after throwing to do both at once. */
    THROW_RELOAD  = TICK_RATE * 12 / 100,
    /* Backpack reload: reload, reload, switch, each this soon after the last. */
    TAP_TICKS     = TICK_RATE * 3 / 10,
    EMPTY_TICKS   = TICK_RATE * 3 / 10,
    GRENADE_FUSE  = TICK_RATE,         /* starts when it first lands */
    LONGEST_LIFE  = 8 * TICK_RATE,     /* of anything flying */
    CAMO_TICKS    = 45 * TICK_RATE,
    SEEN_TICKS    = TICK_RATE / 2,     /* how long firing spoils camo */
    TELEPORT_WAIT = TICK_RATE / 4
};
static const float MELEE_RANGE     = 2.0f;
static const float THROW_SPEED     = 18.0f;
static const float THROW_UP        = 2.0f;  /* extra upwards */
static const float GRENADE_GRAVITY = 13.0f;
static const float BOUNCE          = 0.45f; /* speed kept, straight back off walls */
static const float FLOOR_BOUNCE    = 0.25f; /* low, so one dropped at your feet stays there */
static const float SCRAPE          = 0.75f; /* speed kept, along the surface */
static const float ROLL            = 0.97f; /* speed kept per tick, rolling */
static const float SOFT_BOUNCE     = 1.2f;  /* m/s: slower than this it rolls */
static const float ROCKET_SPEED    = 32.0f;
static const float ITEM_MIDDLE     = 0.4f;  /* above the floor */
static const float ITEM_HOP        = 3.0f;  /* extra upwards, so blasts lift items off ledges */
static const float AT_REST         = 0.05f; /* m/s */
static const float PICKUP_RANGE    = 1.0f;
static const float TELEPORT_RANGE  = 0.8f;
static const float CAMO_HIDDEN = 0.05f, CAMO_SEEN = 0.5f;
static const float PLAYER_WIDTH = 0.3f, PLAYER_TALL = 1.8f;
static const float OFF_SURFACE = 0.02f;

/* Everything comes back on the match clock, whenever it was taken: rockets at
   2:00, 4:00, 6:00... So everyone always knows what is coming, and when. */
const int item_seconds[ITEM_COUNT] = {
    [ITEM_ROCKETS] = 120,
    [ITEM_SNIPER] = 60, [ITEM_OVERSHIELD] = 60, [ITEM_CAMO] = 60,
    [ITEM_LIGHTNING] = 30, [ITEM_GRENADES] = 30, [ITEM_HEALTH] = 30,
};

/* How hard blasts throw each kind of item. Weapons go flying. */
static const float item_throw[ITEM_COUNT] = {
    [ITEM_SNIPER] = 2.5f, [ITEM_LIGHTNING] = 2.5f, [ITEM_ROCKETS] = 2.5f,
    [ITEM_GRENADES] = 1, [ITEM_HEALTH] = 1, [ITEM_OVERSHIELD] = 1, [ITEM_CAMO] = 1,
};

int item_period(const struct Item *const item)
{
    return (item->seconds > 0 ? item->seconds : item_seconds[item->kind]) * TICK_RATE;
}

int item_wait(const struct Fight *const f, const struct Item *const item)
{
    return item_period(item) - f->ticks % item_period(item);
}

/* Something everyone near can hear. */
static void event(struct Fight *const f, const enum EventKind kind, const struct Vec2 at)
{
    const struct Vec2 ear = f->fighters[ME].player.pos;
    if (f->event_count < MAX_EVENTS)
        f->events[f->event_count++] = (struct Event){ kind, hypotf(at.x - ear.x, at.y - ear.y) };
}

/* Something only one fighter hears. */
static void tell(struct Fight *const f, const enum EventKind kind, const int who)
{
    if (who == ME) event(f, kind, f->fighters[ME].player.pos);
}

static int down(const int ticks) { return ticks > 0 ? ticks - 1 : 0; }

/* ---- Bodies ---- */

struct Vec2 side_corner(const struct Vec2 centre, const float radius, const int i)
{
    const float angle = -(float)(i % BODY_SIDES) * 2 * acosf(-1) / BODY_SIDES;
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

/* Distance at which a line enters a part of a body before `range`, or -1. */
static float hit_part(const struct Line *const line, const float range, const enum Part part,
                      const struct Vec2 centre, const float floor)
{
    const struct PartShape *const shape = &part_shapes[part];
    float enter = 0, leave = range;
    for (int i = 0; i < BODY_SIDES; i++) {
        const struct Vec2 a = side_corner(centre, shape->radius, i);
        const struct Vec2 b = side_corner(centre, shape->radius, i + 1);
        const float inside = inside_distance(a, b, line->from), speed = approach(line, a, b);
        if (fabsf(speed) < PARALLEL) {
            if (inside < 0) return -1;
        } else if (speed < 0) {
            enter = fmaxf(enter, inside / speed);
        } else {
            leave = fminf(leave, inside / speed);
        }
    }
    const float low = floor + shape->low - line->height, high = floor + shape->high - line->height;
    if (fabsf(line->climb) < PARALLEL) {
        if (low > 0 || high < 0) return -1;
    } else {
        enter = fmaxf(enter, fminf(low / line->climb, high / line->climb));
        leave = fminf(leave, fmaxf(low / line->climb, high / line->climb));
    }
    return enter > 0 && enter <= leave ? enter : -1;
}

static struct Body *body_of(struct Fight *const f, const int body)
{
    return body < FIRST_TARGET ? &f->fighters[body].body : &f->targets[body - FIRST_TARGET];
}

const struct Body *body_state(const struct Fight *const f, const int body)
{
    return body < FIRST_TARGET ? &f->fighters[body].body : &f->targets[body - FIRST_TARGET];
}

static enum Present body_present(const struct Fight *const f, const struct Map *const map,
                                 const int body)
{
    if (body >= FIRST_TARGET + map->target_count) return ABSENT;
    if (body < FIRST_TARGET && f->fighters[body].present == ABSENT) return ABSENT;
    return body_state(f, body)->respawn == 0 ? PRESENT : ABSENT;
}

static enum Present touches(const struct Place *const p, const int sector)
{
    for (int i = 0; i < p->touching_count; i++)
        if (p->touching[i] == sector) return PRESENT;
    return ABSENT;
}

/* Add a sector and every room the body sticks into from there. */
static void find_touching(struct Place *const p, const struct Map *const map, const int sector)
{
    if (p->touching_count == MAX_TOUCHING || touches(p, sector) == PRESENT) return;
    p->touching[p->touching_count++] = sector;
    const struct Sector *const s = &map->sectors[sector];
    for (int i = 0; i < s->wall_count; i++) {
        if (s->walls[i].neighbour == SOLID) continue;
        const struct Vec2 a = s->walls[i].start, b = wall_end(s, i);
        const float u = fminf(fmaxf(along(a, b, p->at), 0), 1);
        const float distance = hypotf(a.x + (b.x - a.x) * u - p->at.x,
                                      a.y + (b.y - a.y) * u - p->at.y);
        if (distance < part_shapes[BODY].radius) find_touching(p, map, s->walls[i].neighbour);
    }
}

struct Place body_place(const struct Fight *const f, const struct Map *const map, const int body,
                        const float time)
{
    struct Place place = { .touching_count = 0 };
    if (body < FIRST_TARGET) {
        const struct Fighter *const fighter = &f->fighters[body];
        const float t = fminf(fmaxf(time - (float)(f->ticks - 1), 0), 1);
        const struct Player p = player_between(map, fighter->before, fighter->player, t);
        place.at = p.pos;
        place.feet = p.z;
        place.sector = p.sector;
    } else {
        const struct Target *const t = &map->targets[body - FIRST_TARGET];
        place.at = target_position(t, time);
        place.feet = map->sectors[t->sector].floor;
        place.sector = t->sector;
    }
    find_touching(&place, map, place.sector);
    return place;
}

float fighter_visibility(const struct Fighter *const fighter)
{
    if (fighter->camo == 0) return 1;
    return CAMO_HIDDEN + (CAMO_SEEN - CAMO_HIDDEN) * (float)fighter->seen / SEEN_TICKS;
}

/* The first body along a path, apart from one to ignore. Cuts the path short there. */
static int first_body(const struct Fight *const f, const struct Map *const map,
                      const struct Line *const line, struct Trace *const path, const float time,
                      const int ignored, enum Part *const part)
{
    int found = NO_BODY, found_piece = 0;
    float nearest = path->length;
    for (int body = 0; body < FIRST_TARGET + map->target_count; body++) {
        if (body == ignored || body_present(f, map, body) == ABSENT) continue;
        const struct Place place = body_place(f, map, body, time);
        for (int k = 0; k < PART_COUNT; k++) {
            const float at = hit_part(line, nearest, (enum Part)k, place.at, place.feet);
            if (at < 0) continue;
            /* Only if the line gets there in a room the body is really in. */
            for (int n = 0; n < path->piece_count; n++) {
                const struct Piece *const piece = &path->pieces[n];
                if (at < piece->from || at > piece->to) continue;
                if (touches(&place, piece->sector) == ABSENT) continue;
                nearest = at;
                found = body;
                found_piece = n;
                *part = (enum Part)k;
                break;
            }
        }
    }
    if (found == NO_BODY) return NO_BODY;
    path->pieces[found_piece].to = path->length = nearest;
    path->piece_count = found_piece + 1;
    path->sector = path->pieces[found_piece].sector;
    path->surface = SURFACE_NONE;
    return found;
}

struct Shot aim(const struct Fight *const f, const struct Map *const map, const int who,
                const struct Player *const p, const float time, const float range)
{
    struct Shot s = { .line = {
        .from = p->pos, .height = eye_height(map, p),
        .direction = { cosf(p->angle) * cosf(p->pitch), sinf(p->angle) * cosf(p->pitch) },
        .climb = sinf(p->pitch), .sector = p->sector,
    } };
    s.path = trace(map, &s.line, range);
    s.body = first_body(f, map, &s.line, &s.path, time, who, &s.part);
    return s;
}

/* ---- Damage ---- */

static void score(struct Fight *const f, const int who, const int points)
{
    f->fighters[who].score += points;
    if (f->fighters[who].score < SCORE_TO_WIN) return;
    f->winner = who;
    tell(f, who == ME ? EVENT_WON : EVENT_LOST, ME);
}

static void hurt_body(struct Fight *const f, const int body, const int damage, const int by)
{
    struct Body *const b = body_of(f, body);
    if (b->respawn > 0 || f->winner != NOBODY) return;
    b->hurt = hurt(&b->vitals, damage);
    b->hurt_tick = f->ticks;
    if (by != body) {
        f->fighters[by].last_hurt = body;
        f->fighters[by].last_hurt_tick = f->ticks;
        if (b->hurt == HURT_SHIELD_BROKE) tell(f, EVENT_SHIELD_BROKE, by);
    }
    if (body < FIRST_TARGET) {
        f->fighters[body].seen = SEEN_TICKS;
        if (b->hurt != HURT_DIED)
            tell(f, b->hurt == HURT_SHIELD_BROKE ? EVENT_MY_SHIELD_BROKE : EVENT_HURT, body);
    }
    if (b->hurt != HURT_DIED) return;

    b->respawn = RESPAWN_TICKS;
    if (body < FIRST_TARGET) {
        f->fighters[body].deaths++;
        event(f, EVENT_DIED, f->fighters[body].player.pos);
        score(f, by, by == body ? -1 : 1);
    }
    if (by == body) return;
    f->fighters[by].kills++;
    tell(f, EVENT_KILL, by);
}

/* How hard a blast hits a body: 1 = fully, 0 = not at all. Walls protect, unless
   the feet, middle or head can be seen from the blast. */
static float blast_strength(const struct Map *const map, const struct Blast *const b,
                            const struct BlastSpec *const spec, const struct Vec2 at,
                            const float feet, const int sector)
{
    const float nearest = fminf(fmaxf(b->z, feet), feet + PLAYER_TALL);
    const float flat = fmaxf(hypotf(at.x - b->pos.x, at.y - b->pos.y) - PLAYER_WIDTH, 0);
    const float distance = hypotf(flat, nearest - b->z);
    if (distance >= spec->outer) return 0;

    const float heights[] = { 0.1f, 0.9f, 1.7f };
    for (int i = 0; i < 3; i++)
        if (sight(map, b->pos, b->z, b->sector, at, feet + heights[i], sector) == IN_SIGHT)
            return fminf((spec->outer - distance) / (spec->outer - spec->inner), 1);
    return 0;
}

/* Blow items off their ledges, towards you or away from someone else. */
static void throw_items(struct Fight *const f, const struct Map *const map,
                        const struct Blast *const b, const struct BlastSpec *const spec)
{
    for (int i = 0; i < map->item_count; i++) {
        struct Projectile *const p = &f->loose[i];
        if (f->items[i] > 0) continue;
        const float dx = p->pos.x - b->pos.x, dy = p->pos.y - b->pos.y;
        const float dz = p->z + ITEM_MIDDLE - b->z;
        const float far = fmaxf(sqrtf(dx * dx + dy * dy + dz * dz), 0.01f);
        if (far >= spec->outer || sight(map, b->pos, b->z, b->sector, p->pos, p->z + ITEM_MIDDLE,
                                        p->sector) == HIDDEN_FROM) continue;
        const float strength = fminf((spec->outer - far) / (spec->outer - spec->inner), 1);
        const float thrown = strength * item_throw[map->items[i].kind];
        p->velocity.x += dx / far * spec->push * thrown;
        p->velocity.y += dy / far * spec->push * thrown;
        p->climb += (dz / far * spec->push + ITEM_HOP) * thrown;
        p->landed = IN_AIR;
    }
}

static void explode(struct Fight *const f, const struct Map *const map,
                    const struct Projectile *const p, const int spared)
{
    const struct BlastSpec *const spec = p->kind == ROCKET ? &rocket_blast : &grenade_blast;
    const struct Blast b = { p->pos, p->z, p->sector, f->ticks, spec->outer };
    f->blasts[f->blast_count++ % MAX_BLASTS] = b;
    event(f, EVENT_BLAST, b.pos);
    throw_items(f, map, &b, spec);

    for (int body = 0; body < FIRST_TARGET + map->target_count; body++) {
        if (body == spared || body_present(f, map, body) == ABSENT) continue;
        const struct Place at = body_place(f, map, body, (float)f->ticks);
        const float strength = blast_strength(map, &b, spec, at.at, at.feet, at.sector);
        if (strength <= 0) continue;
        if (body < FIRST_TARGET) {
            const float dx = at.at.x - b.pos.x, dy = at.at.y - b.pos.y;
            const float dz = at.feet + PLAYER_TALL / 2 - b.z;
            const float far = fmaxf(sqrtf(dx * dx + dy * dy + dz * dz), 0.01f);
            const float push = spec->push * strength / far;
            push_player(&f->fighters[body].player, (struct Vec2){ dx * push, dy * push }, dz * push);
        }
        const int damage = (int)((float)spec->damage * strength);
        if (damage == 0) continue;
        hurt_body(f, body, damage, p->owner);
        if (body != p->owner) tell(f, EVENT_HIT, p->owner);
    }
}

/* ---- Things that fly ---- */

static void launch(struct Fight *const f, const struct Projectile p)
{
    int slot = 0; /* a free one, or else the oldest */
    for (int i = 0; i < MAX_PROJECTILES; i++) {
        if (f->projectiles[i].kind == NO_PROJECTILE) {
            slot = i;
            break;
        }
        if (f->projectiles[i].fuse < f->projectiles[slot].fuse) slot = i;
    }
    f->projectiles[slot] = p;
}

static void land(struct Projectile *const p)
{
    if (p->landed == ON_GROUND) return;
    p->landed = ON_GROUND;
    p->fuse = GRENADE_FUSE;
}

static void bounce(struct Fight *const f, struct Projectile *const p, const struct Trace *const t)
{
    float impact;
    if (t->surface == SURFACE_LEVEL) {
        impact = fabsf(p->climb);
        const float kept = impact > SOFT_BOUNCE ? SCRAPE : ROLL;
        p->velocity.x *= kept;
        p->velocity.y *= kept;
        p->z += p->climb < 0 ? OFF_SURFACE : -OFF_SURFACE;
        p->climb *= impact > SOFT_BOUNCE ? -FLOOR_BOUNCE : 0;
    } else {
        const struct Vec2 n = t->normal;
        const float into = p->velocity.x * n.x + p->velocity.y * n.y;
        impact = fabsf(into);
        p->velocity.x = (p->velocity.x - n.x * into) * SCRAPE - n.x * into * BOUNCE;
        p->velocity.y = (p->velocity.y - n.y * into) * SCRAPE - n.y * into * BOUNCE;
        p->pos.x += n.x * OFF_SURFACE;
        p->pos.y += n.y * OFF_SURFACE;
    }
    land(p);
    if (impact > SOFT_BOUNCE) event(f, EVENT_BOUNCE, p->pos);
}

/* Move one tick, bouncing off whatever is in the way. Returns the body it hit. */
static int glide(struct Fight *const f, const struct Map *const map, struct Projectile *const p)
{
    p->was = p->pos;
    p->z_was = p->z;
    if (p->kind != ROCKET) p->climb -= GRENADE_GRAVITY * DT;
    const float speed = sqrtf(p->velocity.x * p->velocity.x + p->velocity.y * p->velocity.y +
                              p->climb * p->climb);
    if (speed == 0) return NO_BODY;

    const struct Line line = { p->pos, p->z, { p->velocity.x / speed, p->velocity.y / speed },
                               p->climb / speed, p->sector };
    struct Trace t = trace(map, &line, speed * DT);
    enum Part part = BODY;
    const int hit = p->kind == LOOSE_ITEM ? NO_BODY /* people pick those up */
                  : first_body(f, map, &line, &t, (float)f->ticks, p->owner, &part);

    const int stopped = t.surface != SURFACE_NONE || hit != NO_BODY;
    const float length = stopped ? fmaxf(t.length - OFF_SURFACE, 0) : t.length;
    p->pos = line_at(&line, length);
    p->z += p->climb / speed * length;
    for (int i = 0; i < t.piece_count; i++) /* backing off can cross a doorway again */
        if (length >= t.pieces[i].from) p->sector = t.pieces[i].sector;

    if (p->kind == ROCKET) {
        if (stopped) p->fuse = 0;
    } else if (hit != NO_BODY) { /* grenades drop off people */
        p->velocity.x *= -BOUNCE / 2;
        p->velocity.y *= -BOUNCE / 2;
        land(p);
    } else if (stopped) {
        bounce(f, p, &t);
    }
    return hit;
}

static void fly(struct Fight *const f, const struct Map *const map, struct Projectile *const p)
{
    const int hit = glide(f, map, p);
    if (p->kind == ROCKET && hit != NO_BODY) {
        const struct Vitals *const v = &body_state(f, hit)->vitals;
        f->fighters[p->owner].hits++;
        tell(f, EVENT_HIT, p->owner);
        hurt_body(f, hit, v->shield + v->health, p->owner); /* even through overshield */
    }
    if (p->fuse > 0 && --p->fuse > 0) return;
    const struct Projectile gone = *p;
    p->kind = NO_PROJECTILE;
    explode(f, map, &gone, gone.kind == ROCKET ? hit : NO_BODY);
}

/* ---- Items that get blown around ---- */

static void send_home(struct Fight *const f, const struct Map *const map, const int i)
{
    const struct Item *const item = &map->items[i];
    const float z = map->sectors[item->sector].floor + OFF_SURFACE;
    f->loose[i] = (struct Projectile){ .kind = LOOSE_ITEM, .pos = item->at, .was = item->at,
                                       .z = z, .z_was = z, .sector = item->sector,
                                       .landed = ON_GROUND };
}

static void move_items(struct Fight *const f, const struct Map *const map)
{
    for (int i = 0; i < map->item_count; i++) {
        struct Projectile *const p = &f->loose[i];
        f->items[i] = down(f->items[i]);
        /* On the clock, everything is back in its own place, taken or just moved. */
        if (f->ticks % item_period(&map->items[i]) == 0) send_home(f, map, i);
        if (f->items[i] > 0) continue;
        if (p->landed == ON_GROUND && hypotf(p->velocity.x, p->velocity.y) < AT_REST &&
            fabsf(p->climb) < AT_REST) {
            p->velocity = (struct Vec2){ 0, 0 };
            p->climb = 0;
            p->was = p->pos;
            p->z_was = p->z;
            continue;
        }
        glide(f, map, p);
    }
}

/* ---- What fighters do ---- */

static struct Gun new_gun(const enum WeaponId id)
{
    return (struct Gun){ OWNED, weapons[id].magazine, weapons[id].spare, 0 };
}

/* Bring a fighter to life with starting gear, as far from the others as possible. */
static void enter(struct Fight *const f, const struct Map *const map, const int who)
{
    struct Player best = spawn(map);
    float best_distance = -1;
    /* At the start of the match, you get the player start. */
    const int choices = f->ticks == 0 && who == ME ? 0 : map->spawn_count;
    for (int i = -1; i < choices; i++) {
        const struct Player p = i < 0 ? spawn(map)
            : player_at(map, map->spawns[i].at, map->spawns[i].degrees, map->spawns[i].sector);
        float nearest = 10000;
        for (int n = 0; n < MAX_FIGHTERS; n++) {
            const struct Fighter *const other = &f->fighters[n];
            if (n == who || other->present == ABSENT || other->body.respawn > 0) continue;
            nearest = fminf(nearest, hypotf(other->player.pos.x - p.pos.x,
                                            other->player.pos.y - p.pos.y));
        }
        if (nearest <= best_distance) continue;
        best = p;
        best_distance = nearest;
    }

    struct Fighter *const me = &f->fighters[who];
    me->player = me->before = best;
    me->body = (struct Body){ .vitals = { FULL_SHIELD, FULL_HEALTH, 0 } };
    for (int i = 0; i < WEAPON_COUNT; i++) me->guns[i] = (struct Gun){ NOT_OWNED, 0, 0, 0 };
    me->guns[PISTOL] = new_gun(PISTOL);
    me->held = PISTOL;
    /* None on timed courses: a blast would be a shortcut. */
    me->grenades = map->course_count > 0 ? 0 : START_GRENADES;
    me->reload_later = me->tapped = me->double_tapped = 0;
    me->wait = me->reload = me->throw_wait = me->melee_wait = me->camo = me->seen = 0;
}

static void switch_gun(struct Fight *const f, const int who, const enum WeaponId to)
{
    struct Fighter *const me = &f->fighters[who];
    if (me->guns[to].owned == NOT_OWNED || me->held == to) return;
    /* Putting a gun away stops its reload, unless you know the trick. A gun still
       reloading in the backpack carries on in your hands. */
    if (me->double_tapped > 0) me->guns[me->held].backpack = me->reload;
    me->held = to;
    me->reload = me->guns[to].backpack;
    me->guns[to].backpack = 0;
    me->reload_later = me->tapped = me->double_tapped = 0;
    if (me->wait < SWITCH_TICKS) me->wait = SWITCH_TICKS;
    tell(f, EVENT_SWITCH, who);
}

static void cycle_gun(struct Fight *const f, const int who, const int step)
{
    int to = (int)f->fighters[who].held;
    do to = (to + step + WEAPON_COUNT) % WEAPON_COUNT;
    while (f->fighters[who].guns[to].owned == NOT_OWNED);
    switch_gun(f, who, (enum WeaponId)to);
}

/* Out of ammo: take the next gun that has some. */
static void switch_from_empty(struct Fight *const f, const int who)
{
    struct Fighter *const me = &f->fighters[who];
    for (int i = 1; i < WEAPON_COUNT; i++) {
        const enum WeaponId to = (enum WeaponId)(((int)me->held + i) % WEAPON_COUNT);
        if (me->guns[to].loaded + me->guns[to].spare == 0) continue;
        switch_gun(f, who, to);
        return;
    }
    me->wait = EMPTY_TICKS;
    tell(f, EVENT_EMPTY, who);
}

static void start_reload(struct Fight *const f, const int who)
{
    struct Fighter *const me = &f->fighters[who];
    const struct Gun *const gun = &me->guns[me->held];
    const struct Weapon *const w = &weapons[me->held];
    if (me->reload > 0 || gun->spare == 0 || gun->loaded == w->magazine) return;
    me->reload = w->reload_ticks;
    tell(f, EVENT_RELOAD, who);
}

static void finish_reload(struct Fight *const f, const int who, const enum WeaponId id)
{
    struct Gun *const gun = &f->fighters[who].guns[id];
    const int space = weapons[id].magazine - gun->loaded;
    const int moved = gun->spare < space ? gun->spare : space;
    gun->loaded += moved;
    gun->spare -= moved;
    tell(f, EVENT_READY, who);
}

/* The reload button. During a throw it has to wait, except right at the start. */
static void press_reload(struct Fight *const f, const int who, const enum Button pressed)
{
    struct Fighter *const me = &f->fighters[who];
    if (pressed == HELD) {
        if (me->tapped > 0) me->double_tapped = TAP_TICKS;
        me->tapped = TAP_TICKS;
    } else if (me->reload_later == 0) {
        return;
    }
    const int since_throw = THROW_TICKS - me->throw_wait;
    if (since_throw >= THROW_BUSY || (pressed == HELD && since_throw <= THROW_RELOAD)) {
        me->reload_later = 0;
        start_reload(f, who);
    } else if (me->reload == 0) {
        me->reload_later = 1;
    }
}

static void fire(struct Fight *const f, const struct Map *const map, const int who,
                 const struct Player *const shooter, const float time)
{
    struct Fighter *const me = &f->fighters[who];
    const enum WeaponId id = me->held;
    struct Gun *const gun = &me->guns[id];
    const struct Weapon *const w = &weapons[id];
    if (gun->loaded == 0) {
        if (gun->spare > 0) start_reload(f, who);
        else switch_from_empty(f, who);
        return;
    }
    gun->loaded--;
    me->wait = w->fire_ticks;
    me->seen = SEEN_TICKS;
    me->shots++;
    event(f, (enum EventKind)id, me->player.pos);

    const struct Shot s = aim(f, map, who, shooter, time, w->range);
    if (id == ROCKETS) {
        launch(f, (struct Projectile){
            .kind = ROCKET, .owner = who, .pos = s.line.from, .was = s.line.from,
            .z = s.line.height, .z_was = s.line.height,
            .velocity = { s.line.direction.x * ROCKET_SPEED, s.line.direction.y * ROCKET_SPEED },
            .climb = s.line.climb * ROCKET_SPEED,
            .sector = s.line.sector, .fuse = LONGEST_LIFE,
        });
        return;
    }
    me->shot = s;
    me->shot.weapon = id;
    me->shot_tick = f->ticks;
    if (s.body == NO_BODY) return;

    const int damage = shot_damage(id, &body_state(f, s.body)->vitals, s.part);
    const enum EventKind kind = damage != w->damage ? EVENT_HEADSHOT : EVENT_HIT;
    me->hits++;
    if (kind == EVENT_HEADSHOT) me->heads++;
    tell(f, kind, who);
    hurt_body(f, s.body, damage, who);
}

static void throw_grenade(struct Fight *const f, const struct Map *const map, const int who,
                          const struct Player *const p)
{
    struct Fighter *const me = &f->fighters[who];
    me->grenades--;
    me->throw_wait = THROW_TICKS;
    me->reload = 0;
    me->seen = SEEN_TICKS;
    if (me->wait < THROW_BUSY) me->wait = THROW_BUSY;
    event(f, EVENT_THROW, p->pos);

    const float flat = cosf(p->pitch) * THROW_SPEED, eye = eye_height(map, p);
    launch(f, (struct Projectile){
        .kind = GRENADE, .owner = who, .pos = p->pos, .was = p->pos, .z = eye, .z_was = eye,
        .velocity = { cosf(p->angle) * flat + p->velocity.x, sinf(p->angle) * flat + p->velocity.y },
        .climb = sinf(p->pitch) * THROW_SPEED + THROW_UP + p->climb,
        .sector = p->sector, .fuse = LONGEST_LIFE,
    });
}

static void melee(struct Fight *const f, const struct Map *const map, const int who,
                  const struct Player *const p, const float time)
{
    struct Fighter *const me = &f->fighters[who];
    me->melee_wait = MELEE_TICKS;
    me->reload = 0;
    me->seen = SEEN_TICKS;
    if (me->wait < MELEE_TICKS / 2) me->wait = MELEE_TICKS / 2;
    const struct Shot s = aim(f, map, who, p, time, MELEE_RANGE);
    event(f, s.body == NO_BODY ? EVENT_MELEE : EVENT_MELEE_HIT, p->pos);
    if (s.body != NO_BODY) hurt_body(f, s.body, MELEE_DAMAGE, who);
}

/* ---- Items and teleporters ---- */

enum Taken { LEFT_THERE, TAKEN };

static enum Taken take_gun(struct Fight *const f, const int who, const enum WeaponId id)
{
    struct Gun *const gun = &f->fighters[who].guns[id];
    const struct Weapon *const w = &weapons[id];
    if (gun->owned == NOT_OWNED) {
        *gun = new_gun(id);
        switch_gun(f, who, id);
        return TAKEN;
    }
    /* Already have one: take its ammo. */
    if (w->most_spare == 0) {
        if (gun->loaded == w->magazine) return LEFT_THERE;
        gun->loaded = w->magazine;
        return TAKEN;
    }
    if (gun->spare == w->most_spare) return LEFT_THERE;
    gun->spare += w->magazine + w->spare;
    if (gun->spare > w->most_spare) gun->spare = w->most_spare;
    return TAKEN;
}

static enum Taken take_item(struct Fight *const f, const int who, const enum ItemKind kind)
{
    struct Fighter *const me = &f->fighters[who];
    struct Vitals *const v = &me->body.vitals;
    switch (kind) {
    case ITEM_SNIPER:    return take_gun(f, who, SNIPER);
    case ITEM_LIGHTNING: return take_gun(f, who, LIGHTNING);
    case ITEM_ROCKETS:   return take_gun(f, who, ROCKETS);
    case ITEM_GRENADES:
        if (me->grenades >= MOST_GRENADES) return LEFT_THERE;
        me->grenades = me->grenades + 2 < MOST_GRENADES ? me->grenades + 2 : MOST_GRENADES;
        return TAKEN;
    case ITEM_HEALTH:
        if (v->health >= FULL_HEALTH) return LEFT_THERE;
        v->health = FULL_HEALTH;
        return TAKEN;
    case ITEM_OVERSHIELD:
        if (v->shield >= OVERSHIELD) return LEFT_THERE;
        v->shield = OVERSHIELD;
        return TAKEN;
    case ITEM_CAMO:
        me->camo = CAMO_TICKS;
        return TAKEN;
    case ITEM_COUNT: break;
    }
    return LEFT_THERE;
}

static void touch_items(struct Fight *const f, const struct Map *const map, const int who)
{
    const struct Player *const p = &f->fighters[who].player;
    for (int i = 0; i < map->item_count; i++) {
        const struct Item *const item = &map->items[i];
        const struct Projectile *const at = &f->loose[i];
        if (f->items[i] > 0) continue;
        if (hypotf(at->pos.x - p->pos.x, at->pos.y - p->pos.y) > PICKUP_RANGE) continue;
        if (p->z - at->z > PICKUP_RANGE || at->z - p->z > PLAYER_TALL) continue;
        if (sight(map, p->pos, p->z + PLAYER_TALL / 2, p->sector, at->pos, at->z + ITEM_MIDDLE,
                  at->sector) == HIDDEN_FROM) continue;
        if (take_item(f, who, item->kind) == LEFT_THERE) continue;
        f->items[i] = item_wait(f, item);
        event(f, item->kind == ITEM_OVERSHIELD || item->kind == ITEM_CAMO ? EVENT_POWERUP
                                                                         : EVENT_PICKUP, p->pos);
    }
}

/* You keep your speed, but come out facing and moving the teleporter's way. It
   doesn't work while someone is standing in the way out. */
static void touch_teleporters(struct Fight *const f, const struct Map *const map, const int who)
{
    struct Fighter *const me = &f->fighters[who];
    struct Player *const p = &me->player;
    for (int i = 0; i < map->teleporter_count; i++) {
        const struct Teleporter *const t = &map->teleporters[i];
        if (t->from_sector != p->sector) continue;
        if (hypotf(t->from.x - p->pos.x, t->from.y - p->pos.y) > TELEPORT_RANGE) continue;
        if (p->z - map->sectors[t->from_sector].floor > TELEPORT_RANGE) continue;
        for (int n = 0; n < MAX_FIGHTERS; n++) {
            const struct Fighter *const other = &f->fighters[n];
            if (n == who || other->present == ABSENT || other->body.respawn > 0) continue;
            if (other->player.sector == t->to_sector &&
                hypotf(other->player.pos.x - t->to.x, other->player.pos.y - t->to.y) < TELEPORT_RANGE)
                return;
        }
        const float speed = hypotf(p->velocity.x, p->velocity.y), pitch = p->pitch;
        event(f, EVENT_TELEPORT, p->pos);
        *p = player_at(map, t->to, t->degrees, t->to_sector);
        p->pitch = pitch;
        p->velocity = (struct Vec2){ cosf(p->angle) * speed, sinf(p->angle) * speed };
        me->before = *p; /* so nothing is drawn in between */
        event(f, EVENT_TELEPORT, p->pos);
        return;
    }
}

/* ---- Every tick ---- */

void fight_reset(struct Fight *const f, const struct Map *const map, const enum Present bot)
{
    *f = (struct Fight){ .winner = NOBODY };
    for (int i = 0; i < map->target_count; i++)
        f->targets[i].vitals = (struct Vitals){ FULL_SHIELD, FULL_HEALTH, 0 };
    for (int i = 0; i < map->item_count; i++) send_home(f, map, i);
    for (int i = 0; i < MAX_FIGHTERS; i++) {
        f->fighters[i].last_hurt = NO_BODY;
        if (i != ME && bot == ABSENT) continue;
        enter(f, map, i);
        f->fighters[i].present = PRESENT;
    }
}

static void act(struct Fight *const f, const struct Map *const map, const int who,
                const struct Input in)
{
    struct Fighter *const me = &f->fighters[who];
    me->wait = down(me->wait);
    me->throw_wait = down(me->throw_wait);
    me->melee_wait = down(me->melee_wait);
    me->camo = down(me->camo);
    me->seen = down(me->seen);
    me->tapped = down(me->tapped);
    me->double_tapped = down(me->double_tapped);
    if (me->reload > 0 && --me->reload == 0) finish_reload(f, who, me->held);
    for (int i = 0; i < WEAPON_COUNT; i++)
        if (me->guns[i].backpack > 0 && --me->guns[i].backpack == 0)
            finish_reload(f, who, (enum WeaponId)i);
    if (recharge(&me->body.vitals, f->ticks) == RECHARGE_STARTED) tell(f, EVENT_RECHARGE, who);

    touch_items(f, map, who);

    /* Exactly what was on screen at the click: the fighter part-way between two
       ticks, and the mouse where it was then. */
    struct Player p = player_between(map, me->before, me->player, in.fire_time);
    turn_player(&p, in.fire_turn, in.fire_look);
    const float time = (float)(f->ticks - 1) + in.fire_time;
    if (in.melee == HELD && me->melee_wait == 0) melee(f, map, who, &p, time);
    if (in.grenade == HELD && me->throw_wait == 0 && me->grenades > 0) throw_grenade(f, map, who, &p);
    press_reload(f, who, in.reload);
    if (in.cycle_gun != 0) cycle_gun(f, who, in.cycle_gun);
    if (in.pick_gun > 0 && in.pick_gun <= WEAPON_COUNT)
        switch_gun(f, who, (enum WeaponId)(in.pick_gun - 1));
    if (me->wait > 0 || me->reload > 0) return;
    if (in.fire == HELD) fire(f, map, who, &p, time);
    else if (me->guns[me->held].loaded == 0) start_reload(f, who);
}

static void move(struct Fight *const f, const struct Map *const map, const int who,
                 const struct Input in)
{
    struct Fighter *const me = &f->fighters[who];
    /* The dead can look around, but not move. */
    const struct Input look_only = { .turn = in.turn, .look = in.look };
    me->before = me->player;
    tick(&me->player, map, me->body.respawn > 0 ? look_only : in);
    if (me->body.respawn == 0) touch_teleporters(f, map, who);
}

void fight_tick(struct Fight *const f, const struct Map *const map,
                const struct Input inputs[MAX_FIGHTERS])
{
    f->event_count = 0;
    if (f->winner != NOBODY) { /* the match is over: everything stops */
        for (int i = 0; i < MAX_FIGHTERS; i++) f->fighters[i].before = f->fighters[i].player;
        return;
    }
    move_items(f, map);
    for (int i = 0; i < map->target_count; i++) {
        struct Body *const t = &f->targets[i];
        if (t->respawn == 0) recharge(&t->vitals, f->ticks);
        else if (--t->respawn == 0) t->vitals = (struct Vitals){ FULL_SHIELD, FULL_HEALTH, 0 };
    }

    for (int n = 0; n < MAX_FIGHTERS; n++) {
        const int who = (n + f->ticks) % MAX_FIGHTERS; /* take turns going first */
        struct Fighter *const me = &f->fighters[who];
        if (me->present == ABSENT) continue;
        if (me->body.respawn == 0) act(f, map, who, inputs[who]);
        else if (--me->body.respawn == 0) enter(f, map, who);
    }
    for (int i = 0; i < MAX_PROJECTILES; i++)
        if (f->projectiles[i].kind != NO_PROJECTILE) fly(f, map, &f->projectiles[i]);
    for (int i = 0; i < MAX_FIGHTERS; i++)
        if (f->fighters[i].present == PRESENT) move(f, map, i, inputs[i]);
    f->ticks++;
}
