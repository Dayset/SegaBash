/*
 * SegaBash physics core: fixed-point Verlet ragdoll.
 * Integer math only. See physics.h for format and axes.
 */
#include "physics.h"
#ifdef SB_CHECK_DIVS
#include <stdlib.h>
#endif
#ifdef SGDK_GCC
typedef __INT64_TYPE__ int64_t;
typedef __UINT64_TYPE__ uint64_t;
#endif

/* ------------------------------------------------------------------ */
/* Fixed point helpers                                                */
/* ------------------------------------------------------------------ */

/* 16-bit multiply: emits muls.w on the 68000. A 32-bit multiply
 * is a library call measured at about 1500 cycles in the spike. */
static __attribute__((always_inline)) inline int32_t mul16(int16_t a, int16_t b)
{
#ifdef SGDK_GCC
    /* Forced muls.w: after inlining, GCC sometimes loses that the
     * operands are 16-bit and calls __mulsi3 (v16: 76 such calls in
     * physics.o, half the physics rate). Same result as the C. */
    int32_t r = a;
    __asm__("muls.w %1,%0" : "+d" (r) : "d" (b));
    return r;
#else
    return (int32_t)a * b;
#endif
}

/* The solver relies on arithmetic right shifts for floor division.
 * Keep the existing fast-path tie rule (towards +infinity). The
 * wide fallback rounds half away from zero. */
#if (-1 >> 1) != -1
#error "SegaBash requires arithmetic signed right shift"
#endif

fx fx_mul(fx a, fx b)
{
    /* 32-bit decomposition, exact to within 1 quantum for the value
     * ranges this solver uses. The 64-bit form is a library call on
     * the 68000 and measured as the dominant physics cost in ROM.
     * Round to nearest: a plain shift floors toward negative and
     * biases thousands of solver corrections per step. */
    int32_t ah, bh, cross;
    if (a > FX_FROM_INT(16) || a < -FX_FROM_INT(16) ||
        b > FX_FROM_INT(16) || b < -FX_FROM_INT(16)) {
        int64_t prod = (int64_t)a * (int64_t)b;
        if (prod >= 0) return (fx)((prod + 32768) >> 16);
        return (fx)-(((-prod) + 32768) >> 16);
    }
    ah = a >> 8; bh = b >> 8;
    /* int16 operands so the 68000 uses muls.w; 32-bit multiply is a
     * library call measured at about 1500 cycles in the ROM spike. */
    cross = mul16((int16_t)ah, (int16_t)(b & 255)) +
            mul16((int16_t)(a & 255), (int16_t)bh);
    /* |cross| <= 2 * 4096 * 255. Scaling and the low product fit
     * int32_t. Multiplication also works for negative operands. */
    return (fx)(mul16((int16_t)ah, (int16_t)bh) +
                (((cross * 256) + mul16((int16_t)(a & 255), (int16_t)(b & 255)) + 32768) >> 16));
}

/* Signed 32/16 division. On the 68000 this is the divs.w
 * instruction; a C 32-bit division is a library call measured at
 * about 4500 cycles in the ROM spike. Host uses plain C, same math. */
static int32_t div32_16(int32_t a, int16_t b)
{
#ifdef SGDK_GCC
    int32_t q;
    __asm__ volatile("divs.w %2,%0" : "=d" (q) : "0" (a), "d" ((int32_t)b) : "cc");
    return (int16_t)q;
#else
#ifdef SB_CHECK_DIVS
    /* Host C division can hide a 68000 DIVS quotient overflow. */
    if (!b || (int64_t)a / b < -32768 || (int64_t)a / b > 32767)
        abort();
#endif
    return a / b;
#endif
}

fx fx_div(fx a, fx b)
{
    /* Solver-range fast path: scale divisor to 16 bits and use
     * divs.w. Result precision about 1/256, plenty for constraint
     * correction ratios. Outside the range, exact 64-bit fallback. */
    if (b == 0) return 0;
    if (a <= FX_FROM_INT(4) && a >= -FX_FROM_INT(4) &&
        b >= FX_MILLI(20) && b <= FX_FROM_INT(4) &&
        a <= b * 8 && a >= -b * 8) {
        int16_t b16 = (int16_t)(b >> 8);
        return (fx)(div32_16(a, b16) * 256);
    }
    if (a <= FX_FROM_INT(4) && a >= -FX_FROM_INT(4) &&
        b <= -FX_MILLI(20) && b >= -FX_FROM_INT(4) &&
        a <= -b * 8 && a >= b * 8) {
        int16_t b16 = (int16_t)(b >> 8);
        return (fx)(div32_16(a, b16) * 256);
    }
    return (fx)(((int64_t)a * 65536) / (int64_t)b);
}

fx fx_abs(fx a)
{
    return (a < 0) ? (fx)-a : a;
}

/* Integer square root of a 64-bit value, bitwise method.
 * Deterministic on every platform, no libm. */
static uint64_t isqrt64(uint64_t n)
{
    uint64_t root = 0;
    uint64_t bit = (uint64_t)1 << 62;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= root + bit) {
            n -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return root;
}

fx fx_sqrt(fx a)
{
    /* Precision 1/256 unit (about a third of a screen pixel), which
     * is all constraint distances need. result/256 = sqrt(a) as an
     * integer, so this is a 16-bit isqrt. The exact 32-bit form
     * measured at about 1100 cycles on the 68000. */
    uint32_t n, root, bit;
    if (a <= 0) return 0;
    if (a > FX_ONE)
        return (fx)isqrt64((uint64_t)(uint32_t)a << 16);
    n = (uint32_t)a;
    root = 0;
    bit = (uint32_t)1 << 14;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= root + bit) {
            n -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return (fx)(root << 8);
}

/* ------------------------------------------------------------------ */
/* Body definition tables                                             */
/* ------------------------------------------------------------------ */

/* V14 Toribash alignment. Rest skeleton is the Toribash T-pose
 * scaled 0.625 (docs/toribash-reference.md): total height 1.741,
 * head centre 1.656, shoulder joints +-219, hip joints +-131,
 * upper arm 188, forearm 344, thigh 375, shin 344. Bone rest
 * lengths and joint neutral distances are measured from this
 * rest pose, not from the guard pose, so joint permille targets
 * mean the same angles Toribash moves assume. V13 measured
 * neutrals from a crouched guard with a 188 forearm (Toribash
 * 344 at this scale) and a long thigh/short shin split, which
 * is why the dude read funky and crooked.
 * Facing +X, lateral Z, heights Y, milli-units. */
#ifndef SGDK_GCC
static const int16_t rest_milli[SB_POINT_COUNT][3] = {
    {  63, 1656,    0 }, /* HEAD */
    {  31, 1563,    0 }, /* NECK joint */
    {  50, 1375,    0 }, /* CHEST, breast centre */
    {   0, 1081,    0 }, /* LUMBAR, stomach centre */
    { -31,  931,    0 }, /* PELVIS, thorax centre */
    {  31, 1438, -219 }, /* R_SHOULDER joint */
    {  31, 1438, -406 }, /* R_ELBOW */
    {  31, 1438, -750 }, /* R_WRIST */
    {  31, 1438, -844 }, /* R_HAND centre */
    {  31, 1438,  219 }, /* L_SHOULDER */
    {  31, 1438,  406 }, /* L_ELBOW */
    {  31, 1438,  750 }, /* L_WRIST */
    {  31, 1438,  844 }, /* L_HAND */
    {   0,  875, -131 }, /* R_HIP joint */
    {   0,  500, -125 }, /* R_KNEE */
    {   0,  156, -125 }, /* R_ANKLE */
    {  94,   63, -125 }, /* R_FOOT centre, flat */
    {   0,  875,  131 }, /* L_HIP */
    {   0,  500,  125 }, /* L_KNEE */
    {   0,  156,  125 }, /* L_ANKLE */
    {  94,   63,  125 }  /* L_FOOT */
};

#endif
/* Guard pose derived from the rest skeleton: same torso stack,
 * arms bent with hands up forward, knees with a slight athletic
 * bend on the hip-ankle line, feet flat and parallel. Every
 * segment length matches rest within 1 mm, so the solver does
 * not snap the pose straight at spawn. Left and right are exact
 * mirrors. */
static const int16_t pose_milli[SB_POINT_COUNT][3] = {
    {  63, 1656,    0 }, /* HEAD */
    {  31, 1563,    0 }, /* NECK */
    {  50, 1375,    0 }, /* CHEST */
    {   0, 1081,    0 }, /* LUMBAR */
    { -31,  931,    0 }, /* PELVIS */
    {  31, 1438, -219 }, /* R_SHOULDER */
    {  91, 1278, -249 }, /* R_ELBOW, down and out */
    { 421, 1328, -184 }, /* R_WRIST, forearm up forward */
    { 496, 1353, -166 }, /* R_HAND */
    {  31, 1438,  219 }, /* L_SHOULDER */
    {  91, 1278,  249 }, /* L_ELBOW */
    { 421, 1328,  184 }, /* L_WRIST */
    { 496, 1353,  166 }, /* L_HAND */
    {   0,  875, -131 }, /* R_HIP */
    {  35,  502, -125 }, /* R_KNEE, slight bend */
    {   0,  160, -125 }, /* R_ANKLE */
    {  94,   66, -125 }, /* R_FOOT, flat, parallel */
    {   0,  875,  131 }, /* L_HIP */
    {  35,  502,  125 }, /* L_KNEE */
    {   0,  160,  125 }, /* L_ANKLE */
    {  94,   66,  125 }  /* L_FOOT */
};

#ifdef SGDK_GCC
/* What the ROM needs of the rest of this file, see sb_body. */
void sb_body_init(sb_body *body)
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &body->points[i];
        p->px = p->x = FX_MILLI(pose_milli[i][0]);
        p->py = p->y = FX_MILLI(pose_milli[i][1]);
        p->pz = p->z = FX_MILLI(pose_milli[i][2]);
        p->contact = 0;
    }
    sb_body_set_all_joint_states(body, SB_HOLD);
    body->gravity_step = (fx)-178;
    body->step_count = 0;
}
void sb_body_translate(sb_body *body, fx dx, fx dy, fx dz)
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &body->points[i];
        p->x += dx; p->y += dy; p->z += dz;
        p->px += dx; p->py += dy; p->pz += dz;
    }
}
void sb_body_set_joint_state(sb_body *body, int joint, int state)
{
    body->joints[joint].state = (uint8_t)state;
}
void sb_body_set_all_joint_states(sb_body *body, int state)
{
    int i;
    for (i = 0; i < SB_JOINT_COUNT; i++) body->joints[i].state = (uint8_t)state;
}
void (*sb_substep_hook)(void);
#else
/* Inverse mass permille, v12: torso and head heavy (pelvis
 * mass 5.6x a hand, chest 4.5x), limbs light. Correction
 * shares for bones and joint muscles are precomputed from
 * this table at init, so a swinging arm moves the hand a lot
 * and the chest a little: reaction is in the solve, not
 * faked. V11 ratios (pelvis 300, hand 1000) were too mild. */
static const int16_t inv_mass_permille[SB_POINT_COUNT] = {
    350, 300, 220, 220, 180,
    700, 1000, 1000, 1000,
    700, 1000, 1000, 1000,
    400, 800, 900, 900,
    400, 800, 900, 900
};

/* Contact radii from Toribash joint radii at scale 0.625:
 * head and shoulder 119, hip 113, knee 94, elbow 81 (estimate),
 * hand 69, ankle 69 (estimate), wrist 56, neck 63. Torso radii
 * are self-collision approximations of the block widths. */
/* V16 heel: the ankle's ground radius reaches the floor (ankle
 * 158 high in guard), so a flat foot stands on heel and toe like
 * Toribash's box foot. With one contact point per foot the body
 * is an inverted pendulum on two points and no ankle hold can
 * balance it (measured: hold-all hopped and fell). */
#ifndef SB_HEEL
#define SB_HEEL 90
#endif
static const int16_t radius_milli[SB_POINT_COUNT] = {
    119, 63, 90, 80, 100,
    119, 81, 56, 69,
    119, 81, 56, 69,
    113, 94, SB_HEEL, 66,
    113, 94, SB_HEEL, 66
};

/* Bones and structural braces. Rest lengths are measured from the
 * pose at init, so the table only carries topology and stiffness
 * (permille). Braces keep the torso from collapsing into a chain. */
typedef struct { uint8_t a, b; int16_t stiffness_permille; } bone_def;

static const bone_def bone_defs[] = {
    /* torso chain */
    { SB_HEAD, SB_NECK, 1000 },
    { SB_NECK, SB_CHEST, 1000 },
    { SB_CHEST, SB_LUMBAR, 1000 },
    { SB_LUMBAR, SB_PELVIS, 1000 },
    /* arms */
    { SB_R_SHOULDER, SB_R_ELBOW, 1000 },
    { SB_R_ELBOW, SB_R_WRIST, 1000 },
    { SB_R_WRIST, SB_R_HAND, 1000 },
    { SB_L_SHOULDER, SB_L_ELBOW, 1000 },
    { SB_L_ELBOW, SB_L_WRIST, 1000 },
    { SB_L_WRIST, SB_L_HAND, 1000 },
    /* legs */
    { SB_R_HIP, SB_R_KNEE, 1000 },
    { SB_R_KNEE, SB_R_ANKLE, 1000 },
    { SB_R_ANKLE, SB_R_FOOT, 1000 },
    { SB_L_HIP, SB_L_KNEE, 1000 },
    { SB_L_KNEE, SB_L_ANKLE, 1000 },
    { SB_L_ANKLE, SB_L_FOOT, 1000 },
    /* torso braces */
    { SB_CHEST, SB_PELVIS, 950 },
    { SB_NECK, SB_LUMBAR, 800 },
    { SB_CHEST, SB_R_SHOULDER, 800 },
    { SB_CHEST, SB_L_SHOULDER, 800 },
    { SB_NECK, SB_R_SHOULDER, 600 },
    { SB_NECK, SB_L_SHOULDER, 600 },
    { SB_R_SHOULDER, SB_L_SHOULDER, 800 },
    { SB_PELVIS, SB_R_HIP, 800 },
    { SB_PELVIS, SB_L_HIP, 800 },
    { SB_LUMBAR, SB_R_HIP, 800 },
    { SB_LUMBAR, SB_L_HIP, 800 },
    { SB_R_HIP, SB_L_HIP, 800 },
    { SB_CHEST, SB_R_HIP, 750 },
    { SB_CHEST, SB_L_HIP, 750 },
    { SB_PELVIS, SB_R_SHOULDER, 650 },
    { SB_PELVIS, SB_L_SHOULDER, 650 }
};
#define BONE_DEF_COUNT ((int)(sizeof(bone_defs) / sizeof(bone_defs[0])))

