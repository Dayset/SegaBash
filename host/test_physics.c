/*
 * Host tests for the SegaBash physics core.
 * Floats are allowed here, for printing and angle checks only.
 * The core under test (physics.c) is integer only.
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>
#include "physics.h"
#include "attract.h"

static int failures = 0;

#define CHECK(cond, ...) do { \
    if (cond) { printf("  PASS: "); printf(__VA_ARGS__); printf("\n"); } \
    else { printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static double fx2d(fx v) { return (double)v / 65536.0; }

static double point_y(const sb_body *b, int p) { return fx2d(b->points[p].y); }

/* Angle at joint j between points a and b, degrees. 180 = straight. */
static double joint_angle_deg(const sb_body *b, int a, int j, int c)
{
    double ax = fx2d(b->points[a].x - b->points[j].x);
    double ay = fx2d(b->points[a].y - b->points[j].y);
    double az = fx2d(b->points[a].z - b->points[j].z);
    double cx = fx2d(b->points[c].x - b->points[j].x);
    double cy = fx2d(b->points[c].y - b->points[j].y);
    double cz = fx2d(b->points[c].z - b->points[j].z);
    double la = sqrt(ax*ax + ay*ay + az*az);
    double lc = sqrt(cx*cx + cy*cy + cz*cz);
    double cosang = (ax*cx + ay*cy + az*cz) / (la * lc);
    if (cosang > 1.0) cosang = 1.0;
    if (cosang < -1.0) cosang = -1.0;
    return acos(cosang) * 180.0 / 3.14159265358979;
}

static int all_finite_and_bounded(const sb_body *b, double bound)
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        double x = fx2d(b->points[i].x);
        double y = fx2d(b->points[i].y);
        double z = fx2d(b->points[i].z);
        if (!(x > -bound && x < bound)) return 0;
        if (!(y > -bound && y < bound)) return 0;
        if (!(z > -bound && z < bound)) return 0;
    }
    return 1;
}

static double min_ground_clearance(const sb_body *b)
{
    /* Smallest (y - radius); negative means below ground. */
    double m = 1e9;
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        double c = fx2d(b->points[i].y - b->points[i].radius);
        if (c < m) m = c;
    }
    return m;
}

/* ------------------------------------------------------------------ */

static void test_drop(void)
{
    sb_body b;
    int i;
    double head_start, head_end, clearance;
    printf("drop test: relax all, drop from 2 units, 300 steps\n");
    sb_body_init(&b);
    sb_body_set_all_joint_states(&b, SB_RELAX);
    sb_body_translate(&b, 0, FX_FROM_INT(2), 0);
    head_start = point_y(&b, SB_HEAD);
    for (i = 0; i < 300; i++) sb_body_step(&b);
    head_end = point_y(&b, SB_HEAD);
    clearance = min_ground_clearance(&b);
    printf("  head y %.3f -> %.3f, min clearance %.4f, hash %08x\n",
           head_start, head_end, clearance, sb_body_hash(&b));
    CHECK(head_end < head_start - 1.0, "body fell (head dropped %.3f)",
          head_start - head_end);
    CHECK(clearance >= -0.001, "no point below ground (min %.4f)", clearance);
    CHECK(all_finite_and_bounded(&b, 20.0), "all points finite and bounded");
}

static void test_stand(void)
{
    sb_body b;
    int i;
    double head_start, head_60, head_end, pelvis_drift;
    printf("stand test: hold all, feet on ground, 600 steps (10 s)\n");
    sb_body_init(&b);
    sb_body_set_all_joint_states(&b, SB_HOLD);
    head_start = point_y(&b, SB_HEAD);
    for (i = 0; i < 60; i++) sb_body_step(&b);
    head_60 = point_y(&b, SB_HEAD);
    for (i = 0; i < 540; i++) sb_body_step(&b);
    head_end = point_y(&b, SB_HEAD);
    pelvis_drift = sqrt(pow(fx2d(b.points[SB_PELVIS].x), 2) +
                        pow(fx2d(b.points[SB_PELVIS].z), 2));
    printf("  head y %.3f -> %.3f (60 steps) -> %.3f (600 steps), "
           "pelvis horizontal drift %.3f, hash %08x\n",
           head_start, head_60, head_end, pelvis_drift, sb_body_hash(&b));
    CHECK(head_60 > head_start - 0.25,
          "still upright after 1 s (head %.3f)", head_60);
    /* V12: hold motors, planted-foot friction and a quarter
     * strength posture nudge keep hold-all standing 600 steps,
     * head above 1.45 and drift under 1.0 in both solver
     * configs. V11 drifted 1.94 and sank to head 1.511. */
    CHECK(head_end > 1.45, "standing at 600 steps (head %.3f)", head_end);
    CHECK(pelvis_drift < 1.0, "drift under 1.0 (%.3f)", pelvis_drift);
    CHECK(all_finite_and_bounded(&b, 20.0), "all points finite and bounded");
}

