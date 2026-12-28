#ifndef SB_DUEL_H
#define SB_DUEL_H
#include "boxes.h"
#include "bot_moves.h"

/* The CPU opponent and the rules of a fight, shared by the ROM and the
 * host tests.
 *
 * The bot plays ready-made moves (bot_moves.h) that cost no physics. A
 * blow hard enough to move him hands his body to the live solver at the
 * exact pose, with the speed the move had. If he stays on his feet he
 * finds his stance again, if not he has lost the round. He chooses a move
 * from where the player stands, never from the player's commands.
 *
 * A round is lost by the first one whose trunk or head touches the floor.
 * Everything here follows from the player's commands alone, so a recorded
 * fight replays exactly. */
#define DUEL_ROUNDS 3            /* rounds to win the match */
#define DUEL_GAP 346             /* Q8 metres between the hips at the start */
#define DUEL_TIME 200            /* steps, then the harder hitter wins */
#define DUEL_AFTER 30            /* steps shown after a fall */
#define DUEL_READY 5             /* steps the bot waits in a new round */
#define DUEL_SHRUG 9             /* slower blows don't move the bot */
#define DUEL_LEAN 2              /* he catches himself up to a lean of 1:2 */
#define DUEL_TURN (3*64)         /* the bot turns 3 degrees a step */
enum { DUEL_YOU = 1, DUEL_CPU = 2, DUEL_DRAW = 3 };

typedef struct {
    fx x, z;                     /* where the current move started */
    int16_t yaw;                 /* facing, BOX_DEG units, 0 is +X */
    uint16_t seed, time;
    uint8_t move, step, wait;
    uint8_t live, calm;          /* live physics, steps until he can catch
                                    himself: the harder the blow the more */
    uint8_t rounds[2];           /* won by the player, by the bot */
    uint8_t over, after;         /* who won this round, steps since */
    uint16_t touch[2];           /* strikers still in contact */
    uint16_t dealt[2];           /* force landed this round */
    uint16_t force;              /* last blow, for the HUD */
    uint8_t from;                /* who landed it */
} sb_duel;

/* Solid parts: a landmark or the middle of two, radius in Q8 metres. The
 * first four are the trunk and head, 0 and 4..13 can strike. */
