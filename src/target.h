#ifndef SB_TARGET_H
#define SB_TARGET_H
#include "physics.h"

/* A suspended training ball, then free flight. World axes match the
 * fighter. Keep Q16 positions and velocities between simulation ticks. */
#define TARGET_RADIUS 48 /* Q8, approximately 16 pixels at neutral zoom */
typedef struct {
    fx pos[3], vel[3];
    uint16_t damage, hit_tick;
    uint8_t touching;
} sb_target;

typedef struct {
    int16_t xyz[3];
    uint16_t damage, hit_tick;
} sb_target_key;

static void target_reset(sb_target *t)
{
    sb_target start = {{183*256, 290*256, 0}, {0, 0, 0}, 0, 0, 0};
    *t = start;
}

static void target_capture(sb_target_key *k, const sb_target *t)
{
    int i;
    for (i = 0; i < 3; ++i) {
        /* Force a 32-bit load: (int16_t)(pos >> 8) straight from
         * memory compiles to a word load at pos+1, an odd address
         * that traps on the 68000. Same trap as hi16_of in
         * physics.c, reintroduced here by the training ball. */
        fx pos = t->pos[i];
#ifdef SGDK_GCC
        __asm__("" : "+d" (pos));
#endif
        k->xyz[i] = (int16_t)(pos >> 8);
    }
    k->damage = t->damage;
    k->hit_tick = t->hit_tick;
}

/* Sweep each landmark against the moving ball in relative Q8 space.
 * Use the strongest closing contact once per separation. A stationary
 * limb cannot score from the ball falling back onto it. */
static int target_step(sb_target *t, const sb_body *b, uint8_t mass10)
{
    int i, j, touching = 0, best = 0;
    int16_t strike[3] = {0,0,0};
    const fx floor_y = TARGET_RADIUS * 256;
    if (t->damage) t->vel[1] += b->gravity_step;
    for (i = 0; i < SB_POINT_COUNT; ++i) {
        const sb_point *p = &b->points[i];
        int16_t d[3], v[3], rel[3];
        int radius = TARGET_RADIUS + (i == SB_CHEST ? 44 : i == SB_HEAD ? 34 :
                     i == SB_LUMBAR ? 37 : i == SB_PELVIS ? 30 : 24);
        int32_t dot = 0, vv = 0, dist = 0, push = 0;
        int fraction;
        fx prev[3] = {p->px, p->py, p->pz};
        fx now[3] = {p->x, p->y, p->z};
        for (j = 0; j < 3; ++j) {
            int32_t gap = (t->pos[j] - prev[j]) >> 8;
            int32_t delta = (now[j] - prev[j]) >> 8;
            int32_t move = delta - (t->vel[j] >> 8);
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
        t->hit_tick = (uint16_t)b->step_count;
        t->damage = best > 333 ? 999 : best * 3;
        if (best > 32) best = 32;
        for (j = 0; j < 3; ++j)
            strike[j] = (int16_t)((int32_t)strike[j] * best / 72);
        if (strike[1] < 0) strike[1] /= 4;
        strike[1] += 6 + best / 2;
        for (j = 0; j < 3; ++j) {
            fx v = t->vel[j] + (int32_t)strike[j]*5120/(10+mass10);
            t->vel[j] = v < -8192 ? -8192 : v > 8192 ? 8192 : v;
        }
    }
    if (t->damage) {
        for (j = 0; j < 3; ++j) {
            t->pos[j] += t->vel[j];
            t->vel[j] -= t->vel[j] / 32;
        }
        if (t->pos[1] <= floor_y) {
            t->pos[1] = floor_y;
            t->vel[1] = t->vel[1] < -1024 ? -t->vel[1]/3 : 0;
            t->vel[0] /= 2;
            t->vel[2] /= 2;
        }
    }
    return best != 0;
}
#endif
