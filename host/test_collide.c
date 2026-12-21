#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "boxes.h"
#include "collide.h"

static sb_body body;
static sb_box_motion motion;
static int16_t pts[SB_POINT_COUNT][3];
static const int16_t no_ball[3] = { 0, 0, 0 };

static void load(const sb_body *b)
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        pts[i][0] = (int16_t)(b->points[i].x >> 8);
        pts[i][1] = (int16_t)(b->points[i].y >> 8);
        pts[i][2] = (int16_t)(b->points[i].z >> 8);
    }
}

static void set_pt(int i, int x_mm, int y_mm, int z_mm)
{
    pts[i][0] = (int16_t)(x_mm * 256 / 1000);
    pts[i][1] = (int16_t)(y_mm * 256 / 1000);
    pts[i][2] = (int16_t)(z_mm * 256 / 1000);
}

/* Standing skeleton well clear of itself, arms and legs apart. */
static void spread(void)
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) set_pt(i, 0, 2000, 0);
    set_pt(SB_HEAD, 0, 1750, 0); set_pt(SB_NECK, 0, 1600, 0);
    set_pt(SB_CHEST, 0, 1400, 0); set_pt(SB_LUMBAR, 0, 1150, 0);
    set_pt(SB_PELVIS, 0, 950, 0);
    set_pt(SB_R_SHOULDER, 0, 1450, -220); set_pt(SB_R_ELBOW, 0, 1150, -300);
    set_pt(SB_R_WRIST, 0, 850, -340); set_pt(SB_R_HAND, 0, 720, -360);
    set_pt(SB_L_SHOULDER, 0, 1450, 220); set_pt(SB_L_ELBOW, 0, 1150, 300);
    set_pt(SB_L_WRIST, 0, 850, 340); set_pt(SB_L_HAND, 0, 720, 360);
    set_pt(SB_R_HIP, 0, 920, -120); set_pt(SB_R_KNEE, 0, 520, -140);
    set_pt(SB_R_ANKLE, 0, 120, -150); set_pt(SB_R_FOOT, 140, 60, -150);
    set_pt(SB_L_HIP, 0, 920, 120); set_pt(SB_L_KNEE, 0, 520, 140);
    set_pt(SB_L_ANKLE, 0, 120, 150); set_pt(SB_L_FOOT, 140, 60, 150);
}

/* collide.h pulls target.h for prop constants; the ROM uses the
 * rest of that header, this test does not. */
static void silence_target(void)
{
    (void)target_step; (void)target_capture; (void)target_start;
}