static uint32_t scripted_run(void)
{
    sb_body b;
    int i;
    sb_body_init(&b);
    sb_body_set_all_joint_states(&b, SB_HOLD);
    for (i = 0; i < 240; i++) {
        if (i == 10) sb_body_set_joint_state(&b, SB_J_R_KNEE, SB_CONTRACT);
        if (i == 10) sb_body_set_joint_state(&b, SB_J_R_HIP, SB_CONTRACT);
        if (i == 40) sb_body_set_joint_state(&b, SB_J_R_KNEE, SB_EXTEND);
        if (i == 40) sb_body_set_joint_state(&b, SB_J_L_SHOULDER, SB_CONTRACT);
        if (i == 80) sb_body_set_all_joint_states(&b, SB_RELAX);
        sb_body_step(&b);
    }
    return sb_body_hash(&b);
}

static void test_determinism(void)
{
    uint32_t h1 = scripted_run();
    uint32_t h2 = scripted_run();
    printf("determinism test: scripted 240 steps, run twice\n");
    printf("  hash run1 %08x run2 %08x\n", h1, h2);
    CHECK(h1 == h2, "identical hashes");
}

static void test_contract(void)
{
    sb_body b;
    int i;
    double knee_before, knee_after, elbow_before, elbow_after;

    printf("contract test: zero gravity, pinned torso, contract "
           "right knee and right elbow, 90 steps\n");
    sb_body_init(&b);
    b.gravity_step = 0;
    sb_body_set_all_joint_states(&b, SB_RELAX);
    /* Pin the torso chain so limb motion is isolated. */
    sb_body_set_pinned(&b, SB_HEAD, 1);
    sb_body_set_pinned(&b, SB_NECK, 1);
    sb_body_set_pinned(&b, SB_CHEST, 1);
    sb_body_set_pinned(&b, SB_LUMBAR, 1);
    sb_body_set_pinned(&b, SB_PELVIS, 1);
    sb_body_set_pinned(&b, SB_R_SHOULDER, 1);
    sb_body_set_pinned(&b, SB_R_HIP, 1);

    knee_before = joint_angle_deg(&b, SB_R_HIP, SB_R_KNEE, SB_R_ANKLE);
    elbow_before = joint_angle_deg(&b, SB_R_SHOULDER, SB_R_ELBOW, SB_R_WRIST);
    sb_body_set_joint_state(&b, SB_J_R_KNEE, SB_CONTRACT);
    sb_body_set_joint_state(&b, SB_J_R_ELBOW, SB_CONTRACT);
    for (i = 0; i < 90; i++) sb_body_step(&b);
    knee_after = joint_angle_deg(&b, SB_R_HIP, SB_R_KNEE, SB_R_ANKLE);
    elbow_after = joint_angle_deg(&b, SB_R_SHOULDER, SB_R_ELBOW, SB_R_WRIST);

    printf("  knee angle %.1f -> %.1f deg, elbow angle %.1f -> %.1f deg\n",
           knee_before, knee_after, elbow_before, elbow_after);
    CHECK(knee_after < knee_before - 30.0,
          "knee contracted by %.1f deg", knee_before - knee_after);
    CHECK(elbow_after < elbow_before - 30.0,
          "elbow contracted by %.1f deg", elbow_before - elbow_after);
    CHECK(all_finite_and_bounded(&b, 20.0), "all points finite and bounded");
}

static void test_extend_shoulder(void)
{
    sb_body b;
    int i;
    double elbow_y_before, elbow_y_after, dist_before, dist_after;
    printf("shoulder test: zero gravity, pinned torso, contract "
           "left shoulder (raise arm), 90 steps\n");
    sb_body_init(&b);
    b.gravity_step = 0;
    sb_body_set_all_joint_states(&b, SB_RELAX);
    sb_body_set_pinned(&b, SB_HEAD, 1);
    sb_body_set_pinned(&b, SB_NECK, 1);
    sb_body_set_pinned(&b, SB_CHEST, 1);
    sb_body_set_pinned(&b, SB_LUMBAR, 1);
    sb_body_set_pinned(&b, SB_PELVIS, 1);
    sb_body_set_pinned(&b, SB_L_SHOULDER, 1);
    elbow_y_before = point_y(&b, SB_L_ELBOW);
    dist_before = fx2d(sb_point_distance(&b, SB_PELVIS, SB_L_ELBOW));
    sb_body_set_joint_state(&b, SB_J_L_SHOULDER, SB_CONTRACT);
    for (i = 0; i < 90; i++) sb_body_step(&b);
    elbow_y_after = point_y(&b, SB_L_ELBOW);
    dist_after = fx2d(sb_point_distance(&b, SB_PELVIS, SB_L_ELBOW));
    printf("  left elbow y %.3f -> %.3f, pelvis-elbow dist %.3f -> %.3f\n",
           elbow_y_before, elbow_y_after, dist_before, dist_after);
    /* Raise itself; direction (forward not sideways) is asserted
     * in test_direction below. */
    CHECK(elbow_y_after > elbow_y_before + 0.10,
          "arm raised by %.3f units", elbow_y_after - elbow_y_before);
    CHECK(dist_after > dist_before + 0.15,
          "shoulder opened by %.3f units", dist_after - dist_before);
}



/* --- v4 direction tests ------------------------------------------- */

/* Lateral axis estimated independently in the test, from shoulders
 * orthogonalised against pelvis->chest, same definition as core. */