/* Joint definitions. Two constraints per joint, together a hinge:
 *
 * 1. Angle actuator: a muscle acting on the distance between point
 *    a (parent segment) and point b (child segment), across joint
 *    point j. Contract and extend move the target distance toward
 *    dist_contract / dist_extend at rate per step; hold keeps the
 *    target captured when hold was set; relax applies no muscle,
 *    only the min/max angle limits. Distances are permille of the
 *    neutral pose distance a..b, measured at init.
 * 2. Bend plane: the child segment is kept in the plane through
 *    the joint point perpendicular to the hinge axis. Sagittal
 *    joints hinge on the body lateral axis and keep their rest
 *    lateral offset, so a knee bends backward relative to the body
 *    even when the body has rotated or fallen. Pec and glute
 *    joints hinge on the body facing axis and keep their rest
 *    forward offset, so the limb adducts and abducts in its
 *    frontal plane at rest depth, not through the torso. Firm
 *    plane for hold/contract/extend, soft plane for relax.
 *
 * Axis table: neck, abs, shoulder, elbow, wrist, hip, knee, ankle
 * axis = body lateral (sagittal). Pec and glute axis = body facing
 * (frontal). Shoulder raises and lowers the arm, pec adducts it
 * across the chest and abducts it back out, exactly the Toribash
 * split; hip and glute do the same for the leg. Chest and lumbar
 * torso rotation are the two Toribash joints still missing.
 *
 * V10 muscle power: rates raised per joint toward Toribash
 * feel (pec 14 to 36 permille/step, hip and knee 10/12 to 22,
 * shoulder 16 to 28, abs 10 to 24, glute and ankle 12 to 24,
 * neck 10 to 20, wrist 12 to 20, elbow 12 to 14), shoulder
 * extend target 950 to 880 and hip extend 1030 to 1080.
 * Strengths deliberately unchanged: measured, raising stiffness
 * destabilised hold-all (pelvis drift 2.49 to 5.7-10 units over
 * 600 steps) and broke the shoulder direction test (dev 16.2
 * deg). Rate is the Toribash gap, stiffness is not. Evidence
 * in docs/spike.md v10: clap gap, shovel hand height, kick
 * foot height before and after.
 *
 * Paired joints: shoulder/pec and hip/glute share one child
 * segment, two degrees of freedom at one ball joint. Two firm
 * planes would intersect in a vertical line and lock the limb, and
 * each distance muscle changes the other's measured distance, so
 * while one of a pair is driven (contract/extend) the partner's
 * plane offset and, if held, its distance target track the current
 * position instead of fighting (see sb_body_step). Hold therefore
 * means hold your own angle while your partner moves, which is
 * what Toribash players expect.
 *
 * The distance muscle alone (v3 and earlier) controlled bend
 * amount but not bend plane: direction was emergent from gravity
 * and braces, a ball construction floating in space. The plane
 * constraint is what makes direction principled and deterministic. */
typedef struct {
    uint8_t a, j, b;
    uint8_t axis;               /* SB_AXIS_LAT or SB_AXIS_FWD */
    int8_t pair;                /* paired joint index, or -1 */
    int16_t min_permille, max_permille;
    int16_t contract_permille, extend_permille;
    int16_t rate_permille;      /* target travel per step */
    int16_t strength_permille;  /* muscle stiffness per pass */
} joint_def;

static const joint_def joint_defs[SB_JOINT_COUNT] = {
    /* neck: contract tucks head forward/down */
    { SB_CHEST, SB_NECK, SB_HEAD, SB_AXIS_LAT, -1,
      800, 1030,  880, 1000, 20, 450 },
    /* abs: contract leans torso forward */
    { SB_CHEST, SB_LUMBAR, SB_PELVIS, SB_AXIS_LAT, -1,
      800, 1030,  860, 1010, 24, 550 },
    /* R pec: contract adducts elbow across chest (chest-elbow
     * distance shrinks), extend abducts out to the side. Limits
     * stop the arm crossing the centreline far or hyperextending
     * behind the back; self-collision keeps elbow out of chest. */
    { SB_CHEST, SB_R_SHOULDER, SB_R_ELBOW, SB_AXIS_FWD, SB_J_R_SHOULDER,
      400, 1050,  420, 1020, 48, 700 },
    /* R shoulder: contract raises arm forward (elbow away from pelvis) */
    { SB_PELVIS, SB_R_SHOULDER, SB_R_ELBOW, SB_AXIS_LAT, SB_J_R_PEC,
      620, 1150, 1100,  680, 36, 500 },
    /* R elbow: contract folds forearm */
    { SB_R_SHOULDER, SB_R_ELBOW, SB_R_WRIST, SB_AXIS_LAT, -1,
      400, 1010,  420, 1000, 36, 650 },
    /* R wrist */
    { SB_R_ELBOW, SB_R_WRIST, SB_R_HAND, SB_AXIS_LAT, -1,
      760, 1010,  820, 1000, 20, 350 },
    /* L pec, L shoulder, L elbow, L wrist: mirror of right */
    { SB_CHEST, SB_L_SHOULDER, SB_L_ELBOW, SB_AXIS_FWD, SB_J_L_SHOULDER,
      400, 1050,  420, 1020, 48, 700 },
    { SB_PELVIS, SB_L_SHOULDER, SB_L_ELBOW, SB_AXIS_LAT, SB_J_L_PEC,
      620, 1150, 1100,  680, 36, 500 },
    { SB_L_SHOULDER, SB_L_ELBOW, SB_L_WRIST, SB_AXIS_LAT, -1,
      400, 1010,  420, 1000, 36, 650 },
    { SB_L_ELBOW, SB_L_WRIST, SB_L_HAND, SB_AXIS_LAT, -1,
      760, 1010,  820, 1000, 20, 350 },
    /* R glute: contract adducts knee toward centreline, extend
     * abducts out to the side. Actuator measured from the opposite
     * hip: pelvis-to-knee distance barely changes under adduction
     * (thigh points down), opposite-hip distance changes about
     * three times as much per unit of lateral travel. */
    { SB_L_HIP, SB_R_HIP, SB_R_KNEE, SB_AXIS_FWD, SB_J_R_HIP,
      840, 1220,  890, 1160, 24, 500 },
    /* R hip: contract raises thigh forward (knee toward lumbar) */
    { SB_LUMBAR, SB_R_HIP, SB_R_KNEE, SB_AXIS_LAT, SB_J_R_GLUTE,
      700, 1080,  760, 1040, 28, 750 },
    /* R knee: contract folds shin back */
    { SB_R_HIP, SB_R_KNEE, SB_R_ANKLE, SB_AXIS_LAT, -1,
      430, 1010,  500, 1000, 28, 750 },
    /* R ankle: contract lifts toes */
    { SB_R_KNEE, SB_R_ANKLE, SB_R_FOOT, SB_AXIS_LAT, -1,
      760, 1060,  840, 1030, 24, 600 },
    /* L glute, L hip, L knee, L ankle: mirror of right */
    { SB_R_HIP, SB_L_HIP, SB_L_KNEE, SB_AXIS_FWD, SB_J_L_HIP,
      840, 1220,  890, 1160, 24, 500 },
    { SB_LUMBAR, SB_L_HIP, SB_L_KNEE, SB_AXIS_LAT, SB_J_L_GLUTE,
      700, 1080,  760, 1040, 28, 750 },
    { SB_L_HIP, SB_L_KNEE, SB_L_ANKLE, SB_AXIS_LAT, -1,
      430, 1010,  500, 1000, 28, 750 },
    { SB_L_KNEE, SB_L_ANKLE, SB_L_FOOT, SB_AXIS_LAT, -1,
      760, 1060,  840, 1030, 24, 600 }
};

/* V16 Toribash angle joints. Angles in degrees relative to the
 * joint's angle in the rest T-pose (measured at init), so frame
 * tilt of the rest torso does not shift the ranges. Contract and
 * extend drive the motor target to one end of the range at rate,
 * like Toribash, where the joint keeps pushing with capped torque
 * until it reaches the limit. Hold servos the angle captured when
 * hold was set. Relax: no motor. Limits are hard in every state.
 *
 * Sign conventions, positive angle:
 *   pec      arm swings forward (contract claps, extend opens back)
 *   shoulder arm raises up    (contract raises, extend lowers)
 *   elbow    forearm folds toward the pec-rotated forward axis
 *   wrist    hand folds the same way as the elbow
 *   glute    leg abducts out  (contract adducts, extend abducts)
 *   hip      leg raises forward (contract raises, extend back)
 *   knee     shin folds back
 *   ankle    foot turns toward the shin front-down (rest is 45
 *            deg forward-down; contract lifts toes, extend points)
 * rate in tenths of a degree per step; caps in mrad per substep. */
typedef struct {
    uint8_t kind;
    int16_t min_deg, max_deg, contract_deg, extend_deg;
    int16_t rate_d10;
    uint8_t cap_drive_mrad, cap_hold_mrad;
} ang_def;

static const ang_def ang_defs[SB_JOINT_COUNT] = {
    { SB_JK_DIST, 0, 0, 0, 0, 0, 0, 0 },                 /* neck */
    { SB_JK_DIST, 0, 0, 0, 0, 0, 0, 0 },                 /* abs */
    { SB_JK_PEC,      -50, 110,  110,  -50,  80, 60, 45 }, /* R pec */
    { SB_JK_SHOULDER, -80,  85,   85,  -80,  80, 60, 45 }, /* R shoulder */
    { SB_JK_HINGE,      0, 145,  145,    0,  90, 70, 50 }, /* R elbow */
    { SB_JK_HINGE,    -60,  70,   70,  -60,  60, 60, 40 }, /* R wrist */
    { SB_JK_PEC,      -50, 110,  110,  -50,  80, 60, 45 }, /* L pec */
    { SB_JK_SHOULDER, -80,  85,   85,  -80,  80, 60, 45 }, /* L shoulder */
    { SB_JK_HINGE,      0, 145,  145,    0,  90, 70, 50 }, /* L elbow */
    { SB_JK_HINGE,    -60,  70,   70,  -60,  60, 60, 40 }, /* L wrist */
    { SB_JK_GLUTE,    -30,  75,   -9,   75,  50, 60, 45 }, /* R glute */
    { SB_JK_HIP,      -40, 120,  120,  -40,  70, 70, 50 }, /* R hip */
    { SB_JK_HINGE,      0, 150,  150,    0,  80, 70, 50 }, /* R knee */
    { SB_JK_HINGE,    -40,  35,  -40,   35,  60, 60, 45 }, /* R ankle */
    { SB_JK_GLUTE,    -30,  75,   -9,   75,  50, 60, 45 }, /* L glute */
    { SB_JK_HIP,      -40, 120,  120,  -40,  70, 70, 50 }, /* L hip */
    { SB_JK_HINGE,      0, 150,  150,    0,  80, 70, 50 }, /* L knee */
    { SB_JK_HINGE,    -40,  35,  -40,   35,  60, 60, 45 }  /* L ankle */
};

/* ------------------------------------------------------------------ */
/* Body frame                                                         */
/* ------------------------------------------------------------------ */

/* Normalise an fx vector into out[3], 8.8 arithmetic with 16-bit
 * operands where possible. Returns 0 if the vector is near zero,
 * leaving out unchanged, so a collapsed torso keeps the last
 * sane frame instead of snapping to garbage. */
static int32_t isqrt32(uint32_t n);
static int16_t isqrt16(uint16_t n);
static int normalize3(fx dx, fx dy, fx dz, fx out[3])
{
    int16_t x = (int16_t)(dx >> 8);
    int16_t y = (int16_t)(dy >> 8);
    int16_t z = (int16_t)(dz >> 8);
    int32_t len2 = mul16(x, x) + mul16(y, y) + mul16(z, z);
    int16_t len = (len2 < 65536) ? isqrt16((uint16_t)len2)
                                 : (int16_t)isqrt32((uint32_t)len2);
    if (len < 16) return 0; /* under 1/16 unit: no direction */
    out[0] = (fx)(div32_16((int32_t)x * 256, len) * 256);
    out[1] = (fx)(div32_16((int32_t)y * 256, len) * 256);
    out[2] = (fx)(div32_16((int32_t)z * 256, len) * 256);
    return 1;
}

static fx dot3(const fx a[3], fx x, fx y, fx z)
{
    return fx_mul(a[0], x) + fx_mul(a[1], y) + fx_mul(a[2], z);
}

/* Estimate torso orientation from points. Up from pelvis to chest,
 * lateral from right shoulder to left shoulder orthogonalised
 * against up, facing as their cross product. Cheap: a few dozen
 * fixed-point multiplies once per substep, against hundreds of
 * constraint solves. */
static void compute_frame(sb_body *body)
{
    const sb_point *pelvis = &body->points[SB_PELVIS];
    const sb_point *chest = &body->points[SB_CHEST];
    const sb_point *rs = &body->points[SB_R_SHOULDER];
    const sb_point *ls = &body->points[SB_L_SHOULDER];
    fx lat[3];
    fx d;
    if (!normalize3(chest->x - pelvis->x, chest->y - pelvis->y,
                    chest->z - pelvis->z, body->frame_up))
        return;
    lat[0] = ls->x - rs->x; lat[1] = ls->y - rs->y; lat[2] = ls->z - rs->z;
    d = dot3(body->frame_up, lat[0], lat[1], lat[2]);
    lat[0] -= fx_mul(body->frame_up[0], d);
    lat[1] -= fx_mul(body->frame_up[1], d);
    lat[2] -= fx_mul(body->frame_up[2], d);
    if (!normalize3(lat[0], lat[1], lat[2], body->frame_lat))
        return;
    /* fwd = up x lat */
    body->frame_fwd[0] = fx_mul(body->frame_up[1], body->frame_lat[2]) -
                         fx_mul(body->frame_up[2], body->frame_lat[1]);
    body->frame_fwd[1] = fx_mul(body->frame_up[2], body->frame_lat[0]) -
                         fx_mul(body->frame_up[0], body->frame_lat[2]);
    body->frame_fwd[2] = fx_mul(body->frame_up[0], body->frame_lat[1]) -
                         fx_mul(body->frame_up[1], body->frame_lat[0]);
}

/* ------------------------------------------------------------------ */
/* Init                                                               */
/* ------------------------------------------------------------------ */

fx sb_point_distance(const sb_body *body, int a, int b)
{
    const sb_point *pa = &body->points[a];
    const sb_point *pb = &body->points[b];
    fx dx = pb->x - pa->x;
    fx dy = pb->y - pa->y;
    fx dz = pb->z - pa->z;
    fx d2 = fx_mul(dx, dx) + fx_mul(dy, dy) + fx_mul(dz, dz);
    return fx_sqrt(d2);
}

static fx permille_of(fx base, int permille)
{
    return (fx)(((int64_t)base * permille) / 1000);
}

/* Distance in the rest T-pose table, milli-units to fx. Bone
 * rest lengths and joint neutrals come from here, so guard and
 * T-pose spawns share one skeleton. */
