#ifndef SB_TARGET_H
#define SB_TARGET_H
#include "physics.h"
#include "modes.h"

/* World coordinates and velocities are Q16. Prop dimensions are Q8 metres. */
#define ROPE_X 183
#define ROPE_Y 290
#define ROPE_LENGTH 240
#define FORCE_GOAL 500
#define BOARD_X 128
#define BOARD_Y 290
#define BOARD_HALF 86
#define BOARD_DEPTH 40
#define BOARD_FORCE 250
#define FOOTBALL_R 36
#define NET_X 384
#define NET_HALF 164
#define NET_H 282
#define TARGET_RADIUS 48 /* Q8, approximately 16 pixels at neutral zoom */
/* Force is shown in full, never capped at 999. Storage is uint16, so
 * the only saturation left is the storage limit itself. The HUD row
 * fits five digits: "D 0.22M H 1.15M FORCE 65535 C1" is 31 of 38. */
#define FORCE_MAX 65535
static inline uint16_t force_store(int force)
{
    return force > FORCE_MAX ? FORCE_MAX : force < 0 ? 0 : (uint16_t)force;
}
typedef struct {
    fx pos[3], vel[3];
    uint16_t damage, hit_tick;
    fx start_x, start_y;
    uint16_t result_tick;
    uint8_t touching, mode, result;
} sb_target;

typedef struct {
    int16_t xyz[3];
    uint16_t damage, hit_tick, result_tick;
    uint16_t result;
} sb_target_key;

static void target_reset(sb_target *t)
{
    static const sb_target start = {.pos = {ROPE_X*256, ROPE_Y*256, 0}};
    *t = start;
}

static void target_start(sb_target *t, const sb_body *b, uint8_t mode)
{
    target_reset(t);
    t->mode = mode;
    t->start_x = b->points[SB_PELVIS].x;
    t->start_y = b->points[SB_PELVIS].y;
    if (mode == MODE_SOCCER) {
        t->pos[0] = 100*256;
        t->pos[1] = FOOTBALL_R*256;
        t->pos[2] = -34*256;
    }
}

static void resolve(sb_target *t, const sb_body *b, uint8_t result)
{
    t->result = result;
    t->result_tick = (uint16_t)b->step_count;
}

/* A narrowed word at pos+1 traps on a 68000. Force the aligned long read. */
static inline int16_t target_q8(fx pos)
{
#ifdef SGDK_GCC
    __asm__("" : "+d"(pos));
#endif
    return (int16_t)(pos >> 8);
}

static void target_capture(sb_target_key *k, const sb_target *t)
{
    int i;
    for (i = 0; i < 3; ++i) k->xyz[i] = target_q8(t->pos[i]);
    k->damage = t->damage;
    k->hit_tick = t->hit_tick;
    k->result = t->result;
    k->result_tick = t->result_tick;
}

/* Elastic rope. The old tether projected the ball back onto a rigid
 * sphere every step, so displacement could never pass the rope
 * diameter, 481 Q8, however hard the hit, and the ball settled beside
 * the warrior. Now the rope only pulls when stretched past rest
 * length: spring accel is stretch/32 per step, so a force 1000 hit
 * stretches it past twice rest and a 5540 hit past three times, the
 * ball jumps metres away and swings wide before coming back. Hard
 * cap at four times rest length keeps the tether products in int32
 * at the launch speed cap and the ball in the arena. The rope never
 * breaks. Offsets are Q8*16, products stay under 2^30. */
#define ROPE_STRETCH_MAX (ROPE_LENGTH*4)
static void tether(sb_target *t)
{
    static const fx pivot[] = {ROPE_X*256, (ROPE_Y+ROPE_LENGTH)*256, 0};
    int32_t d[3], n = 0;
    int i;
    const int32_t r = ROPE_LENGTH*16;
    const int32_t cap = ROPE_STRETCH_MAX*16;
    for (i = 0; i < 3; i++) {
        d[i] = (t->pos[i] - pivot[i]) / 16;
        n += d[i]*d[i];
    }
    int32_t length = fx_sqrt(n >> 8) >> 4;
    if (length <= r) return;
    if (length > cap) {
        int32_t dot = 0;
        for (i = 0; i < 3; i++) {
            d[i] = d[i]*cap / length;
            t->pos[i] = pivot[i] + d[i]*16;
            dot += t->vel[i]*d[i];
        }
        dot /= cap;
        if (dot > 0)
            for (i = 0; i < 3; i++) t->vel[i] -= dot*d[i] / cap;
        length = cap;
    }
    /* Spring pull toward the pivot, accel stretch/32 in fx units:
     * (length-r)*16/32 = (length-r)/2, times the unit direction. */
    {
        int32_t pull = (length - r) / 2;
        for (i = 0; i < 3; i++)
            t->vel[i] -= pull * d[i] / length;
    }
}