static void test_lateral(const sb_body *b, double lat[3])
{
    double up[3], d, len;
    int i;
    up[0] = fx2d(b->points[SB_CHEST].x - b->points[SB_PELVIS].x);
    up[1] = fx2d(b->points[SB_CHEST].y - b->points[SB_PELVIS].y);
    up[2] = fx2d(b->points[SB_CHEST].z - b->points[SB_PELVIS].z);
    len = sqrt(up[0]*up[0] + up[1]*up[1] + up[2]*up[2]);
    for (i = 0; i < 3; i++) up[i] /= len;
    lat[0] = fx2d(b->points[SB_L_SHOULDER].x - b->points[SB_R_SHOULDER].x);
    lat[1] = fx2d(b->points[SB_L_SHOULDER].y - b->points[SB_R_SHOULDER].y);
    lat[2] = fx2d(b->points[SB_L_SHOULDER].z - b->points[SB_R_SHOULDER].z);
    d = lat[0]*up[0] + lat[1]*up[1] + lat[2]*up[2];
    for (i = 0; i < 3; i++) lat[i] -= d * up[i];
    len = sqrt(lat[0]*lat[0] + lat[1]*lat[1] + lat[2]*lat[2]);
    for (i = 0; i < 3; i++) lat[i] /= len;
}

/* Angle between segment j->b and the sagittal plane, degrees.
 * 0 = perfectly in plane. */
static double plane_deviation_deg(const sb_body *b, int j, int c)
{
    double lat[3], v[3], len, dot;
    test_lateral(b, lat);
    v[0] = fx2d(b->points[c].x - b->points[j].x);
    v[1] = fx2d(b->points[c].y - b->points[j].y);
    v[2] = fx2d(b->points[c].z - b->points[j].z);
    len = sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
    dot = (v[0]*lat[0] + v[1]*lat[1] + v[2]*lat[2]) / len;
    if (dot > 1.0) dot = 1.0;
    if (dot < -1.0) dot = -1.0;
    return asin(fabs(dot)) * 180.0 / 3.14159265358979;
}

static void pin_torso(sb_body *b)
{
    sb_body_set_pinned(b, SB_HEAD, 1);
    sb_body_set_pinned(b, SB_NECK, 1);
    sb_body_set_pinned(b, SB_CHEST, 1);
    sb_body_set_pinned(b, SB_LUMBAR, 1);
    sb_body_set_pinned(b, SB_PELVIS, 1);
    sb_body_set_pinned(b, SB_R_SHOULDER, 1);
    sb_body_set_pinned(b, SB_L_SHOULDER, 1);
    sb_body_set_pinned(b, SB_R_HIP, 1);
    sb_body_set_pinned(b, SB_L_HIP, 1);
}

