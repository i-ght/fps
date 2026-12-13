#include "bot.h"

#include <math.h>

const char *const bot_skill_names[BOT_SKILL_COUNT] = {
    [BOT_OFF] = "off", [BOT_EASY] = "easy", [BOT_NORMAL] = "normal", [BOT_HARD] = "hard",
};

/* ---- Tune the bot here ---- */
struct Skill {
    int late;         /* ticks behind what it sees; at most BOT_MEMORY - 1 */
    float error;      /* radians its aim wanders */
    float turn;       /* radians per second, at most */
    float quick;      /* share of the remaining turn made each tick */
    int grenades;     /* throws one in this many chances; fewer = more often */
};
static const struct Skill SKILLS[BOT_SKILL_COUNT] = {
    [BOT_EASY]   = { 50, 0.060f,  5, 0.06f, 12 },
    [BOT_NORMAL] = { 34, 0.028f,  9, 0.10f, 6 },
    [BOT_HARD]   = { 22, 0.012f, 14, 0.16f, 4 },
};
enum {
    THINK_TICKS  = 16,              /* between choosing where to go */
    DRIFT_TICKS  = TICK_RATE / 5,   /* between changes of aim error */
    FORGET_TICKS = 5 * TICK_RATE,
    STUCK_TICKS  = TICK_RATE,
    WRIGGLE_TICKS = TICK_RATE / 2
};
static const float VIEW_COS      = 0.35f; /* sees about 70 degrees to each side */
static const float CAMO_RANGE    = 5;     /* sees a camouflaged enemy this near */
static const float HEARING       = 30;    /* metres for shots */
static const float ROCKET_FLIGHT = 32;    /* m/s, to aim ahead */
static const float TOO_CLOSE     = 6;     /* for its own rockets and grenades */
static const float EARLY         = 4;     /* seconds to be early for a strong item */
static const float RUNNING       = 10;    /* m/s */

static float clamp(const float x, const float low, const float high)
{
    return fminf(fmaxf(x, low), high);
}

static float turn_between(const float from, const float to)
{
    return remainderf(to - from, 2 * acosf(-1));
}

static unsigned roll(struct Bot *const bot, const unsigned sides)
{
    bot->random = bot->random * 1103515245u + 12345u;
    return (bot->random >> 16) % sides;
}

/* -1 to 1 */
static float wobble(struct Bot *const bot) { return (float)roll(bot, 2001) / 1000 - 1; }

void bot_reset(struct Bot *const bot, const enum BotSkill skill, const unsigned seed)
{
    *bot = (struct Bot){ .skill = skill, .random = seed, .strafe = 1 };
    for (int i = 0; i < MAX_ITEMS; i++) bot->there[i] = 1; /* everything is, at the start */
}

/* ---- Seeing ---- */

static enum Sight can_see(const struct Fight *const f, const struct Map *const map, const int who,
                          const int enemy)
{
    const struct Fighter *const other = &f->fighters[enemy];
    const struct Player *const p = &f->fighters[who].player, *const e = &other->player;
    if (other->present == ABSENT || other->body.respawn > 0) return HIDDEN_FROM;
    const float dx = e->pos.x - p->pos.x, dy = e->pos.y - p->pos.y, far = hypotf(dx, dy);
    if (far > 1 && (dx * cosf(p->angle) + dy * sinf(p->angle)) / far < VIEW_COS) return HIDDEN_FROM;
    if (other->camo > 0 && other->seen == 0 && far > CAMO_RANGE) return HIDDEN_FROM;

    const float eye = eye_height(map, p);
    if (sight(map, p->pos, eye, p->sector, e->pos, e->z + EYE_HEIGHT, e->sector) == IN_SIGHT) return IN_SIGHT;
    return sight(map, p->pos, eye, p->sector, e->pos, e->z + PLAYER_HEIGHT / 2, e->sector);
}