static fx rest_distance(int a, int b)
{
    int32_t dx = rest_milli[b][0] - rest_milli[a][0];
    int32_t dy = rest_milli[b][1] - rest_milli[a][1];
    int32_t dz = rest_milli[b][2] - rest_milli[a][2];
    uint32_t d2 = (uint32_t)(dx * dx + dy * dy + dz * dz);
    return FX_MILLI((int)isqrt32(d2));
}

static void solve_limbs(sb_body *body, int drive, int sub);

static void set_points(sb_body *body, const int16_t pose[SB_POINT_COUNT][3])
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &body->points[i];
        p->x = FX_MILLI(pose[i][0]);
        p->y = FX_MILLI(pose[i][1]);
        p->z = FX_MILLI(pose[i][2]);
        p->px = p->x; p->py = p->y; p->pz = p->z;
    }
}

static void body_init_pose(sb_body *body,
                           const int16_t pose[SB_POINT_COUNT][3])
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &body->points[i];
        p->x = FX_MILLI(pose[i][0]);
        p->y = FX_MILLI(pose[i][1]);
        p->z = FX_MILLI(pose[i][2]);
        p->px = p->x; p->py = p->y; p->pz = p->z;
        p->radius = FX_MILLI(radius_milli[i]);
        p->inv_mass = permille_of(FX_ONE, inv_mass_permille[i]);
        p->pinned = 0;
        p->contact = 0;
        p->ground_load = 0;
    }

    body->constraint_count = 0;
    for (i = 0; i < BONE_DEF_COUNT && i < SB_MAX_CONSTRAINTS; i++) {
        sb_constraint *c = &body->constraints[body->constraint_count++];
        c->a = bone_defs[i].a;
        c->b = bone_defs[i].b;
        c->rest = rest_distance(c->a, c->b);
        c->stiffness = permille_of(FX_ONE, bone_defs[i].stiffness_permille);
        c->share_a = fx_div(body->points[c->a].inv_mass,
                            body->points[c->a].inv_mass +
                            body->points[c->b].inv_mass);
    }

    for (i = 0; i < SB_JOINT_COUNT; i++) {
        const joint_def *d = &joint_defs[i];
        sb_joint *jt = &body->joints[i];
        fx neutral = rest_distance(d->a, d->b);
        jt->a = d->a; jt->j = d->j; jt->b = d->b;
        jt->state = SB_HOLD;
        jt->dist_min = permille_of(neutral, d->min_permille);
        jt->dist_max = permille_of(neutral, d->max_permille);
        jt->dist_contract = permille_of(neutral, d->contract_permille);
        jt->dist_extend = permille_of(neutral, d->extend_permille);
        jt->dist_target = sb_point_distance(body, d->a, d->b);
        jt->rate = permille_of(neutral, d->rate_permille);
        jt->seg_a_len = rest_distance(d->a, d->j);
        jt->seg_b_len = rest_distance(d->j, d->b);
        jt->strength = permille_of(FX_ONE, d->strength_permille);
        jt->axis = d->axis;
        jt->pair = d->pair;
        jt->share_a = fx_div(body->points[d->a].inv_mass,
                             body->points[d->a].inv_mass +
                             body->points[d->b].inv_mass);
        {
            const ang_def *ad = &ang_defs[i];
            /* torso parent for gimbals: chest for arms, pelvis
             * for legs, so the reaction lands on the heavy body */
            int par = (ad->kind == SB_JK_PEC || ad->kind == SB_JK_SHOULDER)
                          ? SB_CHEST
                          : (ad->kind == SB_JK_GLUTE || ad->kind == SB_JK_HIP)
                                ? SB_PELVIS : d->a;
            int32_t wp = inv_mass_permille[par], wc = inv_mass_permille[d->b];
            jt->kind = ad->kind;
            jt->stress = 0;
            jt->settled = 0;
            jt->share_c8 = (int16_t)((wc * 256) / (wp + wc));
            /* Gimbals: the torso's rotational inertia about a
             * shoulder or hip dwarfs one limb's, so it takes 1/16.
             * The point-mass ratio (about a fifth) made held arms
             * and legs kick each other through the shared torso
             * frames (measured: hold-all zero-g KE 2.5e5). */
            if (par == SB_CHEST || par == SB_PELVIS)
                jt->share_c8 = 240;
            else
                jt->share_c8 = 0;   /* hinges: inertia decides */
            jt->ang_rate = (int16_t)(((int32_t)ad->rate_d10 * 71489L) / 10000L);
            jt->cap_drive = (int16_t)((ad->cap_drive_mrad * 4096L) / 1000);
            jt->cap_hold = (int16_t)((ad->cap_hold_mrad * 4096L) / 1000);
            jt->dir_c = 16384; jt->dir_s = 0;
            jt->ang = 0;
        }
    }

    /* V16: limits and targets are relative to the rest T-pose
     * angle, measured with the solver's own math; then the spawn
     * pose is measured and every joint holds it. */
    if (pose != rest_milli) set_points(body, rest_milli);
    solve_limbs(body, 0, 0);
    for (i = 0; i < SB_JOINT_COUNT; i++) {
        const ang_def *ad = &ang_defs[i];
        sb_joint *jt = &body->joints[i];
        int16_t r = jt->ang;
        if (jt->kind == SB_JK_DIST) continue;
        jt->ang_min = (int16_t)(r + SB_DEG(ad->min_deg));
        jt->ang_max = (int16_t)(r + SB_DEG(ad->max_deg));
        jt->ang_contract = (int16_t)(r + SB_DEG(ad->contract_deg));
        jt->ang_extend = (int16_t)(r + SB_DEG(ad->extend_deg));
    }
    if (pose != rest_milli) {
        set_points(body, pose);
        solve_limbs(body, 0, 0);
    }
    for (i = 0; i < SB_JOINT_COUNT; i++)
        body->joints[i].ang_target = body->joints[i].ang;

    /* Body frame at rest, then each joint's bend-plane offset:
     * the child segment's rest component along its hinge axis.
     * Keeping this offset (instead of forcing zero) preserves the
     * limb's own bend plane: sagittal plane offset laterally from
     * the torso centre, frontal plane offset forward at rest
     * depth for pec and glute. */
    body->frame_fwd[0] = FX_ONE; body->frame_fwd[1] = 0; body->frame_fwd[2] = 0;
    body->frame_up[0] = 0; body->frame_up[1] = FX_ONE; body->frame_up[2] = 0;
    body->frame_lat[0] = 0; body->frame_lat[1] = 0; body->frame_lat[2] = FX_ONE;
    compute_frame(body);
    for (i = 0; i < SB_JOINT_COUNT; i++) {
        sb_joint *jt = &body->joints[i];
        const sb_point *j = &body->points[jt->j];
        const sb_point *b = &body->points[jt->b];
        const fx *axis = (jt->axis == SB_AXIS_FWD) ? body->frame_fwd
                                                   : body->frame_lat;
        jt->plane_offset8 = (int16_t)(dot3(axis,
                                b->x - j->x, b->y - j->y, b->z - j->z) >> 8);
    }

    /* g = 9.8 units/s^2, dt = 1/60 s: g*dt*dt = 0.002722 units. */
    body->gravity_step = (fx)-178;
    body->iterations = 1;
    body->substeps = 6; /* ROM solver config, v14 default */
    body->step_count = 0;
}

void sb_body_init(sb_body *body)
{
    body_init_pose(body, pose_milli);
}

/* Toribash spawn: straight T-pose, arms horizontal, legs straight,
 * exact left/right symmetry. Same skeleton as guard. */
void sb_body_init_tpose(sb_body *body)
{
    body_init_pose(body, rest_milli);
}

void sb_body_translate(sb_body *body, fx dx, fx dy, fx dz)
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &body->points[i];
        p->x += dx; p->y += dy; p->z += dz;
        p->px += dx; p->py += dy; p->pz += dz;
    }
}

void sb_body_set_joint_state(sb_body *body, int joint, int state)
{
    sb_joint *jt;
    if (joint < 0 || joint >= SB_JOINT_COUNT) return;
    jt = &body->joints[joint];
    if (state != jt->state) jt->settled = 0;
    if (state == SB_HOLD) {
        /* Hold captures the current bend as the target, distance
         * and bend plane alike, so holding after a pec adduction
         * holds the arm across the chest instead of snapping the
         * plane back to its rest offset. Frame is last step's. */
        const fx *axis = (jt->axis == SB_AXIS_FWD) ? body->frame_fwd
                                                   : body->frame_lat;
        const sb_point *j = &body->points[jt->j];
        const sb_point *b = &body->points[jt->b];
        jt->dist_target = sb_point_distance(body, jt->a, jt->b);
        jt->plane_offset8 = (int16_t)(dot3(axis,
                                b->x - j->x, b->y - j->y, b->z - j->z) >> 8);
    }
    /* Angle joints: hold servos the current angle; contract and
     * extend start their travel from it, as in Toribash. */
    if (jt->kind != SB_JK_DIST && state != jt->state)
        jt->ang_target = jt->ang;
    jt->state = (uint8_t)state;
}

void sb_body_set_all_joint_states(sb_body *body, int state)
{
    int i;
    for (i = 0; i < SB_JOINT_COUNT; i++)
        sb_body_set_joint_state(body, i, state);
}