static void test_direction(void)
{
    sb_body b;
    int i;
    double x0, y0, z0, dx, dy, dz, dev;

    printf("direction test: hinge planes, zero gravity, pinned torso\n");

    /* Knee contract: ankle must travel backward (facing is +X)
     * and the shin must stay in the sagittal plane. */
    sb_body_init(&b); b.gravity_step = 0;
    sb_body_set_all_joint_states(&b, SB_RELAX);
    pin_torso(&b);
    /* Segment-relative: shin direction must swing backward.
     * Absolute ankle can stay put while the thigh rotates. */
    x0 = fx2d(b.points[SB_R_ANKLE].x - b.points[SB_R_KNEE].x);
    z0 = fx2d(b.points[SB_R_ANKLE].z - b.points[SB_R_KNEE].z);
    sb_body_set_joint_state(&b, SB_J_R_KNEE, SB_CONTRACT);
    for (i = 0; i < 60; i++) sb_body_step(&b);
    dx = fx2d(b.points[SB_R_ANKLE].x - b.points[SB_R_KNEE].x) - x0;
    dz = fx2d(b.points[SB_R_ANKLE].z - b.points[SB_R_KNEE].z) - z0;
    dev = plane_deviation_deg(&b, SB_R_KNEE, SB_R_ANKLE);
    printf("  knee contract: ankle dx %.3f dz %.3f, shin plane dev %.1f deg\n",
           dx, dz, dev);
    CHECK(dx < -0.05, "shin swung backward (seg dx %.3f)", dx);
    CHECK(dev < 15.0, "shin in sagittal plane (dev %.1f deg)", dev);

    /* Elbow contract: wrist forward/up in plane. */
    sb_body_init(&b); b.gravity_step = 0;
    sb_body_set_all_joint_states(&b, SB_RELAX);
    pin_torso(&b);
    x0 = fx2d(b.points[SB_R_WRIST].x - b.points[SB_R_ELBOW].x);
    y0 = fx2d(b.points[SB_R_WRIST].y - b.points[SB_R_ELBOW].y);
    sb_body_set_joint_state(&b, SB_J_R_ELBOW, SB_CONTRACT);
    for (i = 0; i < 60; i++) sb_body_step(&b);
    dx = fx2d(b.points[SB_R_WRIST].x - b.points[SB_R_ELBOW].x) - x0;
    dy = fx2d(b.points[SB_R_WRIST].y - b.points[SB_R_ELBOW].y) - y0;
    dev = plane_deviation_deg(&b, SB_R_ELBOW, SB_R_WRIST);
    printf("  elbow contract: wrist dx %.3f dy %.3f, forearm dev %.1f deg\n",
           dx, dy, dev);
    CHECK(dy > 0.03 && dx < -0.05,
          "forearm folded up/back in plane (seg dx %.3f dy %.3f)", dx, dy);
    CHECK(dev < 15.0, "forearm in sagittal plane (dev %.1f deg)", dev);

    /* Shoulder contract: elbow raises forward, not sideways. */
    sb_body_init(&b); b.gravity_step = 0;
    sb_body_set_all_joint_states(&b, SB_RELAX);
    pin_torso(&b);
    x0 = fx2d(b.points[SB_R_ELBOW].x); z0 = fx2d(b.points[SB_R_ELBOW].z);
    sb_body_set_joint_state(&b, SB_J_R_SHOULDER, SB_CONTRACT);
    for (i = 0; i < 60; i++) sb_body_step(&b);
    dx = fx2d(b.points[SB_R_ELBOW].x) - x0;
    dz = fx2d(b.points[SB_R_ELBOW].z) - z0;
    dev = plane_deviation_deg(&b, SB_R_SHOULDER, SB_R_ELBOW);
    printf("  shoulder contract: elbow dx %.3f dz %.3f, upper arm dev %.1f deg\n",
           dx, dz, dev);
    CHECK(dx > 0.05 && dx > 2.0 * fabs(dz),
          "arm raised forward not sideways (dx %.3f, dz %.3f)", dx, dz);
    CHECK(dev < 15.0, "upper arm in sagittal plane (dev %.1f deg)", dev);

    /* Key test: rotate whole body 90 degrees about Y so facing is
     * +Z. Knee must still bend backward relative to the body,
     * i.e. ankle travels in -Z, with small lateral (X) travel.
     * Direction follows the body frame, not the world. */
    sb_body_init(&b); b.gravity_step = 0;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *p = &b.points[i];
        fx ox = p->x, oz = p->z;
        p->x = -oz; p->z = ox; p->px = p->x; p->pz = p->z;
    }
    sb_body_set_all_joint_states(&b, SB_RELAX);
    pin_torso(&b);
    /* Segment-relative: shin direction must swing backward.
     * Absolute ankle can stay put while the thigh rotates. */
    x0 = fx2d(b.points[SB_R_ANKLE].x - b.points[SB_R_KNEE].x);
    z0 = fx2d(b.points[SB_R_ANKLE].z - b.points[SB_R_KNEE].z);
    sb_body_set_joint_state(&b, SB_J_R_KNEE, SB_CONTRACT);
    for (i = 0; i < 60; i++) sb_body_step(&b);
    dx = fx2d(b.points[SB_R_ANKLE].x - b.points[SB_R_KNEE].x) - x0;
    dz = fx2d(b.points[SB_R_ANKLE].z - b.points[SB_R_KNEE].z) - z0;
    dev = plane_deviation_deg(&b, SB_R_KNEE, SB_R_ANKLE);
    printf("  rotated body knee: ankle dx %.3f dz %.3f, shin dev %.1f deg\n",
           dx, dz, dev);
    CHECK(dz < -0.05, "shin swung backward vs new facing (seg dz %.3f)", dz);
    CHECK(fabs(dx) < 0.5 * fabs(dz),
          "lateral travel small (dx %.3f vs dz %.3f)", dx, dz);
    CHECK(dev < 15.0, "shin in body sagittal plane (dev %.1f deg)", dev);
}


/* --- v6 lateral tests: pec and glute ------------------------------ */