/* A horizontal board breaks on a downward strike through its finite
 * top face. Sample the actual crossing so a fast blow cannot skip it. */
static int board_step(sb_target *t, const sb_body *b)
{
    static const uint8_t ends[] = {SB_R_HAND, SB_L_HAND, SB_R_FOOT, SB_L_FOOT};
    const fx plane = (BOARD_Y+20)*256;
    int best = 0;
    for (int i = 0; i < 4; i++) {
        const sb_point *p = &b->points[ends[i]];
        if (p->py <= plane || p->y > plane) continue;
        fx w = (p->py - plane)*256 / (p->py - p->y);
        fx x = p->px + (p->x-p->px)*w/256 - BOARD_X*256;
        fx z = p->pz + (p->z-p->pz)*w/256;
        if (fx_abs(x) > BOARD_DEPTH*256 || fx_abs(z) > BOARD_HALF*256) continue;
        int force = target_q8(p->py-p->y)*10;
        if (force > best) best = force;
    }
    if (best) {
        t->damage = force_store(best);
        t->hit_tick = (uint16_t)b->step_count;
        if (best >= BOARD_FORCE) resolve(t, b, CLEARED);
    }
    return best != 0;
}

/* Sweep each landmark against the moving ball in relative Q8 space.
 * Use the strongest closing contact once per separation. A stationary
 * limb cannot score from the ball falling back onto it. */
