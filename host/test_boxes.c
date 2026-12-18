#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include "boxes.h"
#include "attract.h"

static sb_body body;
static sb_box_motion motion;

static void length(int a, int b, double units)
{
    const sb_point *p = &body.points[a], *q = &body.points[b];
    double x = (p->x-q->x)/64., y = (p->y-q->y)/64., z = (p->z-q->z)/64.;
    assert(fabs(sqrt(x*x+y*y+z*z)-units) < 4.);
}

static void run(int ticks)
{
    while (ticks--) {
        int side;
        sb_boxes_step(&body, &motion);
        assert(sb_boxes_bottom(&body, &motion) >= 0);
        length(SB_NECK, SB_HEAD, 101);
        length(SB_PELVIS, SB_LUMBAR, 157);
        length(SB_LUMBAR, SB_CHEST, 305);
        for (side = 0; side < 2; side++) {
            int arm = SB_R_SHOULDER + 4*side, leg = SB_R_HIP + 4*side;
            int knee = motion.angle[SB_J_R_KNEE + 4*side];
            assert(knee >= 0 && knee <= 150*16);
            length(arm, arm+1, 188);
            length(arm+1, arm+2, 352);
            length(arm+2, arm+3, 84);
            length(leg, leg+1, 384);
            length(leg+1, leg+2, 352);
            length(leg+2, leg+3, 136);
        }
    }
}

static void settle(int drop, int roll)
{
    uint32_t hash;
    sb_boxes_init(&body, &motion);
    sb_body_set_all_joint_states(&body, SB_RELAX);
    motion.angle[BOX_ROLL] = roll*16;
    sb_body_translate(&body, 0, drop*FX_ONE, 0);
    if (drop) {
        run(10);
        assert(!motion.supported && motion.vy == 10*body.gravity_step);
    }
    run(600);
    assert(motion.asleep && motion.supported);
    assert(body.points[SB_PELVIS].y < FX_MILLI(450));
    hash = sb_body_hash(&body);
    run(1200);
    assert(hash == sb_body_hash(&body));
    sb_body_set_joint_state(&body, SB_J_NECK, SB_EXTEND);
    run(1);
    assert(!motion.asleep);
}

static uint32_t demo(void)
{
    unsigned i;
    uint32_t hash = 0;
    for (i = 0; i < SB_ATTRACT_PHASE_COUNT; i++) {
        const sb_attract_phase *p = &sb_attract_phases[i];
        int j;
        if (!i || p->move != sb_attract_phases[i-1].move)
            sb_boxes_init(&body, &motion);
        for (j = 0; j < SB_ATTRACT_MAX_JOINTS && p->joints[j][0] != 255; j++)
            sb_body_set_joint_state(&body, p->joints[j][0], p->joints[j][1]);
        run(p->turns*5);
        hash = hash*31u + sb_body_hash(&body);
    }
    return hash;
}

/* Six mixed turns, then release every joint. Keep the seed fixed so
 * contact chatter in any of these poses is reproducible. */
static void release_after_motion(void)
{
    uint32_t seed = 721;
    int i, turn, j;
    for (i = 0; i < 100; i++) {
        sb_boxes_init(&body, &motion);
        for (turn = 0; turn < 6; turn++) {
            for (j = 0; j < SB_JOINT_COUNT; j++) {
                seed = seed*1664525u + 1013904223u;
                sb_body_set_joint_state(&body, j, seed >> 30);
            }
            run(5);
        }
        sb_body_set_all_joint_states(&body, SB_RELAX);
        run(1000);
        assert(motion.asleep && motion.supported);
    }
}

static void reach(void)
{
    int side;
    sb_boxes_init(&body, &motion);
    sb_body_set_joint_state(&body, SB_J_ABS, SB_CONTRACT);
    run(30);
    assert(motion.angle[SB_J_ABS] == 110*16);
    assert(body.points[SB_NECK].y < body.points[SB_LUMBAR].y);

    sb_boxes_init(&body, &motion);
    for (side = 0; side < 2; side++) {
        sb_body_set_joint_state(&body, SB_J_R_SHOULDER + 4*side, SB_CONTRACT);
        sb_body_set_joint_state(&body, SB_J_R_ELBOW + 4*side, SB_EXTEND);
    }
    run(30);
    for (side = 0; side < 2; side++) {
        const sb_point *shoulder = &body.points[SB_R_SHOULDER + 4*side];
        const sb_point *hand = &body.points[SB_R_HAND + 4*side];
        assert(motion.angle[SB_J_R_SHOULDER + 4*side] == 180*16);
        assert(hand->y - shoulder->y > FX_MILLI(600));
        assert(fx_abs(hand->x - shoulder->x) < FX_MILLI(25));
        assert(fx_abs(hand->z - shoulder->z) < FX_MILLI(25));
    }
}