static void test_pec_glute(void)
{
    sb_body b;
    int i;
    double x0, z0, dx, dz, centre0, centre1;

    printf("lateral test: pec/glute frontal hinges, zero gravity, "
           "pinned torso\n");

    /* Pec contract from guard: right elbow must travel toward the
     * centreline (chest z), in its frontal plane (small forward
     * travel), not swing forward or back. */
    sb_body_init(&b); b.gravity_step = 0;
    sb_body_set_all_joint_states(&b, SB_RELAX);
    pin_torso(&b);
    x0 = fx2d(b.points[SB_R_ELBOW].x); z0 = fx2d(b.points[SB_R_ELBOW].z);
    centre0 = fabs(z0 - fx2d(b.points[SB_CHEST].z));
    sb_body_set_joint_state(&b, SB_J_R_PEC, SB_CONTRACT);
    for (i = 0; i < 90; i++) sb_body_step(&b);
    dx = fx2d(b.points[SB_R_ELBOW].x) - x0;
    dz = fx2d(b.points[SB_R_ELBOW].z) - z0;
    centre1 = fabs(fx2d(b.points[SB_R_ELBOW].z) -
                   fx2d(b.points[SB_CHEST].z));
    printf("  pec contract: elbow dx %.3f dz %.3f, centre dist "
           "%.3f -> %.3f\n", dx, dz, centre0, centre1);
    CHECK(centre1 < centre0 - 0.10,
          "elbow adducted toward centreline (%.3f -> %.3f)",
          centre0, centre1);
    CHECK(fabs(dx) < 0.5 * fabs(dz),
          "frontal plane kept, forward travel small (dx %.3f vs dz %.3f)",
          dx, dz);

    /* Pec extend from guard: elbow abducts out to the side. */
    sb_body_init(&b); b.gravity_step = 0;
    sb_body_set_all_joint_states(&b, SB_RELAX);
    pin_torso(&b);
    z0 = fx2d(b.points[SB_R_ELBOW].z);
    centre0 = fabs(z0 - fx2d(b.points[SB_CHEST].z));
    sb_body_set_joint_state(&b, SB_J_R_PEC, SB_EXTEND);
    for (i = 0; i < 90; i++) sb_body_step(&b);
    dz = fx2d(b.points[SB_R_ELBOW].z) - z0;
    centre1 = fabs(fx2d(b.points[SB_R_ELBOW].z) -
                   fx2d(b.points[SB_CHEST].z));
    printf("  pec extend: elbow dz %.3f, centre dist %.3f -> %.3f\n",
           dz, centre0, centre1);
    CHECK(centre1 > centre0 + 0.08,
          "elbow abducted outward (%.3f -> %.3f)", centre0, centre1);

    /* Pec contract while shoulder holds: the paired hold must not
     * fight adduction. This is the actual gameplay case, default
     * state is hold everywhere. */
    sb_body_init(&b); b.gravity_step = 0;
    sb_body_set_all_joint_states(&b, SB_HOLD);
    pin_torso(&b);
    centre0 = fabs(fx2d(b.points[SB_R_ELBOW].z) -
                   fx2d(b.points[SB_CHEST].z));
    sb_body_set_joint_state(&b, SB_J_R_PEC, SB_CONTRACT);
    for (i = 0; i < 90; i++) sb_body_step(&b);
    centre1 = fabs(fx2d(b.points[SB_R_ELBOW].z) -
                   fx2d(b.points[SB_CHEST].z));
    printf("  pec contract, shoulder hold: centre dist %.3f -> %.3f\n",
           centre0, centre1);
    CHECK(centre1 < centre0 - 0.08,
          "adduction works against shoulder hold (%.3f -> %.3f)",
          centre0, centre1);

    /* Glute contract: right knee toward centreline (pelvis z). */
    sb_body_init(&b); b.gravity_step = 0;
    sb_body_set_all_joint_states(&b, SB_RELAX);
    pin_torso(&b);
    x0 = fx2d(b.points[SB_R_KNEE].x); z0 = fx2d(b.points[SB_R_KNEE].z);
    centre0 = fabs(z0 - fx2d(b.points[SB_PELVIS].z));
    sb_body_set_joint_state(&b, SB_J_R_GLUTE, SB_CONTRACT);
    for (i = 0; i < 90; i++) sb_body_step(&b);
    dx = fx2d(b.points[SB_R_KNEE].x) - x0;
    dz = fx2d(b.points[SB_R_KNEE].z) - z0;
    centre1 = fabs(fx2d(b.points[SB_R_KNEE].z) -
                   fx2d(b.points[SB_PELVIS].z));
    printf("  glute contract: knee dx %.3f dz %.3f, centre dist "
           "%.3f -> %.3f\n", dx, dz, centre0, centre1);
    CHECK(centre1 < centre0 - 0.05,
          "knee adducted toward centreline (%.3f -> %.3f)",
          centre0, centre1);
    CHECK(fabs(dx) < 0.5 * fabs(dz),
          "frontal plane kept, forward travel small (dx %.3f vs dz %.3f)",
          dx, dz);

    /* Glute extend: knee abducts out to the side. */
    sb_body_init(&b); b.gravity_step = 0;
    sb_body_set_all_joint_states(&b, SB_RELAX);
    pin_torso(&b);
    centre0 = fabs(fx2d(b.points[SB_R_KNEE].z) -
                   fx2d(b.points[SB_PELVIS].z));
    sb_body_set_joint_state(&b, SB_J_R_GLUTE, SB_EXTEND);
    for (i = 0; i < 90; i++) sb_body_step(&b);
    centre1 = fabs(fx2d(b.points[SB_R_KNEE].z) -
                   fx2d(b.points[SB_PELVIS].z));
    printf("  glute extend: centre dist %.3f -> %.3f\n", centre0, centre1);
    CHECK(centre1 > centre0 + 0.08,
          "knee abducted outward (%.3f -> %.3f)", centre0, centre1);

    /* Rotated body, facing +Z: pec contract must still adduct
     * relative to the body. Lateral is now world X, right elbow
     * starts at x +0.300, centreline x is chest x. */
    sb_body_init(&b); b.gravity_step = 0;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        sb_point *pt = &b.points[i];
        fx ox = pt->x, oz = pt->z;
        pt->x = -oz; pt->z = ox; pt->px = pt->x; pt->pz = pt->z;
    }
    sb_body_set_all_joint_states(&b, SB_RELAX);
    pin_torso(&b);
    x0 = fx2d(b.points[SB_R_ELBOW].x); z0 = fx2d(b.points[SB_R_ELBOW].z);
    centre0 = fabs(x0 - fx2d(b.points[SB_CHEST].x));
    sb_body_set_joint_state(&b, SB_J_R_PEC, SB_CONTRACT);
    for (i = 0; i < 90; i++) sb_body_step(&b);
    dx = fx2d(b.points[SB_R_ELBOW].x) - x0;
    dz = fx2d(b.points[SB_R_ELBOW].z) - z0;
    centre1 = fabs(fx2d(b.points[SB_R_ELBOW].x) -
                   fx2d(b.points[SB_CHEST].x));
    printf("  rotated body pec contract: elbow dx %.3f dz %.3f, "
           "centre dist %.3f -> %.3f\n", dx, dz, centre0, centre1);
    CHECK(centre1 < centre0 - 0.10,
          "elbow adducted vs body frame (%.3f -> %.3f)",
          centre0, centre1);
    CHECK(fabs(dz) < 0.5 * fabs(dx),
          "forward travel small (dz %.3f vs dx %.3f)", dz, dx);
    CHECK(all_finite_and_bounded(&b, 20.0), "all points finite and bounded");
}

