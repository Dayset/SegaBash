#ifndef SB_RESIM_H
#define SB_RESIM_H
#include "boxes.h"
#include "sequence.h"
#include "target.h"
#include "replay.h"

/* One step of everything. main.c adds the CPU fighter. */
#ifndef RESIM_STEP
#define RESIM_STEP(body, motion, ball, mass10) do { \
        sb_boxes_step(body, motion); \
        if (target_step(ball, body, mass10)) (motion)->events |= SB_BLOCK; \
    } while (0)
#endif
/* Exact replay by re-simulation. The cached movie keeps only 129
 * keys, so a 515-step run decimates to keys every 8 steps and
 * linear interpolation between them cuts limb range: in Slow the
 * limb went straight to the key endpoint, skipping the motion
 * inside the span. The sequence commands are deterministic, so
 * replay simulates each step again and interpolates only between
 * adjacent steps. Normal and Slow sample the same trajectory at
 * the same tick; Slow just advances the clock slower.
 * Caller resets body, motion and ball first, exactly as replay
 * preparation does. */
typedef struct {
    const sb_sequence *seq;
    uint16_t pos, seg_left, done, duration, turn;
    uint32_t dirty;          /* joint rows changed by segment edits */
    sb_pose prev, cur;
    sb_target_key ball_prev, ball_cur;
} sb_resim;

static void resim_apply_segment(sb_resim *r, sb_body *body)
{
    uint8_t before[SB_JOINT_COUNT];
    uint16_t j;
    for (j = 0; j < SB_JOINT_COUNT; ++j)
        before[j] = body->joints[j].state;
    r->pos = seq_next_steps(r->seq, body, r->pos, &r->seg_left);
    ++r->turn;
    for (j = 0; j < SB_JOINT_COUNT; ++j)
        if (body->joints[j].state != before[j])
            r->dirty |= 1UL << j;
}

static void resim_init(sb_resim *r, const sb_sequence *seq,
                       sb_body *body, const sb_target *ball)
{
    r->seq = seq;
    r->pos = r->seg_left = r->done = r->turn = 0;
    r->dirty = 0;
    r->duration = seq_total_steps(seq, seq->count);
    replay_capture(&r->prev, body);
    r->cur = r->prev;
    target_capture(&r->ball_prev, ball);
    r->ball_cur = r->ball_prev;
    if (r->duration)
        resim_apply_segment(r, body);
}

/* Sample at tick_q8 steps in 8.8. Simulates forward as needed,
 * never backward; caller re-inits on loop wrap. Writes the
 * interpolated warrior points and ball key. */
static void resim_sample(sb_resim *r, sb_body *body, sb_box_motion *motion,
                         sb_target *ball, uint8_t mass10, uint32_t tick_q8,
                         sb_point *out, sb_target_key *out_ball)
{
    uint32_t duration_q8 = (uint32_t)r->duration << 8;
    uint16_t need, i;
    int16_t weight;
    if (tick_q8 > duration_q8) tick_q8 = duration_q8;
    need = (uint16_t)((tick_q8 + 255) >> 8);
    while (r->done < need && r->done < r->duration) {
        if (!r->seg_left)
            resim_apply_segment(r, body);
        r->prev = r->cur;
        r->ball_prev = r->ball_cur;
        RESIM_STEP(body, motion, ball, mass10);
        replay_capture(&r->cur, body);
        target_capture(&r->ball_cur, ball);
        ++r->done;
        --r->seg_left;
    }
    if (!r->done)
        weight = 0;
    else {
        uint32_t w = tick_q8 - ((uint32_t)(r->done - 1) << 8);
        weight = (int16_t)(w > 256 ? 256 : w);
    }
    for (i = 0; i < SB_POINT_COUNT; ++i) {
        out[i].x = replay_axis(r->prev.xyz[i][0], r->cur.xyz[i][0], weight);
        out[i].y = replay_axis(r->prev.xyz[i][1], r->cur.xyz[i][1], weight);
        out[i].z = replay_axis(r->prev.xyz[i][2], r->cur.xyz[i][2], weight);
    }
    *out_ball = r->ball_prev;
    for (i = 0; i < 3; ++i)
        out_ball->xyz[i] = fx8(replay_axis(r->ball_prev.xyz[i],
                                           r->ball_cur.xyz[i], weight));
    if (weight == 256 ||
        (r->ball_cur.hit_tick && (tick_q8 >> 8) >= r->ball_cur.hit_tick)) {
        out_ball->damage = r->ball_cur.damage;
        out_ball->hit_tick = r->ball_cur.hit_tick;
    }
    if (weight == 256 ||
        (r->ball_cur.result && (tick_q8 >> 8) >= r->ball_cur.result_tick)) {
        out_ball->result = r->ball_cur.result;
        out_ball->result_tick = r->ball_cur.result_tick;
    }
}
#endif
