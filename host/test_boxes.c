#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include "boxes.h"
#include "target.h"
static uint8_t sram_stub[2164];
static uint8_t SRAM_readByte(uint32_t address) { return sram_stub[address]; }
static void SRAM_writeByte(uint32_t address, uint8_t value)
{ sram_stub[address] = value; }
#include "sequence.h"
static int16_t fx8(fx v) { return (int16_t)(v >> 8); }
static int32_t m16(int16_t a, int16_t b) { return (int32_t)a * b; }
static uint16_t divu(uint32_t a, uint16_t b) { return (uint16_t)(a / b); }
#include "replay.h"
#include "resim.h"
#include "attract.h"
#include "chord.h"
#include "preview.h"
#include "camera.h"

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
        assert(sb_boxes_bottom(&body, &motion) >= -16);
        length(SB_NECK, SB_HEAD, 101);
        length(SB_PELVIS, SB_LUMBAR, 157);
        length(SB_LUMBAR, SB_CHEST, 305);
        for (side = 0; side < 2; side++) {
            int arm = SB_R_SHOULDER + 4*side, leg = SB_R_HIP + 4*side;
            int knee = motion.angle[SB_J_R_KNEE + 4*side];
            assert(knee >= 0 && knee <= 150*BOX_DEG);
            length(arm, arm+1, 188);
            length(arm+1, arm+2, 352);
            length(arm+2, arm+3, 84);
            length(leg, leg+1, 384);
            length(leg+1, leg+2, 352);
            length(leg+2, leg+3, 136);
        }
    }
}

static void all(int state) { sb_body_set_all_joint_states(&body, state); }
static void one(int joint, int state) { sb_body_set_joint_state(&body, joint, state); }
static void both(int joint, int state) { one(joint, state); one(joint + 4, state); }
static double at(fx v) { return v/65536.; }
static double com(int axis)
{
    fx c[3];
    sb_boxes_com(&body, &motion, c);
    return at(c[axis]);
}
/* Cosine of the trunk's lean, and its pitch in degrees (back is +). */
static double upright(void)
{
    double x = motion.turn[1]/1073741824., z = motion.turn[3]/1073741824.;
    return 1 - 2*(x*x + z*z);
}
static double pitch(void)
{
    double w = motion.turn[0]/1073741824., x = motion.turn[1]/1073741824.;
    double y = motion.turn[2]/1073741824., z = motion.turn[3]/1073741824.;
    return -atan2(2*(x*y - w*z), 1 - 2*(x*x + z*z))*57.29578;
}
static void tip(int axis, double degrees)
{
    motion.turn[0] = (int32_t)(cos(degrees/114.59156)*1073741824.);
    motion.turn[1+axis] = (int32_t)(sin(degrees/114.59156)*1073741823.);
}

static void settle(int drop, int roll)
{
    uint32_t hash;
    sb_boxes_init(&body, &motion);
    all(SB_RELAX);
    if (roll) tip(0, roll);
    sb_body_translate(&body, 0, drop*FX_ONE + (roll ? FX_ONE/2 : 0), 0);
    if (drop) {
        double y = com(1);
        run(10);
        assert(!motion.supported);
        assert(abs(motion.vel[1] - 10*body.gravity_step) < 12);
        assert(fabs(com(1) - y - at(55*body.gravity_step)) < .003);
    }
    run(900);
    assert(motion.asleep && motion.supported);
    assert(body.points[SB_PELVIS].y < FX_MILLI(600));
    hash = sb_body_hash(&body);
    run(1200);
    assert(hash == sb_body_hash(&body));
    one(SB_J_NECK, motion.angle[SB_J_NECK] < 0 ? SB_CONTRACT : SB_EXTEND);
    run(1);
    assert(!motion.asleep);
}

/* The mass centre stands just below the navel, over the feet, and a
 * bent body leaves it in the open air in front of the belly. */
static void mass_centre(void)
{
    double height, nearest = 9;
    int i;
    sb_boxes_init(&body, &motion);
    height = at(body.points[SB_HEAD].y) + .108;
    assert(com(1)/height > .53 && com(1)/height < .58);
    assert(com(1) > at(body.points[SB_PELVIS].y) && com(1) < at(body.points[SB_LUMBAR].y));
    assert(com(0) > at(body.points[SB_R_ANKLE].x) && com(0) < at(body.points[SB_R_FOOT].x));
    sb_body_translate(&body, 0, 20*FX_ONE, 0);
    one(SB_J_ABS, SB_CONTRACT);
    both(SB_J_R_HIP, SB_CONTRACT);
    both(SB_J_R_KNEE, SB_EXTEND);
    both(SB_J_R_SHOULDER, SB_CONTRACT);
    run(8);
    for (i = 0; i < SB_POINT_COUNT; i++) {
        const sb_point *p = &body.points[i];
        double d = hypot(hypot(at(p->x)-com(0), at(p->y)-com(1)), at(p->z)-com(2));
        if (d < nearest) nearest = d;
    }
    assert(nearest > .16);
}

/* In the air nothing but gravity and drag acts on the whole. Tucking
 * speeds the spin up, opening slows it, and limbs trade their swing
 * with the trunk. */
static void flight(void)
{
    double x, before, tucked, opened;
    int tick;
    sb_boxes_init(&body, &motion);
    sb_body_translate(&body, 0, 30*FX_ONE, 0);
    motion.spin[2] = 3000;
    motion.vel[0] = 900;
    x = com(0);
    before = pitch(); run(4); before = pitch() - before;
    one(SB_J_ABS, SB_CONTRACT);
    both(SB_J_R_HIP, SB_CONTRACT);
    both(SB_J_R_KNEE, SB_CONTRACT);
    run(20);
    tucked = pitch(); run(4); tucked = pitch() - tucked;
    if (tucked < 0) tucked += 360;
    assert(tucked > 2*before);
    assert(motion.spin[2] > 2800 && motion.spin[2] <= 3000);
    one(SB_J_ABS, SB_EXTEND);
    both(SB_J_R_HIP, SB_EXTEND);
    both(SB_J_R_KNEE, SB_EXTEND);
    run(20);
    opened = pitch(); run(4); opened = pitch() - opened;
    if (opened < 0) opened += 360;
    assert(opened < tucked*.6);
    assert(fabs(com(0) - x - 52*at(900)) < .02);

    /* From rest, raising both legs folds the trunk toward them. Nothing spins
     * once they stop. */
    sb_boxes_init(&body, &motion);
    sb_body_translate(&body, 0, 30*FX_ONE, 0);
    both(SB_J_R_HIP, SB_CONTRACT);
    run(30);
    assert(pitch() < -15);
    assert(!motion.spin[0] && !motion.spin[1] && !motion.spin[2]);
    before = pitch(); run(10);
    assert(fabs(pitch() - before) < .1);

    /* Limbs out catch more air. */
    for (tick = 0, before = 0; tick < 2; tick++) {
        sb_boxes_init(&body, &motion);
        sb_body_translate(&body, 0, 60*FX_ONE, 0);
        both(tick ? SB_J_R_HIP : SB_J_R_SHOULDER, SB_CONTRACT);
        both(tick ? SB_J_R_KNEE : SB_J_R_ELBOW, tick ? SB_CONTRACT : SB_EXTEND);
        run(90);
        if (tick) assert(motion.vel[1] < before - 100);
        before = motion.vel[1];
    }
}

