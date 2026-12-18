/*
 * SegaBash physics core: fixed-point Verlet ragdoll.
 * Integer math only. See physics.h for format and axes.
 */
#include "physics.h"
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
    return (int32_t)a * b;
}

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
    /* Include the low byte product so rounding is exact. */
    return (fx)(mul16((int16_t)ah, (int16_t)bh) +
                (((cross << 8) + mul16((int16_t)(a & 255), (int16_t)(b & 255)) + 32768) >> 16));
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
        return (fx)(div32_16(a, b16) << 8);
    }
    if (a <= FX_FROM_INT(4) && a >= -FX_FROM_INT(4) &&
        b <= -FX_MILLI(20) && b >= -FX_FROM_INT(4) &&
        a <= -b * 8 && a >= b * 8) {
        int16_t b16 = (int16_t)(b >> 8);
        return (fx)(div32_16(a, b16) << 8);
    }
    return (fx)(((int64_t)a << 16) / (int64_t)b);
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
static const int16_t radius_milli[SB_POINT_COUNT] = {
    119, 63, 90, 80, 100,
    119, 81, 56, 69,
    119, 81, 56, 69,
    113, 94, 90, 66,
    113, 94, 90, 66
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
    out[0] = (fx)(div32_16((int32_t)x << 8, len) << 8);
    out[1] = (fx)(div32_16((int32_t)y << 8, len) << 8);
    out[2] = (fx)(div32_16((int32_t)z << 8, len) << 8);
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
    }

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
    diff = (int16_t)div32_16(((int32_t)dist - (target >> 8)) << 8, dist);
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
        b->x -= (fx)cx << 8; b->y -= (fx)cy << 8; b->z -= (fx)cz << 8;
    } else {
        a->x += (fx)cx << 8; a->y += (fx)cy << 8; a->z += (fx)cz << 8;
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
        ax = (int16_t)(axis[0] >> 8);
        ay = (int16_t)(axis[1] >> 8);
        az = (int16_t)(axis[2] >> 8);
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
     * Half share in fx is correction8 << 7. */
    if (!b->pinned && !j->pinned) {
        fx bx = (fx)cx << 7, by = (fx)cy << 7, bz = (fx)cz << 7;
        b->x -= bx; b->y -= by; b->z -= bz;
        b->px -= bx; b->py -= by; b->pz -= bz;
        j->x += bx; j->y += by; j->z += bz;
        j->px += bx; j->py += by; j->pz += bz;
    } else if (!b->pinned) {
        fx bx = (fx)cx << 8, by = (fx)cy << 8, bz = (fx)cz << 8;
        b->x -= bx; b->y -= by; b->z -= bz;
        b->px -= bx; b->py -= by; b->pz -= bz;
    } else {
        fx bx = (fx)cx << 8, by = (fx)cy << 8, bz = (fx)cz << 8;
        j->x += bx; j->y += by; j->z += bz;
        j->px += bx; j->py += by; j->pz += bz;
    }
}

static void ground_clamp(sb_body *body)
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &body->points[i];
        if (p->y < p->radius) {
            fx pen = p->radius - p->y;
            if (pen > p->ground_load) p->ground_load = pen;
            p->y = p->radius;
            p->contact = 1;
        }
    }
}

/* The hinge pass shifts previous positions too, so use the actual
 * pre-integration footprint for static friction. Allow a small gap
 * (roughly two 8.8 solver quanta) only during a supported stance.
 * Never change vertical motion or capture an airborne body. */
static void grip_foot(sb_point *p, fx x, fx z, int supported)
{
    fx limit = p->radius + FX_MILLI(7);
    if (p->pinned || (!supported && !p->contact) ||
        p->y > limit || p->py > limit) return;

    if (fx_abs(p->x - x) + fx_abs(p->z - z) <= FX_MILLI(8) + p->ground_load) {
        p->x = p->px = x;
        p->z = p->pz = z;
    }
}

static void body_substep(sb_body *body, int sub)
{
    int i, pass;
    sb_point *r = &body->points[SB_R_FOOT];
    sb_point *l = &body->points[SB_L_FOOT];
    fx rx = r->x, rz = r->z, lx = l->x, lz = l->z;
    int supported = r->y <= r->radius || l->y <= l->radius;
    /* Round once per substep. Truncating -178/36 to -4 loses
     * 19 percent of gravity in the ROM's six-substep solver. */
    int n = body->substeps * body->substeps;
    fx gravity = (body->gravity_step + (body->gravity_step < 0 ? -n/2 : n/2)) / n;

    /* Verlet integrate, damping 31/32 per substep. Comment in
     * v11 claimed 255/256, code shifted by 5. Reducing damping
     * (63/64, 127/128, velocity-dependent) was measured in v12
     * and reverted: solver correction energy then walks the
     * standing body metres sideways. Feel gains came from
     * mass, friction and motor caps instead. */
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &body->points[i];
        fx vx, vy, vz;
        p->contact = 0;
        p->ground_load = 0;
        if (p->pinned) {
            p->px = p->x; p->py = p->y; p->pz = p->z;
            continue;
        }
        vx = (fx)((p->x - p->px) - ((p->x - p->px) >> 5));
        vy = (fx)((p->y - p->py) - ((p->y - p->py) >> 5));
        vz = (fx)((p->z - p->pz) - ((p->z - p->pz) >> 5));
        p->px = p->x; p->py = p->y; p->pz = p->z;
        p->x += vx;
        p->y += vy + gravity;
        p->z += vz;
    }

    /* Relaxation passes: bones, joint muscles/limits, ground. */
    for (pass = 0; pass < body->iterations; pass++) {
        for (i = 0; i < body->constraint_count; i++) {
            const sb_constraint *c = &body->constraints[i];
            solve_distance(body, c->a, c->b, c->rest, c->stiffness,
                               c->share_a, 0);
        }
        for (i = 0; i < SB_JOINT_COUNT; i++) {
            const sb_joint *jt = &body->joints[i];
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
    for (i = 0; i < SB_JOINT_COUNT; i++)
        solve_hinge_plane(body, &body->joints[i]);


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

    grip_foot(r, rx, rz, supported);
    grip_foot(l, lx, lz, supported);

    /* Sliding and other contacts: cancel downward velocity and
     * reduce tangential speed by the penetration-based friction
     * budget. Feet and ankles get 8 mm total base grip. */
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &body->points[i];
        if (p->contact && !p->pinned) {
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

}


void (*sb_substep_hook)(void);

void sb_body_step(sb_body *body)
{
    int i, sub;
    /* Muscle targets travel toward contract/extend goals. */
    for (i = 0; i < SB_JOINT_COUNT; i++) {
        sb_joint *jt = &body->joints[i];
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
    for (sub = 0; sub < body->substeps; sub++) {
        body_substep(body, sub);
        if (sb_substep_hook)
            sb_substep_hook();
    }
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
