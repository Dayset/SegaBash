#ifndef SB_ARCADE_H
#define SB_ARCADE_H
/* VS mode: two fighters in real time, in the manner of Ballz. All moves are
 * stored keys (arcade_moves.h, tools/gen_arcade.py), 30 a second, and a
 * blow lands by a table: the right keys of the move, near enough, in front.
 * No physics. Shared by the ROM and host/test_arcade.c, which bring m16,
 * divs and yaw_sin. */
#include "arcade_moves.h"

typedef struct {
    s16 x, z;               /* Q8 metres, where the move started */
    u16 face;               /* 1024 a turn, as cam_yaw */
    u8 move, key;
    bool hit;               /* this strike has landed */
    s8 drift;               /* speed of a jump */
    u8 row;                 /* blows taken without a break */
    u8 plan, wait;          /* the CPU's current idea */
    s8 hp;
    u8 wins;
    bool cpu;
} arc_man;
enum { ARC_FWD = 1, ARC_BACK = 2, ARC_UP = 4, ARC_DOWN = 8, ARC_A = 16, ARC_B = 32, ARC_C = 64 };
#define ARC_HP 96
#define ARC_WINS 2          /* rounds to win */
#define ARC_TIME (60*30)    /* keys in a round */
#define ARC_READY 45        /* keys before it */
#define ARC_AFTER 100       /* and after */
#define ARC_RING 900        /* Q8 metres round the middle */
#define ARC_NEAR 165        /* the two never stand closer */
#define ARC_WALK 16         /* Q8 metres a key */
#define ARC_LEVELS 5

/* Keys that can land, furthest distance between the two, damage, the move
 * the other one answers with, and whether it passes under a jump. */
static const struct { u8 from, to; s16 reach; u8 damage, answer, low; } arc_rule[A_MOVES] = {
    [A_JAB]       = { 3, 5,  200,  3, A_HIGH, 1 },
    [A_CROSS]     = { 4, 7,  235,  9, A_HIGH, 0 },
    [A_UPPERCUT]  = { 4, 7,  195, 13, A_FALL, 0 },
    [A_FRONTKICK] = { 5, 8,  240,  9, A_BODY, 0 },
    [A_LOWKICK]   = { 5, 8,  225,  7, A_LEG,  1 },
    [A_HIGHKICK]  = { 6, 9,  245, 14, A_HIGH, 0 },
    [A_JUMPKICK]  = { 5, 12, 235, 11, A_FALL, 0 },
};
#define ARC_AIR(m) (((m)->move == A_JUMP || (m)->move == A_JUMPKICK) && (m)->key > 2 && (m)->key < 14)

static arc_man arc[2];
static u8 arc_freeze;               /* both stand still for a blow */
static u8 arc_over, arc_winner;     /* keys since the round ended; 1, 2 or 3 */
static u8 arc_ready, arc_round, arc_level;
static u8 arc_events;               /* sounds of this key */
static u16 arc_time, arc_seed = 1;     /* the seed is never 0 */

static u16 arc_rand(void)
{
    arc_seed ^= arc_seed << 7;
    arc_seed ^= arc_seed >> 9;
    arc_seed ^= arc_seed << 8;
    return arc_seed;
}
static s16 arc_cos(u16 a) { return yaw_sin((a + 256) & 1023); }
static s16 arc_sin(u16 a) { return yaw_sin(a & 1023); }

/* The other one, seen from m: Q8 metres ahead and to the left. */
static void arc_look(const arc_man *m, const arc_man *o, s16 *ahead, s16 *side)
{
    s16 dx = o->x - m->x, dz = o->z - m->z, c = arc_cos(m->face), s = arc_sin(m->face);
    *ahead = (s16)((m16(dx, c) - m16(dz, s)) >> 14);
    *side = (s16)((m16(dx, s) + m16(dz, c)) >> 14);
}
/* How far to turn towards something there, at most most. */
static s16 arc_turn(s16 ahead, s16 side, s16 most)
{
    s16 t = ahead <= 0 ? (side > 0 ? most : -most) : (s16)divs(m16(side, 163), ahead);
    return t > most ? most : t < -most ? -most : t;
}
static void arc_shift(arc_man *m, s16 ahead, s16 left)
{
    s16 c = arc_cos(m->face), s = arc_sin(m->face);
    m->x += (s16)((m16(ahead, c) + m16(left, s)) >> 14);
    m->z += (s16)((m16(left, c) - m16(ahead, s)) >> 14);
}
static void arc_start(arc_man *m, u8 move) { m->move = move; m->key = 0; m->hit = FALSE; }