/* Hold everything. The stance has to be stable enough to keep. */
static void stand(void)
{
    all(SB_HOLD);
    run(200);
    assert(motion.asleep && upright() > .95);
    assert(body.points[SB_PELVIS].y > FX_MILLI(650));
}

/* A loaded foot stays put and the hips move over it. */
static void stepping(void)
{
    double hip, foot;
    sb_boxes_init(&body, &motion);
    hip = at(body.points[SB_PELVIS].x);
    foot = at(body.points[SB_R_ANKLE].x);

    /* Swing the left leg out and drive the hips over the right foot. */
    sb_boxes_init(&body, &motion);
    one(SB_J_R_ANKLE, SB_CONTRACT); one(SB_J_L_HIP, SB_CONTRACT);
    run(5);
    one(SB_J_L_HIP, SB_HOLD);
    run(5);
    one(SB_J_R_HIP, SB_EXTEND); one(SB_J_R_ANKLE, SB_EXTEND);
    run(15);
    stand();
    assert(at(body.points[SB_PELVIS].x) > hip + .35);
    assert(at(body.points[SB_L_ANKLE].x) > foot + .7);
    assert(fabs(at(body.points[SB_R_ANKLE].x) - foot) < .05);

    /* Backward over the same foot. */
    sb_boxes_init(&body, &motion);
    one(SB_J_L_GLUTE, SB_EXTEND);
    run(5);
    one(SB_J_L_GLUTE, SB_HOLD);
    run(15);
    one(SB_J_R_HIP, SB_CONTRACT); one(SB_J_R_ANKLE, SB_EXTEND);
    one(SB_J_L_HIP, SB_EXTEND);
    run(5);
    stand();
    assert(at(body.points[SB_PELVIS].x) < hip - .3);
    assert(at(body.points[SB_L_ANKLE].x) < foot - .6);
    assert(fabs(at(body.points[SB_R_ANKLE].x) - foot) < .05);

    /* Shift the weight, swing, and the whole body strides. */
    sb_boxes_init(&body, &motion);
    one(SB_J_R_GLUTE, SB_CONTRACT);
    run(10);
    one(SB_J_R_GLUTE, SB_HOLD);
    one(SB_J_R_HIP, SB_EXTEND); one(SB_J_L_HIP, SB_CONTRACT);
    run(30);
    stand();
    assert(at(body.points[SB_PELVIS].x) > hip + .8);
}

/* The same leg drive is much slower with the body on it. */
static int leg_drive(int lift)
{
    int knee, leg;
    sb_boxes_init(&body, &motion);
    for (leg = 0; leg < 3; leg++) both(SB_J_R_HIP + leg, SB_CONTRACT);
    run(20);
    assert(upright() > .95 && body.points[SB_PELVIS].y < FX_MILLI(600));
    sb_body_translate(&body, 0, lift*FX_ONE, 0);
    for (leg = 0; leg < 3; leg++) both(SB_J_R_HIP + leg, SB_EXTEND);
    knee = motion.angle[SB_J_R_KNEE];
    run(5);
    return knee - motion.angle[SB_J_R_KNEE];
}
static void load(void)
{
    int loaded = leg_drive(0), free = leg_drive(5);
    assert(loaded > 10*BOX_DEG && loaded < free/2);
}

/* The title screen moves: repeatable, upright, and they do what their
 * names say. */
static uint32_t demo(void)
{
    unsigned i;
    uint32_t hash = 0;
    fx foot = 0;
    for (i = 0; i < SB_ATTRACT_PHASE_COUNT; i++) {
        const sb_attract_phase *p = &sb_attract_phases[i];
        int j;
        if (!i || p->move != sb_attract_phases[i-1].move)
            sb_boxes_init(&body, &motion);
        for (j = 0; j < SB_ATTRACT_MAX_JOINTS && p->joints[j][0] != 255; j++)
            sb_body_set_joint_state(&body, p->joints[j][0], p->joints[j][1]);
        for (j = 0; j < p->turns*5; j++) {
            run(1);
            assert(body.points[SB_HEAD].y - body.points[SB_PELVIS].y > FX_MILLI(300));
            if (p->move == SB_MOVE_KICK && body.points[SB_R_FOOT].y > foot)
                foot = body.points[SB_R_FOOT].y;
        }
        hash = hash*31u + sb_body_hash(&body);
    }
    assert(foot > FX_MILLI(800));
    return hash;
}

/* Six mixed turns, then release every joint. Keep the seed fixed so
 * contact chatter in any of these poses is reproducible. */