static void look_around(struct Bot *const bot, const struct Fight *const f,
                        const struct Map *const map, const int who, const int enemy)
{
    const struct Fighter *const me = &f->fighters[who], *const other = &f->fighters[enemy];
    const struct BotSight now = { other->player.pos, other->player.velocity, other->player.z,
                                  other->player.sector };
    bot->memory[f->ticks % BOT_MEMORY] = now;
    if (bot->forget > 0) bot->forget--;
    if (other->body.respawn > 0) bot->forget = 0;

    if (can_see(f, map, who, enemy) == IN_SIGHT) {
        bot->watched++;
        bot->last_seen = now;
        bot->forget = FORGET_TICKS;
    } else {
        bot->watched = 0;
        /* Being hit, or a shot nearby, gives the enemy away. */
        const float far = hypotf(now.pos.x - me->player.pos.x, now.pos.y - me->player.pos.y);
        const int heard = other->shots > 0 && f->ticks - other->shot_tick < 2 && far < HEARING;
        const int hit = me->body.hurt_tick > 0 && f->ticks - me->body.hurt_tick < 2;
        if ((heard || hit) && other->body.respawn == 0) {
            bot->last_seen = now;
            bot->forget = FORGET_TICKS;
        }
    }

    /* Like any good player, it knows the clock. Otherwise it has to look. */
    if (f->ticks % THINK_TICKS != 0) return;
    const struct Player *const p = &me->player;
    const float eye = eye_height(map, p);
    for (int i = 0; i < map->item_count; i++) {
        const struct Item *const item = &map->items[i];
        const struct Projectile *const real = &f->loose[i];
        if (f->ticks % item_period(item) < THINK_TICKS) {
            bot->there[i] = 1;
            bot->item_at[i] = item->at;
            bot->item_sector[i] = item->sector;
        }
        const int sector = bot->item_sector[i];
        if (f->items[i] == 0 && sight(map, p->pos, eye, p->sector, real->pos, real->z + 0.4f,
                                      real->sector) == IN_SIGHT) {
            bot->there[i] = 1;
            bot->item_at[i] = real->pos;
            bot->item_sector[i] = real->sector;
        } else if (sight(map, p->pos, eye, p->sector, bot->item_at[i],
                         map->sectors[sector].floor + 0.4f, sector) == IN_SIGHT) {
            bot->there[i] = 0; /* it isn't where it should be */
        }
    }
}

/* ---- Choosing where to go ---- */

/* How many metres an item is worth walking for. */
static float worth(const struct Fighter *const me, const enum ItemKind kind)
{
    const struct Vitals *const v = &me->body.vitals;
    switch (kind) {
    case ITEM_ROCKETS:    return me->guns[ROCKETS].spare < weapons[ROCKETS].most_spare ? 140 : 0;
    case ITEM_OVERSHIELD: return v->shield < 200 ? 130 : 0;
    case ITEM_SNIPER:     return me->guns[SNIPER].owned == NOT_OWNED ? 80 : me->guns[SNIPER].spare < 8 ? 30 : 0;
    case ITEM_CAMO:       return me->camo == 0 ? 60 : 0;
    case ITEM_LIGHTNING:  return me->guns[LIGHTNING].owned == NOT_OWNED ? 60 : me->guns[LIGHTNING].loaded < 60 ? 40 : 0;
    case ITEM_GRENADES:   return me->grenades < MOST_GRENADES ? 40 : 0;
    case ITEM_HEALTH:     return v->health < 60 ? 150 : v->health < FULL_HEALTH ? 60 : 0;
    case ITEM_COUNT: break;
    }
    return 0;
}

static void choose_goal(struct Bot *const bot, const struct Fight *const f,
                        const struct Map *const map, const int who)
{
    const struct Fighter *const me = &f->fighters[who];
    nav_search(&bot->nav, map, me->player.pos, me->player.sector);

    float best = 0;
    for (int i = 0; i < map->item_count; i++) {
        const struct Item *const item = &map->items[i];
        const struct Vec2 at = bot->there[i] ? bot->item_at[i] : item->at;
        const int sector = bot->there[i] ? bot->item_sector[i] : item->sector;
        const float far = nav_distance(&bot->nav, at, sector);
        const float wait = (float)item_wait(f, item) / TICK_RATE;
        if (far < 0 || (bot->there[i] == 0 && wait > far / RUNNING + EARLY)) continue;
        const float score = worth(me, item->kind) - far;
        if (score <= best) continue;
        best = score;
        bot->goal = at;
        bot->goal_sector = sector;
    }

    /* Hunt, unless something is really worth having, or it is too weak to. */
    const int weak = me->body.vitals.shield == 0 && best > 0;
    const float enemy = bot->forget > 0
        ? nav_distance(&bot->nav, bot->last_seen.pos, bot->last_seen.sector) : -1;
    if (enemy >= 0 && !weak && 70 - enemy > best) {
        bot->goal = bot->last_seen.pos;
        bot->goal_sector = bot->last_seen.sector;
        return;
    }
    if (best > 0) return;

    /* Nothing to do: walk round the map's spawns, where someone may turn up. */
    const int places = map->spawn_count + 1;
    for (int tries = 0; tries < places; tries++) {
        const int i = bot->roam % places;
        bot->goal = i == 0 ? map->start : map->spawns[i - 1].at;
        bot->goal_sector = i == 0 ? map->start_sector : map->spawns[i - 1].sector;
        const float far = nav_distance(&bot->nav, bot->goal, bot->goal_sector);
        if (far > 3) return;
        bot->roam += 1 + (int)roll(bot, 3);
    }
}