void sb_body_set_pinned(sb_body *body, int point, int pinned)
{
    if (point < 0 || point >= SB_POINT_COUNT) return;
    body->points[point].pinned = pinned ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* Solver                                                             */
/* ------------------------------------------------------------------ */

/* Move a and b toward target distance. Equal masses; pinned points
 * do not move and the other point takes the full correction.
 *
 * The solve runs in 8.8 fixed point with 16-bit operands: positions
 * stay 16.16, but deltas, distance and corrections are converted to
 * 8.8 (1/256 unit, about a third of a screen pixel). On the 68000
 * 32-bit multiply and divide are library calls measured at about
 * 1500 and 4500 cycles; muls.w and divs.w are single instructions.
 * This was the difference between 3 and a playable number of
 * physics steps per second in the ROM spike. */
/* Exact floor sqrt, 16-bit fast path: most constraint distances
 * are under 1 unit, dist2 under 65536 in 8.8, and the 32-bit loop
 * is 16 iterations of 32-bit ops on the 68000. Same result as
 * isqrt32, dynamics unchanged. Added in v6 after pec/glute joints
 * dropped ROM physics from 8 to 6 pair-steps/s. */
static __attribute__((always_inline)) inline int16_t isqrt16(uint16_t n)
{
    uint16_t root = 0;
    uint16_t bit = (uint16_t)1 << 14;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= root + bit) {
            n = (uint16_t)(n - (root + bit));
            root = (uint16_t)((root >> 1) + bit);
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return (int16_t)root;
}

static int32_t isqrt32(uint32_t n)
{
    uint32_t root = 0;
    uint32_t bit = (uint32_t)1 << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= root + bit) {
            n -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return (int32_t)root;
}

/* (int16_t)(x >> 8) of an fx in memory: GCC may turn it into a
 * word load at address+1, which is odd and traps on the 68000
 * (v4 plane_offset, again in v16 once more code was inlined:
 * ADDRESS ERROR in solve_hinge_plane). Force a 32-bit load. */
static __attribute__((always_inline)) inline int16_t hi16_of(const fx *p)
{
    fx t = *p;
#ifdef SGDK_GCC
    __asm__("" : "+d" (t));
#endif
    return (int16_t)(t >> 8);
}

static __attribute__((always_inline)) inline int16_t rshift8_round(int32_t v)
{
    return (int16_t)((v >= 0) ? ((v + 128) >> 8) : -(((-v) + 128) >> 8));
}

/* max_corr8: motor force limit, cap on correction magnitude
 * per pass in 8.8 units, 0 = unlimited (bones, self-collision).
 * Joint muscles pass 2 for hold, 4 for contract/extend/relax
 * limits, v12: a held joint resists with limited force and can
 * be overpowered by momentum or a landing, a driven joint
 * pushes harder but not infinitely. Caps rarely bind in normal
 * motion, they bind exactly when the old solver yanked. */
static void solve_distance(sb_body *body, int ia, int ib, fx target,
                           fx stiffness, fx share_a, int16_t max_corr8)
{
    sb_point *a = &body->points[ia];
    sb_point *b = &body->points[ib];
    int16_t dx, dy, dz, dist, diff, cx, cy, cz;
    int32_t dist2;

    if (a->pinned && b->pinned) return;
#ifdef SGDK_GCC
    /* inlined, these are struct fields: keep (x >> 8) a register
     * shift, not an odd-address word load (see hi16_of) */
    __asm__("" : "+d" (target), "+d" (stiffness), "+d" (share_a));
#endif
    dx = (int16_t)((b->x - a->x) >> 8);
    dy = (int16_t)((b->y - a->y) >> 8);
    dz = (int16_t)((b->z - a->z) >> 8);
    dist2 = mul16(dx, dx) + mul16(dy, dy) + mul16(dz, dz);
    /* Skip tiny errors before isqrt: most braces and held muscles
     * are already satisfied most passes. Bounds are exactly
     * equivalent to the old post-isqrt skip |dist-target8| <= 1,
     * i.e. floor(sqrt(dist2)) in [target8-1, target8+1] means
     * dist2 in [(target8-1)^2, (target8+2)^2), so dynamics are
     * bit-identical. Approximate tolerances were tried in v6 and
     * wrecked plane deviation or drift; solver is sensitive. */
    {
        int16_t target8 = (int16_t)(target >> 8);
        int32_t lo = (target8 > 0) ?
            mul16((int16_t)(target8 - 1), (int16_t)(target8 - 1)) : 0;
        int32_t hi = mul16((int16_t)(target8 + 2),
                           (int16_t)(target8 + 2));
        if (dist2 >= lo && dist2 < hi) return;
    }
    dist = (dist2 < 65536) ? isqrt16((uint16_t)dist2)
                           : (int16_t)isqrt32((uint32_t)dist2);
    if (dist == 0) return;

    /* diff = (dist - target) / dist * stiffness, all 8.8. */
    diff = (int16_t)div32_16(((int32_t)dist - (target >> 8)) * 256, dist);
    diff = rshift8_round(mul16(diff, (int16_t)(stiffness >> 8)));
    cx = rshift8_round(mul16(dx, diff));
    cy = rshift8_round(mul16(dy, diff));
    cz = rshift8_round(mul16(dz, diff));
    if (max_corr8 > 0) {
        int16_t m = cx < 0 ? (int16_t)-cx : cx;
        int16_t my = cy < 0 ? (int16_t)-cy : cy;
        int16_t mz = cz < 0 ? (int16_t)-cz : cz;
        if (my > m) m = my;
        if (mz > m) m = mz;
        if (m > max_corr8) {
            cx = (int16_t)div32_16(mul16(cx, max_corr8), m);
            cy = (int16_t)div32_16(mul16(cy, max_corr8), m);
            cz = (int16_t)div32_16(mul16(cz, max_corr8), m);
        }
    }

    if (!a->pinned && !b->pinned) {
        int16_t share_a8 = (int16_t)(share_a >> 8);
        int16_t share_b8 = (int16_t)(256 - share_a8);
        a->x += mul16(cx, share_a8); /* 8.8*8.8 = 16.16 fx */
        a->y += mul16(cy, share_a8); /* 8.8*8.8 = 16.16 fx */
        a->z += mul16(cz, share_a8); /* 8.8*8.8 = 16.16 fx */
        b->x -= mul16(cx, share_b8);
        b->y -= mul16(cy, share_b8);
        b->z -= mul16(cz, share_b8);
    } else if (a->pinned) {
        b->x -= (fx)cx * 256; b->y -= (fx)cy * 256; b->z -= (fx)cz * 256;
    } else {
        a->x += (fx)cx * 256; a->y += (fx)cy * 256; a->z += (fx)cz * 256;
    }
}

/* Hinge bend-plane constraint. The child point b is pulled toward
 * the bend plane through joint point j: its component along the
 * hinge axis (body lateral for sagittal joints, body facing for
 * pec and glute) must equal the joint's plane offset. Correction
 * is along the axis only, split between b and j by fixed shares,
 * pinned points do not move. This is the constraint that gives
 * joints a direction: the distance muscle decides how much bend,
 * this decides which way. */
static void solve_hinge_plane(sb_body *body, const sb_joint *jt)
{
    sb_point *j = &body->points[jt->j];
    sb_point *b = &body->points[jt->b];
    int16_t ax, ay, az, dx, dy, dz, err, cx, cy, cz;
    int32_t stiff8;
    if (j->pinned && b->pinned) return;
    /* 8.8 arithmetic, 16-bit operands: the fx form measured
     * physics 8 to 6 pair-steps/s in ROM. Axis and delta in 8.8,
     * err in 8.8 units, correction back to fx at apply time. */
    {
        const fx *axis = (jt->axis == SB_AXIS_FWD) ? body->frame_fwd
                                                   : body->frame_lat;
        ax = hi16_of(&axis[0]);
        ay = hi16_of(&axis[1]);
        az = hi16_of(&axis[2]);
    }
    dx = (int16_t)((b->x - j->x) >> 8);
    dy = (int16_t)((b->y - j->y) >> 8);
    dz = (int16_t)((b->z - j->z) >> 8);
    err = (int16_t)(rshift8_round(mul16(ax, dx) + mul16(ay, dy) +
                                  mul16(az, dz))
                    - jt->plane_offset8);
    if (err >= -1 && err <= 1) return; /* under 1/256 unit */
    /* Firm plane when driven or held, soft when relaxed so a limp
     * limb can still flop a little. 1/8 per substep, applied
     * 4 substeps per step: stronger values ratchet the body
     * sideways through ground friction (measured drift 7.8 units
     * in 600 steps at 1/2, 0.68 at 1/8 per substep frame rate,
     * v3 was 1.85). */
    stiff8 = (jt->state == SB_RELAX) ? 16 : 64; /* 1/32, 1/8 in 8.8 */
    err = rshift8_round(mul16(err, (int16_t)stiff8));
    cx = rshift8_round(mul16(ax, err));
    cy = rshift8_round(mul16(ay, err));
    cz = rshift8_round(mul16(az, err));
    /* Previous positions move by the same correction: the plane
     * projection must not inject velocity, or the coupled
     * distance/plane Gauss-Seidel cycle pumps energy into the
     * body (measured: standing body launched itself in v4 first
     * cut). Direction is kinematic, muscles provide the motion.
     * Equal shares: net displacement zero, otherwise the
     * projection ratchets the whole body sideways step after
     * step (measured 7 units drift in 600 steps at 3/4-1/4).
     * Half share in fx is correction8 * 128. */
    if (!b->pinned && !j->pinned) {
        fx bx = (fx)cx * 128, by = (fx)cy * 128, bz = (fx)cz * 128;
        b->x -= bx; b->y -= by; b->z -= bz;
        b->px -= bx; b->py -= by; b->pz -= bz;
        j->x += bx; j->y += by; j->z += bz;
        j->px += bx; j->py += by; j->pz += bz;
    } else if (!b->pinned) {
        fx bx = (fx)cx * 256, by = (fx)cy * 256, bz = (fx)cz * 256;
        b->x -= bx; b->y -= by; b->z -= bz;
        b->px -= bx; b->py -= by; b->pz -= bz;
    } else {
        fx bx = (fx)cx * 256, by = (fx)cy * 256, bz = (fx)cz * 256;
        j->x += bx; j->y += by; j->z += bz;
        j->px += bx; j->py += by; j->pz += bz;
    }
}


/* ------------------------------------------------------------------ */
/* V16 Toribash angle joints                                          */
/* ------------------------------------------------------------------ */
/* All in 8.8 vectors with 16-bit operands (muls.w, divs.w on the
 * 68000), angles Q12 radians. Corrections are rotations of the
 * child chain about the joint by share of the angle error, and of
 * the parent point the other way by the rest: a motor torque with
 * its reaction, so extending a knee with the foot planted lifts the
 * body instead of pushing the foot into the floor. */

#ifndef SB_PLANT_PLANE
#define SB_PLANT_PLANE 1
#endif
#ifndef SB_ANCHOR_K
#define SB_ANCHOR_K 4
#endif
static const int16_t atan_q12[129] = {
    0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 319, 351,
    383, 415, 446, 478, 509, 541, 572, 604, 635, 666, 697, 728,
    759, 790, 821, 852, 882, 913, 943, 973, 1003, 1033, 1063, 1093,
    1123, 1153, 1182, 1211, 1241, 1270, 1299, 1327, 1356, 1385, 1413, 1441,
    1470, 1498, 1525, 1553, 1581, 1608, 1635, 1662, 1689, 1716, 1743, 1769,
    1795, 1822, 1848, 1873, 1899, 1925, 1950, 1975, 2000, 2025, 2050, 2074,
    2099, 2123, 2147, 2171, 2195, 2218, 2242, 2265, 2288, 2311, 2334, 2356,
    2379, 2401, 2423, 2445, 2467, 2489, 2510, 2531, 2553, 2574, 2595, 2615,
    2636, 2656, 2676, 2697, 2716, 2736, 2756, 2775, 2795, 2814, 2833, 2852,
    2871, 2889, 2908, 2926, 2944, 2962, 2980, 2998, 3016, 3033, 3051, 3068,
    3085, 3102, 3119, 3135, 3152, 3168, 3185, 3201, 3217,
};
#define PI_Q12 12868

static int16_t atan2_q12(int16_t y, int16_t x)
{
    int16_t ax = x < 0 ? (int16_t)-x : x, ay = y < 0 ? (int16_t)-y : y;
    int16_t q, idx, a;
    int swap = 0;
    if (ax == 0 && ay == 0) return 0;
    if (ay > ax) { int16_t t = ax; ax = ay; ay = t; swap = 1; }
    q = (int16_t)div32_16((int32_t)ay * 4096, ax);    /* 0..4096 */
    idx = (int16_t)(q >> 5);
    a = atan_q12[idx];
    if (idx < 128)
        a = (int16_t)(a + (mul16((int16_t)(atan_q12[idx + 1] - a), (int16_t)(q & 31)) >> 5));
    if (swap) a = (int16_t)(PI_Q12 / 2 - a);
    if (x < 0) a = (int16_t)(PI_Q12 - a);
    return y < 0 ? (int16_t)-a : a;
}

static int16_t wrap_q12(int32_t a)
{
    while (a > PI_Q12) a -= 2 * PI_Q12;
    while (a < -PI_Q12) a += 2 * PI_Q12;
    return (int16_t)a;
}

/* Vectors here: point deltas Q12 (1/4096 unit, so a 0.19 upper
 * arm resolves angles to 0.07 deg; 8.8 gave 1.2 deg steps and the
 * velocity motor amplified them into jitter), unit vectors Q14. */
static __attribute__((always_inline)) inline int16_t rsh_round(int32_t v, int n)
{
    int32_t h = (int32_t)1 << (n - 1);
    return (int16_t)((v >= 0) ? ((v + h) >> n) : -(((-v) + h) >> n));
}

static void delta12(const sb_body *body, int i, int j, int16_t out[3])
{
    /* rounded, not floored: left and right must mirror exactly */
    out[0] = rsh_round(body->points[j].x - body->points[i].x, 4);
    out[1] = rsh_round(body->points[j].y - body->points[i].y, 4);
    out[2] = rsh_round(body->points[j].z - body->points[i].z, 4);
}

/* a Q14 unit times b any scale: result in b's scale */
static int16_t dot14(const int16_t a[3], const int16_t b[3])
{
    return rsh_round(mul16(a[0], b[0]) + mul16(a[1], b[1]) +
                     mul16(a[2], b[2]), 14);
}

static void cross14(const int16_t a[3], const int16_t b[3], int16_t o[3])
{
    o[0] = rsh_round(mul16(a[1], b[2]) - mul16(a[2], b[1]), 14);
    o[1] = rsh_round(mul16(a[2], b[0]) - mul16(a[0], b[2]), 14);
    o[2] = rsh_round(mul16(a[0], b[1]) - mul16(a[1], b[0]), 14);
}

/* Unit vector Q14 of a Q12 (or Q14) vector. 0 if near zero. */
static int unit14(const int16_t v[3], int16_t o[3])
{
    int32_t len2 = mul16(v[0], v[0]) + mul16(v[1], v[1]) + mul16(v[2], v[2]);
    int32_t len = isqrt32((uint32_t)len2);
    if (len < 16) return 0;
    o[0] = (int16_t)div32_16((int32_t)v[0] * 16384, (int16_t)len);
    o[1] = (int16_t)div32_16((int32_t)v[1] * 16384, (int16_t)len);
    o[2] = (int16_t)div32_16((int32_t)v[2] * 16384, (int16_t)len);
    return 1;
}

/* Rotate point i about axis n (unit Q14) through point pv by d
 * (Q12 rad), second order so bone lengths stay close. Positions
 * only: the motion becomes velocity, which is the motor's push. */
static int limit_hit;   /* last motor_delta was a limit correction */

/* Point mass, 1/256 units of a hand: from inv_mass_permille. */
/* 256000 / inv_mass_permille, precomputed: a division per call
 * is a library call on the 68000. */
static const int16_t mass8_tab[SB_POINT_COUNT] = { 731, 853, 1163, 1163, 1422, 365, 256, 256, 256, 365, 256, 256, 256, 640, 320, 284, 284, 640, 320, 284, 284 };
#define mass8(i) (mass8_tab[i])

static int32_t mom[3];   /* sum of mass8 * displacement, this rotation */

static void rotate_point(sb_body *body, int i, int pv, const int16_t n[3],
                         int16_t d, int kin)
{
    sb_point *p = &body->points[i];
    int16_t v[3], w[3], nv, h, k;
    fx disp[3];
    if (p->pinned) return;
    delta12(body, pv, i, v);
    cross14(n, v, w);
    nv = dot14(n, v);
    h = (int16_t)(mul16(d, d) >> 13);          /* d^2 / 2, Q12 */
    for (k = 0; k < 3; k++) {
        int16_t sec = (int16_t)(rsh_round(mul16(n[k], nv), 14) - v[k]);
        int32_t q = mul16(w[k], d) + mul16(sec, h);       /* Q24 */
        /* symmetric rounding: a floor here biased every rotation
         * the same way and the held body flew off at 3 units/s */
        disp[k] = (q >= 0) ? ((q + 128) >> 8) : -(((-q) + 128) >> 8);
        if (disp[k] > 32767) disp[k] = 32767;
        if (disp[k] < -32767) disp[k] = -32767;
    }
    p->x += disp[0]; p->y += disp[1]; p->z += disp[2];
    if (kin) { p->px += disp[0]; p->py += disp[1]; p->pz += disp[2]; }
    {
        int16_t m = mass8(i);
        /* displacements stay under half a unit: 16-bit operands */
        mom[0] += mul16((int16_t)disp[0], m); mom[1] += mul16((int16_t)disp[1], m);
        mom[2] += mul16((int16_t)disp[2], m);
    }
}

/* Child chain rotates by the child share, the parent body the
 * other way by the rest. The parent is rotated as a whole (every
 * point that defines its frame), so the measured angle changes by
 * exactly d: rotating one torso point alone tilts the frame the
 * angle is measured in and the correction feeds itself (measured:
 * hip limit alone blew relax-all up to KE 1.5e6). */
/* Arm joints: an arm is a few percent of the body, so the torso takes
 * no reaction from it (measured: any single arm drive from a held
 * stance tipped or slid the fighter). */
#ifndef SB_X_HINGE
#define SB_X_HINGE 1
#endif
#ifndef SB_ARM_SH
#define SB_ARM_SH 192
#endif
#ifndef SB_X_ARMS
#define SB_X_ARMS 1
#endif
static int is_arm(const sb_body *body, const sb_joint *jt)
{
    int i = (int)(jt - body->joints);
    return i >= SB_J_R_PEC && i <= SB_J_L_WRIST;
}

/* A planted leg hinge folds the body above it only when both legs
 * are driven alike (a squat). Driven alone, the shin swings and the
 * foot lifts, as in Toribash: anchoring it dragged the whole body
 * backward (measured: one knee contract slid the pelvis 1.5 units
 * and lifted both feet). */
static int mirror_driven(const sb_body *body, const sb_joint *jt)
{
    int i = (int)(jt - body->joints);
    const sb_joint *o;
    if (i < SB_J_R_GLUTE) return 0;
    o = &body->joints[i < SB_J_L_GLUTE ? i + 4 : i - 4];
    return (jt->state == SB_CONTRACT || jt->state == SB_EXTEND) && o->state == jt->state;
}

static void apply_rot(sb_body *body, const sb_joint *jt,
                      const uint8_t *chain, int nchain,
                      const uint8_t *parent, int nparent,
                      int pivot, const int16_t n[3], int16_t d, int kin)
{
    int16_t dc;
    int i, k;
    int32_t msum;
    /* A foot can lift or slide. Pinning its whole leg during a hip
     * drive let the motor push the torso against an unlimited external
     * reaction. Share the turn by inertia and let contact resolve it.
     * Explicit pins and hard stops keep their normal treatment. */
    int free_hip = jt->kind == SB_JK_HIP && !limit_hit &&
                   (jt->state == SB_EXTEND || jt->state == SB_CONTRACT);
    /* Shares by rotational inertia about the pivot, sum m r^2:
     * child chain gets Ip / (Ic + Ip) of the turn, parent the rest,
     * so the turn conserves angular momentum about the pivot.
     * Point-mass shares ignored lever arms (measured: relaxed leg
     * in zero-g, knee contract swung the whole leg backward).
     * jt->share_c8 is an upper bound: gimbals cap the torso's part
     * because the torso parent set is only its frame points. */
    {
        int32_t ic = 0, ip = 0, sh8;
        int16_t v[3];
        for (i = 0; i < nchain; i++) {
            delta12(body, pivot, chain[i], v);
            int32_t r2 = (mul16(v[0], v[0]) + mul16(v[1], v[1]) + mul16(v[2], v[2])) >> 12;
            if (r2 > 32767) r2 = 32767;
            ic += mul16((int16_t)r2, mass8(chain[i]));
        }
        int pp = 0, pc = 0;
        for (i = 0; i < nparent; i++) {
            delta12(body, pivot, parent[i], v);
            int32_t r2 = (mul16(v[0], v[0]) + mul16(v[1], v[1]) + mul16(v[2], v[2])) >> 12;
            if (r2 > 32767) r2 = 32767;
            ip += mul16((int16_t)r2, mass8(parent[i]));
            pp |= body->points[parent[i]].pinned;
        }
        /* Gimbals (torso parent): a chain point on the floor is
         * anchored like a pin, so a hip or glute with the foot
         * planted turns the torso, not the planted leg (which the
         * floor pushed back up: hops). Hinges keep inertia shares:
         * anchoring them too made held stances skate and fall. */
        for (i = 0; i < nchain; i++) {
            const sb_point *q = &body->points[chain[i]];
            if (!SB_X_HINGE || jt->kind != SB_JK_HINGE || jt->state == SB_EXTEND || mirror_driven(body, jt))
                pc |= q->pinned || (!free_hip && q->y <= q->radius + FX_MILLI(3));
        }
        while (ic + ip > 32767) { ic >>= 1; ip >>= 1; }
        sh8 = (ic + ip) > 0 ? div32_16(ip * 256, (int16_t)(ic + ip)) : 256;
        if (sh8 < jt->share_c8) sh8 = jt->share_c8;
        if (nparent == 0 || body->points[pivot].pinned || (SB_X_ARMS && is_arm(body, jt) && sh8 > SB_ARM_SH)) sh8 = (nparent == 0 || body->points[pivot].pinned) ? 256 : SB_ARM_SH;
        else if (pc) {
            sh8 = 0;
            /* Planted chain: the body above turns instead. A motor's
             * push is under-relaxed: both feet planted close a loop
             * through the pelvis and a full push on one side
             * overshoots the other (measured: glutes pumped each
             * other), and a full push launched jumps 2 units high.
             * A limit acts in full, or a shoved knee bends back. */
            if (!limit_hit) d = (int16_t)(mul16(d, SB_ANCHOR_K) >> 4);
        }
        dc = (int16_t)(mul16(d, (int16_t)sh8) >> 8);
        /* Parent anchored at its far end (a test pin): the parent
         * segment cannot turn about the pivot, it turns about its
         * anchor, carrying the pivot and the child chain. Giving the
         * child everything instead injected spin (measured: relaxed
         * arm, shoulder pinned, elbow contract spun the arm). */
        if (pp && nparent == 1 && sh8 < 256) {
            for (i = 0; i < nchain; i++)
                rotate_point(body, chain[i], parent[0], n, (int16_t)(dc - d), kin);
            rotate_point(body, pivot, parent[0], n, (int16_t)(dc - d), kin);
            for (i = 0; i < nchain; i++)
                rotate_point(body, chain[i], pivot, n, d, kin);
            return;
        }
    }
    mom[0] = mom[1] = mom[2] = 0;
    for (i = 0; i < nchain; i++)
        rotate_point(body, chain[i], pivot, n, dc, kin);
    for (i = 0; i < nparent; i++)
        rotate_point(body, parent[i], pivot, n, (int16_t)(dc - d), kin);
    /* Momentum: a rotation about a fixed pivot moves the limb's
     * centre of mass, which a real joint force pays for. Translate
     * everything this rotation involved (chain, parent, pivot)
     * uniformly by minus the moved momentum over their mass, so
     * corrections conserve linear momentum (measured without:
     * hold-all in zero-g random-walked the whole body, KE 3.5e5).
     * Uniform, so no angle changes: shifting only the pivot side
     * swung the parent segment and re-crossed the limit it was
     * correcting (measured: elbow at its limit whipped the pec
     * 80 deg in 4 substeps). Pinned points are external, skipped. */
    msum = mass8(pivot);
    for (i = 0; i < nparent; i++) msum += mass8(parent[i]);
    for (i = 0; i < nchain; i++) msum += mass8(chain[i]);
    /* a pinned or grounded point is an external anchor: it takes
     * the reaction (sh8 0 means the child chain was anchored) */
    if (body->points[pivot].pinned || dc == 0) return;
    for (i = 0; i < nparent; i++) if (body->points[parent[i]].pinned) return;
    /* the floor is external too: a rotation touching a planted
     * point gets its reaction from the floor, and translating the
     * planted foot made it skate (measured: T-pose hold slid 4 units) */
    for (i = 0; i < nchain; i++) {
        const sb_point *q = &body->points[chain[i]];
        if (!free_hip && q->y <= q->radius + FX_MILLI(3)) return;
    }
    for (k = 0; k < 3; k++) {
        fx t;
        if (mom[k] > 32767L * msum || mom[k] < -32767L * msum) continue;
        t = -(fx)div32_16(mom[k], (int16_t)msum);   /* divs.w: truncates, symmetric */
        sb_point *p;
        if (!t) continue;
        for (i = -1; i < nparent + nchain; i++) {
            p = &body->points[i < 0 ? pivot : i < nparent ? parent[i] : chain[i - nparent]];
            if (p->pinned) continue;
            if (k == 0) { p->x += t; if (kin) p->px += t; }
            else if (k == 1) { p->y += t; if (kin) p->py += t; }
            else { p->z += t; if (kin) p->pz += t; }
        }
    }
}

/* Limits are plain position projection, as standard PBD: the
 * velocity into the limit is cancelled by it. A kinematic limit
 * (previous positions moved too) kept that velocity and a shoved
 * elbow bent 104 deg backward through it. Stale pole angles, which
 * once made limit projections kick, are now excluded upstream
 * (no pec/glute correction at the gimbal pole). */
static void apply_torque(sb_body *body, const sb_joint *jt,
                         const uint8_t *chain, int nchain,
                         const uint8_t *parent, int nparent,
                         int pivot, const int16_t n[3], int16_t d)
{
    apply_rot(body, jt, chain, nchain, parent, nparent, pivot, n, d, 0);
}

/* Toribash-style motor plus hard limits, position based like
 * every other constraint here (PBD): the correction is a rotation
 * toward the target by a fraction of the error, at most the torque
 * cap per substep, so a driven joint pushes hard but finite and a
 * hold yields to a big enough hit. A velocity-level servo was
 * tried first and is unstable here: when the parent is heavy or the
 * foot is planted only part of a correction lands, the angular
 * velocity estimate drifts and feeds back (measured: relax-all
 * zero-g blew up to KE 1e8). Then the limits: the predicted angle
 * is clamped into [min, max], a hard projection like the ground,
 * so a joint stops at its range end and never bends past it,
 * backward included. Over 3 deg past a limit counts stress, the
 * hook for a later damage model. */
/* Angular velocity of child point b about axis n through pivot j,
 * relative to parent point a (or none, a < 0), from the Verlet
 * velocities (x - px), Q12 rad per substep. Read from point
 * velocities, not from successive angles: that estimate needed to
 * know how much of each correction landed, and guessing fed back. */
static int16_t ang_vel1(const sb_body *body, int j, int b, const int16_t n[3])
{
    const sb_point *pb = &body->points[b], *pj = &body->points[j];
    int16_t r[3], t[3], tu[3];
    int32_t len2, len, w;
    delta12(body, j, b, r);
    cross14(n, r, t);                          /* Q12, |r| sin */
    len2 = mul16(t[0], t[0]) + mul16(t[1], t[1]) + mul16(t[2], t[2]);
    len = isqrt32((uint32_t)len2);
    if (len < 64 || !unit14(t, tu)) return 0;
    {
        /* 16-bit operands: a 32-bit multiply is a library call on
         * the 68000. Relative velocity under half a unit per substep
         * fits. */
        int32_t vx = (pb->x - pb->px) - (pj->x - pj->px);
        int32_t vy = (pb->y - pb->py) - (pj->y - pj->py);
        int32_t vz = (pb->z - pb->pz) - (pj->z - pj->pz);
        if (vx > 32767) vx = 32767;
        if (vx < -32767) vx = -32767;
        if (vy > 32767) vy = 32767;
        if (vy < -32767) vy = -32767;
        if (vz > 32767) vz = 32767;
        if (vz < -32767) vz = -32767;
        w = mul16((int16_t)vx, tu[0]) + mul16((int16_t)vy, tu[1]) +
            mul16((int16_t)vz, tu[2]);                       /* fx * Q14 */
    }
    w = (w >> 14) * 256;                       /* fx * 256 */
    if (w > 2000000) w = 2000000;
    if (w < -2000000) w = -2000000;
    return (int16_t)div32_16(w, (int16_t)len);
}
#define DRIVEN(jt) ((jt)->state == SB_CONTRACT || (jt)->state == SB_EXTEND)
static int16_t ang_vel(const sb_body *body, int j, int b, int a, const int16_t n[3])
{
    /* the angle grows when b turns +n about j and when a turns -n */
    int16_t w = ang_vel1(body, j, b, n);
    if (a >= 0) w = (int16_t)(w - ang_vel1(body, j, a, n));
    return w;
}

#ifndef SB_MOTOR_K
#define SB_MOTOR_K 8      /* sixteenths of the error per substep */
#endif
#ifndef SB_HOLD_K
#define SB_HOLD_K 8
#endif
#ifndef SB_HOLD_DB
#define SB_HOLD_DB 72      /* 1 deg */
#endif
#ifndef SB_MOTOR_DAMP
#define SB_MOTOR_DAMP 8   /* sixteenths of the angular velocity removed */
#endif
static int16_t motor_delta(sb_joint *jt, int16_t ang, int16_t w)
{
    int32_t d = 0, pred, m;
    /* Hold: the strut does it for gimbals; hinges also servo the
     * angle, because a strut cannot hold a straight knee (its
     * length barely changes near straight: measured T-pose knees
     * wobbling 0..20 deg while held, feet walking away). */
    if (jt->state == SB_CONTRACT || jt->state == SB_EXTEND) {
        int16_t cap = (jt->state == SB_HOLD) ? jt->cap_hold : jt->cap_drive;
        int16_t e = wrap_q12((int32_t)jt->ang_target - ang);
        /* Hold deadband: solver noise is about a degree; servoing
         * it makes planted feet push the floor at random, and the
         * floor, pushing back only one way, turns that into hops. */
        if (jt->state == SB_HOLD) {
            if (e > SB_HOLD_DB) e = (int16_t)(e - SB_HOLD_DB);
            else if (e < -SB_HOLD_DB) e = (int16_t)(e + SB_HOLD_DB);
            else e = 0;
        }
        d = mul16(e, (int16_t)(jt->state == SB_HOLD ? SB_HOLD_K : SB_MOTOR_K)) >> 4;
        /* Damping, as Toribash's velocity motors: the servo is a
         * spring otherwise, and gravity-loaded holds coupled
         * through the torso pumped energy until the body fell
         * (measured: T-pose hold-all, shoulders and hips). Drive
         * damps toward the target's own travel rate. */
        if (jt->state == SB_HOLD)
            d -= mul16(w, SB_MOTOR_DAMP) >> 4;
        else {
            /* target speed: the target's travel rate, less when
             * close, so a reached goal is not chattered around */
            int16_t wt = (int16_t)(mul16(e, SB_MOTOR_K) >> 4);
            int16_t r = (int16_t)div32_16(jt->ang_rate, 6);
            if (wt > r) wt = r;
            if (wt < -r) wt = (int16_t)-r;
            d -= mul16((int16_t)(w - wt), SB_MOTOR_DAMP) >> 4;
        }
        if (d > cap) d = cap;
        if (d < -cap) d = -cap;
    }
    m = d;
    pred = ang + d;
    {
        /* Held joints get a 2 deg band: the strut already holds
         * the pose, and limit corrections on standing noise (a
         * straight T-pose knee sits on its limit) knocked held
         * stances over. A real shove past the band is stopped. */
        int16_t lo = jt->ang_min, hi = jt->ang_max;
        if (jt->state == SB_HOLD) { lo = (int16_t)(lo - SB_DEG(2)); hi = (int16_t)(hi + SB_DEG(2)); }
        limit_hit = pred < lo || pred > hi;
        if (pred < lo) {
            d = lo - ang;
            if (ang < jt->ang_min - SB_DEG(3) && jt->stress < 255) jt->stress++;
        } else if (pred > hi) {
            d = hi - ang;
            if (ang > jt->ang_max + SB_DEG(3) && jt->stress < 255) jt->stress++;
        }
    }
    if (d > 512) d = 512;            /* 0.125 rad per substep */
    if (d < -512) d = -512;
    (void)m;
    return (int16_t)d;
}

/* Elbow and knee: the hinge axis is state, not derived from the
 * gimbal. Each substep it is carried with the parent segment
 * (projected off it), and re-read from the bent limb (parent x
 * child) whenever the limb bends to the positive side. Bent past
 * straight to the wrong side, the re-read would flip, so the
 * stored axis is kept: the angle reads negative and the limit
 * pushes back. That is the no-backward-bend guarantee, and it is
 * continuous through straight, where the axis cannot be read.
 * Upper arm and thigh twist is not in a point model; away from the
 * gimbal pole a twist servo turns the limb about the parent segment
 * so the axis follows the gimbal (pec/shoulder, glute/hip), firm
 * when those are held or driven, off when both relax. ng: the
 * gimbal's axis for this hinge, NULL at the pole. */
static void solve_axis_hinge(sb_body *body, sb_joint *jt, const int16_t ng[3],
                             int twist, const uint8_t *chain, int nchain,
                             int reread, int drive, int16_t n_out[3])
{
    int16_t c[3], cu[3], n[3], m[3], v[3], k, i2;
    int i, planted = 0;
    /* A planted chain (foot on the floor) is not slid around by
     * the kinematic plane and twist corrections: they skidded the
     * foot on the floor and the stance never settled. */
    for (i = 0; i < nchain; i++) {
        const sb_point *q = &body->points[chain[i]];
        if (q->y <= q->radius + FX_MILLI(3)) planted = 1;
    }
    delta12(body, jt->a, jt->j, c);
    if (!unit14(c, cu)) return;
    delta12(body, jt->j, jt->b, v);
    k = dot14(cu, jt->axis_n);
    for (i = 0; i < 3; i++) m[i] = (int16_t)(jt->axis_n[i] - rsh_round(mul16(cu[i], k), 14));
    if (!unit14(m, n)) { n[0] = jt->axis_n[0]; n[1] = jt->axis_n[1]; n[2] = jt->axis_n[2]; }
    cross14(cu, v, m);                              /* Q12, |v| sin */
    /* reread: +1 the joint lives on the positive side (elbow,
     * knee), -1 on the negative side (ankle, 45 deg at rest), 0
     * both (wrist): carried only, never re-read */
    if (reread < 0) { m[0] = (int16_t)-m[0]; m[1] = (int16_t)-m[1]; m[2] = (int16_t)-m[2]; }
    if (reread &&
        (mul16(m[0], m[0]) + mul16(m[1], m[1]) + mul16(m[2], m[2])) * 16 >
        mul16(v[0], v[0]) + mul16(v[1], v[1]) + mul16(v[2], v[2])) {
        int16_t mu[3];
        if (unit14(m, mu) && mul16(mu[0], n[0]) + mul16(mu[1], n[1]) +
                             mul16(mu[2], n[2]) > 0) {
            n[0] = mu[0]; n[1] = mu[1]; n[2] = mu[2];
        }
    }
    /* A carried hinge can drift through a half turn and then report
     * positive flexion on the wrong side. Reacquire the anatomical
     * axis if the parent frame is reliable and the sign disagrees. */
    if ((jt->j == SB_R_KNEE || jt->j == SB_L_KNEE) && ng &&
        dot14(n, ng) < 0 && dot14(cu, v) > 0)
        unit14(ng, n);
    if (jt->state == SB_HOLD) twist = 0;
    if (drive && ng && twist && !planted) {
        /* twist about the parent segment toward the gimbal axis */
        int16_t x[3], tw, sn, cs;
        cross14(n, ng, x);
        sn = dot14(cu, x); cs = dot14(n, ng);
        tw = (int16_t)(atan2_q12(sn, cs) >> 2);
        if (tw > 120) tw = 120;
        if (tw < -120) tw = -120;
        if (tw) {
            /* kinematic: an alignment, not a muscle doing work */
            mom[0] = mom[1] = mom[2] = 0;
            for (i = 0; i < nchain; i++)
                rotate_point(body, chain[i], jt->j, cu, tw, 1);
            /* the axis turns with the limb */
            cross14(cu, n, x);
            for (i = 0; i < 3; i++)
                m[i] = (int16_t)(n[i] + rsh_round(mul16(x[i], tw), 12));
            if (unit14(m, x)) { n[0] = x[0]; n[1] = x[1]; n[2] = x[2]; }
            delta12(body, jt->j, jt->b, v);
        }
    }
    jt->axis_n[0] = n[0]; jt->axis_n[1] = n[1]; jt->axis_n[2] = n[2];
    n_out[0] = n[0]; n_out[1] = n[1]; n_out[2] = n[2];
    {
        int16_t d[3];
        cross14(n, cu, d);                          /* fold direction */
        jt->ang = atan2_q12(dot14(d, v), dot14(cu, v));
    }
    if (!drive) return;
    i2 = dot14(n, v);                               /* plane error, Q12 */
    if (jt->state != SB_HOLD && (i2 > 4 || i2 < -4)) {
        int sh = (jt->state == SB_RELAX) ? 12 : 11;
        fx dx = -(mul16(n[0], i2) >> sh), dy = -(mul16(n[1], i2) >> sh),
           dz = -(mul16(n[2], i2) >> sh);
        if (planted && SB_PLANT_PLANE) {
            /* planted: move the joint point into the plane instead
             * (the knee, not the foot on the floor) */
            sb_point *p = &body->points[jt->j];
            if (!p->pinned) {
                p->x -= dx; p->y -= dy; p->z -= dz;
                p->px -= dx; p->py -= dy; p->pz -= dz;
            }
        } else
        for (i = 0; i < nchain; i++) {
            sb_point *p = &body->points[chain[i]];
            if (p->pinned) continue;
            p->x += dx; p->y += dy; p->z += dz;
            p->px += dx; p->py += dy; p->pz += dz;
        }
    }
    {
        int16_t dl = motor_delta(jt, jt->ang,
                     DRIVEN(jt) ? ang_vel(body, jt->j, jt->b, jt->a, n) : 0);
        if (dl) apply_torque(body, jt, chain, nchain, &jt->a, 1, jt->j, n, dl);
    }
}

/* Chest frame for arms, pelvis frame for legs. Unit Q14. */
static void limb_frames(const sb_body *body, int16_t U[3][3], int16_t P[3][3])
{
    int16_t v[3], w[3], k;
    int i;
    /* U: up lumbar->neck, lat right->left shoulder, fwd up x lat */
    delta12(body, SB_LUMBAR, SB_NECK, v);
    if (unit14(v, U[1])) {
        delta12(body, SB_R_SHOULDER, SB_L_SHOULDER, v);
        k = dot14(U[1], v);
        for (i = 0; i < 3; i++) w[i] = (int16_t)(v[i] - rsh_round(mul16(U[1][i], k), 14));
        if (unit14(w, U[2])) cross14(U[1], U[2], U[0]);
    }
    /* P: lat right->left hip, up pelvis->lumbar, fwd up x lat */
    delta12(body, SB_R_HIP, SB_L_HIP, v);
    if (unit14(v, P[2])) {
        delta12(body, SB_PELVIS, SB_LUMBAR, v);
        k = dot14(P[2], v);
        for (i = 0; i < 3; i++) w[i] = (int16_t)(v[i] - rsh_round(mul16(P[2][i], k), 14));
        if (unit14(w, P[1])) cross14(P[1], P[2], P[0]);
    }
}

/* Gimbal first axis direction with continuity across the pole:
 * measured 2D direction (x, y) is used only when its magnitude is
 * over a fifth of the segment, and flipped to agree with the stored
 * one, so passing over the top keeps the angle continuous. */
static int gimbal_dir(sb_joint *jt, int16_t x, int16_t y, int32_t len2)
{
    int32_t m2 = mul16(x, x) + mul16(y, y);
    int32_t m;
    int16_t mx, my;
    if (m2 * 25 <= len2 || m2 == 0) return 0;
    m = isqrt32((uint32_t)m2);
    if (m < 8) return 0;
    mx = (int16_t)div32_16((int32_t)x * 16384, (int16_t)m);
    my = (int16_t)div32_16((int32_t)y * 16384, (int16_t)m);
    if (mul16(mx, jt->dir_c) + mul16(my, jt->dir_s) < 0) { mx = (int16_t)-mx; my = (int16_t)-my; }
    jt->dir_c = mx; jt->dir_s = my;
    return 1;
}

static void solve_arm(sb_body *body, int left, const int16_t U[3][3], int drive)
{
    sb_joint *pec = &body->joints[left ? SB_J_L_PEC : SB_J_R_PEC];
    sb_joint *sh = &body->joints[left ? SB_J_L_SHOULDER : SB_J_R_SHOULDER];
    sb_joint *el = &body->joints[left ? SB_J_L_ELBOW : SB_J_R_ELBOW];
    sb_joint *wr = &body->joints[left ? SB_J_L_WRIST : SB_J_R_WRIST];
    int sp = pec->j;
    uint8_t chain[3], par[4];
    int16_t out[3], c[3], hphi[3], hdir[3], n[3], ne[3], fu[3], flex[3];
    int16_t cf, cu, co;
    int32_t len2;
    int i, away, far;
    chain[0] = el->j; chain[1] = wr->j; chain[2] = wr->b;
    par[0] = SB_NECK; par[1] = SB_CHEST; par[2] = SB_LUMBAR;
    par[3] = left ? SB_R_SHOULDER : SB_L_SHOULDER;
    for (i = 0; i < 3; i++) out[i] = left ? U[2][i] : (int16_t)-U[2][i];
    delta12(body, sp, el->j, c);
    cf = dot14(U[0], c); cu = dot14(U[1], c); co = dot14(out, c);
    len2 = mul16(c[0], c[0]) + mul16(c[1], c[1]) + mul16(c[2], c[2]);
    away = gimbal_dir(pec, co, cf, len2);
    /* the elbow twist servo needs the pec direction well defined:
     * arm at least 30 deg from the pole (horizontal part > half) */
    far = (mul16(co, co) + mul16(cf, cf)) * 4 > len2;
    pec->ang = atan2_q12(pec->dir_s, pec->dir_c);
    for (i = 0; i < 3; i++) {
        hphi[i] = rsh_round(mul16(pec->dir_c, out[i]) + mul16(pec->dir_s, U[0][i]), 14);
        hdir[i] = rsh_round(mul16(pec->dir_c, U[0][i]) - mul16(pec->dir_s, out[i]), 14);
    }
    sh->ang = atan2_q12(cu, dot14(hphi, c));
    if (!drive) { pec->ang_prev = pec->ang; sh->ang_prev = sh->ang; }
    else {
        /* at the pole the pec angle is arm twist, which points
         * cannot show: no pec correction there */
        int16_t dl;
        for (i = 0; i < 3; i++) n[i] = left ? U[1][i] : (int16_t)-U[1][i];
        dl = away ? motor_delta(pec, pec->ang,
                     DRIVEN(pec) ? ang_vel(body, sp, el->j, -1, n) : 0) : 0;
        if (dl) {
            apply_torque(body, pec, chain, 3, par, 4, sp, n, dl);
        }
        cross14(hphi, U[1], n);
        dl = motor_delta(sh, sh->ang, DRIVEN(sh) ? ang_vel(body, sp, el->j, -1, n) : 0);
        if (dl) {
            apply_torque(body, sh, chain, 3, par, 4, sp, n, dl);
        }
    }
    {
        int16_t cu2[3], ng[3];
        int tw = pec->state != SB_RELAX || sh->state != SB_RELAX;
        if (unit14(c, cu2)) cross14(cu2, hdir, ng);
        if (!drive) { el->axis_n[0] = ng[0]; el->axis_n[1] = ng[1]; el->axis_n[2] = ng[2]; }
        solve_axis_hinge(body, el, far ? ng : 0, tw, chain + 1, 2, 1, drive, ne);
    }
    delta12(body, el->j, wr->j, c);
    if (unit14(c, fu)) {
        cross14(ne, fu, flex);
        /* wrist: own carried axis (a twisted relaxed arm would flip
         * an axis derived from the elbow's), steered toward the
         * elbow plane while held or driven */
        int16_t ng[3];
        cross14(fu, flex, ng);
        if (!drive) { wr->axis_n[0] = ng[0]; wr->axis_n[1] = ng[1]; wr->axis_n[2] = ng[2]; }
        solve_axis_hinge(body, wr, ng, wr->state != SB_RELAX, chain + 2, 1, 0, drive, n);
    }
}

/* Legs: hip first (about pelvis lateral, raises the thigh forward),
 * then glute (about the hip-rotated forward axis, abducts). This
 * puts the gimbal pole at 90 deg sideways splits, beyond the glute
 * range, so forward kicks and deep crouches never cross it. The
 * glute-first order had its pole at the thigh pointing straight
 * forward, right in a high kick. The hip angle is the stored 2D
 * direction of the thigh in the sagittal plane (dir_c down, dir_s
 * forward); the glute angle is the thigh's tilt out of that plane. */
static void solve_leg(sb_body *body, int left, const int16_t P[3][3], int drive)
{
    sb_joint *gl = &body->joints[left ? SB_J_L_GLUTE : SB_J_R_GLUTE];
    sb_joint *hp = &body->joints[left ? SB_J_L_HIP : SB_J_R_HIP];
    sb_joint *kn = &body->joints[left ? SB_J_L_KNEE : SB_J_R_KNEE];
    sb_joint *an = &body->joints[left ? SB_J_L_ANKLE : SB_J_R_ANKLE];
    int hpt = hp->j;
    uint8_t chain[3], par[3];
    int16_t out[3], nu[3], c[3], cn[3], sg[3], dk[3], n[3], nk[3], su[3], flex[3];
    int16_t cd, co, cf;
    int32_t len2;
    int i, away;
    chain[0] = kn->j; chain[1] = an->j; chain[2] = an->b;
    par[0] = SB_PELVIS; par[1] = SB_LUMBAR;
    par[2] = left ? SB_R_HIP : SB_L_HIP;
    for (i = 0; i < 3; i++) {
        out[i] = left ? P[2][i] : (int16_t)-P[2][i];
        nu[i] = (int16_t)-P[1][i];
    }
    delta12(body, hpt, kn->j, c);
    cd = dot14(nu, c); co = dot14(out, c); cf = dot14(P[0], c);
    len2 = mul16(c[0], c[0]) + mul16(c[1], c[1]) + mul16(c[2], c[2]);
    away = gimbal_dir(hp, cd, cf, len2);
    hp->ang = atan2_q12(hp->dir_s, hp->dir_c);
    for (i = 0; i < 3; i++)     /* thigh direction in the sagittal plane */
        sg[i] = rsh_round(mul16(hp->dir_c, nu[i]) + mul16(hp->dir_s, P[0][i]), 14);
    gl->ang = atan2_q12(co, dot14(sg, c));
    if (drive) {
        int16_t dl;
        cross14(nu, P[0], n);                  /* turns down toward forward */
        dl = away ? motor_delta(hp, hp->ang,
                     DRIVEN(hp) ? ang_vel(body, hpt, kn->j, -1, n) : 0) : 0;
        if (dl) {
            apply_torque(body, hp, chain, 3, par, 3, hpt, n, dl);
        }
        cross14(sg, out, n);                   /* turns the thigh outward */
        dl = motor_delta(gl, gl->ang, DRIVEN(gl) ? ang_vel(body, hpt, kn->j, -1, n) : 0);
        if (dl) {
            apply_torque(body, gl, chain, 3, par, 3, hpt, n, dl);
        }
        delta12(body, hpt, kn->j, c);
    }
    /* knee folds toward minus the leg-carried forward axis: forward
     * turned by the hip, then tilted with the glute, is
     * f' = -sin(hip) down + cos(hip) fwd (unchanged by the glute
     * tilt, which turns about it) */
    if (!unit14(c, cn)) return;
    for (i = 0; i < 3; i++)
        dk[i] = rsh_round(mul16(hp->dir_s, nu[i]) - mul16(hp->dir_c, P[0][i]), 14);
    {
        int16_t ng[3];
        int tw = gl->state != SB_RELAX || hp->state != SB_RELAX;
        cross14(cn, dk, ng);
        if (unit14(ng, n)) { ng[0] = n[0]; ng[1] = n[1]; ng[2] = n[2]; }
        if (!drive) { kn->axis_n[0] = ng[0]; kn->axis_n[1] = ng[1]; kn->axis_n[2] = ng[2]; }
        solve_axis_hinge(body, kn, away ? ng : 0, tw, chain + 1, 2, 1, drive, nk);
    }
    delta12(body, kn->j, an->j, c);
    if (unit14(c, su)) {
        int16_t ng[3];
        cross14(nk, su, flex);
        cross14(su, flex, ng);
        if (!drive) { an->axis_n[0] = ng[0]; an->axis_n[1] = ng[1]; an->axis_n[2] = ng[2]; }
        /* ankle: own carried axis, re-read from the foot (always
         * bent about 45 deg, on the negative side); deriving it
         * from the knee axis flipped it when a relaxed leg twisted
         * (measured: ankle read 122 deg past its range) */
        solve_axis_hinge(body, an, ng, 0, chain + 2, 1, -1, drive, n);
    }
}

/* Optional (SB_LIMB_SKIP, off): a limb whose four joints all hold
 * and are clear of their limits is solved once per step instead of
 * every substep. Measured: host 18.8 to 8.7 us/step, but held
 * stances and the attract shovel changed enough to fail tests, so
 * it stays off until standing is less sensitive. */
static int limb_busy(const sb_body *body, int first)
{
    int i;
    for (i = first; i < first + 4; i++) {
        const sb_joint *jt = &body->joints[i];
        if (jt->state != SB_HOLD) return 1;
        /* near a limit, it is watched every substep: a shove can
         * cross a limit within one step (measured: 62 deg) */
        if (jt->ang < jt->ang_min + SB_DEG(6) ||
            jt->ang > jt->ang_max - SB_DEG(6)) return 1;
    }
    return 0;
}

#ifndef SB_LIMB_SKIP
#define SB_LIMB_SKIP 0   /* skipping held limbs between substeps: see limb_busy */
#endif
static void solve_limbs(sb_body *body, int drive, int sub)
{
    int16_t U[3][3] = { { 16384, 0, 0 }, { 0, 16384, 0 }, { 0, 0, 16384 } };
    int16_t P[3][3] = { { 16384, 0, 0 }, { 0, 16384, 0 }, { 0, 0, 16384 } };
    int all = !SB_LIMB_SKIP || !drive || sub == 0;
    int rl = all || limb_busy(body, SB_J_R_GLUTE);
    int ll = all || limb_busy(body, SB_J_L_GLUTE);
    int ra = all || limb_busy(body, SB_J_R_PEC);
    int la = all || limb_busy(body, SB_J_L_PEC);
    if (!(rl | ll | ra | la)) return;
    limb_frames(body, U, P);
    if (rl) solve_leg(body, 0, P, drive);
    if (ll) solve_leg(body, 1, P, drive);
    if (ra) solve_arm(body, 0, U, drive);
    if (la) solve_arm(body, 1, U, drive);
}

static void ground_clamp(sb_body *body)
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &body->points[i];
        fx floor = p->radius;
        if (!p->pinned && (i == SB_R_ANKLE || i == SB_L_ANKLE)) {
            /* Two support regions per foot. The existing toe and a
             * rectangular heel pad under the ankle. Against a flat
             * floor only the lower edge matters: half-width 48/1024
             * units times the vertical component of the Q14 axle.
             * Fade the pad out as the foot turns over. */
            const sb_point *toe = &body->points[i == SB_R_ANKLE ? SB_R_FOOT : SB_L_FOOT];
            fx drop = p->y - toe->y;
            if (drop > 0 && p->y < FX_MILLI(170)) {
                const sb_joint *a = &body->joints[i == SB_R_ANKLE ? SB_J_R_ANKLE : SB_J_L_ANKLE];
                fx heel = FX_MILLI(118) + (mul16((int16_t)fx_abs(a->axis_n[1]), 48) >> 8);
                if (floor + drop < heel) heel = floor + drop;
                floor = heel;
            }
        }
        if (p->y < floor) {
            fx pen = floor - p->y;
            if (pen > p->ground_load) p->ground_load = pen;
            p->y = floor;
            p->contact = 1;
        }
    }
}