static void arc_new_round(void)
{
    u16 i;
    for (i = 0; i < 2; i++)
    {
        arc_man *m = &arc[i];
        m->x = i ? 190 : -190; m->z = 0;
        m->face = i ? 512 : 0;
        m->hp = ARC_HP;
        m->wait = m->plan = 0;
        arc_start(m, A_IDLE);
    }
    arc_over = arc_winner = arc_freeze = 0;
    arc_ready = ARC_READY;
    arc_time = ARC_TIME;
    arc_round++;
}
static void arc_new_match(void)
{
    arc[0].wins = arc[1].wins = arc_round = 0;
    arc_new_round();
}
static bool arc_match_over(void) { return arc[0].wins == ARC_WINS || arc[1].wins == ARC_WINS; }

/* The CPU presses the buttons a player has. He sees the other one's move
 * and place, never his buttons. Higher levels wait less and block more. */
static u8 arc_think(arc_man *m, const arc_man *o)
{
    s16 ahead, side;
    u16 r;
    arc_look(m, o, &ahead, &side);
    if (arc_rule[o->move].damage && o->key == 2 && ahead < 280 && (arc_rand() & 15) < 3 + 2 * arc_level)
    {
        m->plan = ARC_BACK; m->wait = 8;
    }
    if (m->wait) { m->wait--; return m->plan; }
    r = arc_rand() & 31;
    if (ahead > 235)
    {
        m->wait = 3;
        m->plan = r < 22 ? ARC_FWD : r < 24 ? ARC_C | ARC_FWD : r < 26 ? ARC_UP : r < 28 ? ARC_DOWN : 0;
        return m->plan;
    }
    if (r < 12 + 3 * arc_level)
    {
        static const u8 strike[8] = { ARC_A, ARC_A, ARC_A | ARC_FWD, ARC_A | ARC_BACK, ARC_B, ARC_B,
                                      ARC_B | ARC_BACK, ARC_B | ARC_FWD };
        m->wait = 1;
        m->plan = strike[arc_rand() & 7];
    }
    else
    {
        static const u8 other[4] = { 0, ARC_BACK, ARC_UP, ARC_DOWN };
        m->wait = 14 - 2 * arc_level;
        m->plan = other[r & 3];
    }
    return m->plan;
}

static void arc_act(arc_man *m, const arc_man *o, u8 in, u8 pressed)
{
    s16 ahead, side;
    u8 walk = A_IDLE;
    if (m->move == A_JUMP && m->key > 2 && m->key < 9 && (pressed & (ARC_A | ARC_B)))
    {
        m->move = A_JUMPKICK;                       /* key for key the same jump */
        m->hit = FALSE;
        return;
    }
    if (m->move > A_BACK && m->move != A_GUARD) return;
    arc_look(m, o, &ahead, &side);
    m->face = (m->face - arc_turn(ahead, side, 48)) & 1023;
    if (pressed & (ARC_A | ARC_B | ARC_C))
    {
        arc_start(m, pressed & ARC_A ? (in & ARC_FWD ? A_CROSS : in & ARC_BACK ? A_UPPERCUT : A_JAB) :
                     pressed & ARC_B ? (in & ARC_FWD ? A_HIGHKICK : in & ARC_BACK ? A_LOWKICK : A_FRONTKICK) :
                     A_JUMP);
        m->drift = in & ARC_FWD ? 18 : in & ARC_BACK ? -18 : 0;
        return;
    }
    if ((in & ARC_BACK) && arc_rule[o->move].damage && !o->hit && ahead < 330) walk = A_GUARD;
    else if (in & ARC_BACK) { walk = A_BACK; arc_shift(m, -ARC_WALK, 0); }
    else if (in & ARC_FWD) { walk = A_STEP; if (ahead > ARC_NEAR + ARC_WALK) arc_shift(m, ARC_WALK, 0); }
    else if (in & (ARC_UP | ARC_DOWN)) { walk = A_STEP; arc_shift(m, 0, in & ARC_UP ? -ARC_WALK : ARC_WALK); }
    if (walk != m->move) arc_start(m, walk);
    else if (walk == A_GUARD && m->key >= 3) m->key = 2;     /* stays covered */
}

static void arc_end(u8 winner)
{
    if (arc_over) return;
    arc_over = 1;
    arc_winner = winner;
    if (winner < 3) arc[winner - 1].wins++;
}

