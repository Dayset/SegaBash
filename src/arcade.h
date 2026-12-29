#ifndef SB_ARCADE_H
#define SB_ARCADE_H
/* Arcade test (-DSB_ARCADE): two fighters in real time, as in Ballz. All
 * moves are stored keys (arcade_moves.h, tools/gen_arcade.py), 30 a second.
 * A blow lands by a rule: right keys of the move, near enough, in front.
 * No physics at all. This part is plain C for the ROM and the host. */
#include "arcade_moves.h"

typedef struct {
    s16 x, z;               /* Q8 metres, where the move started */
    u16 face;               /* 1024 a turn, as cam_yaw */
    u8 move, key;
    u8 hit;                 /* this strike has landed */
    u8 wait, plan;          /* the CPU's current idea */
    s8 hp;
    u8 wins, cpu;
} arc_man;
enum { ARC_FWD = 1, ARC_AWAY = 2, ARC_UP = 4, ARC_DOWN = 8, ARC_A = 16, ARC_B = 32, ARC_C = 64 };
#define ARC_HP 96
#define ARC_RING 900        /* Q8 metres round the middle */
#define ARC_NEAR 165        /* the two never stand closer */
#define ARC_WALK 16         /* Q8 metres a key */

/* The hit rules: keys that can land, furthest distance between the two,
 * damage, what it does to the other one. */
static const struct { u8 from, to; s16 reach; u8 damage, react; s16 push; } arc_rule[A_MOVES] = {
    [A_JAB]       = { 3, 5, 215,  6, A_HIGH, 0 },
    [A_CROSS]     = { 4, 7, 235, 10, A_HIGH, 0 },
    [A_UPPERCUT]  = { 4, 7, 200, 16, A_FALL, 0 },
    [A_FRONTKICK] = { 5, 8, 240, 11, A_BODY, 0 },
    [A_LOWKICK]   = { 5, 8, 225,  8, A_LEG, 0 },
};
static arc_man arc[2];
static u8 arc_freeze, arc_over, arc_round, arc_events;
static u16 arc_seed = 0x1D2B;

static u16 arc_rand(void)
{
    arc_seed = (u16)(arc_seed * 25173u + 13849u);
    return arc_seed >> 6;
}
static s16 arc_cos(u16 a) { return yaw_sin((a + 256) & 1023); }
static s16 arc_sin(u16 a) { return yaw_sin(a & 1023); }
static bool arc_free(const arc_man *m) { return m->move <= A_BACK || m->move == A_GUARD; }

/* The other one, seen from m: Q8 metres ahead and to the left. */
static void arc_look(const arc_man *m, const arc_man *o, s16 *ahead, s16 *side)
{
    s16 dx = o->x - m->x, dz = o->z - m->z, c = arc_cos(m->face), s = arc_sin(m->face);
    *ahead = (s16)((m16(dx, c) - m16(dz, s)) >> 14);
    *side = (s16)((m16(dx, s) + m16(dz, c)) >> 14);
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
        arc[i].x = i ? 190 : -190; arc[i].z = 0;
        arc[i].face = i ? 512 : 0;
        arc[i].hp = ARC_HP;
        arc[i].wait = 0; arc[i].plan = 0;
        arc_start(&arc[i], A_IDLE);
    }
    arc_over = 0;
    arc_round++;
}

/* The CPU presses the same buttons a player has. */
static u8 arc_think(arc_man *m, const arc_man *o)
{
    s16 ahead, side;
    u16 r;
    arc_look(m, o, &ahead, &side);
    if (arc_rule[o->move].damage && o->key < 3 && ahead < 260 && (arc_rand() & 7) < 2)
    {
        m->plan = ARC_AWAY; m->wait = 8;
    }
    if (m->wait) { m->wait--; return m->plan; }
    r = arc_rand() & 15;
    if (ahead > 225)
    {
        m->plan = r < 13 ? ARC_FWD : r & 1 ? ARC_UP : ARC_DOWN;
        m->wait = 3;
        return m->plan;
    }
    m->wait = r < 9 ? 1 : r < 11 ? 12 : 9;
    m->plan = r < 3 ? ARC_A : r < 5 ? ARC_A | ARC_FWD : r < 7 ? ARC_B : r < 8 ? ARC_B | ARC_AWAY : r < 9 ? ARC_C :
              r < 11 ? ARC_AWAY : r < 13 ? ARC_UP : r < 14 ? ARC_DOWN : 0;
    return m->plan;
}