/* Enforce the knee side on the final geometry, including hold and
 * relax. The hip line and hip-to-ankle chord span the straight-leg
 * plane. Its front normal turns with the pelvis, even upside down.
 * Project only a violating knee; leave the foot and ankle alone. */
static void knee_stop(sb_body *body, int joint, const int16_t lateral[3])
{
    sb_joint *jt = &body->joints[joint];
    sb_point *p = &body->points[jt->j];
    int16_t chord[3], thigh[3], normal[3], u[3], depth;
    fx dx, dy, dz;
    if (p->pinned) return;
    delta12(body, jt->a, jt->b, chord);
    delta12(body, jt->a, jt->j, thigh);
    cross14(lateral, chord, normal);
    if (mul16(normal[0], thigh[0]) + mul16(normal[1], thigh[1]) +
        mul16(normal[2], thigh[2]) >= 0 || !unit14(normal, u)) return;
    depth = (int16_t)-dot14(u, thigh);
    if (depth <= 0) return;
    dx = mul16(u[0], depth) >> 10;
    dy = mul16(u[1], depth) >> 10;
    dz = mul16(u[2], depth) >> 10;
    p->x += dx; p->y += dy; p->z += dz;
    /* A large correction (>10 mm in Q12) repairs the pose without
     * converting the entire displacement into takeoff velocity. */
    if (depth > 40) {
        if (jt->stress < 255 && jt->ang >= jt->ang_min - SB_DEG(3))
            jt->stress++;
        p->px += dx; p->py += dy; p->pz += dz;
    }
    if (p->y < p->radius) p->y = p->radius;
}

