/*
 * SegaBash physics core.
 *
 * Platform-clean fixed-point Verlet ragdoll. No floats, no malloc, no
 * platform headers beyond stdint (SGDK types.h in ROM builds),
 * so this file should compile unchanged
 * on the host (gcc -std=c99) and under SGDK m68k gcc later.
 *
 * Number format: fx is signed 16.16 fixed point in int32_t.
 *   Range about +-32767 units, resolution 1/65536 unit.
 *   1 unit is roughly 1 metre; a fighter stands about 1.8 units tall.
 * Why 16.16 and not 8.8: gravity displacement per 1/60 s step is
 * g*dt*dt = 0.0027 units, which is 0.7 of an 8.8 quantum and would
 * quantise badly. In 16.16 it is about 178 quanta. The cost is 64-bit
 * intermediates inside fx_mul/fx_div/fx_sqrt only; on the 68000 those
 * are library calls, acceptable for turn precompute, and the first
 * optimisation target if profiling says otherwise (see host/README.md).
 *
 * Axes: X forward (toward opponent), Y up, Z lateral (fighter's left).
 * Ground plane is y = 0. Fixed step: 1/60 s, baked into constants.
 */
#ifndef SEGABASH_PHYSICS_H
#define SEGABASH_PHYSICS_H

#ifdef SGDK_GCC
#include "types.h"   /* SGDK types; stdint.h is not usable in that build */
#else
#include <stdint.h>
#endif

typedef int32_t fx;
#define FX_ONE      ((fx)65536)
/* Signed inputs in [-32768, 32767] keep both products in range. */
#define FX_FROM_INT(i) ((fx)(i) * FX_ONE)
/* Compile-time fx from a decimal given as thousandths: FX_MILLI(1500) = 1.5 */
#define FX_MILLI(m) ((fx)(((m) * 65536) / 1000))

/* Results must fit fx. fx_abs requires a != INT32_MIN. */
fx fx_mul(fx a, fx b);
fx fx_div(fx a, fx b);          /* b == 0 returns 0 */
fx fx_sqrt(fx a);               /* a <= 0 returns 0 */
fx fx_abs(fx a);

/* ------------------------------------------------------------------ */
/* Body layout: 21 points.                                            */
/* ------------------------------------------------------------------ */
enum {
    SB_HEAD = 0,
    SB_NECK,
    SB_CHEST,
    SB_LUMBAR,
    SB_PELVIS,
    SB_R_SHOULDER, SB_R_ELBOW, SB_R_WRIST, SB_R_HAND,
    SB_L_SHOULDER, SB_L_ELBOW, SB_L_WRIST, SB_L_HAND,
    SB_R_HIP, SB_R_KNEE, SB_R_ANKLE, SB_R_FOOT,
    SB_L_HIP, SB_L_KNEE, SB_L_ANKLE, SB_L_FOOT,
    SB_POINT_COUNT
};

/* Joints with a state, 18 of Toribash's 20 (chest and lumbar
 * torso rotation missing). Sagittal joints hinge on the body
 * lateral axis: knees, elbows, ankles and wrists bend in the
 * sagittal plane, hips and shoulders raise and lower in the
 * sagittal plane, neck and abs lean forward and back. Pec and
 * glute joints hinge on the body facing axis and move the limb
 * in the frontal plane: pec contract adducts the arm across the
 * chest, extend abducts it out to the side; glute does the same
 * for the leg. Shoulder/pec and hip/glute are pairs sharing one
 * child segment, two degrees of freedom at one ball joint. */
enum {
    SB_J_NECK = 0,
    SB_J_ABS,
    SB_J_R_PEC, SB_J_R_SHOULDER, SB_J_R_ELBOW, SB_J_R_WRIST,
    SB_J_L_PEC, SB_J_L_SHOULDER, SB_J_L_ELBOW, SB_J_L_WRIST,
    SB_J_R_GLUTE, SB_J_R_HIP, SB_J_R_KNEE, SB_J_R_ANKLE,
    SB_J_L_GLUTE, SB_J_L_HIP, SB_J_L_KNEE, SB_J_L_ANKLE,
    SB_JOINT_COUNT
};