static void test_demo_pose(void)
{
    /* Attract basic moves showcase, shared table src/attract.h,
     * ROM solver 6x1. Each move resets to guard, phases hold for
     * 5-step turns. Body must stay human and standing through
     * 2 full loops, identical hash each loop. */
    double min_head_pelvis = 1e9, min_torso_ratio = 1e9;
    double max_torso_ratio = 0, min_elbow = 1e9, min_knee = 1e9;
    double clap_gap = 0, kick_foot = 0;
    unsigned loop_hash[2] = { 0, 0 };
    int loop;
    printf("demo pose test: attract moves, ROM solver 6x1, 2 loops\n");
    for (loop = 0; loop < 2; loop++) {
        sb_body b;
        double torso0 = 0;
        int prev_move = -1;
        unsigned ph;
        for (ph = 0; ph < SB_ATTRACT_PHASE_COUNT; ph++) {
            const sb_attract_phase *phase = &sb_attract_phases[ph];
            int turn, i, j;
            if ((int)phase->move != prev_move) {
                if (prev_move >= 0)
                    printf("  loop %d %-8s end head y %.3f pelvis y %.3f\n",
                           loop, sb_move_name[prev_move],
                           point_y(&b, SB_HEAD), point_y(&b, SB_PELVIS));
                sb_body_init(&b);
                b.substeps = 6; b.iterations = 1;
                torso0 = fx2d(sb_point_distance(&b, SB_CHEST, SB_PELVIS));
                prev_move = phase->move;
            }
            for (j = 0; j < SB_ATTRACT_MAX_JOINTS &&
                        phase->joints[j][0] != 255; j++)
                sb_body_set_joint_state(&b, phase->joints[j][0],
                                        phase->joints[j][1]);
            for (turn = 0; turn < phase->turns; turn++)
                for (i = 0; i < 5; i++) {
                    double hp, tr, ea, ka;
                    sb_body_step(&b);
                    hp = point_y(&b, SB_HEAD) - point_y(&b, SB_PELVIS);
                    if (hp < min_head_pelvis) min_head_pelvis = hp;
                    tr = fx2d(sb_point_distance(&b, SB_CHEST, SB_PELVIS))
                         / torso0;
                    if (tr < min_torso_ratio) min_torso_ratio = tr;
                    if (tr > max_torso_ratio) max_torso_ratio = tr;
                    ea = joint_angle_deg(&b, SB_R_SHOULDER, SB_R_ELBOW,
                                         SB_R_WRIST);
                    if (ea < min_elbow) min_elbow = ea;
                    ka = joint_angle_deg(&b, SB_R_HIP, SB_R_KNEE,
                                         SB_R_ANKLE);
                    if (ka < min_knee) min_knee = ka;
                    if (phase->move == SB_MOVE_KICK &&
                        point_y(&b, SB_R_FOOT) > kick_foot)
                        kick_foot = point_y(&b, SB_R_FOOT);
                }
            if (phase->move == SB_MOVE_NOOBCLAP)
                clap_gap = fx2d(sb_point_distance(&b, SB_R_HAND,
                                                  SB_L_HAND));
        }
        printf("  loop %d %-8s end head y %.3f pelvis y %.3f hash %08x\n",
               loop, sb_move_name[prev_move], point_y(&b, SB_HEAD),
               point_y(&b, SB_PELVIS), sb_body_hash(&b));
        loop_hash[loop] = sb_body_hash(&b);
        CHECK(point_y(&b, SB_HEAD) > 1.0,
              "standing at loop %d end (head %.3f)",
              loop, point_y(&b, SB_HEAD));
    }
    printf("  min head-pelvis %.3f, torso ratio %.3f..%.3f, "
           "min elbow %.1f deg, min knee %.1f deg\n",
           min_head_pelvis, min_torso_ratio, max_torso_ratio,
           min_elbow, min_knee);
    printf("  clap hand gap %.3f, kick foot max height %.3f\n",
           clap_gap, kick_foot);
    CHECK(loop_hash[0] == loop_hash[1], "attract loops identical");
    CHECK(min_head_pelvis > 0.30, "head stayed above pelvis (min %.3f)",
          min_head_pelvis);
    CHECK(min_torso_ratio > 0.80 && max_torso_ratio < 1.20,
          "torso length preserved (%.3f..%.3f)",
          min_torso_ratio, max_torso_ratio);
    CHECK(min_elbow > 30.0, "elbow within human range (min %.1f)",
          min_elbow);
    CHECK(min_knee > 30.0, "knee within human range (min %.1f)", min_knee);
    CHECK(clap_gap < 0.35, "clap hands close (gap %.3f)", clap_gap);
    CHECK(kick_foot > 0.20, "kick foot leaves ground (%.3f)", kick_foot);
}