static void release_after_motion(int profile)
{
    uint32_t seed = 721;
    int i, turn, j;
    for (i = 0; i < 100; i++) {
        sb_boxes_init(&body, &motion);
        motion.power10 = (profile & 1) ? 20 : 10;
        if (profile & 2) body.gravity_step /= 2;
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
    sb_body_translate(&body, 0, 9*FX_ONE, 0);
    sb_body_set_joint_state(&body, SB_J_ABS, SB_CONTRACT);
    run(40);
    assert(motion.angle[SB_J_ABS] == 110*BOX_DEG);

    sb_boxes_init(&body, &motion);
    for (side = 0; side < 2; side++) {
        sb_body_set_joint_state(&body, SB_J_R_SHOULDER + 4*side, SB_CONTRACT);
        sb_body_set_joint_state(&body, SB_J_R_ELBOW + 4*side, SB_EXTEND);
    }
    run(30);
    for (side = 0; side < 2; side++) {
        const sb_point *shoulder = &body.points[SB_R_SHOULDER + 4*side];
        const sb_point *hand = &body.points[SB_R_HAND + 4*side];
        assert(motion.angle[SB_J_R_SHOULDER + 4*side] == 180*BOX_DEG);
        assert(hand->y - shoulder->y > FX_MILLI(570));
    }
}

/* Lean into a crouch, then extend everything. */
static void jump(void)
{
    double x, peak = 0;
    int i, leg;
    sb_boxes_init(&body, &motion);
    x = com(0);
    one(SB_J_ABS, SB_CONTRACT);
    for (leg = 0; leg < 3; leg++) both(SB_J_R_HIP + leg, SB_CONTRACT);
    run(20);
    one(SB_J_ABS, SB_EXTEND);
    for (leg = 0; leg < 3; leg++) both(SB_J_R_HIP + leg, SB_EXTEND);
    for (i = 0; i < 45; i++) {
        double gap;
        run(1);
        gap = at(sb_boxes_bottom(&body, &motion));
        if (gap > peak) peak = gap;
    }
    /* Abs base rate 8: the same crouch now launches higher and
     * tumbles forward instead of landing upright. */
    assert(peak > .9 && peak < 1.3);
    assert(com(0) - x > 1 && com(2) == 0);
}

/* Lean, drive the hips, kick, then tuck. No rotation is scripted: it
 * all comes from the push. */
static void flip(void)
{
    double turned = 0, last = 0;
    int i;
    sb_boxes_init(&body, &motion);
    for (i = 0; i < 100; i++) {
        double d;
        if (i == 0) {
            one(SB_J_ABS, SB_CONTRACT);
            both(SB_J_R_KNEE, SB_CONTRACT); both(SB_J_R_ANKLE, SB_CONTRACT);
        }
        if (i == 15) both(SB_J_R_HIP, SB_EXTEND);
        if (i == 25) both(SB_J_R_KNEE, SB_EXTEND);
        if (i == 40) { both(SB_J_R_HIP, SB_CONTRACT); both(SB_J_R_KNEE, SB_CONTRACT); }
        run(1);
        d = pitch() - last; last = pitch();
        turned += d < -180 ? d + 360 : d > 180 ? d - 360 : d;
    }
    assert(fabs(turned) > 300);
}

/* From guard a punch straightens the arm across the body and a clap
 * brings the fists together. The chest must not catch the elbow. */
static void arms(void)
{
    sb_boxes_init(&body, &motion);
    one(SB_J_R_ELBOW, SB_EXTEND); one(SB_J_R_PEC, SB_CONTRACT);
    run(20);
    assert(motion.angle[SB_J_R_ELBOW] < 10*BOX_DEG && motion.angle[SB_J_R_PEC] > 60*BOX_DEG);
    sb_boxes_init(&body, &motion);
    both(SB_J_R_ELBOW, SB_EXTEND); both(SB_J_R_PEC, SB_CONTRACT);
    run(20);
    assert(fx_abs(body.points[SB_R_HAND].z - body.points[SB_L_HAND].z) < FX_MILLI(250));
    /* At shoulder height and full speed they still meet, not pass. */
    sb_boxes_init(&body, &motion);
    both(SB_J_R_SHOULDER, SB_CONTRACT);
    run(5);
    both(SB_J_R_SHOULDER, SB_HOLD);
    both(SB_J_R_ELBOW, SB_EXTEND); both(SB_J_R_PEC, SB_CONTRACT);
    run(20);
    assert(body.points[SB_L_HAND].z - body.points[SB_R_HAND].z > FX_MILLI(100));
    assert(body.points[SB_L_HAND].z - body.points[SB_R_HAND].z < FX_MILLI(250));
}

static void checkpoint_turn(void)
{
    sb_box_motion saved;
    fx x, y, z;
    uint32_t expected;
    sb_boxes_init(&body, &motion);
    motion.power10 = 20;
    body.gravity_step /= 2;
    one(SB_J_L_HIP, SB_CONTRACT);
    run(5);
    saved = motion;
    x = body.points[SB_PELVIS].x;
    y = body.points[SB_PELVIS].y;
    z = body.points[SB_PELVIS].z;
    one(SB_J_R_ELBOW, SB_EXTEND);
    run(5);
    expected = sb_body_hash(&body);
    motion = saved;
    sb_boxes_restore(&body, &motion, x, y, z);
    assert(body.joints[SB_J_R_ELBOW].state == SB_HOLD);
    one(SB_J_R_ELBOW, SB_EXTEND);
    run(5);
    assert(sb_body_hash(&body) == expected);
}

static void profiles(void)
{
    int p, i, j, hits, blocks;
    double height[4];
    for (p=0;p<4;p++) {
        sb_boxes_init(&body,&motion);
        motion.power10=(p&1)?20:10;
        if(p&2) body.gravity_step/=2;
        one(SB_J_ABS, SB_CONTRACT);
        for (j=0;j<3;j++) both(SB_J_R_HIP+j,SB_CONTRACT);
        run(20);
        one(SB_J_ABS, SB_EXTEND);
        for (j=0;j<3;j++) both(SB_J_R_HIP+j,SB_EXTEND);
        double peak = 0;
        hits=blocks=0;
        for(i=0;i<250;i++) {
            run(1);
            if(motion.events&SB_LAND) hits++;
            if(motion.events&SB_BLOCK) blocks++;
            double gap=at(sb_boxes_bottom(&body,&motion));
            if(gap>peak)peak=gap;
        }
        height[p] = peak;
        assert(hits >= 1);
        sb_boxes_init(&body,&motion);
        motion.power10=(p&1)?20:10;
        if(p&2) body.gravity_step/=2;
        sb_body_translate(&body,0,FX_ONE,0);
        hits=0;
        for(i=0;i<200;i++){run(1); if(motion.events&SB_LAND)hits++;}
        assert(hits == 1);
        both(SB_J_R_ELBOW, SB_EXTEND); both(SB_J_R_PEC, SB_CONTRACT);
        blocks=0;
        for(i=0;i<200;i++){run(1);if(motion.events&SB_BLOCK)blocks++;}
        assert(blocks == 1);
    }
    /* Abs rate 8 timing: 2x power now jumps lower than 1x at full
     * gravity (0.85 m against 1.04 m), half gravity still raises
     * both and 2x half gravity is highest. */
    assert(height[1] > .7 && height[2] > height[0] && height[3] > height[2]);
}

static void full_scale(void)
{
    int i, p, g;
    for (p=1; p<=50; ++p) {
        for (g=1; g<=50; ++g) {
            sb_boxes_init(&body, &motion);
            motion.power10 = p;
            body.gravity_step = -(178*g+5)/10;
            both(SB_J_R_HIP, SB_CONTRACT);
            both(SB_J_R_KNEE, SB_CONTRACT);
            run(10);
            both(SB_J_R_HIP, SB_EXTEND);
            both(SB_J_R_KNEE, SB_EXTEND);
            run(15);
            for (i=0; i<3; ++i) assert(abs(motion.vel[i]) < 32767);
        }
    }
}

static void target_hits(void)
{
    sb_target light, heavy;
    sb_target_key key;
    int i;
    sb_boxes_init(&body, &motion);
    motion.power10 = 20;
    target_reset(&light);
    for (i = 0; i < 30; ++i) {
        sb_boxes_step(&body, &motion);
        assert(!target_step(&light, &body, 10));
    }
    assert(!light.damage);
    sb_boxes_init(&body, &motion);
    motion.power10 = 20;
    sb_body_set_joint_state(&body, SB_J_R_ELBOW, SB_EXTEND);
    sb_boxes_step(&body, &motion);
    heavy = light;
    assert(target_step(&light, &body, 10));
    assert(target_step(&heavy, &body, 50));
    assert(light.damage && light.damage == heavy.damage);
    assert(light.vel[0] > heavy.vel[0] && heavy.vel[0] > 0);
    assert(light.vel[1] > 0 && !target_step(&light, &body, 10));
    for (i = 0; i < 500; ++i) {
        sb_boxes_step(&body, &motion);
        target_step(&light, &body, 10);
        assert(light.pos[1] >= TARGET_RADIUS*256);
    }
    target_capture(&key, &light);
    assert(key.xyz[1] == TARGET_RADIUS && key.damage && !light.vel[1]);

    /* Capture truncates each fx position to 8.8, sign included.
     * The 68000 side of this expression is guarded by
     * tools/check_alignment.py in build.sh: read straight from
     * memory it compiled to an odd-address word load and crashed
     * the first simulated step. */
    light.pos[0] = 183*256 + 255;
    light.pos[1] = -290*256 - 1;
    light.pos[2] = 123456;
    light.damage = 42;
    light.hit_tick = 7;
    target_capture(&key, &light);
    assert(key.xyz[0] == 183 && key.xyz[1] == -291 &&
           key.xyz[2] == 482 && key.damage == 42 && key.hit_tick == 7);

    /* Both endpoints outside, hand crosses the entire ball in one step. */
    target_reset(&light);
    sb_boxes_init(&body, &motion);
    body.points[SB_R_HAND].px = light.pos[0] - 100*256;
    body.points[SB_R_HAND].x = light.pos[0] + 100*256;
    body.points[SB_R_HAND].py = body.points[SB_R_HAND].y = light.pos[1];
    body.points[SB_R_HAND].pz = body.points[SB_R_HAND].z = 0;
    assert(target_step(&light, &body, 10) && light.vel[0] > 0);

    /* Full force, no 999 cap. The same crossing strike in Rope Hit
     * scores closing speed 277 times 20. Storage saturates only at
     * the uint16 limit, and the measures HUD line fits five digits
     * inside its 38 columns. */
    assert(force_store(999) == 999 && force_store(1000) == 1000);
    assert(force_store(FORCE_MAX) == FORCE_MAX);
    assert(force_store(FORCE_MAX + 1) == FORCE_MAX && !force_store(-5));
    target_reset(&light);
    light.mode = MODE_ROPE;
    sb_boxes_init(&body, &motion);
    body.points[SB_R_HAND].px = light.pos[0] - 100*256;
    body.points[SB_R_HAND].x = light.pos[0] + 100*256;
    body.points[SB_R_HAND].py = body.points[SB_R_HAND].y = light.pos[1];
    body.points[SB_R_HAND].pz = body.points[SB_R_HAND].z = 0;
    assert(target_step(&light, &body, 10));
    assert(light.damage == 5540 && light.result == CLEARED);
    {
        char line[64];
        int n = snprintf(line, sizeof line, "D 0.22M H 1.15M FORCE %u C1 REC",
                         (unsigned)FORCE_MAX);
        assert(n > 0 && n <= 38);
    }

    /* A harder hit must fly farther, far. The rope used to be rigid,
     * projecting the ball onto a sphere of rest length every step,
     * so displacement capped at the rope diameter, 481 Q8, and a
     * 5540 hit settled beside the warrior like a 3120 hit. The rope
     * is elastic now: stretch past three times rest on a really
     * strong hit, displacement past three rope lengths, monotonic
     * in force, never past the four-times stretch cap, never under
     * the floor. Rendered capture must match physics position
     * within Q8 truncation. Body points move away after the strike
     * so the swinging ball cannot score follow-up hits. */
    {
        static const int spans[4] = {18, 36, 50, 100};
        int reach[4], rope[4], force[4], s;
        for (s = 0; s < 4; s++) {
            int step, far = 0, longest = 0;
            target_reset(&light);
            light.mode = MODE_ROPE;
            sb_boxes_init(&body, &motion);
            body.points[SB_R_HAND].px = light.pos[0] - spans[s]*256;
            body.points[SB_R_HAND].x = light.pos[0] + spans[s]*256;
            body.points[SB_R_HAND].py = body.points[SB_R_HAND].y = light.pos[1];
            body.points[SB_R_HAND].pz = body.points[SB_R_HAND].z = 0;
            assert(target_step(&light, &body, 10));
            force[s] = light.damage;
            for (i = 0; i < SB_POINT_COUNT; ++i) {
                body.points[i].px = body.points[i].x = -100000*256;
                body.points[i].py = body.points[i].y = -100000*256;
                body.points[i].pz = body.points[i].z = 0;
            }
            for (step = 0; step < 600; step++) {
                int dx, dy, dz, dist, len;
                target_step(&light, &body, 10);
                target_capture(&key, &light);
                /* Capture is an arithmetic shift, floor for
                 * negatives, not C truncation toward zero. */
                assert(key.xyz[0] == (light.pos[0] >> 8));
                assert(key.xyz[1] == (light.pos[1] >> 8));
                assert(key.xyz[2] == (light.pos[2] >> 8));
                assert(key.xyz[1] >= TARGET_RADIUS);
                dx = key.xyz[0] - ROPE_X;
                dy = key.xyz[1] - ROPE_Y;
                dz = key.xyz[2];
                dist = (int)sqrt((double)(dx*dx + dy*dy + dz*dz));
                if (dist > far) far = dist;
                dy = key.xyz[1] - (ROPE_Y + ROPE_LENGTH);
                len = (int)sqrt((double)(dx*dx + dy*dy + dz*dz));
                if (len > longest) longest = len;
                assert(len <= ROPE_STRETCH_MAX + 2);
            }
            reach[s] = far;
            rope[s] = longest;
        }
        printf("ball reach force %d/%d/%d/%d far %d/%d/%d/%d Q8 "
               "rope %d/%d/%d/%d Q8\n",
               force[0], force[1], force[2], force[3],
               reach[0], reach[1], reach[2], reach[3],
               rope[0], rope[1], rope[2], rope[3]);
        assert(force[3] == 5540);
        assert(reach[0] < reach[1] && reach[1] < reach[2] &&
               reach[2] < reach[3]);
        assert(reach[0] < ROPE_LENGTH);
        assert(reach[3] > 3 * ROPE_LENGTH);
        assert(rope[3] > 3 * ROPE_LENGTH);
    }
}

static void challenge(sb_target *t, int mode)
{
    sb_boxes_init(&body, &motion);
    motion.power10 = 20;
    target_start(t, &body, mode);
    assert(!t->result && !t->damage);
}

static void play(sb_target *t, int ticks)
{
    while (ticks--) {
        sb_boxes_step(&body, &motion);
        target_step(t, &body, 10);
    }
}

static void challenges(void)
{
    sb_target t;
    sb_target_key key;
    challenge(&t, MODE_ROPE);
    one(SB_J_R_ELBOW, SB_EXTEND);
    play(&t, 5);
    assert(t.damage > 0 && t.damage < FORCE_GOAL && t.result == ACTIVE);
    challenge(&t, MODE_ROPE);
    one(SB_J_ABS, SB_CONTRACT);
    one(SB_J_R_PEC, SB_CONTRACT);
    one(SB_J_R_ELBOW, SB_EXTEND);
    play(&t, 5);
    target_capture(&key, &t);
    assert(key.damage == 500 && key.result == CLEARED && key.result_tick == 1);
    /* Elastic rope: length may slack below rest and stretch toward
     * the four-times cap under load, never past it, and the ball
     * settles back near rest length plus spring sag. */
    for (int i = 0; i < 600; i++) {
        play(&t, 1);
        double x = at(t.pos[0])-ROPE_X/256., y = at(t.pos[1])-(ROPE_Y+ROPE_LENGTH)/256.;
        double z = at(t.pos[2]);
        double len = sqrt(x*x+y*y+z*z);
        assert(len <= ROPE_STRETCH_MAX/256. + .01);
        assert(at(t.pos[1]) >= TARGET_RADIUS/256. - .001);
        if (i == 599)
            assert(fabs(len-ROPE_LENGTH/256.) < .15);
    }

    assert(t.damage >= FORCE_GOAL && t.result == CLEARED && t.result_tick == 1);

    /* A weak blow meets the plank but leaves it whole. A strong one
     * outside its finite face must miss. */
    challenge(&t, MODE_PLANK);
    sb_point *hand = &body.points[SB_R_HAND];
    hand->px = hand->x = BOARD_X*256;
    hand->pz = hand->z = 0;
    hand->py = (BOARD_Y+21)*256;
    hand->y = (BOARD_Y+18)*256;
    assert(target_step(&t, &body, 10) && t.result == ACTIVE && t.damage == 30);
    hand->px = hand->x = (BOARD_X+BOARD_DEPTH+1)*256;
    hand->y = (BOARD_Y-20)*256;
    assert(!target_step(&t, &body, 10) && t.result == ACTIVE);
    challenge(&t, MODE_PLANK);
    play(&t, 10);
    assert(t.result == ACTIVE);
    one(SB_J_R_SHOULDER, SB_EXTEND);
    play(&t, 5);
    assert(t.result == CLEARED && t.damage >= BOARD_FORCE);

    challenge(&t, MODE_SOCCER);
    hand->px = t.pos[0] - 100*256;
    hand->x = t.pos[0] + 100*256;
    hand->py = hand->y = t.pos[1];
    hand->pz = hand->z = t.pos[2];
    assert(!target_step(&t, &body, 10) && t.damage == 0);
    challenge(&t, MODE_SOCCER);
    one(SB_J_R_HIP, SB_CONTRACT);
    play(&t, 5);
    assert(t.damage && !t.result);
    play(&t, 20);
    assert(t.result == CLEARED);
    challenge(&t, MODE_SOCCER);
    t.pos[0] = (NET_X + FOOTBALL_R)*256;
    t.pos[2] = NET_HALF*256;
    t.damage = 1;
    play(&t, 1);
    assert(t.result == MISSED);
    challenge(&t, MODE_SOCCER);
    t.pos[0] = (NET_X+FOOTBALL_R)*256;
    t.pos[1] = NET_H*256;
    t.damage = 1;
    play(&t, 1);
    assert(t.result == MISSED);

    challenge(&t, MODE_JUMP);
    body.gravity_step = -18;
    for (int state = SB_CONTRACT; state <= SB_EXTEND; state++) {
        one(SB_J_ABS, state);
        for (int j = SB_J_R_HIP; j <= SB_J_R_ANKLE; j++) both(j, state);
        play(&t, state == SB_CONTRACT ? 20 : 180);
    }
    assert(t.result == CLEARED && t.damage >= 5*256);

    challenge(&t, MODE_STRIDE);
    for (int i = 0; i < 20; i++) {
        int state = i%2 ? SB_CONTRACT : SB_EXTEND;
        one(SB_J_ABS, state);
        both(SB_J_R_HIP, state);
        both(SB_J_R_KNEE, SB_EXTEND);
        both(SB_J_R_ANKLE, state);
        play(&t, 11); /* abs base rate 8: 11 step phases clear, 10 reach 4.57 m */
    }
    assert(t.result == CLEARED && t.damage >= 5*256);
    challenge(&t, MODE_STRIDE);
    body.points[SB_PELVIS].y += FX_ONE;
    body.points[SB_PELVIS].z += 5*FX_ONE;
    target_step(&t, &body, 10);
    assert(t.result == ACTIVE && !t.damage);
    body.points[SB_PELVIS].y++;
    body.points[SB_PELVIS].x += 5*FX_ONE;
    target_step(&t, &body, 10);
    assert(t.result == MISSED);
    challenge(&t, MODE_FREE);
    one(SB_J_R_ELBOW, SB_EXTEND);
    play(&t, 5);
    assert(!t.damage && !t.result);
}

static void prediction(void)
{
    sb_body copy;
    sb_box_motion state;
    fx path[6][3], actual[3];
    sb_boxes_init(&body, &motion);
    one(SB_J_R_HIP, SB_CONTRACT);
    one(SB_J_R_ELBOW, SB_EXTEND);
    uint32_t before = sb_body_hash(&body);
    for (int i = 0; i < 5; i++)
        sb_boxes_forecast_step(&body, &motion, &copy, &state, path, i);
    assert(before == sb_body_hash(&body) && !body.step_count);
    for (int i = 0; i <= 5; i++) {
        if (i) sb_boxes_step(&body, &motion);
        sb_boxes_com(&body, &motion, actual);
        for (int axis = 0; axis < 3; axis++) assert(actual[axis] == path[i][axis]);
    }
    assert(sb_body_hash(&body) == sb_body_hash(&copy));
    for (int i = 0; i < SB_POINT_COUNT; ++i) {
        const sb_point *a = &body.points[i], *b = &copy.points[i];
        assert(a->x == b->x && a->y == b->y && a->z == b->z);
    }
}

static void preview_workflow(void)
{
    fx out[SB_POINT_COUNT][3];
    uint32_t before;
    int mode = PRED_SINGLE;
    pred_key a = { 12, 40, 1, 20, 10, 10, 10 };
    pred_key b = a;
    /* A+B single to full and back. Four frames, steps 0, 2, 3, 5,
     * each held 8 VBlanks, 32 VBlank cycle. */
    mode = pred_toggle_mode(mode);
    assert(mode == PRED_FULL);
    mode = pred_toggle_mode(mode);
    assert(mode == PRED_SINGLE);
    assert(pred_frame_step(0) == 0 && pred_frame_step(1) == 2 &&
           pred_frame_step(2) == 3 && pred_frame_step(3) == 5);
    for (unsigned f = 0; f < 32; f++)
        assert(pred_frame(f) == (int)(f / PRED_FRAME_HOLD));
    assert(pred_frame(32) == 0 && pred_frame(40) == 1);
    assert(pred_frame_slot(0) == -1 && pred_frame_slot(1) == -1 &&
           pred_frame_slot(2) == 0 && pred_frame_slot(3) == 1 &&
           pred_frame_slot(4) == -1 && pred_frame_slot(5) == 2);
    /* Cache key: selection is not in it, every real input is. */
    assert(pred_key_same(&a, &b));
    b.count++; assert(!pred_key_same(&a, &b)); b = a;
    b.step++; assert(!pred_key_same(&a, &b)); b = a;
    b.mode++; assert(!pred_key_same(&a, &b)); b = a;
    b.power++; assert(!pred_key_same(&a, &b)); b = a;
    b.gravity++; assert(!pred_key_same(&a, &b)); b = a;
    b.mass++; assert(!pred_key_same(&a, &b)); b = a;
    b.abs += 5; assert(!pred_key_same(&a, &b));
    /* Single limb: selected elbow extends, body itself untouched,
     * hold gives no preview pose. */
    sb_boxes_init(&body, &motion);
    one(SB_J_R_ELBOW, SB_EXTEND);
    before = sb_body_hash(&body);
    assert(sb_boxes_preview(&body, &motion, SB_J_R_ELBOW, out));
    assert(before == sb_body_hash(&body));
    assert(out[SB_R_HAND][0] != body.points[SB_R_HAND].x ||
           out[SB_R_HAND][1] != body.points[SB_R_HAND].y);
    one(SB_J_R_ELBOW, SB_HOLD);
    assert(!sb_boxes_preview(&body, &motion, SB_J_R_ELBOW, out));
    /* Four frame cache: steps 2, 3, 5 poses, hand travel grows
     * frame by frame and the end frame matches the old preview. */
    {
        static int16_t frames[3][SB_POINT_COUNT][3];
        long travel[3];
        one(SB_J_R_ELBOW, SB_EXTEND);
        assert(sb_boxes_preview_frames(&body, &motion, SB_J_R_ELBOW,
                                       frames));
        assert(sb_boxes_preview(&body, &motion, SB_J_R_ELBOW, out));
        for (int f = 0; f < 3; f++) {
            long dx = frames[f][SB_R_HAND][0] -
                      (body.points[SB_R_HAND].x >> 8);
            long dy = frames[f][SB_R_HAND][1] -
                      (body.points[SB_R_HAND].y >> 8);
            travel[f] = dx * dx + dy * dy;
        }
        assert(travel[0] > 0 && travel[0] < travel[1] &&
               travel[1] < travel[2]);
        for (int i = 0; i < SB_POINT_COUNT; i++)
            for (int axis = 0; axis < 3; axis++)
                assert(frames[2][i][axis] == (out[i][axis] >> 8));
        printf("preview frames hand travel Q8^2 %ld %ld %ld\n",
               travel[0], travel[1], travel[2]);
    }
    puts("Single and full preview workflow passed");
}

static void camera_framing(void)
{
    /* Airborne fighter bounds alone end at the feet. Including the
     * floor contact point extends the frame to the shadow plus a
     * margin below it, and sideways to the shadow x. */
    sb_frame_bounds b = { 32767, -32768, 32767, -32768 };
    sb_frame_include(&b, 150, 30);   /* head */
    sb_frame_include(&b, 170, 90);   /* feet, airborne */
    assert(b.max_y == 90);
    sb_frame_include_floor(&b, 132, 190, 13);
    assert(b.min_x == 132 && b.max_y == 203);
    assert(b.max_y - b.min_y >= 168);
    /* Zoom cap tightens as pelvis height rises. */
    assert(sb_camera_zoom_cap(240) == 330);
    assert(sb_camera_zoom_cap(289) == 240);
    assert(sb_camera_zoom_cap(385) == 210);
    assert(sb_camera_zoom_cap(513) == 180);
    /* Manual zoom clamps wide and close. */
    assert(sb_camera_manual_scale(256, 1, 12) == 268);
    assert(sb_camera_manual_scale(256, -1, 12) == 244);
    assert(sb_camera_manual_scale(295, 1, 12) == 300);
    assert(sb_camera_manual_scale(70, -1, 12) == 64);
    /* B+C reset exact, A+B preview and ABC menu do not match. */
    assert(sb_camera_reset_input(6));
    assert(!sb_camera_reset_input(3));
    assert(!sb_camera_reset_input(7));
    assert(!sb_camera_reset_input(14));
    /* B+Left/Right group cycle, both directions wrap. */
    assert(sb_camera_group_row(0, 1) == 5);
    assert(sb_camera_group_row(5, 1) == 9);
    assert(sb_camera_group_row(9, 1) == 0);
    assert(sb_camera_group_row(0, -1) == 9);
    assert(sb_camera_group_row(9, -1) == 5);
    puts("Camera floor framing passed");
}

static void chord_toggle(void)
{
    int armed = 0;
    /* Plain A tap never arms. */
    assert(ab_chord(&armed, 1, 1, 0) == CHORD_NONE);
    assert(ab_chord(&armed, 0, 0, 1) == CHORD_NONE);
    /* A then B, release B: one toggle. */
    assert(ab_chord(&armed, 1, 1, 0) == CHORD_NONE);
    assert(ab_chord(&armed, 3, 2, 0) == CHORD_SWALLOW);
    assert(ab_chord(&armed, 3, 0, 0) == CHORD_SWALLOW);
    assert(ab_chord(&armed, 1, 0, 2) == CHORD_TOGGLE);
    assert(!armed);
    /* Simultaneous A+B, release both: one toggle. */
    assert(ab_chord(&armed, 3, 3, 0) == CHORD_SWALLOW);
    assert(ab_chord(&armed, 0, 0, 3) == CHORD_TOGGLE);
    /* Staggered A+B+C: menu, no toggle. */
    assert(ab_chord(&armed, 1, 1, 0) == CHORD_NONE);
    assert(ab_chord(&armed, 3, 2, 0) == CHORD_SWALLOW);
    assert(ab_chord(&armed, 7, 4, 0) == CHORD_MENU);
    assert(!armed);
    /* Simultaneous ABC: no arm, caller opens menu. */
    assert(ab_chord(&armed, 7, 7, 0) == CHORD_NONE);
    /* A+C is not the chord. */
    assert(ab_chord(&armed, 5, 5, 0) == CHORD_NONE);
    puts("A+B prediction chord passed");
}

/* Exact replay: Slow samples must pass through intermediate limb
 * positions, Normal and Slow must agree at the same tick, and a
 * long run must not lose limb range to decimated movie keys. */
static void resim_replay(void)
{
    static sb_sequence seq;
    static sb_replay movie;
    static int16_t truth[320][3];
    sb_body b2;
    sb_box_motion m2;
    sb_target ball, ball2;
    sb_resim slow, normal;
    sb_point out[SB_POINT_COUNT], out2[SB_POINT_COUNT];
    sb_target_key key, key2;
    uint16_t pos = 0, steps = 0, tick = 0;
    uint32_t q;
    int max_movie_err = 0, distinct_mid = 0;
    seq.count = 0;
    seq.power10 = 20; seq.gravity10 = 10; seq.mass10 = 10;
    seq.mode = MODE_ROPE;
    seq.code[seq.count++] = SB_J_ABS * 4 + SB_CONTRACT;
    seq.code[seq.count++] = SB_J_R_PEC * 4 + SB_CONTRACT;
    seq.code[seq.count++] = SB_J_R_ELBOW * 4 + SB_EXTEND;
    seq.code[seq.count++] = SB_J_R_SHOULDER * 4 + SB_EXTEND;
    assert(seq_commit(&seq));
    assert(seq_run_commit(&seq, 300));

    /* True trajectory, step by step, plus the decimated movie. */
    sb_boxes_init(&body, &motion);
    motion.power10 = 20;
    body.gravity_step = -178;
    target_start(&ball, &body, MODE_ROPE);
    replay_reset(&movie, &body);
    truth[0][0] = fx8(body.points[SB_R_HAND].x);
    truth[0][1] = fx8(body.points[SB_R_HAND].y);
    truth[0][2] = fx8(body.points[SB_R_HAND].z);
    while (pos < seq.count) {
        uint16_t i;
        pos = seq_next_steps(&seq, &body, pos, &steps);
        for (i = 0; i < steps; i++) {
            sb_boxes_step(&body, &motion);
            target_step(&ball, &body, 10);
            replay_append(&movie, &body);
            ++tick;
            truth[tick][0] = fx8(body.points[SB_R_HAND].x);
            truth[tick][1] = fx8(body.points[SB_R_HAND].y);
            truth[tick][2] = fx8(body.points[SB_R_HAND].z);
        }
    }
    assert(tick == 305 && movie.shift >= 2);

    /* Slow: eighth-step samples. Integer ticks exact, eighth
     * samples between steps distinct where the hand moves. */
    sb_boxes_init(&body, &motion);
    motion.power10 = 20;
    body.gravity_step = -178;
    target_start(&ball, &body, MODE_ROPE);
    resim_init(&slow, &seq, &body, &ball);
    sb_boxes_init(&b2, &m2);
    m2.power10 = 20;
    b2.gravity_step = -178;
    target_start(&ball2, &b2, MODE_ROPE);
    resim_init(&normal, &seq, &b2, &ball2);
    for (q = 0; q <= 305u * 256; q += 32) {
        int j;
        resim_sample(&slow, &body, &motion, &ball, 10, q, out, &key);
        if (!(q & 255)) {
            uint16_t t = (uint16_t)(q >> 8);
            assert(abs(fx8(out[SB_R_HAND].x) - truth[t][0]) <= 1);
            assert(abs(fx8(out[SB_R_HAND].y) - truth[t][1]) <= 1);
            assert(abs(fx8(out[SB_R_HAND].z) - truth[t][2]) <= 1);
            /* Normal at the same tick must match Slow exactly. */
            resim_sample(&normal, &b2, &m2, &ball2, 10, q, out2, &key2);
            for (j = 0; j < SB_POINT_COUNT; j++) {
                assert(out[j].x == out2[j].x);
                assert(out[j].y == out2[j].y);
                assert(out[j].z == out2[j].z);
            }
            assert(key.xyz[0] == key2.xyz[0] &&
                   key.damage == key2.damage);
            /* Decimated movie error at the same tick, for scale. */
            {
                sb_body view = {0};
                int err;
                replay_sample_q8(&movie, q, &view);
                err = abs(fx8(view.points[SB_R_HAND].x) - truth[t][0]) +
                      abs(fx8(view.points[SB_R_HAND].y) - truth[t][1]) +
                      abs(fx8(view.points[SB_R_HAND].z) - truth[t][2]);
                if (err > max_movie_err) max_movie_err = err;
            }
        } else if (q > 256) {
            /* Mid-step sample lies between the step endpoints,
             * not already at the final pose. */
            uint16_t t = (uint16_t)(q >> 8);
            int moved = abs(truth[t+1][0] - truth[t][0]) +
                        abs(truth[t+1][1] - truth[t][1]);
            if (moved > 16) {
                int hx = fx8(out[SB_R_HAND].x);
                int lo = truth[t][0] < truth[t+1][0] ?
                         truth[t][0] : truth[t+1][0];
                int hi = truth[t][0] < truth[t+1][0] ?
                         truth[t+1][0] : truth[t][0];
                if (hx > lo && hx < hi) distinct_mid++;
            }
        }
    }
    printf("resim replay: slow exact, mid-step samples %d, "
           "movie key hand error up to %d Q8\n",
           distinct_mid, max_movie_err);
    assert(distinct_mid > 20);
    assert(max_movie_err > 8);
}


/* ABS menu setting x1.0 to x3.0: abs contract and extend travel
 * farther per turn, other joints are untouched, x3 is exact. */
static void abs_strength(void)
{
    int flex[2], back[2], peak[2], shoulder[2], i;
    uint32_t hash = 0;
    for (i = 0; i < 2; i++) {
        sb_boxes_init(&body, &motion);
        motion.power10 = 20;
        motion.abs10 = i ? 30 : 10;
        one(SB_J_ABS, SB_CONTRACT);
        run(1);
        peak[i] = motion.speed[SB_J_ABS];
        run(4);
        flex[i] = motion.angle[SB_J_ABS];
        /* Extend measured from full flexion, so reversal momentum
         * from the contract stroke does not hide the rate. */
        one(SB_J_ABS, SB_CONTRACT);
        run(40);
        assert(motion.angle[SB_J_ABS] == 110*BOX_DEG);
        one(SB_J_ABS, SB_EXTEND);
        run(5);
        back[i] = 110*BOX_DEG - motion.angle[SB_J_ABS];
        sb_boxes_init(&body, &motion);
        motion.power10 = 20;
        motion.abs10 = i ? 30 : 10;
        one(SB_J_R_SHOULDER, SB_CONTRACT);
        run(5);
        shoulder[i] = motion.angle[SB_J_R_SHOULDER];
    }
    printf("abs x1 flex %.1f deg back %.1f peak %.2f deg/step, "
           "x3 flex %.1f back %.1f peak %.2f\n",
           flex[0]/(double)BOX_DEG, back[0]/(double)BOX_DEG,
           peak[0]/(double)BOX_DEG, flex[1]/(double)BOX_DEG,
           back[1]/(double)BOX_DEG, peak[1]/(double)BOX_DEG);
    assert(flex[1] > flex[0] + 10*BOX_DEG);
    assert(back[1] > back[0] + 10*BOX_DEG);
    assert(peak[1] > peak[0]);
    assert(shoulder[0] == shoulder[1]);
    for (i = 0; i < 2; i++) {
        sb_boxes_init(&body, &motion);
        motion.power10 = 20;
        motion.abs10 = 30;
        one(SB_J_ABS, SB_CONTRACT);
        run(20);
        one(SB_J_ABS, SB_EXTEND);
        run(20);
        assert(motion.angle[SB_J_ABS] >= -28*BOX_DEG &&
               motion.angle[SB_J_ABS] <= 110*BOX_DEG);
        if (i) assert(hash == sb_body_hash(&body));
        hash = sb_body_hash(&body);
    }
    /* Glute base rate 8, torque tier unchanged: extend travels
     * farther per turn than rate 6 did (23.1 deg), contract reaches
     * the body stop, standing stays supported. */
    sb_boxes_init(&body, &motion);
    motion.power10 = 20;
    one(SB_J_R_GLUTE, SB_EXTEND);
    run(5);
    printf("glute rate8 extend %.1f deg/turn\n",
           motion.angle[SB_J_R_GLUTE]/(double)BOX_DEG);
    assert(motion.angle[SB_J_R_GLUTE] > 24*BOX_DEG);
    sb_boxes_init(&body, &motion);
    motion.power10 = 20;
    one(SB_J_R_GLUTE, SB_CONTRACT);
    run(5);
    assert(motion.angle[SB_J_R_GLUTE] <= -10*BOX_DEG);
    sb_boxes_init(&body, &motion);
    motion.power10 = 20;
    both(SB_J_R_GLUTE, SB_EXTEND);
    run(60);
    assert(motion.supported && sb_boxes_bottom(&body, &motion) >= -16);
    /* Single preview uses the same setting. */
    {
        static int16_t frames[3][SB_POINT_COUNT][3];
        int chest[2];
        for (i = 0; i < 2; i++) {
            sb_boxes_init(&body, &motion);
            motion.power10 = 20;
            motion.abs10 = i ? 30 : 10;
            one(SB_J_ABS, SB_CONTRACT);
            assert(sb_boxes_preview_frames(&body, &motion, SB_J_ABS, frames));
            chest[i] = frames[2][SB_CHEST][0];
        }
        assert(chest[1] != chest[0]);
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
    target_hits();
    resim_replay();
    challenges();
    prediction();
    preview_workflow();
    abs_strength();
    camera_framing();
    chord_toggle();
    puts("Five challenges, free play and full-turn prediction passed");
    mass_centre();
    flight();
    stepping();
    load();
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
            run(400);
            assert(motion.speed[j] == 0);
        }
    }
    reach();
    jump();
    flip();
    arms();
    for (j = 0; j < 4; j++) release_after_motion(j);
    checkpoint_turn();
    profiles();
    full_scale();
    hash = demo();
    assert(hash == demo());
    puts("Mass centre, flight, steps, load, drops, sleep, limits and demo passed");
    return 0;
}