/* Hinge axis choice per joint, table-driven in physics.c. */
enum {
    SB_AXIS_LAT = 0,   /* body lateral: sagittal bend plane */
    SB_AXIS_FWD = 1    /* body facing: frontal bend plane */
};

/* V16 joint kinds. Neck and abs keep the v4 distance muscle plus
 * bend plane. Limb joints are Toribash hinges on signed angles:
 * pec then shoulder is a gimbal on the chest frame (pec swings the
 * arm forward/back about chest up, shoulder raises/lowers it about
 * the pec-rotated forward axis), glute then hip the same on the
 * pelvis frame (glute abducts about pelvis forward, hip raises the
 * leg about the glute-rotated lateral axis). Elbow, wrist, knee and
 * ankle are single hinges whose axis is carried by the parent
 * segment, so an elbow folds the forearm forward from a T-pose like
 * Toribash, wherever the arm points. Angles have hard limits in
 * every state: a joint never bends past them, backward included. */
enum {
    SB_JK_DIST = 0,
    SB_JK_HINGE,
    SB_JK_PEC,
    SB_JK_SHOULDER,
    SB_JK_GLUTE,
    SB_JK_HIP
};

/* Angles are int16 radians Q12: 4096 = 1 rad, pi = 12868. */
/* 4096 * pi / 180 = 71.4887; kept in 32 bits (68000 long is 32
 * bits: the pi-in-millionths form overflowed in the ROM build) */
#define SB_DEG(d) ((int16_t)(((int32_t)(d) * 71489L) / 1000L))

enum {
    SB_RELAX = 0,
    SB_HOLD,
    SB_CONTRACT,
    SB_EXTEND
};

#define SB_MAX_CONSTRAINTS 64

#ifdef SGDK_GCC
/* The ROM solves bodies with boxes.c alone. It keeps what that and the
 * drawing read, 572 bytes instead of 3,262, so that two bodies and their
 * background copies fit in RAM. */
typedef struct {
    fx x, y, z;
    fx px, py, pz;
    uint8_t contact;
} sb_point;
typedef struct { uint8_t state; } sb_joint;
typedef struct {
    sb_point points[SB_POINT_COUNT];
    sb_joint joints[SB_JOINT_COUNT];
    fx gravity_step;
    uint32_t step_count;
} sb_body;
#else
typedef struct {
    fx x, y, z;        /* current position */
    fx px, py, pz;     /* previous position; velocity is x-px etc. */
    fx radius;         /* ground contact radius, also sphere draw size hint */
    fx inv_mass;       /* inverse mass, FX_ONE = light limb point */
    uint8_t pinned;    /* pinned points never move (tests, grab anchor) */
    uint8_t contact;   /* set each substep: touching ground */
    fx ground_load;    /* max solver penetration this substep:
                          normal-load approx for friction cap */
} sb_point;

typedef struct {
    uint8_t a, b;
    fx rest;           /* rest length */
    fx stiffness;      /* 0..FX_ONE, fraction of error corrected per pass */
    fx share_a;        /* precomputed inverse-mass share for point a */
} sb_constraint;