int main(void)
{
    silence_target();
    sb_hits scan, base, fresh;
    sb_hit markers[SB_HIT_MAX];
    int i, j, state;

    /* Clean spread pose: no contacts at all. */
    spread();
    sb_collide_scan(&scan, pts, MODE_FREE, no_ball, 0);
    assert(scan.count == 0);

    /* Right hand driven into the chest: self contact, one marker. */
    spread();
    set_pt(SB_R_WRIST, 60, 1250, -80);
    set_pt(SB_R_HAND, 30, 1380, -30);
    sb_collide_scan(&scan, pts, MODE_FREE, no_ball, 0);
    assert(scan.count > 0);
    assert(sb_hits_markers(&scan, markers) >= 1);
    printf("hand to chest: %d contacts, deepest %d mm\n",
           scan.count, markers[0].depth);

    /* Floor penetration: foot core below the floor. */
    spread();
    set_pt(SB_R_ANKLE, 0, 10, -150);
    set_pt(SB_R_FOOT, 140, -30, -150);
    sb_collide_scan(&scan, pts, MODE_FREE, no_ball, 0);
    assert(sb_hits_depth(&scan, 0x100 + 12) > 0);

    /* Baseline filter: same pose against itself is never new,
     * a deeper version of the same contact is. */
    sb_hits_clear(&fresh);
    sb_hits_new(&fresh, &scan, &scan);
    assert(fresh.count == 0);
    base = scan;
    set_pt(SB_R_FOOT, 140, -90, -150);
    sb_collide_scan(&scan, pts, MODE_FREE, no_ball, 0);
    sb_hits_clear(&fresh);
    sb_hits_new(&fresh, &scan, &base);
    assert(fresh.count > 0);

    /* Prop ball overlap at the hand. */
    spread();
    {
        int16_t ball[3] = { 0, 720 * 256 / 1000, -360 * 256 / 1000 };
        sb_collide_scan(&scan, pts, MODE_ROPE, ball, TARGET_RADIUS);
        assert(sb_hits_depth(&scan, 0x200 + SB_R_HAND) > 0);
    }

    /* Board slab overlap at the hand. */
    spread();
    set_pt(SB_R_HAND, BOARD_X * 1000 / 256, (BOARD_Y + 10) * 1000 / 256, 0);
    sb_collide_scan(&scan, pts, MODE_PLANK, no_ball, 0);
    assert(sb_hits_depth(&scan, 0x300 + SB_R_HAND) > 0);

    /* Merge and cap: ten spread contacts cap at SB_HIT_MAX,
     * deepest first, near duplicates merged away. */
    sb_hits_clear(&scan);
    for (i = 0; i < 10; i++)
        sb_hits_add(&scan, (uint16_t)i, (int16_t)(i * 60), 100, 0,
                    (int16_t)(10 + i));
    sb_hits_add(&scan, 99, 545, 100, 0, 5);   /* near the deepest */
    i = sb_hits_markers(&scan, markers);
    assert(i == SB_HIT_MAX);
    assert(markers[0].depth == 19);
    for (i = 1; i < SB_HIT_MAX; i++)
        assert(markers[i].depth < markers[i - 1].depth);

    /* Real guard pose: baseline contacts may exist, but a preview
     * of the same pose marks nothing, and every single-limb
     * preview stays within the marker cap. */
    sb_boxes_init(&body, &motion);
    load(&body);
    sb_collide_scan(&base, pts, MODE_ROPE,
                    (const int16_t[]){ ROPE_X, ROPE_Y, 0 }, TARGET_RADIUS);
    printf("guard baseline contacts: %d\n", base.count);
    for (i = 0; i < base.count; i++)
        printf("  key %04x depth %d at %d,%d,%d\n", base.hit[i].key,
               base.hit[i].depth, base.hit[i].x, base.hit[i].y,
               base.hit[i].z);
    for (j = 0; j < SB_JOINT_COUNT; j++)
        for (state = SB_CONTRACT; state <= SB_EXTEND; state++)
        {
            static fx raw[SB_POINT_COUNT][3];
            int k;
            sb_body_set_all_joint_states(&body, SB_HOLD);
            sb_body_set_joint_state(&body, j, state);
            if (!sb_boxes_preview(&body, &motion, j, raw)) continue;
            for (k = 0; k < SB_POINT_COUNT; k++)
            {
                pts[k][0] = (int16_t)(raw[k][0] >> 8);
                pts[k][1] = (int16_t)(raw[k][1] >> 8);
                pts[k][2] = (int16_t)(raw[k][2] >> 8);
            }
            sb_collide_scan(&scan, pts, MODE_ROPE,
                            (const int16_t[]){ ROPE_X, ROPE_Y, 0 },
                            TARGET_RADIUS);
            sb_hits_clear(&fresh);
            sb_hits_new(&fresh, &scan, &base);
            i = sb_hits_markers(&fresh, markers);
            assert(i <= SB_HIT_MAX);
            if (fresh.count)
                printf("joint %d state %d: %d new, %d markers, "
                       "deepest %d mm key %04x\n", j, state,
                       fresh.count, i, markers[0].depth, markers[0].key);
        }
    printf("test_collide PASS\n");
    return 0;
}