/* The hinge pass shifts previous positions too, so use the actual
 * pre-integration footprint for static friction. Allow a small gap
 * (roughly two 8.8 solver quanta) only during a supported stance.
 * Never change vertical motion or capture an airborne body. */
static void grip_foot(sb_point *p, fx x, fx z, int supported, int active)
{
    fx limit = p->radius + (active ? FX_MILLI(1) : FX_MILLI(7));
    if (p->pinned || (!supported && !p->contact) ||
        p->y > limit || p->py > limit) return;

    /* About 7.8 mm in Q16 at rest. Release earlier when pushing
     * through the knee or spreading the legs. */
    if (fx_abs(p->x - x) + fx_abs(p->z - z) <= (active ? FX_MILLI(5) : 510) + p->ground_load) {
        p->x = p->px = x;
        p->z = p->pz = z;
    }
}

static int body_substep(sb_body *body, int sub, int holding)
{
    int i, pass, touched = 0;
    sb_point *r = &body->points[SB_R_FOOT];
    sb_point *l = &body->points[SB_L_FOOT];
    fx rx = r->x, rz = r->z, lx = l->x, lz = l->z;
    int supported = r->y <= r->radius || l->y <= l->radius;
    /* Round once per substep. Truncating -178/36 to -4 loses
     * 19 percent of gravity in the ROM's six-substep solver. */
    int n = body->substeps * body->substeps;
    const fx g_sub = (body->gravity_step + (body->gravity_step < 0 ? -n/2 : n/2)) / n;

    /* Dissipate solver chatter in a supported, fully braced stance.
     * Keep normal 31/32 damping during moves and free flight. */
    int shift = holding && (supported || body->points[SB_R_ANKLE].contact ||
                body->points[SB_L_ANKLE].contact || body->points[SB_PELVIS].contact ||
                body->points[SB_CHEST].contact || body->points[SB_HEAD].contact) ? 2 : 5;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &body->points[i];
        fx vx, vy, vz;
        p->contact = 0;
        p->ground_load = 0;
        if (p->pinned) {
            p->px = p->x; p->py = p->y; p->pz = p->z;
            continue;
        }
        vx = (fx)((p->x - p->px) - ((p->x - p->px) >> shift));
        vy = (fx)((p->y - p->py) - ((p->y - p->py) >> shift));
        vz = (fx)((p->z - p->pz) - ((p->z - p->pz) >> shift));
        p->px = p->x; p->py = p->y; p->pz = p->z;
        p->x += vx;
        p->y += vy + g_sub;
        p->z += vz;
    }

    /* Relaxation passes: bones, joint muscles/limits, ground. */
    for (pass = 0; pass < body->iterations; pass++) {
        for (i = 0; i < body->constraint_count; i++) {
            const sb_constraint *c = &body->constraints[i];
            /* Let the abs shorten the chest-to-pelvis diagonal
             * without removing the torso's structural support. */
            fx stiff = c->stiffness;
            if (c->a == SB_CHEST && c->b == SB_PELVIS && DRIVEN(&body->joints[SB_J_ABS]))
                stiff = FX_MILLI(800);
            solve_distance(body, c->a, c->b, c->rest, stiff,
                               c->share_a, 0);
        }
        for (i = 0; i < SB_JOINT_COUNT; i++) {
            const sb_joint *jt = &body->joints[i];
            /* V16 hybrid: a held limb joint is the v4 strut, the
             * a..b distance captured at hold time, a pure internal
             * force that keeps a standing body rigid. Angle servos
             * for hold were tried and form loops through the torso
             * braces and planted feet (measured: hold-all fell in
             * under a second in every tuning). Contract and extend
             * are the angle motors; limits and planes stay angle
             * based in every state. */
            if (jt->kind != SB_JK_DIST && jt->state != SB_HOLD) continue;
            /* A strut cannot tell bent from bent backward (same
             * length): past a limit it would hold the mirror pose,
             * so it lets go until the limit has brought the joint
             * back (measured: shoved knees held 28 deg backward). */
            if (jt->kind != SB_JK_DIST &&
                (jt->ang < jt->ang_min - SB_DEG(3) ||
                 jt->ang > jt->ang_max + SB_DEG(3))) continue;
            if (jt->state != SB_RELAX) {
                /* Angle actuator: distance muscle for bend amount.
                 * Bend plane is solve_hinge_plane below. */
                solve_distance(body, jt->a, jt->b, jt->dist_target,
                               jt->strength, jt->share_a,
                               jt->state == SB_HOLD ? 3 : 4);
            } else {
                /* Relaxed: only enforce angle limits. */
                fx d = sb_point_distance(body, jt->a, jt->b);
                if (d < jt->dist_min)
                    solve_distance(body, jt->a, jt->b, jt->dist_min,
                                   FX_ONE / 2, jt->share_a, 4);
                else if (d > jt->dist_max)
                    solve_distance(body, jt->a, jt->b, jt->dist_max,
                                   FX_ONE / 2, jt->share_a, 4);
            }
        }
        solve_limbs(body, 1, sub);
        ground_clamp(body);
    }

    /* Bend planes once per substep, after distance relaxation:
     * direction projection, not another relaxation fighter.
     * Alternate-substep planes were tried in v6 to recover ROM
     * physics rate and failed direction tests (elbow plane
     * deviation 15 to 17 deg, glute forward travel), so planes
     * stay every substep and the rate is recovered in
     * solve_distance instead. */
    (void)sub;
    for (i = 0; i < SB_JOINT_COUNT; i++) {
        const sb_joint *jt = &body->joints[i];
        /* held shoulder/pec and hip/glute: two struts leave the
         * elbow or knee free on a circle, the v4 plane fixes it */
        if (jt->kind == SB_JK_DIST || jt->state == SB_HOLD)
            solve_hinge_plane(body, jt);
    }


    /* Posture assist, v12 reduced to 1/512 per substep (was
     * 1/128): a quarter of the old balance crutch. Full removal
     * was measured and the hold-all body falls by 600 steps
     * (head 0.34), it is an inverted pendulum with point feet
     * and no ankle torque model. At 1/512 standing comes mostly
     * from hold motors and planted-foot friction, this only
     * counters slow balance drift while grounded. */
    if (body->points[SB_R_FOOT].contact || body->points[SB_L_FOOT].contact ||
        body->points[SB_R_ANKLE].contact || body->points[SB_L_ANKLE].contact) {
        static const uint8_t upper[3] = { SB_CHEST, SB_NECK, SB_HEAD };
        int u;
        for (u = 0; u < 3; u++) {
            sb_point *p = &body->points[upper[u]];
            if (p->pinned) continue;
            p->x += (body->points[SB_PELVIS].x - p->x) >> 9;
            p->z += (body->points[SB_PELVIS].z - p->z) >> 9;
        }
    }

    /* Self-collision lite: limb points stay out of torso spheres.
     * Min-distance only, few pairs, prevents arms and knees
     * passing through chest/pelvis/head into impossible poses. */
    {
        static const uint8_t limb_pts[8] = {
            SB_R_ELBOW, SB_R_HAND, SB_L_ELBOW, SB_L_HAND,
            SB_R_KNEE, SB_L_KNEE, SB_R_FOOT, SB_L_FOOT
        };
        static const uint8_t torso_pts[3] = { SB_HEAD, SB_CHEST, SB_PELVIS };
        int a, b2;
        for (a = 0; a < 8; a++)
            for (b2 = 0; b2 < 3; b2++) {
                sb_point *p = &body->points[limb_pts[a]];
                sb_point *t = &body->points[torso_pts[b2]];
                fx min_d = p->radius + t->radius;
                int16_t dx = (int16_t)((p->x - t->x) >> 8);
                int16_t dy = (int16_t)((p->y - t->y) >> 8);
                int16_t dz = (int16_t)((p->z - t->z) >> 8);
                int16_t md8 = (int16_t)(min_d >> 8);
                int32_t d2 = mul16(dx, dx) + mul16(dy, dy) + mul16(dz, dz);
                if (d2 < mul16(md8, md8) && d2 > 0)
                    solve_distance(body, limb_pts[a], torso_pts[b2],
                                   min_d, FX_ONE / 2, FX_ONE * 3 / 4, 0);
            }
    }

    {
        int16_t lateral[3];
        delta12(body, SB_R_HIP, SB_L_HIP, lateral);
        knee_stop(body, SB_J_R_KNEE, lateral);
        knee_stop(body, SB_J_L_KNEE, lateral);
    }
    grip_foot(r, rx, rz, supported,
              DRIVEN(&body->joints[SB_J_R_KNEE]) ||
              DRIVEN(&body->joints[SB_J_R_GLUTE]));
    grip_foot(l, lx, lz, supported,
              DRIVEN(&body->joints[SB_J_L_KNEE]) ||
              DRIVEN(&body->joints[SB_J_L_GLUTE]));

    /* Sliding and other contacts: cancel downward velocity and
     * reduce tangential speed by the penetration-based friction
     * budget. Feet and ankles get 8 mm total base grip. */
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &body->points[i];
        if (p->contact && !p->pinned) {
            touched = 1;
            if (p->py > p->y) p->py = p->y;
            {
                fx vx = p->x - p->px, vz = p->z - p->pz;
                fx cap = FX_MILLI(2) + p->ground_load;
                if (i==SB_R_FOOT||i==SB_L_FOOT||i==SB_R_ANKLE||i==SB_L_ANKLE) cap += FX_MILLI(6);
                fx sp = fx_abs(vx) + fx_abs(vz);
                if (sp <= cap) { p->px = p->x; p->pz = p->z; }
                else { p->px += fx_div(fx_mul(vx,cap),sp); p->pz += fx_div(fx_mul(vz,cap),sp); }
            }
        }
    }
    return touched;
}


