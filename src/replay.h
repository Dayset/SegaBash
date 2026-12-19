#ifndef SB_REPLAY_H
#define SB_REPLAY_H
#include "physics.h"

/* Display coordinates use the same 8.8 precision as compute_proj.
 * 129 x 126 bytes, independent of command count. When full, retain
 * every second key and double the spacing. Always keep both ends. */
#define REPLAY_INTERVALS 128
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

static void replay_append(sb_replay *r, const sb_body *b)
{
    uint16_t i;
    if (r->steps == (REPLAY_INTERVALS << r->shift)) {
        for (i = 1; i <= REPLAY_INTERVALS / 2; ++i)
            r->pose[i] = r->pose[2*i];
        ++r->shift;
    }
    i = 1 + (r->steps >> r->shift);
    ++r->steps;
    replay_capture(&r->pose[i], b);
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