static void arc_act(arc_man *m, const arc_man *o, u8 in, u8 pressed)
{
    s16 ahead, side, turn;
    u8 walk = A_IDLE;
    if (!arc_free(m)) return;
    arc_look(m, o, &ahead, &side);
    turn = ahead <= 0 ? (side > 0 ? 48 : -48) : (s16)divs(m16(side, 163), ahead);
    if (turn > 48) turn = 48;
    if (turn < -48) turn = -48;
    m->face = (m->face - turn) & 1023;
    if (pressed & (ARC_A | ARC_B | ARC_C))
    {
        arc_start(m, pressed & ARC_A ? (in & ARC_FWD ? A_CROSS : A_JAB) :
                     pressed & ARC_B ? (in & ARC_AWAY ? A_LOWKICK : A_FRONTKICK) : A_UPPERCUT);
        return;
    }
    if ((in & ARC_AWAY) && arc_rule[o->move].damage && !o->hit && ahead < 300) walk = A_GUARD;
    else if (in & ARC_AWAY) { walk = A_BACK; arc_shift(m, -ARC_WALK, 0); }
    else if (in & ARC_FWD) { walk = A_STEP; if (ahead > ARC_NEAR + ARC_WALK) arc_shift(m, ARC_WALK, 0); }
    else if (in & (ARC_UP | ARC_DOWN)) { walk = A_STEP; arc_shift(m, 0, in & ARC_UP ? -ARC_WALK : ARC_WALK); }
    if (walk != m->move) arc_start(m, walk);
    else if (walk == A_GUARD && m->key >= 3) m->key = 3;     /* stay covered */
}

static void arc_land(arc_man *m, arc_man *o)
{
    s16 ahead, side;
    u8 damage = arc_rule[m->move].damage;
    if (!damage || m->hit || m->key < arc_rule[m->move].from || m->key > arc_rule[m->move].to) return;
    if (o->move == A_FALL || o->move == A_KO) return;
    arc_look(m, o, &ahead, &side);
    if (ahead <= 0 || ahead > arc_rule[m->move].reach || side > 70 || side < -70) return;
    m->hit = TRUE;
    arc_freeze = 2;
    arc_events |= SB_BLOCK;
    if (o->move == A_GUARD)
    {
        o->hp -= damage >> 2;
        arc_shift(o, -20, 0);
        if (o->hp > 0) return;
    }
    else o->hp -= damage;
    if (o->hp <= 0)
    {
        o->hp = 0;
        m->wins++;
        arc_over = 1;
        arc_start(o, A_KO);
    }
    else arc_start(o, arc_rule[m->move].react);
}

static void arc_next_key(arc_man *m)
{
    u8 last = arc_moves[m->move].steps;
    if (m->key < last) { m->key++; if ((m->move == A_FALL && m->key == 14) || (m->move == A_KO && m->key == 16)) arc_events |= SB_LAND; return; }
    if (m->move == A_KO || m->move == A_IDLE) return;        /* stays down */
    if (m->move > A_BACK) arc_shift(m, arc_moves[m->move].dx, arc_moves[m->move].dz);
    if (m->move == A_STEP || m->move == A_BACK) { m->key = 1; return; }
    arc_start(m, A_IDLE);
}

/* One key of the fight. in: what the two players press. */
static void arc_tick(const u8 pad[2])
{
    static u8 was[2];
    u16 i;
    s16 ahead, side;
    arc_events = 0;
    if (arc_freeze) { arc_freeze--; return; }
    if (arc_over && ++arc_over > 90)
    {
        if (arc[0].wins == 2 || arc[1].wins == 2) arc[0].wins = arc[1].wins = arc_round = 0;
        arc_new_round();
    }
    for (i = 0; i < 2; i++)
    {
        u8 in = arc_over ? 0 : arc[i].cpu ? arc_think(&arc[i], &arc[1-i]) : pad[i];
        arc_act(&arc[i], &arc[1-i], in, in & ~was[i]);
        was[i] = in;
        arc_next_key(&arc[i]);
    }
    arc_land(&arc[0], &arc[1]);
    arc_land(&arc[1], &arc[0]);
    /* Room between them, and the ring. */
    arc_look(&arc[0], &arc[1], &ahead, &side);
    if (ahead >= 0 && ahead < ARC_NEAR && side < 60 && side > -60 && arc[0].move < A_FALL && arc[1].move < A_FALL)
    {
        ahead = (ARC_NEAR + 1 - ahead) >> 1;
        arc_shift(&arc[0], -ahead, 0);
        arc_shift(&arc[1], -ahead, 0);
    }
    for (i = 0; i < 2; i++)
    {
        if (arc[i].x > ARC_RING) arc[i].x = ARC_RING;
        if (arc[i].x < -ARC_RING) arc[i].x = -ARC_RING;
        if (arc[i].z > ARC_RING) arc[i].z = ARC_RING;
        if (arc[i].z < -ARC_RING) arc[i].z = -ARC_RING;
    }
}
#endif