void (*sb_substep_hook)(void);

/* ------------------------------------------------------------------ */
/* Planning preview: where one driven joint ends the turn            */
/* ------------------------------------------------------------------ */

/* sin of an angle in Q12 radians, Q12 result, 16-bit mul only. */
static int16_t sin_q12(int16_t a)
{
    int32_t x = a, x2, t;
    if (x > 6434) x = 12868 - x;
    else if (x < -6434) x = -12868 - x;
    x2 = mul16((int16_t)x, (int16_t)x) >> 12;
    t = 4096 - (mul16((int16_t)x2, 98) >> 12);                /* 1/42 */
    t = 4096 - (mul16((int16_t)(mul16((int16_t)x2, (int16_t)t) >> 12), 205) >> 12); /* 1/20 */
    t = 4096 - (mul16((int16_t)(mul16((int16_t)x2, (int16_t)t) >> 12), 683) >> 12); /* 1/6 */
    return (int16_t)(mul16((int16_t)x, (int16_t)t) >> 12);
}

int sb_preview_pose(const sb_body *body, int joint, fx out[][3])
{
    const sb_joint *jt = &body->joints[joint];
    int16_t U[3][3], P[3][3], n[3], hphi[3], sg[3], c[3], out_v[3], nu[3];
    int16_t goal, delta, lim, s, omc;
    uint8_t chain[3];
    int nchain = 0, pivot = jt->j, left = joint >= SB_J_L_PEC && joint <= SB_J_L_WRIST;
    int i, k;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        out[i][0] = body->points[i].x; out[i][1] = body->points[i].y;
        out[i][2] = body->points[i].z;
    }
    if (jt->kind == SB_JK_DIST || jt->settled) return 0;
    if (jt->state == SB_CONTRACT) goal = jt->ang_contract;
    else if (jt->state == SB_EXTEND) goal = jt->ang_extend;
    else return 0;
    lim = (int16_t)(jt->ang_rate * 5);                       /* TURN_STEPS */
    delta = (int16_t)(goal - jt->ang);
    if (delta > lim) delta = lim;
    if (delta < -lim) delta = -lim;
    if (!delta) return 0;
    limb_frames(body, U, P);
    switch (joint) {
    case SB_J_R_PEC: case SB_J_L_PEC: case SB_J_R_SHOULDER: case SB_J_L_SHOULDER: {
        const sb_joint *el = &body->joints[left ? SB_J_L_ELBOW : SB_J_R_ELBOW];
        const sb_joint *wr = &body->joints[left ? SB_J_L_WRIST : SB_J_R_WRIST];
        const sb_joint *pec = &body->joints[left ? SB_J_L_PEC : SB_J_R_PEC];
        chain[0] = el->j; chain[1] = wr->j; chain[2] = wr->b; nchain = 3;
        for (i = 0; i < 3; i++) out_v[i] = left ? U[2][i] : (int16_t)-U[2][i];
        if (jt->kind == SB_JK_PEC) {
            for (i = 0; i < 3; i++) n[i] = left ? U[1][i] : (int16_t)-U[1][i];
        } else {
            for (i = 0; i < 3; i++)
                hphi[i] = rsh_round(mul16(pec->dir_c, out_v[i]) + mul16(pec->dir_s, U[0][i]), 14);
            cross14(hphi, U[1], n);
        }
        break; }
    case SB_J_R_GLUTE: case SB_J_L_GLUTE: case SB_J_R_HIP: case SB_J_L_HIP: {
        const sb_joint *kn = &body->joints[(joint >= SB_J_L_GLUTE) ? SB_J_L_KNEE : SB_J_R_KNEE];
        const sb_joint *an = &body->joints[(joint >= SB_J_L_GLUTE) ? SB_J_L_ANKLE : SB_J_R_ANKLE];
        const sb_joint *hp = &body->joints[(joint >= SB_J_L_GLUTE) ? SB_J_L_HIP : SB_J_R_HIP];
        int lft = joint >= SB_J_L_GLUTE;
        chain[0] = kn->j; chain[1] = an->j; chain[2] = an->b; nchain = 3;
        for (i = 0; i < 3; i++) {
            out_v[i] = lft ? P[2][i] : (int16_t)-P[2][i];
            nu[i] = (int16_t)-P[1][i];
        }
        if (jt->kind == SB_JK_HIP) cross14(nu, P[0], n);
        else {
            for (i = 0; i < 3; i++)
                sg[i] = rsh_round(mul16(hp->dir_c, nu[i]) + mul16(hp->dir_s, P[0][i]), 14);
            cross14(sg, out_v, n);
        }
        break; }
    default: {                                   /* hinges */
        const sb_joint *nx = 0;
        chain[0] = jt->b; nchain = 1;
        if (joint == SB_J_R_ELBOW || joint == SB_J_L_ELBOW) nx = &body->joints[joint + 1];
        else if (joint == SB_J_R_KNEE || joint == SB_J_L_KNEE) nx = &body->joints[joint + 1];
        if (nx) { chain[1] = nx->b; nchain = 2; }
        for (i = 0; i < 3; i++) n[i] = jt->axis_n[i];
        break; }
    }
    (void)c;
    s = sin_q12(delta);
    omc = (int16_t)(4096 - sin_q12((int16_t)(delta + 6434)));
    for (i = 0; i < nchain; i++) {
        int16_t v[3], w[3], nv;
        delta12(body, pivot, chain[i], v);
        cross14(n, v, w);
        nv = dot14(n, v);
        for (k = 0; k < 3; k++) {
            int16_t sec = (int16_t)(rsh_round(mul16(n[k], nv), 14) - v[k]);
            out[chain[i]][k] += (fx)((mul16(w[k], s) + mul16(sec, omc)) >> 8);
        }
    }
    return 1;
}