typedef struct { uint8_t a, b, r, box; } duel_part;
static const duel_part duel_parts[] = {
    { SB_HEAD, SB_HEAD, 31, BOX_HEAD }, { SB_CHEST, SB_CHEST, 38, BOX_CHEST },
    { SB_LUMBAR, SB_LUMBAR, 34, BOX_ABDOMEN }, { SB_PELVIS, SB_PELVIS, 32, BOX_PELVIS },
#define ARM(s) { SB_##s##_HAND, SB_##s##_HAND, 17, BOX_##s##_HAND }, \
               { SB_##s##_ELBOW, SB_##s##_ELBOW, 15, BOX_##s##_UPPER }
#define LEG(s) { SB_##s##_KNEE, SB_##s##_KNEE, 17, BOX_##s##_THIGH }, \
               { SB_##s##_KNEE, SB_##s##_ANKLE, 14, BOX_##s##_SHIN }, \
               { SB_##s##_FOOT, SB_##s##_FOOT, 17, BOX_##s##_FOOT }
    ARM(R), ARM(L), LEG(R), LEG(L),
#undef LEG
#undef ARM
    { SB_R_HIP, SB_R_KNEE, 20, BOX_R_THIGH }, { SB_L_HIP, SB_L_KNEE, 20, BOX_L_THIGH },
    { SB_R_SHOULDER, SB_R_ELBOW, 19, BOX_R_UPPER }, { SB_L_SHOULDER, SB_L_ELBOW, 19, BOX_L_UPPER }
};
#define DUEL_PARTS 18
#define DUEL_TRUNK 4
#define DUEL_STRIKERS 14

static inline int16_t duel_q8(fx v)
{
#ifdef SGDK_GCC
    __asm__("" : "+d"(v));       /* no word load at an odd address */
#endif
    return (int16_t)(v >> 8);
}
static inline int32_t duel_mul(int16_t a, int16_t b)
{
#ifdef SGDK_GCC
    int32_t r = a;
    __asm__("muls.w %1,%0" : "+d"(r) : "dm"(b) : "cc");
    return r;
#else
    return (int32_t)a * b;
#endif
}

/* The bot's points for a key of his move. */
static void duel_show(const sb_duel *d, sb_body *b)
{
    const bot_key *k = &bot_keys[bot_moves[d->move].first + d->step];
    int16_t s = sb_boxes_sin(d->yaw), c = sb_boxes_sin(d->yaw + 90*BOX_DEG);
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &b->points[i];
        int16_t x = k->xyz[i][0], z = k->xyz[i][2];
        p->px = p->x; p->py = p->y; p->pz = p->z;
        p->x = d->x + ((duel_mul(x, c) + duel_mul(z, s)) >> 6);
        p->y = (fx)k->xyz[i][1] * 256;
        p->z = d->z + ((duel_mul(z, c) - duel_mul(x, s)) >> 6);
    }
}

/* Root turn of a key after the bot's own facing. */
static void duel_root(const sb_duel *d, const bot_key *k, int16_t out[4])
{
    int16_t s = sb_boxes_sin(d->yaw / 2), c = sb_boxes_sin(d->yaw / 2 + 90*BOX_DEG);
    const int16_t *q = k->turn;
    out[0] = (int16_t)((duel_mul(c, q[0]) - duel_mul(s, q[2])) >> 14);
    out[1] = (int16_t)((duel_mul(c, q[1]) + duel_mul(s, q[3])) >> 14);
    out[2] = (int16_t)((duel_mul(c, q[2]) + duel_mul(s, q[0])) >> 14);
    out[3] = (int16_t)((duel_mul(c, q[3]) - duel_mul(s, q[1])) >> 14);
}

static void duel_stand(sb_duel *d, sb_body *b)
{
    int i;
    d->move = BOT_IDLE; d->step = 0; d->live = 0;
    duel_show(d, b);
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &b->points[i];
        p->px = p->x; p->py = p->y; p->pz = p->z;
    }
}

/* Hand the bot to the solver at the pose and speed of his move. */
static void duel_let_go(sb_duel *d, sb_body *b, sb_box_motion *m)
{
    const bot_key *k = &bot_keys[bot_moves[d->move].first + d->step];
    const bot_key *was = d->step ? k - 1 : k;
    const sb_point *p = &b->points[SB_PELVIS];
    fx x = p->x, y = p->y, z = p->z;
    fx vx = x - p->px, vz = z - p->pz;
    int16_t q[4];
    uint8_t power = m->power10;
    static const sb_box_motion still;
    int i;
    *m = still;
    m->power10 = power;
    m->supported = 1;
    duel_root(d, k, q);
    for (i = 0; i < 4; i++) m->turn[i] = (int32_t)q[i] * 65536;
    for (i = 0; i < SB_JOINT_COUNT; i++) {
        m->angle[i] = k->angle[i];
        m->speed[i] = k->angle[i] - was->angle[i];
        m->last[i] = SB_HOLD;
    }
    sb_boxes_restore(b, m, x, y, z);
    m->vel[0] = (int16_t)(vx > 8000 ? 8000 : vx < -8000 ? -8000 : vx);
    m->vel[2] = (int16_t)(vz > 8000 ? 8000 : vz < -8000 ? -8000 : vz);
    d->live = 1;
}

static __attribute__((noinline)) void duel_round(sb_duel *d, sb_body *you, sb_box_motion *ym,
                       sb_body *bot, sb_box_motion *bm)
{
    uint32_t steps = you->step_count;
    fx gravity = you->gravity_step;
    uint8_t power = ym->power10;
    sb_boxes_init(you, ym);
    you->step_count = steps;
    you->gravity_step = bot->gravity_step = gravity;
    ym->power10 = bm->power10 = power;
    d->x = DUEL_GAP * 256L; d->z = 0;
    d->yaw = 180*BOX_DEG;
    d->time = 0;
    d->wait = DUEL_READY;
    d->calm = d->over = d->after = 0;
    d->touch[0] = d->touch[1] = 0;
    d->dealt[0] = d->dealt[1] = 0;
    d->force = 0; d->from = 0;
    duel_stand(d, bot);
}

static void duel_start(sb_duel *d, sb_body *you, sb_box_motion *ym,
                       sb_body *bot, sb_box_motion *bm)
{
    d->rounds[0] = d->rounds[1] = 0;
    d->seed = 0x5EB;
    duel_round(d, you, ym, bot, bm);
}

/* Player seen from the bot: Q8 metres ahead and to his left. */
static void duel_look(const sb_duel *d, const sb_body *you, const sb_body *bot,
                      int16_t *ahead, int16_t *side)
{
    int16_t dx = duel_q8(you->points[SB_PELVIS].x - bot->points[SB_PELVIS].x);
    int16_t dz = duel_q8(you->points[SB_PELVIS].z - bot->points[SB_PELVIS].z);
    int16_t s = sb_boxes_sin(d->yaw), c = sb_boxes_sin(d->yaw + 90*BOX_DEG);
    *ahead = (int16_t)((duel_mul(dx, c) - duel_mul(dz, s)) >> 14);
    *side = (int16_t)((duel_mul(dx, s) + duel_mul(dz, c)) >> 14);
}

static uint8_t duel_choose(sb_duel *d, const sb_body *you, int16_t ahead, int16_t side)
{
    static const uint8_t near[8] = { BOT_JAB, BOT_CROSS, BOT_UPPERCUT, BOT_UPPERCUT,
                                     BOT_LOWKICK, BOT_BACK, BOT_GUARD, BOT_FRONTKICK };
    static const uint8_t mid[8] = { BOT_JAB, BOT_JAB, BOT_CROSS, BOT_CROSS,
                                    BOT_FRONTKICK, BOT_FRONTKICK, BOT_GUARD, BOT_STEP };
    static const uint8_t far[8] = { BOT_STEP, BOT_STEP, BOT_STEP, BOT_STEP,
                                    BOT_STEP, BOT_FRONTKICK, BOT_GUARD, BOT_IDLE };
    const sb_point *p = &you->points[SB_HEAD];
    uint8_t n;
    /* Where the player's body is makes two fights differ. */
    d->seed = (uint16_t)((uint16_t)(d->seed ^ duel_q8(p->x) ^ (duel_q8(p->y) << 5)) * 25173u + 13849u);
    n = (d->seed >> 11) & 7;
    if (ahead < 100 || side > ahead || -side > ahead)     /* behind or on top of him */
        return ahead < 0 ? BOT_IDLE : BOT_BACK;
    return ahead < 190 ? near[n] : ahead < 260 ? mid[n] : ahead < 400 ? far[n] : BOT_STEP;
}

static __attribute__((noinline)) void duel_bot_step(sb_duel *d, const sb_body *you, sb_body *bot, sb_box_motion *m)
{
    if (d->live) {
        /* Upright again some steps after the blow: back to the stance. */
        const sb_point *head = &bot->points[SB_HEAD], *hips = &bot->points[SB_PELVIS];
        if (d->calm) d->calm--;
        if (!d->over && !d->calm) {
            int16_t lx = duel_q8(head->x - hips->x), lz = duel_q8(head->z - hips->z);
            int16_t up = duel_q8(head->y - hips->y);
            if (d->live > 1 || (lx < 0 ? -lx : lx) + (lz < 0 ? -lz : lz) < up / DUEL_LEAN) {
                int16_t q[4];
                if (d->live == 1) {
                    /* Keep facing the way the chest points. */
                    const sb_point *r = &bot->points[SB_R_HIP], *l = &bot->points[SB_L_HIP];
                    int16_t s = sb_boxes_sin(d->yaw), c = sb_boxes_sin(d->yaw + 90*BOX_DEG);
                    int16_t fx_ = duel_q8(l->z - r->z), fz = duel_q8(r->x - l->x);
                    int32_t turn = duel_mul(fz, c) + duel_mul(fx_, s);
                    if (duel_mul(fx_, c) - duel_mul(fz, s) < 0) d->yaw += turn > 0 ? -90*BOX_DEG : 90*BOX_DEG;
                    if (d->yaw > 180*BOX_DEG) d->yaw -= 360*BOX_DEG;
                    if (d->yaw < -180*BOX_DEG) d->yaw += 360*BOX_DEG;
                    d->live = 13;
                }
                duel_root(d, bot_keys, q);
                sb_boxes_ease(bot, m, bot_keys[0].angle, q, d->live - 1);
                if (--d->live == 1) {
                    d->x = hips->x; d->z = hips->z;
                    d->wait = 3;
                    d->move = BOT_IDLE; d->step = 0; d->live = 0;
                }
                return;
            }
        }
        sb_boxes_step(bot, m);
        return;
    }
    if (d->move == BOT_IDLE || d->move == BOT_STEP || d->move == BOT_BACK || d->move == BOT_GUARD) {
        int16_t ahead, side;
        duel_look(d, you, bot, &ahead, &side);
        if (ahead < 0 || side > ahead >> 3 || -side > ahead >> 3) {
            d->yaw += side > 0 ? -DUEL_TURN : DUEL_TURN;
            if (d->yaw > 180*BOX_DEG) d->yaw -= 360*BOX_DEG;
            if (d->yaw < -180*BOX_DEG) d->yaw += 360*BOX_DEG;
        }
        if (d->move == BOT_IDLE) {
            if (d->wait) d->wait--;
            else if (!d->over) d->move = duel_choose(d, you, ahead, side);
        }
    }
    if (d->move != BOT_IDLE) d->step++;
    duel_show(d, bot);
    if (d->step >= bot_moves[d->move].steps && d->move != BOT_IDLE) {
        /* The next move starts where this one ended. */
        d->wait = d->move == BOT_STEP ? 0 : 4 + ((d->seed >> 7) & 7);
        d->x = bot->points[SB_PELVIS].x; d->z = bot->points[SB_PELVIS].z;
        d->move = BOT_IDLE; d->step = 0;
    }
}

typedef struct { int16_t at[DUEL_PARTS][3], go[DUEL_PARTS][3]; } duel_solid;
static void duel_place(duel_solid *s, const sb_body *b)
{
    int i;
    for (i = 0; i < DUEL_PARTS; i++) {
        const sb_point *p = &b->points[duel_parts[i].a], *q = &b->points[duel_parts[i].b];
        int16_t *at = s->at[i], *go = s->go[i];
        at[0] = duel_q8(p->px); at[1] = duel_q8(p->py); at[2] = duel_q8(p->pz);
        go[0] = duel_q8(p->x - p->px); go[1] = duel_q8(p->y - p->py); go[2] = duel_q8(p->z - p->pz);
        if (p != q) {
            at[0] = (at[0] + duel_q8(q->px)) >> 1;
            at[1] = (at[1] + duel_q8(q->py)) >> 1;
            at[2] = (at[2] + duel_q8(q->pz)) >> 1;
            go[0] = (go[0] + duel_q8(q->x - q->px)) >> 1;
            go[1] = (go[1] + duel_q8(q->y - q->py)) >> 1;
            go[2] = (go[2] + duel_q8(q->z - q->pz)) >> 1;
        }
    }
}

/* Strongest new blow of a on b in this step. Returns its closing speed
 * in Q8 metres a step, never more than the striking limb's own speed. */
typedef struct { int16_t speed; uint8_t limb, part; int16_t dir[3]; } duel_blow;
static void duel_strike(const duel_solid *a, const duel_solid *b, uint16_t *touch, duel_blow *best)
{
    uint16_t now = 0;
    int i, j, k;
    best->speed = 0;
    for (i = 0; i < DUEL_STRIKERS; i++) {
        const int16_t *at = a->at[i], *go = a->go[i];
        if (i && i < DUEL_TRUNK) continue;
        for (j = 0; j < DUEL_PARTS; j++) {
            int16_t d[3], v[3], reach;
            int32_t dot = 0, vv = 0, own = 0, dist = 0;
            if (j >= 4 && j <= 7) continue;      /* hands and elbows give way */
            reach = duel_parts[i].r + duel_parts[j].r;
            for (k = 0; k < 3; k++) {
                int16_t gap = b->at[j][k] - at[k], move = go[k] - b->go[j][k];
                if ((gap > reach && gap - move > reach) ||
                    (gap < -reach && gap - move < -reach)) break;
                d[k] = gap; v[k] = move;
            }
            if (k < 3) continue;
            for (k = 0; k < 3; k++) {
                dot += duel_mul(d[k], v[k]);
                vv += duel_mul(v[k], v[k]);
                own += duel_mul(d[k], go[k]);
            }
            if (dot > 0) {
                int16_t w = dot >= vv ? 256 : (int16_t)(dot * 256 / vv);
                for (k = 0; k < 3; k++) {
                    int16_t c = d[k] - (int16_t)(duel_mul(v[k], w) >> 8);
                    dist += duel_mul(c, c);
                }
            } else for (k = 0; k < 3; k++) dist += duel_mul(d[k], d[k]);
            if (dist > duel_mul(reach, reach)) continue;
            now |= 1u << i;
            if (own < dot) dot = own;
            if ((*touch >> i & 1) || dot <= 0) continue;
            {
                int16_t speed = (int16_t)(dot / reach);
                if (speed <= best->speed) continue;
                best->speed = speed;
                best->limb = i; best->part = j;
                for (k = 0; k < 3; k++) best->dir[k] = (int16_t)(d[k] * 256L / reach);
            }
        }
    }
    *touch = now;
}

/* Push of a blow, Q16 m/step per unit of body mass. It grows faster than
 * the speed, and is halved when an arm or leg is in the way. */
static void duel_push(const duel_blow *w, int16_t out[3])
{
    int16_t n = w->speed > 64 ? 64 : w->speed;
    int k;
    n = n * 16 + (n * n >> 1);
    if (w->part >= DUEL_TRUNK) n >>= 1;
    for (k = 0; k < 3; k++) out[k] = (int16_t)(duel_mul(w->dir[k], n) >> 8);
}
static void duel_blow_at(sb_body *b, sb_box_motion *m, uint8_t part, const int16_t push[3])
{
    const sb_point *p = &b->points[duel_parts[part].a], *q = &b->points[duel_parts[part].b];
    fx at[3] = { (p->x + q->x) / 2, (p->y + q->y) / 2, (p->z + q->z) / 2 };
    sb_boxes_hit(b, m, duel_parts[part].box, at, push);
}

static int duel_down(const sb_body *b, const sb_box_motion *m)
{
    int i;
    for (i = 0; i < m->contacts; i++)
        if (m->contact[i].box <= BOX_HEAD) return 1;
    return b->points[SB_HEAD].y < FX_MILLI(450);
}

/* Blows and shoves of one step. On its own because the two sets of parts
 * take 432 bytes of stack that the solver needs too. */
static __attribute__((noinline)) int duel_contact(sb_duel *d, sb_body *you, sb_box_motion *ym,
                                                  sb_body *bot, sb_box_motion *bm)
{
    duel_solid a, b;
    duel_blow w;
    int16_t push[3];
    int hit = 0, k, i, j;
    duel_place(&a, you);
    duel_place(&b, bot);
    duel_strike(&a, &b, &d->touch[0], &w);
    if (w.speed > 2 && !d->over) {
        d->force = w.speed * 20; d->from = DUEL_YOU;
        d->dealt[0] += w.speed;
        hit = 1;
        duel_push(&w, push);
        if (w.speed >= DUEL_SHRUG) {
            if (d->live != 1) duel_let_go(d, bot, bm);
            d->live = 1; d->calm = 8 + (w.speed > 60 ? 60 : w.speed);
            duel_blow_at(bot, bm, w.part, push);
        }
        for (k = 0; k < 3; k++) push[k] = -push[k] / 8;
        duel_blow_at(you, ym, w.limb, push);
    }
    duel_strike(&b, &a, &d->touch[1], &w);
    if (w.speed > 2 && !d->over) {
        d->force = w.speed * 20; d->from = DUEL_CPU;
        d->dealt[1] += w.speed;
        hit = 1;
        duel_push(&w, push);
        duel_blow_at(you, ym, w.part, push);
        if (d->live == 1) {
            for (k = 0; k < 3; k++) push[k] = -push[k] / 8;
            duel_blow_at(bot, bm, w.limb, push);
        }
    }
    /* Trunks don't pass through each other. One pair a step is enough. */
    for (i = 0; i < DUEL_TRUNK; i++) for (j = 0; j < DUEL_TRUNK; j++) {
        int16_t v[3], reach = duel_parts[i].r + duel_parts[j].r, n;
        int32_t dist = 0, close = 0;
        for (k = 0; k < 3; k++) {
            v[k] = b.at[j][k] + b.go[j][k] - a.at[i][k] - a.go[i][k];
            if (v[k] > reach || v[k] < -reach) break;
            dist += duel_mul(v[k], v[k]);
        }
        if (k < 3 || dist >= duel_mul(reach, reach)) continue;
        n = duel_q8(fx_sqrt(dist));
        if (n < 1) n = 1;
        for (k = 0; k < 3; k++) close += duel_mul(v[k], a.go[i][k] - b.go[j][k]) / n;
        /* Out along the line between them, plus what they close at. */
        close = (close > 0 ? close * 64 : 0) + (reach - n) * 12;
        if (close > 2400) close = 2400;
        if (close > 1200 && !d->live) { duel_let_go(d, bot, bm); d->calm = 20; }
        for (k = 0; k < 3; k++) push[k] = (int16_t)(duel_mul(v[k], (int16_t)close) / n);
        if (d->live == 1) duel_blow_at(bot, bm, j, push);
        for (k = 0; k < 3; k++) push[k] = -push[k];
        duel_blow_at(you, ym, i, push);
        return hit;
    }
    return hit;
}

/* One step of the fight. Returns 1 when a blow landed. */
static int duel_step(sb_duel *d, sb_body *you, sb_box_motion *ym,
                     sb_body *bot, sb_box_motion *bm)
{
    int hit = 0;
    int16_t gap;
    if (d->over && ++d->after > DUEL_AFTER) {
        if (d->rounds[0] < DUEL_ROUNDS && d->rounds[1] < DUEL_ROUNDS)
            duel_round(d, you, ym, bot, bm);
        else d->after = DUEL_AFTER;
    }
    sb_boxes_step(you, ym);
    duel_bot_step(d, you, bot, bm);
    d->time++;
    gap = duel_q8(you->points[SB_PELVIS].x - bot->points[SB_PELVIS].x);
    if (gap < 0) gap = -gap;
    if (gap < 560) hit = duel_contact(d, you, ym, bot, bm);
    else d->touch[0] = d->touch[1] = 0;
    if (!d->over) {
        int yd = duel_down(you, ym), bd = d->live == 1 && duel_down(bot, bm);
        if (yd || bd) d->over = yd && bd ? DUEL_DRAW : bd ? DUEL_YOU : DUEL_CPU;
        else if (d->time >= DUEL_TIME)
            d->over = d->dealt[0] > d->dealt[1] ? DUEL_YOU : d->dealt[1] > d->dealt[0] ? DUEL_CPU : DUEL_DRAW;
        if (d->over && d->over < DUEL_DRAW) d->rounds[d->over - 1]++;
    }
    return hit;
}
#endif
