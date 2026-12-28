#ifndef SB_REPLAY_H
#define SB_REPLAY_H
#include "physics.h"

/* Display coordinates use the same 8.8 precision as compute_proj.
 * 113 x 126 bytes, independent of command count. When full, retain
 * every second key and double the spacing. Always keep both ends.
 * 112 (was 128) leaves RAM for the background turn calculation. */
#ifndef REPLAY_INTERVALS
#define REPLAY_INTERVALS 112
#endif
/* Intervals in use, never more than the array has. */
#ifndef REPLAY_LIMIT
#define REPLAY_LIMIT REPLAY_INTERVALS
#endif
typedef struct {
    int16_t xyz[SB_POINT_COUNT][3];
} sb_pose;

typedef struct {
    sb_pose pose[REPLAY_INTERVALS + 1];
    uint16_t steps, shift;
} sb_replay;

static void replay_capture(sb_pose *p, const sb_body *b)
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; ++i) {
        const sb_point *q = &b->points[i];
        p->xyz[i][0] = fx8(q->x);
        p->xyz[i][1] = fx8(q->y);
        p->xyz[i][2] = fx8(q->z);
    }
}

static void replay_reset(sb_replay *r, const sb_body *b)
{
    r->steps = r->shift = 0;
    replay_capture(&r->pose[0], b);
}

/* Slot for the next step's key, decimating when full. */
static sb_pose *replay_next(sb_replay *r)
{
    uint16_t i;
    if (r->steps == (REPLAY_LIMIT << r->shift)) {
        for (i = 1; i <= REPLAY_LIMIT / 2; ++i)
            r->pose[i] = r->pose[2*i];
        ++r->shift;
    }
    i = 1 + (r->steps >> r->shift);
    ++r->steps;
    return &r->pose[i];
}

static void replay_append(sb_replay *r, const sb_body *b)
{
    replay_capture(replay_next(r), b);
}

/* One signed 16x16 multiply per interpolated coordinate. The caller
 * supplies fx8, m16 and divu for the host or 68000. */
static inline fx replay_axis(int16_t a, int16_t b, int16_t weight)
{
    return (fx)a * 256 + m16((int16_t)(b - a), weight);
}

/* Live turns use a separate full-resolution pose strip. Index zero
 * is the first midpoint and the last sample lands on the final pose. */
#define TURN_SAMPLES_PER_STEP 2
static inline void replay_turn_sample(const sb_pose *poses, uint16_t index,
                                      sb_point *out, uint16_t pelvis_only)
{
    const sb_pose *a = &poses[index / TURN_SAMPLES_PER_STEP];
    const sb_pose *b = a + 1;
    int16_t w = ((index % TURN_SAMPLES_PER_STEP) + 1) * 256 / TURN_SAMPLES_PER_STEP;
    uint16_t i = pelvis_only ? SB_PELVIS : 0;
    uint16_t end = pelvis_only ? SB_PELVIS + 1 : SB_POINT_COUNT;
    for (; i < end; i++)
    {
        sb_point *p = &out[i];
        p->x = replay_axis(a->xyz[i][0], b->xyz[i][0], w);
        p->y = replay_axis(a->xyz[i][1], b->xyz[i][1], w);
        p->z = replay_axis(a->xyz[i][2], b->xyz[i][2], w);
    }
}

/* Sub-step sample: tick_q8 is steps in 8.8, so Normal replay at
 * half a step per display frame and Slow at an eighth both get a
 * fresh interpolated pose every refresh, up to 60 per second.
 * Keys may be decimated by shift; interpolation spans the whole
 * key interval, not just whole steps. */
static void replay_sample_q8(const sb_replay *r, uint32_t tick_q8,
                             sb_body *view)
{
    uint32_t duration_q8 = (uint32_t)r->steps << 8;
    uint16_t key, start, span;
    int16_t weight;
    const sb_pose *a, *b;
    uint16_t i;
    if (tick_q8 > duration_q8) tick_q8 = duration_q8;
    key = (uint16_t)((tick_q8 >> 8) >> r->shift);
    start = (uint16_t)(key << r->shift);
    span = (uint16_t)(1 << r->shift);
    if (r->steps - start < span) span = (uint16_t)(r->steps - start);
    if (!span || tick_q8 == ((uint32_t)start << 8))
        weight = 0;
    else
        /* span is a power of two, so the weight is a shift. */
        weight = (int16_t)((tick_q8 - ((uint32_t)start << 8)) >> r->shift);
    if (weight > 256) weight = 256;
    a = &r->pose[key];
    b = weight ? a + 1 : a;
    for (i = 0; i < SB_POINT_COUNT; ++i) {
        sb_point *p = &view->points[i];
        p->x = replay_axis(a->xyz[i][0], b->xyz[i][0], weight);
        p->y = replay_axis(a->xyz[i][1], b->xyz[i][1], weight);
        p->z = replay_axis(a->xyz[i][2], b->xyz[i][2], weight);
    }
}

/* One display tick per step. The last interval may be shorter. */
static void replay_sample(const sb_replay *r, uint16_t tick, sb_body *view)
{
    uint16_t duration = r->steps;
    uint16_t span = 1 << r->shift;
    uint16_t key, start, i;
    int16_t weight;
    const sb_pose *a, *b;
    if (tick > duration) tick = duration;
    key = tick >> r->shift;
    start = key << r->shift;
    if (duration - start < span) span = duration - start;
    weight = tick == start ? 0 :
        (int16_t)divu((uint32_t)(tick - start) << 8, span);
    a = &r->pose[key];
    b = weight ? a + 1 : a;
    for (i = 0; i < SB_POINT_COUNT; ++i) {
        sb_point *p = &view->points[i];
        p->x = replay_axis(a->xyz[i][0], b->xyz[i][0], weight);
        p->y = replay_axis(a->xyz[i][1], b->xyz[i][1], weight);
        p->z = replay_axis(a->xyz[i][2], b->xyz[i][2], weight);
    }
}
#endif