static void test_feel(void)
{
    /* V12 physics feel regressions, ROM solver 6x1. */
    sb_body b;
    int i;
    double pelvis0, pelvis_max = 0, foot_air = 0;
    printf("feel test: jump from crouch, ROM solver 6x1\n");
    sb_body_init(&b); b.substeps = 6; b.iterations = 1;
    pelvis0 = point_y(&b, SB_PELVIS);
    sb_body_set_joint_state(&b, SB_J_R_HIP, SB_CONTRACT);
    sb_body_set_joint_state(&b, SB_J_L_HIP, SB_CONTRACT);
    sb_body_set_joint_state(&b, SB_J_R_KNEE, SB_CONTRACT);
    sb_body_set_joint_state(&b, SB_J_L_KNEE, SB_CONTRACT);
    sb_body_set_joint_state(&b, SB_J_ABS, SB_CONTRACT);
    /* Arm swing, Toribash jump style: shoulders down in the
     * crouch, raised on extension. V14 geometry needs it, legs
     * alone rise only 0.02 (measured). */
    sb_body_set_joint_state(&b, SB_J_R_SHOULDER, SB_EXTEND);
    sb_body_set_joint_state(&b, SB_J_L_SHOULDER, SB_EXTEND);
    for (i = 0; i < 11; i++) sb_body_step(&b);
    sb_body_set_joint_state(&b, SB_J_R_HIP, SB_EXTEND);
    sb_body_set_joint_state(&b, SB_J_L_HIP, SB_EXTEND);
    sb_body_set_joint_state(&b, SB_J_R_KNEE, SB_EXTEND);
    sb_body_set_joint_state(&b, SB_J_L_KNEE, SB_EXTEND);
    sb_body_set_joint_state(&b, SB_J_R_ANKLE, SB_EXTEND);
    sb_body_set_joint_state(&b, SB_J_L_ANKLE, SB_EXTEND);
    sb_body_set_joint_state(&b, SB_J_ABS, SB_EXTEND);
    sb_body_set_joint_state(&b, SB_J_R_SHOULDER, SB_CONTRACT);
    sb_body_set_joint_state(&b, SB_J_L_SHOULDER, SB_CONTRACT);
    for (i = 0; i < 90; i++) {
        double f;
        sb_body_step(&b);
        if (point_y(&b, SB_PELVIS) > pelvis_max)
            pelvis_max = point_y(&b, SB_PELVIS);
        f = point_y(&b, SB_R_FOOT) < point_y(&b, SB_L_FOOT) ?
            point_y(&b, SB_R_FOOT) : point_y(&b, SB_L_FOOT);
        if (f > foot_air) foot_air = f;
    }
    printf("  pelvis max %.3f (rise %.3f), both-feet height %.3f, "
           "end head %.3f\n", pelvis_max, pelvis_max - pelvis0,
           foot_air, point_y(&b, SB_HEAD));
    CHECK(pelvis_max - pelvis0 > 0.03,
          "jump leaves ground (pelvis rise %.3f)", pelvis_max - pelvis0);
    CHECK(foot_air > 0.12, "both feet airborne (%.3f)", foot_air);
    CHECK(point_y(&b, SB_HEAD) > 1.2,
          "lands standing (head %.3f)", point_y(&b, SB_HEAD));
}