/* ---- Moving ---- */

static void steer(struct Input *const in, const struct Player *const p, const float x, const float y)
{
    const float length = hypotf(x, y);
    if (length < 0.001f) return;
    const float c = cosf(p->angle), s = sinf(p->angle);
    in->forward = (c * x + s * y) / length;
    in->right = (s * x - c * y) / length;
}

/* Returns where it is heading. */
static struct Vec2 walk(struct Bot *const bot, const struct Fight *const f,
                        const struct Map *const map, const int who, struct Input *const in,
                        const enum Sight fighting)
{
    const struct Player *const p = &f->fighters[who].player;
    if (p->sector != bot->nav.start) nav_search(&bot->nav, map, p->pos, p->sector);
    const struct Step step = nav_first(&bot->nav, bot->goal_sector);
    const struct Vec2 to = step.kind == STEP_NONE ? bot->goal
                                                  : nav_aim(map, &step, p->sector, p->pos);
    float x = to.x - p->pos.x, y = to.y - p->pos.y;
    const float far = hypotf(x, y);
    if (far > 0) { x /= far; y /= far; }
    if (step.kind == STEP_NONE && far < 0.3f) x = y = 0; /* there: wait */

    if (fighting == IN_SIGHT) {
        /* Keep moving sideways, so it is hard to hit, and keep its distance. */
        const struct BotSight *const e = &bot->last_seen;
        const float ex = e->pos.x - p->pos.x, ey = e->pos.y - p->pos.y;
        const float apart = fmaxf(hypotf(ex, ey), 0.1f);
        if (roll(bot, TICK_RATE * 2 / 3) == 0) bot->strafe = -bot->strafe;
        const float closer = apart < TOO_CLOSE ? -0.7f : apart > 18 ? 0.5f : 0;
        x = x * 0.6f + (-ey * (float)bot->strafe + ex * closer) / apart;
        y = y * 0.6f + (ex * (float)bot->strafe + ey * closer) / apart;
        if (roll(bot, TICK_RATE * 2) == 0) in->jump = HELD;
    }

    if (step.kind == STEP_DOOR && far < 2 &&
        map->sectors[step.to].floor - p->z > 0.45f) in->jump = HELD;

    /* Wanted to move but didn't? Wriggle free. */
    if (f->ticks % STUCK_TICKS == 0) {
        const float moved = hypotf(p->pos.x - bot->stuck_at.x, p->pos.y - bot->stuck_at.y);
        if (moved < 0.7f && (x != 0 || y != 0)) bot->unstick = WRIGGLE_TICKS;
        bot->stuck_at = p->pos;
    }
    if (bot->unstick > 0) {
        bot->unstick--;
        in->jump = HELD;
        const float turned = x;
        x = x * 0.3f - y * (float)bot->strafe;
        y = y * 0.3f + turned * (float)bot->strafe;
        if (bot->unstick == 0) bot->strafe = -bot->strafe;
    }
    steer(in, p, x, y);
    return to;
}

/* ---- Shooting ---- */

static enum WeaponId best_gun(const struct Fighter *const me, const float far,
                              const struct Vitals *const enemy)
{
    const enum WeaponId wanted[] = {
        far > TOO_CLOSE && far < 28 ? ROCKETS : PISTOL,
        far > 20 ? SNIPER : PISTOL,
        far < 20 && enemy->shield > 0 ? LIGHTNING : PISTOL,
        PISTOL, LIGHTNING, SNIPER, ROCKETS,
    };
    for (int i = 0; i < (int)(sizeof wanted / sizeof wanted[0]); i++) {
        const enum WeaponId id = wanted[i];
        const struct Gun *const gun = &me->guns[id];
        if (i < 3 && id == PISTOL) continue;
        if (gun->owned == OWNED && gun->loaded + gun->spare > 0) return id;
    }
    return PISTOL;
}

/* Turn towards a direction as a hand would, and return how far off it still is. */
static float turn_to(struct Input *const in, const struct Skill *const skill,
                     const struct Player *const p, const float angle, const float pitch)
{
    const float most = skill->turn / TICK_RATE;
    const float turn = turn_between(p->angle, angle), look = pitch - p->pitch;
    in->turn = -clamp(turn * skill->quick * 2, -most, most);
    in->look = clamp(look * skill->quick * 2, -most, most);
    in->fire_turn = in->turn;
    in->fire_look = in->look;
    return hypotf(turn + in->turn, look - in->look);
}