static void jump(void)
{
    int i, side;
    fx peak = 0;
    sb_boxes_init(&body, &motion);
    for (i = 0; i < 2; i++) {
        int state = i ? SB_EXTEND : SB_CONTRACT;
        for (side = 0; side < 2; side++) {
            sb_body_set_joint_state(&body, SB_J_R_HIP + 4*side, state);
            sb_body_set_joint_state(&body, SB_J_R_KNEE + 4*side, state);
        }
        if (!i) run(10);
    }
    for (i = 0; i < 100; i++) {
        fx vy = motion.vy, gap = sb_boxes_bottom(&body, &motion);
        run(1);
        if (gap > peak) peak = gap;
        if (gap > FX_MILLI(50) && !motion.supported)
            assert(motion.vy == vy + body.gravity_step);
        assert(motion.vy <= FX_MILLI(82));
    }
    assert(peak > FX_MILLI(800) && peak < FX_MILLI(1300));
    /* The landing can rock from toes to heels before settling. */
    run(300);
    assert(motion.supported && motion.asleep);
}

static void flip(int forward)
{
    int i, side, spin = 0, inverted = 0;
    sb_boxes_init(&body, &motion);
    for (side = 0; side < 2; side++) {
        int leg = 4*side;
        assert(body.points[SB_R_ANKLE+leg].y - body.points[SB_R_FOOT+leg].y < FX_MILLI(30));
        sb_body_set_joint_state(&body, SB_J_R_KNEE+leg, SB_CONTRACT);
        if (!forward) sb_body_set_joint_state(&body, SB_J_R_HIP+leg, SB_CONTRACT);
    }
    sb_body_set_joint_state(&body, SB_J_ABS, forward ? SB_CONTRACT : SB_EXTEND);
    run(forward ? 15 : 10);
    for (side = 0; side < 2; side++) {
        int leg = 4*side;
        sb_body_set_joint_state(&body, SB_J_R_KNEE+leg, SB_EXTEND);
        sb_body_set_joint_state(&body, SB_J_R_HIP+leg, SB_EXTEND);
        if (forward) sb_body_set_joint_state(&body, SB_J_R_ANKLE+leg, SB_EXTEND);
    }
    for (i = 0; i < 120; i++) {
        run(1);
        assert(abs(motion.speed[BOX_PITCH]) <= 128);
        spin += motion.speed[BOX_PITCH];
        if (body.points[SB_HEAD].y < body.points[SB_PELVIS].y) inverted = 1;
    }
    assert(inverted);
    assert(forward ? spin < -180*16 : spin > 360*16);
}

static void rotation_seam(void)
{
    int axis, dir;
    for (axis = BOX_ROLL; axis <= BOX_PITCH; axis++) {
        for (dir = -1; dir <= 1; dir += 2) {
            sb_boxes_init(&body, &motion);
            sb_body_translate(&body, 0, 3*FX_ONE, 0);
            motion.angle[axis] = dir*179*16;
            motion.speed[axis] = dir*2*16;
            run(1);
            assert(motion.angle[axis] == -dir*179*16);
            assert(motion.speed[axis] == dir*2*16);
        }
    }
}

int main(void)
{
    int j, state;
    uint32_t hash;
    sb_boxes_init(&body, &motion);
    hash = sb_body_hash(&body);
    run(600);
    assert(hash == sb_body_hash(&body));
    settle(0, 0);
    settle(2, 0);
    settle(0, 50);
    for (j = 0; j < SB_JOINT_COUNT; j++) {
        for (state = SB_CONTRACT; state <= SB_EXTEND; state++) {
            int start;
            sb_boxes_init(&body, &motion);
            start = motion.angle[j];
            sb_body_set_joint_state(&body, j, state);
            run(20);
            if (motion.angle[j] == start) printf("blocked %d %d\n", j, state);
            assert(motion.angle[j] != start);
            run(180);
            assert(motion.speed[j] == 0);
        }
    }
    reach();
    jump();
    rotation_seam();
    flip(0);
    flip(1);
    release_after_motion();
    hash = demo();
    assert(hash == demo());
    puts("Box rig, drops, sleep, wake, motor limits and demo passed");
    return 0;
}