static void test_proportions(void)
{
    /* V14: T-pose proportions vs Toribash reference at scale
     * 0.625 (docs/toribash-reference.md), exact symmetry. */
    sb_body b;
    int i;
    double sym = 0;
    static const int pairs[8][2] = {
        { SB_R_SHOULDER, SB_L_SHOULDER }, { SB_R_ELBOW, SB_L_ELBOW },
        { SB_R_WRIST, SB_L_WRIST }, { SB_R_HAND, SB_L_HAND },
        { SB_R_HIP, SB_L_HIP }, { SB_R_KNEE, SB_L_KNEE },
        { SB_R_ANKLE, SB_L_ANKLE }, { SB_R_FOOT, SB_L_FOOT }
    };
    printf("proportion test: Toribash T-pose alignment\n");
    sb_body_init_tpose(&b);
    for (i = 0; i < 8; i++) {
        double dx = fabs(fx2d(b.points[pairs[i][0]].x -
                              b.points[pairs[i][1]].x));
        double dy = fabs(fx2d(b.points[pairs[i][0]].y -
                              b.points[pairs[i][1]].y));
        double dz = fabs(fx2d(b.points[pairs[i][0]].z +
                              b.points[pairs[i][1]].z));
        if (dx > sym) sym = dx;
        if (dy > sym) sym = dy;
        if (dz > sym) sym = dz;
    }
    printf("  head %.3f shoulder width %.3f hip width %.3f "
           "hand span %.3f\n",
           point_y(&b, SB_HEAD),
           fx2d(b.points[SB_L_SHOULDER].z - b.points[SB_R_SHOULDER].z),
           fx2d(b.points[SB_L_HIP].z - b.points[SB_R_HIP].z),
           fx2d(b.points[SB_L_HAND].z - b.points[SB_R_HAND].z));
    printf("  upper arm %.3f forearm %.3f thigh %.3f shin %.3f "
           "symmetry error %.4f\n",
           fx2d(sb_point_distance(&b, SB_R_SHOULDER, SB_R_ELBOW)),
           fx2d(sb_point_distance(&b, SB_R_ELBOW, SB_R_WRIST)),
           fx2d(sb_point_distance(&b, SB_R_HIP, SB_R_KNEE)),
           fx2d(sb_point_distance(&b, SB_R_KNEE, SB_R_ANKLE)), sym);
    CHECK(sym < 0.001, "T-pose exact left/right symmetry");
    CHECK(fabs(point_y(&b, SB_HEAD) - 1.656) < 0.01,
          "head height Toribash scale");
    CHECK(fabs(fx2d(sb_point_distance(&b, SB_R_ELBOW, SB_R_WRIST)) -
               0.344) < 0.01, "forearm length Toribash scale");
    CHECK(fabs(fx2d(sb_point_distance(&b, SB_R_HIP, SB_R_KNEE)) -
               0.375) < 0.01, "thigh length Toribash scale");
    for (i = 0; i < 600; i++) sb_body_step(&b);
    printf("  T-pose hold 600: head %.3f\n", point_y(&b, SB_HEAD));
    CHECK(point_y(&b, SB_HEAD) > 1.45, "T-pose hold stands");
}

/* One ROM turn from guard, then hold the resulting elbow angle. */
static void test_foot_grip(void)
{
    int side, extend;
    for (side = 0; side < 2; ++side) {
        for (extend = 0; extend < 2; ++extend) {
            sb_body b;
            const int feet[] = { SB_R_FOOT, SB_L_FOOT };
            int joint = side ? SB_J_L_ELBOW : SB_J_R_ELBOW;
            fx x[2], z[2], slip = 0, lift = 0;
            int i, step;
            sb_body_init(&b);
            sb_body_set_all_joint_states(&b, SB_HOLD);
            for (i = 0; i < 2; ++i) {
                x[i] = b.points[feet[i]].x;
                z[i] = b.points[feet[i]].z;
            }
            sb_body_set_joint_state(&b, joint, extend ? SB_EXTEND : SB_CONTRACT);
            for (step = 0; step < 120; ++step) {
                fx gap = FX_ONE;
                if (step == 5) sb_body_set_joint_state(&b, joint, SB_HOLD);
                sb_body_step(&b);
                for (i = 0; i < 2; ++i) {
                    const sb_point *p = &b.points[feet[i]];
                    fx d = fx_abs(p->x - x[i]) + fx_abs(p->z - z[i]);
                    if (step < 5 && d > slip) slip = d;
                    if (p->y - p->radius < gap) gap = p->y - p->radius;
                }
                if (gap > lift) lift = gap;
            }
            CHECK(slip <= FX_MILLI(2) && lift <= FX_MILLI(2),
                  "%s elbow %s: turn slip %.4f, airborne gap %.4f",
                  side ? "left" : "right", extend ? "extend" : "contract",
                  fx2d(slip), fx2d(lift));
        }
    }
}

static void test_performance(void)
{
    sb_body b;
    int i;
    const int steps = 20000;
    clock_t t0, t1;
    double seconds, per_sec;
    sb_body_init(&b);
    sb_body_set_all_joint_states(&b, SB_HOLD);
    printf("performance: %d steps, one body, %d bone constraints + "
           "%d joints, %d iterations x %d substeps = %d solves/step\n",
           steps, b.constraint_count, SB_JOINT_COUNT, b.iterations, b.substeps,
           (b.constraint_count + SB_JOINT_COUNT) * b.iterations *
           b.substeps);
    t0 = clock();
    for (i = 0; i < steps; i++) sb_body_step(&b);
    t1 = clock();
    seconds = (double)(t1 - t0) / (double)CLOCKS_PER_SEC;
    per_sec = steps / seconds;
    printf("  %.3f s, %.0f steps/s on host, %.1f us/step, hash %08x\n",
           seconds, per_sec, seconds * 1e6 / steps, sb_body_hash(&b));
    printf("  note: host number only. 68000 will be far slower; "
           "turn precompute is the budget that matters.\n");
    CHECK(per_sec > 1000.0, "host throughput sane");
}

int main(void)
{
    printf("SegaBash physics host tests\n");
    printf("points %d, joints %d\n\n", SB_POINT_COUNT, SB_JOINT_COUNT);
    test_drop();
    test_stand();
    test_determinism();
    test_contract();
    test_extend_shoulder();
    test_direction();
    test_pec_glute();
    test_demo_pose();
    test_feel();
    test_proportions();
    test_foot_grip();
    test_performance();
    printf("\n%s (%d failure%s)\n",
           failures == 0 ? "ALL PASS" : "FAILURES",
           failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