static void shoot(struct Bot *const bot, const struct Fight *const f, const struct Map *const map,
                  const int who, const int enemy, struct Input *const in)
{
    const struct Skill *const skill = &SKILLS[bot->skill];
    const struct Fighter *const me = &f->fighters[who], *const other = &f->fighters[enemy];
    const struct Player *const p = &me->player;

    /* It sees the past, and guesses the present from how they were moving. */
    const struct BotSight seen = bot->memory[(f->ticks - skill->late + BOT_MEMORY) % BOT_MEMORY];
    float x = seen.pos.x - p->pos.x, y = seen.pos.y - p->pos.y;
    const float apart = hypotf(x, y);
    const float ahead = (float)skill->late / TICK_RATE +
                        (me->held == ROCKETS ? apart / ROCKET_FLIGHT : 0);
    if (hypotf(seen.velocity.x, seen.velocity.y) < 15) { /* not just teleported or thrown */
        x += seen.velocity.x * ahead;
        y += seen.velocity.y * ahead;
    }
    const float far = fmaxf(hypotf(x, y), 0.1f);

    const enum WeaponId gun = best_gun(me, far, &other->body.vitals);
    if (gun != me->held && me->wait == 0) in->pick_gun = (int)gun + 1;

    const int head = me->held == SNIPER || (me->held == PISTOL && other->body.vitals.shield == 0);
    const float height = me->held == ROCKETS ? 0.1f : head ? (NECK_HEIGHT + PLAYER_HEIGHT) / 2 : PLAYER_HEIGHT * 0.55f;
    const float angle = atan2f(y, x), pitch = atan2f(seen.z + height - eye_height(map, p), far);

    if (f->ticks % DRIFT_TICKS == 0) {
        bot->drift_turn = wobble(bot) * skill->error;
        bot->drift_look = wobble(bot) * skill->error * 0.6f;
    }
    bot->error_turn += (bot->drift_turn - bot->error_turn) * 0.06f;
    bot->error_look += (bot->drift_look - bot->error_look) * 0.06f;
    const float off = turn_to(in, skill, p, angle + bot->error_turn, pitch + bot->error_look);

    if (far < 1.9f && off < 0.3f) in->melee = HELD;
    if (off > atan2f(0.5f, far) + 0.02f) return;
    if (me->held == LIGHTNING && far > weapons[LIGHTNING].range) return;
    if (me->held == ROCKETS) { /* not into a wall in its own face */
        const struct Shot s = aim(f, map, who, p, (float)f->ticks, 100);
        if (s.path.length < TOO_CLOSE) return;
    }
    in->fire = HELD;

    /* Now and then a grenade instead, aimed to land at their feet. */
    if (me->grenades == 0 || me->throw_wait > 0 || far < 9 || far > 24) return;
    if (f->ticks % (TICK_RATE / 2) != 0 || roll(bot, (unsigned)skill->grenades) != 0) return;
    in->fire = RELEASED;
    in->grenade = HELD;
    in->fire_look = (far - 12) / 12 * 0.35f - p->pitch;
}

/* ---- Every tick ---- */

struct Input bot_think(struct Bot *const bot, const struct Fight *const f,
                       const struct Map *const map, const int who, const int enemy)
{
    struct Input in = { .fire_time = 1 };
    const struct Skill *const skill = &SKILLS[bot->skill];
    const struct Fighter *const me = &f->fighters[who];
    if (bot->skill == BOT_OFF) return in;
    if (me->body.respawn > 0) {
        bot->watched = bot->forget = 0;
        return in;
    }

    look_around(bot, f, map, who, enemy);
    if (f->ticks % THINK_TICKS == 0) choose_goal(bot, f, map, who);
    const enum Sight fighting = bot->watched > skill->late ? IN_SIGHT : HIDDEN_FROM;
    const struct Vec2 to = walk(bot, f, map, who, &in, fighting);

    if (fighting == IN_SIGHT) {
        shoot(bot, f, map, who, enemy, &in);
        return in;
    }
    /* Look where it last saw them, if that was just now, or else where it walks. */
    const struct Player *const p = &me->player;
    const int recent = bot->forget > FORGET_TICKS - TICK_RATE;
    const struct Vec2 at = recent ? bot->last_seen.pos : to;
    if (hypotf(at.x - p->pos.x, at.y - p->pos.y) > 0.5f)
        turn_to(&in, skill, p, atan2f(at.y - p->pos.y, at.x - p->pos.x), 0);
    const struct Gun *const gun = &me->guns[me->held];
    if (!recent && me->reload == 0 && gun->loaded * 2 < weapons[me->held].magazine) in.reload = HELD;
    return in;
}