/* A completed hip or abs stroke braces the torso against the floor.
 * Project small net horizontal creep out of the whole assembly rather
 * than distorting individual links. A common translation preserves
 * lengths and angles. Also remove its average Verlet velocity so the
 * next substep does not simply recover the drift. */
static void brace_friction(sb_body *body, const fx *x0, const fx *z0)
{
    int i;
    int32_t dx = 0, dz = 0;
    int16_t mass = 0;
    fx x, z, px, pz;
    for (i = 0; i < SB_POINT_COUNT; ++i) {
        const sb_point *p = &body->points[i];
        x = p->x - x0[i];
        z = p->z - z0[i];
        /* Outside signed 16-bit multiply range: leave impacts alone. */
        if (x < -32767 || x > 32767 || z < -32767 || z > 32767) return;
        dx += mul16((int16_t)x, mass8(i));
        dz += mul16((int16_t)z, mass8(i));
        mass += mass8(i);
    }
    x = div32_16(dx, mass);
    z = div32_16(dz, mass);
    if (fx_abs(x) + fx_abs(z) > FX_MILLI(20)) return;
    px = x - x / body->substeps;
    pz = z - z / body->substeps;
    for (i = 0; i < SB_POINT_COUNT; ++i) {
        sb_point *p = &body->points[i];
        p->x -= x; p->px -= px;
        p->z -= z; p->pz -= pz;
    }
}

void sb_body_step(sb_body *body)
{
    int i, sub;
    int holding = 1;
    fx x0[SB_POINT_COUNT], z0[SB_POINT_COUNT];
    int passive = 0, touched = 0;
    /* Muscle targets travel toward contract/extend goals. */
    for (i = 0; i < SB_JOINT_COUNT; i++) {
        sb_joint *jt = &body->joints[i];
        /* End a hip or abs stroke when its target finishes travelling.
         * Capture the reachable pose once, even under load. Keep the
         * user's command for HUD, replay and repeated input, but solve
         * it as a passive hold until the command changes. */
        if (jt->settled) jt->state = SB_HOLD;
        else if (DRIVEN(jt) &&
                 ((jt->kind == SB_JK_HIP && jt->ang_target ==
                   (jt->state == SB_EXTEND ? jt->ang_extend : jt->ang_contract)) ||
                  (i == SB_J_ABS && jt->dist_target ==
                   (jt->state == SB_EXTEND ? jt->dist_extend : jt->dist_contract)))) {
            uint8_t command = jt->state;
            sb_body_set_joint_state(body, i, SB_HOLD);
            jt->settled = command;
        }
        if (jt->kind != SB_JK_DIST) {
            int16_t goal;
            if (jt->state == SB_CONTRACT) goal = jt->ang_contract;
            else if (jt->state == SB_EXTEND) goal = jt->ang_extend;
            else continue;
            if (jt->ang_target < goal) {
                jt->ang_target = (int16_t)(jt->ang_target + jt->ang_rate);
                if (jt->ang_target > goal) jt->ang_target = goal;
            } else if (jt->ang_target > goal) {
                jt->ang_target = (int16_t)(jt->ang_target - jt->ang_rate);
                if (jt->ang_target < goal) jt->ang_target = goal;
            }
            continue;
        }
        if (jt->state == SB_CONTRACT) {
            if (jt->dist_target < jt->dist_contract) {
                jt->dist_target += jt->rate;
                if (jt->dist_target > jt->dist_contract)
                    jt->dist_target = jt->dist_contract;
            } else if (jt->dist_target > jt->dist_contract) {
                jt->dist_target -= jt->rate;
                if (jt->dist_target < jt->dist_contract)
                    jt->dist_target = jt->dist_contract;
            }
        } else if (jt->state == SB_EXTEND) {
            if (jt->dist_target < jt->dist_extend) {
                jt->dist_target += jt->rate;
                if (jt->dist_target > jt->dist_extend)
                    jt->dist_target = jt->dist_extend;
            } else if (jt->dist_target > jt->dist_extend) {
                jt->dist_target -= jt->rate;
                if (jt->dist_target < jt->dist_extend)
                    jt->dist_target = jt->dist_extend;
            }
        }
    }

    /* Body frame once per step, hinge axes for all substeps.
     * Per-substep recompute measured physics 8 to 6 pair-steps/s
     * in ROM; torso orientation changes little within one step,
     * and direction tests are unchanged at this rate. */
    compute_frame(body);
    /* Paired joints (shoulder/pec, hip/glute): while one is driven,
     * the partner must not fight it. The partner's plane offset
     * tracks the current child position, and a held partner's
     * distance target tracks too, so hold keeps its own angle
     * while the partner moves the limb in the other plane. Without
     * this, two firm planes intersect in a vertical line and lock
     * the limb, and each muscle undoes the other's travel. */
    for (i = 0; i < SB_JOINT_COUNT; i++) {
        const sb_joint *jt = &body->joints[i];
        sb_joint *partner;
        const fx *axis;
        const sb_point *j, *b;
        if (jt->pair < 0) continue;
        if (jt->state != SB_CONTRACT && jt->state != SB_EXTEND) continue;
        partner = &body->joints[(int)jt->pair];
        axis = (partner->axis == SB_AXIS_FWD) ? body->frame_fwd
                                              : body->frame_lat;
        j = &body->points[partner->j];
        b = &body->points[partner->b];
        partner->plane_offset8 = (int16_t)(dot3(axis,
                                b->x - j->x, b->y - j->y, b->z - j->z) >> 8);
        if (partner->state == SB_HOLD)
            partner->dist_target = sb_point_distance(body, partner->a,
                                                     partner->b);
    }
    /* V16: the same for held joints further down a limb whose
     * upper joint is driven. A held elbow keeps its v4 plane at a
     * fixed offset in the torso frame, so a pec swinging the arm
     * forward dragged the forearm against it (measured: T-pose
     * noobclap hands ended 0.98 apart, behind the body). The plane
     * follows the limb; the strut still holds the elbow angle. */
    {
        static const int8_t below[SB_JOINT_COUNT][2] = {
            { -1, -1 }, { -1, -1 },
            { SB_J_R_ELBOW, SB_J_R_WRIST }, { SB_J_R_ELBOW, SB_J_R_WRIST },
            { SB_J_R_WRIST, -1 }, { -1, -1 },
            { SB_J_L_ELBOW, SB_J_L_WRIST }, { SB_J_L_ELBOW, SB_J_L_WRIST },
            { SB_J_L_WRIST, -1 }, { -1, -1 },
            { SB_J_R_KNEE, SB_J_R_ANKLE }, { SB_J_R_KNEE, SB_J_R_ANKLE },
            { SB_J_R_ANKLE, -1 }, { -1, -1 },
            { SB_J_L_KNEE, SB_J_L_ANKLE }, { SB_J_L_KNEE, SB_J_L_ANKLE },
            { SB_J_L_ANKLE, -1 }, { -1, -1 }
        };
        int k;
        for (i = 0; i < SB_JOINT_COUNT; i++) {
            if (body->joints[i].state != SB_CONTRACT &&
                body->joints[i].state != SB_EXTEND) continue;
            for (k = 0; k < 2; k++) {
                sb_joint *h;
                const fx *axis;
                const sb_point *j, *b;
                if (below[i][k] < 0) continue;
                h = &body->joints[(int)below[i][k]];
                if (h->state != SB_HOLD) continue;
                axis = (h->axis == SB_AXIS_FWD) ? body->frame_fwd
                                                : body->frame_lat;
                j = &body->points[h->j];
                b = &body->points[h->b];
                h->plane_offset8 = (int16_t)(dot3(axis,
                                b->x - j->x, b->y - j->y, b->z - j->z) >> 8);
            }
        }
    }
    for (i = 0; i < SB_JOINT_COUNT; i++) {
        if (body->joints[i].state != SB_HOLD) {
            holding = 0;
            break;
        }
    }
    if (holding && (body->joints[SB_J_ABS].settled ||
                    body->joints[SB_J_R_HIP].settled || body->joints[SB_J_L_HIP].settled)) {
        passive = 1;
        for (i = 0; i < SB_POINT_COUNT; i++) {
            const sb_point *p = &body->points[i];
            if (p->pinned) { passive = 0; break; }
            x0[i] = p->x; z0[i] = p->z;
        }
    }
    for (sub = 0; sub < body->substeps; sub++) {
        touched |= body_substep(body, sub, holding);
        if (sb_substep_hook)
            sb_substep_hook();
    }
    for (i = 0; i < SB_JOINT_COUNT; ++i) {
        sb_joint *jt = &body->joints[i];
        if (jt->settled) jt->state = jt->settled;
    }
    if (passive && touched) brace_friction(body, x0, z0);
    body->step_count++;
}

/* ------------------------------------------------------------------ */
/* Hash                                                               */
/* ------------------------------------------------------------------ */

static uint32_t fnv1a_word(uint32_t hash, uint32_t word)
{
    int i;
    for (i = 0; i < 4; i++) {
        hash ^= (word >> (i * 8)) & 0xFFu;
        hash *= 16777619u;
    }
    return hash;
}

uint32_t sb_body_hash(const sb_body *body)
{
    uint32_t hash = 2166136261u;
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        const sb_point *p = &body->points[i];
        hash = fnv1a_word(hash, (uint32_t)p->x);
        hash = fnv1a_word(hash, (uint32_t)p->y);
        hash = fnv1a_word(hash, (uint32_t)p->z);
        hash = fnv1a_word(hash, (uint32_t)p->px);
        hash = fnv1a_word(hash, (uint32_t)p->py);
        hash = fnv1a_word(hash, (uint32_t)p->pz);
    }
    return hash;
}
#endif