typedef struct {
    uint8_t a;         /* point on parent segment */
    uint8_t j;         /* joint point (informational, for UI/selection) */
    uint8_t b;         /* point on child segment */
    uint8_t state;     /* SB_RELAX / SB_HOLD / SB_CONTRACT / SB_EXTEND */
    fx dist_min;       /* angle limits as min/max distance a..b */
    fx dist_max;
    fx dist_contract;  /* target a..b distance when fully contracted */
    fx dist_extend;    /* target a..b distance when fully extended */
    fx dist_target;    /* current muscle target, moves at rate per step */
    fx rate;           /* target movement per step */
    fx seg_a_len;      /* rest length a..j, for angle target */
    fx seg_b_len;      /* rest length j..b */
    fx strength;       /* stiffness of the muscle constraint */
    fx share_a;        /* precomputed inverse-mass share for point a:
                          torso-anchored muscles (pec, shoulder) must
                          not yank the chest/pelvis with a half share */
    int16_t plane_offset8; /* rest (b-j) component along hinge axis,
                          8.8: the plane this joint bends in, offset
                          from the joint point, body frame. For
                          sagittal joints this is the lateral offset
                          of the limb's own sagittal plane; for pec
                          and glute it is the forward offset of the
                          frontal plane, so the limb adducts at its
                          rest depth and is not pulled through the
                          torso. Stored as int16, not fx: reading
                          fx>>8 lets the compiler emit a word load
                          at an odd address, which traps on 68000
                          (measured ADDRESS ERROR in v4 ROM). */
    uint8_t axis;      /* SB_AXIS_LAT or SB_AXIS_FWD */
    int8_t pair;       /* paired joint sharing this child segment
                          (shoulder<->pec, hip<->glute), or -1 */
    /* V16 angle joints (kind != SB_JK_DIST), radians Q12. */
    uint8_t settled;   /* completed drive command, or zero while active */
    uint8_t kind;
    uint8_t stress;    /* limit hits, saturating: damage model hook */
    int16_t ang;       /* measured angle, last substep */
    int16_t ang_prev;  /* previous substep: angular velocity */
    int16_t ang_target;/* motor target, travels at ang_rate */
    int16_t ang_min, ang_max;      /* hard limits */
    int16_t ang_contract, ang_extend;
    int16_t ang_rate;  /* target travel per step */
    int16_t cap_drive; /* motor torque cap: max correction/substep */
    int16_t cap_hold;
    int16_t share_c8;  /* child share of a correction, 8.8 */
    int16_t axis_n[3]; /* elbow/knee hinge axis, unit Q14, carried
                          with the parent segment (see physics.c) */
    int16_t dir_c, dir_s; /* gimbal first-axis direction, unit 8.8
                          (pec/glute): kept across the pole so the
                          angle stays continuous */
} sb_joint;

typedef struct {
    sb_point points[SB_POINT_COUNT];
    sb_constraint constraints[SB_MAX_CONSTRAINTS];
    int constraint_count;
    sb_joint joints[SB_JOINT_COUNT];
    /* Body frame, recomputed each substep from torso points:
     * up = pelvis->chest, lat = right shoulder->left shoulder
     * orthogonalised against up, fwd = up x lat. Hinge axes are
     * frame_lat for sagittal joints, frame_fwd for pec/glute, so
     * bend direction follows the body when it rotates or falls,
     * not the world. Unit vectors, fx. */
    fx frame_fwd[3];
    fx frame_up[3];
    fx frame_lat[3];
    fx gravity_step;   /* gravity displacement per step^2, negative = down */
    int iterations;    /* constraint relaxation passes per substep */
    int substeps;      /* physics substeps per 1/60 s step */
    uint32_t step_count;
} sb_body;
#endif

/* Standing pose at origin, facing +X, feet on ground, all joints HOLD. */
void sb_body_init(sb_body *body);

/* Toribash T-pose spawn, same skeleton, arms horizontal. */
void sb_body_init_tpose(sb_body *body);

/* Shift whole body (position and previous position) by a delta. */
void sb_body_translate(sb_body *body, fx dx, fx dy, fx dz);

void sb_body_set_joint_state(sb_body *body, int joint, int state);
void sb_body_set_all_joint_states(sb_body *body, int state);
void sb_body_set_pinned(sb_body *body, int point, int pinned);

/* One fixed 1/60 s step: integrate, relax constraints, ground. */
void sb_body_step(sb_body *body);

/* Optional, NULL by default: called after every substep of
 * sb_body_step. The ROM uses it to keep the camera moving during a
 * long step. It must not modify any body. */
extern void (*sb_substep_hook)(void);

/* Planning preview: out[] gets all point positions with the child
 * chain of `joint` turned to where its CONTRACT/EXTEND would put it
 * after one turn (rigid rotation about the joint, no simulation).
 * Returns 0 when the joint is not driven, has no angle, or is
 * already there; out then holds the current pose. */
int sb_preview_pose(const sb_body *body, int joint, fx out[][3]);

/* Distance between two points, fx. */
fx sb_point_distance(const sb_body *body, int a, int b);

/* FNV-1a hash over all point positions and previous positions.
 * Same inputs give the same hash on any platform: bytes are fed by
 * shifting, not by memory layout. */
uint32_t sb_body_hash(const sb_body *body);

#endif /* SEGABASH_PHYSICS_H */