static void arc_land(arc_man *m, arc_man *o)
{
    s16 ahead, side;
    u8 damage = arc_rule[m->move].damage, answer = arc_rule[m->move].answer;
    if (arc_over || !damage || m->hit || m->key < arc_rule[m->move].from || m->key > arc_rule[m->move].to) return;
    if (o->move == A_FALL || o->move == A_KO || (ARC_AIR(o) && arc_rule[m->move].low)) return;
    arc_look(m, o, &ahead, &side);
    if (ahead <= 0 || ahead > arc_rule[m->move].reach || side > 70 || side < -70) return;
    m->hit = TRUE;
    /* He is thrown the way the blow goes. */
    o->face = (m->face + 512) & 1023;
    if (o->move == A_GUARD)
    {
        /* A block sends both apart, and opens the way for an answer. */
        arc_shift(o, -20, 0);
        arc_shift(m, -30, 0);
        o->wait = 0;
        return;
    }
    arc_freeze = 2;
    arc_events |= SB_BLOCK;
    o->hp -= damage;
    if (o->hp <= 0)
    {
        o->hp = 0;
        arc_end(m - arc + 1);
        arc_start(o, A_KO);
        return;
    }
    /* The third blow in a row knocks down, so nobody is held for ever. */
    o->row = o->move >= A_HIGH ? o->row + 1 : 1;
    if (ARC_AIR(o) || o->row == 3) answer = A_FALL;
    if (answer != A_FALL) arc_shift(o, -14, 0);
    arc_start(o, answer);
}

static void arc_next_key(arc_man *m)
{
    if (m->move == A_JUMP || m->move == A_JUMPKICK)
    {
        if (ARC_AIR(m)) arc_shift(m, m->drift, 0);
    }
    if (m->key < arc_moves[m->move].steps)
    {
        m->key++;
        if (m->key == (m->move == A_FALL ? 14 : m->move == A_KO ? 24 : 255)) arc_events |= SB_LAND;
        return;
    }
    if (m->move == A_IDLE || m->move >= A_KO || m->move == A_WIN) return;    /* the last key stays */
    if (m->move == A_STEP || m->move == A_BACK) { m->key = 1; return; }
    arc_shift(m, arc_moves[m->move].dx, arc_moves[m->move].dz);
    arc_start(m, A_IDLE);
}

/* One key of the fight. pad: what the two press. Returns FALSE when a
 * match has ended and waits for the players. */
static bool arc_tick(const u8 pad[2])
{
    static u8 was[2];
    u16 i, n;
    s16 ahead, side;
    arc_events = 0;
    if (arc_freeze) { arc_freeze--; return TRUE; }
    if (arc_ready) arc_ready--;
    else if (!arc_over && !--arc_time)
        arc_end(arc[0].hp > arc[1].hp ? 1 : arc[1].hp > arc[0].hp ? 2 : 3);
    if (arc_over && ++arc_over > ARC_AFTER)
    {
        if (arc_match_over()) { arc_over = ARC_AFTER; return FALSE; }
        arc_new_round();
    }
    /* Who goes first changes every key, or the second would have the edge. */
    for (n = 0, i = arc_time & 1; n < 2; n++, i ^= 1)
    {
        arc_man *m = &arc[i];
        u8 in = arc_ready || arc_over ? 0 : m->cpu ? arc_think(m, &arc[1-i]) : pad[i];
        if (arc_over > 25 && arc_winner == i + 1 && m->move <= A_BACK) arc_start(m, A_WIN);
        arc_act(m, &arc[1-i], in, in & ~was[i]);
        was[i] = in;
    }
    arc_next_key(&arc[0]);
    arc_next_key(&arc[1]);
    arc_land(&arc[i], &arc[1-i]);
    arc_land(&arc[1-i], &arc[i]);
    /* Room between them, and the ring. */
    arc_look(&arc[0], &arc[1], &ahead, &side);
    if (ahead >= 0 && ahead < ARC_NEAR && side < 60 && side > -60 && arc[0].move < A_FALL && arc[1].move < A_FALL &&
        !ARC_AIR(&arc[0]) && !ARC_AIR(&arc[1]))
    {
        s16 half = (ARC_NEAR + 1 - ahead) >> 1, c = arc_cos(arc[0].face), s = arc_sin(arc[0].face);
        s16 x = (s16)(m16(half, c) >> 14), z = (s16)(m16(half, s) >> 14);
        arc[0].x -= x; arc[0].z += z;
        arc[1].x += x; arc[1].z -= z;
    }
    for (i = 0; i < 2; i++)
    {
        arc_man *m = &arc[i];
        if (m->x > ARC_RING) m->x = ARC_RING;
        if (m->x < -ARC_RING) m->x = -ARC_RING;
        if (m->z > ARC_RING) m->z = ARC_RING;
        if (m->z < -ARC_RING) m->z = -ARC_RING;
    }
    return TRUE;
}
#endif
