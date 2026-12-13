#pragma once

#include "fight.h"
#include "nav.h"

/* A computer opponent. It only presses the buttons a player has. It sees what is
   in front of it, reacts late, and aims with an error. Its choices and its aim use
   random numbers, but the game's rules still don't. */

enum BotSkill { BOT_OFF, BOT_EASY, BOT_NORMAL, BOT_HARD, BOT_SKILL_COUNT };
extern const char *const bot_skill_names[BOT_SKILL_COUNT];

enum { BOT_MEMORY = 64 }; /* ticks of the enemy's movement it can be late by */

struct BotSight { struct Vec2 pos, velocity; float z; int sector; };

struct Bot {
    enum BotSkill skill;
    unsigned random;
    struct Nav nav;

    int watched;                          /* ticks the enemy has been in view */
    struct BotSight memory[BOT_MEMORY];
    struct BotSight last_seen;
    int forget;                           /* ticks until it gives up looking */

    int there[MAX_ITEMS];                 /* does it think the item is around? 1 = yes */
    struct Vec2 item_at[MAX_ITEMS];       /* and where; blasts can move them */
    int item_sector[MAX_ITEMS];
    struct Vec2 goal;
    int goal_sector;
    int roam;                             /* where it goes with nothing better to do */

    float error_turn, error_look;         /* how far off its aim is, in radians */
    float drift_turn, drift_look;         /* what those are moving towards */
    int strafe;                           /* -1 or 1 */
    struct Vec2 stuck_at;
    int unstick;                          /* ticks left of wriggling free */
};

void bot_reset(struct Bot *const bot, const enum BotSkill skill, const unsigned seed);

/* What fighter `who` does this tick, against fighter `enemy`. */
struct Input bot_think(struct Bot *const bot, const struct Fight *const f,
                       const struct Map *const map, const int who, const int enemy);