static int target_step(sb_target *t, const sb_body *b, uint8_t mass10)
{
    int i, j, touching = 0, best = 0;
    int16_t strike[3] = {0,0,0};
    int soccer = t->mode == MODE_SOCCER;
    int radius_ball = soccer ? FOOTBALL_R : TARGET_RADIUS;
    const fx floor_y = radius_ball * 256;
    if (t->mode == MODE_FREE || t->mode == MODE_FIGHT || (t->result != ACTIVE && t->mode != MODE_ROPE)) return 0;
    if (t->mode == MODE_PLANK) return board_step(t, b);
    if (t->mode == MODE_JUMP || t->mode == MODE_STRIDE) {
        const sb_point *p = &b->points[SB_PELVIS];
        fx rise = p->y - t->start_y;
        fx progress = t->mode == MODE_JUMP ? rise : p->x - t->start_x;
        if (progress > t->damage * 256L) {
            t->damage = target_q8(progress);
            t->hit_tick = (uint16_t)b->step_count;
        }
        if (t->mode == MODE_STRIDE && rise > FX_ONE) resolve(t, b, MISSED);
        else if (progress >= 5*FX_ONE) resolve(t, b, CLEARED);
        return 0;
    }
    if (t->damage) t->vel[1] += b->gravity_step;
    for (i = 0; i < SB_POINT_COUNT; ++i) {
        const sb_point *p = &b->points[i];
        int16_t d[3], v[3], rel[3];
        if (soccer && i != SB_R_FOOT && i != SB_L_FOOT) continue;
        int radius = radius_ball + (i == SB_CHEST ? 44 : i == SB_HEAD ? 34 :
                     i == SB_LUMBAR ? 37 : i == SB_PELVIS ? 30 : 24);
        int32_t dot = 0, vv = 0, dist = 0, push = 0;
        int fraction;
        fx prev[3] = {p->px, p->py, p->pz};
        fx now[3] = {p->x, p->y, p->z};
        for (j = 0; j < 3; ++j) {
            int32_t gap = (t->pos[j] - prev[j]) >> 8;
            int32_t delta = (now[j] - prev[j]) >> 8;
            int32_t move = delta - target_q8(t->vel[j]);
            /* Reject distant pairs before any multiply. Bound exceptional
             * teleports too, keeping the Q8 fraction in signed 32 bits. */
            if (move < -1024 || move > 1024 ||
                (gap > radius && gap - move > radius) ||
                (gap < -radius && gap - move < -radius)) break;
            d[j] = (int16_t)gap;
            v[j] = (int16_t)delta;
            rel[j] = (int16_t)move;
        }
        if (j != 3) continue;
        for (j = 0; j < 3; ++j) {
            dot += (int32_t)d[j]*rel[j];
            vv += (int32_t)rel[j]*rel[j];
            push += (int32_t)d[j]*v[j];
        }
        if (dot <= 0) fraction = 0;
        else if (dot >= vv) fraction = 256;
        else fraction = (int)(dot * 256 / vv);
        for (j = 0; j < 3; ++j) {
            int16_t closest = d[j] - (((int32_t)rel[j]*fraction) >> 8);
            dist += (int32_t)closest*closest;
        }
        if (dist > radius*radius) continue;
        touching = 1;
        if (dot < push) push = dot;
        if (!t->touching && push >= 2*radius) {
            int speed = (int)(push / radius);
            if (speed > best) {
                best = speed;
                for (j = 0; j < 3; ++j) strike[j] = d[j];
            }
        }
    }
    t->touching = (uint8_t)touching;
    if (best) {
        /* Impact score is independent of the mass slider. A unit striker
         * transfers normal speed scaled by 2/(1+mass), plus an arcade lift. */
        int score = best * (t->mode == MODE_LEGACY ? 3 : t->mode == MODE_ROPE ? 20 : 10);
        /* A weaker follow-up can still swing the pendulum without
         * hiding the impact that cleared the challenge. */
        if (t->mode != MODE_ROPE || score > t->damage) {
            t->hit_tick = (uint16_t)b->step_count;
            t->damage = force_store(score);
        }
        if (t->mode == MODE_ROPE && !t->result && score >= FORCE_GOAL) resolve(t, b, CLEARED);
        /* Launch keeps growing past the old best=32 saturation, so a
         * 999-plus hit visibly out-flies a 640 hit instead of landing
         * beside the warrior. Soft cap: half rate above 32, hard cap
         * 128. Velocity cap 24576, 0.375 m per step, keeps tether
         * products in int32 at the four-times stretch cap. */
        if (best > 32) best = 32 + (best - 32) / 2;
        if (best > 128) best = 128;
        for (j = 0; j < 3; ++j)
            strike[j] = (int16_t)((int32_t)strike[j] * best / 72);
        if (strike[1] < 0) strike[1] /= 4;
        /* Arcade lift, small at tap strength: the elastic rope no
         * longer eats the radial part of a weak hit. */
        strike[1] += 2 + best / 2;
        for (j = 0; j < 3; ++j) {
            fx v = t->vel[j] + (int32_t)strike[j]*5120/(10+mass10);
            t->vel[j] = v < -24576 ? -24576 : v > 24576 ? 24576 : v;
        }
    }
    if (t->damage) {
        /* Rope ball keeps its swing, damping 1/128. The old 1/32
         * killed a hard hit in about half a second beside the
         * warrior. Other modes keep the quicker settle. */
        int damp = t->mode == MODE_ROPE ? 128 : 32;
        for (j = 0; j < 3; ++j) {
            t->pos[j] += t->vel[j];
            t->vel[j] -= t->vel[j] / damp;
        }
        if (t->mode == MODE_ROPE) {
            tether(t);
            /* A stretched rope can pull the ball to the floor. */
            if (t->pos[1] < floor_y) {
                t->pos[1] = floor_y;
                if (t->vel[1] < -1024) t->vel[1] = -t->vel[1] / 3;
                else if (t->vel[1] < 0) t->vel[1] = 0;
            }
            return best != 0;
        }
        if (t->pos[1] <= floor_y) {
            t->pos[1] = floor_y;
            t->vel[1] = t->vel[1] < -1024 ? -t->vel[1]/3 : 0;
            t->vel[0] /= 2;
            t->vel[2] /= 2;
        }
        /* The whole ball must enter between the posts under the bar. */
        if (soccer && t->pos[0] >= (NET_X + FOOTBALL_R)*256) {
            int inside = fx_abs(t->pos[2]) <= (NET_HALF - FOOTBALL_R)*256 &&
                         t->pos[1] <= (NET_H - FOOTBALL_R)*256;
            resolve(t, b, inside ? CLEARED : MISSED);
        }
    }
    return best != 0;
}
#endif
