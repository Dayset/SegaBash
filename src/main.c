#include "genesis.h"
#include "physics.h"
#include "sphere_tiles.h"

/*
 * SegaBash ROM spike v2: two ball-men in guard pose, pad joint
 * control, turn advance with interpolated playback, attract demo,
 * boot benchmarks.
 *
 * Readability pass after Dayset feedback on v1 (folded column of
 * balls, head not identifiable): guard pose with limbs clear of the
 * torso, 27 balls per fighter including mid-limb balls, thin
 * skeleton lines rasterised into a BG plane under the balls, head
 * ball larger with a headband, selected joint marked by a ring
 * sprite over the ball instead of recoloring it, demo script that
 * punches and returns to guard instead of folding the body.
 *
 * Controls (pad 1): D-pad select joint, A contract, B extend,
 * C hold/relax toggle, Start advance one turn (5 steps).
 * Boot title screen plays the demo script as an attract replay;
 * Start begins manual planning.
 */

#define BALL_TILE   TILE_USER_INDEX
#define FLOOR_TILE  (BALL_TILE + SPHERE_TILE_COUNT)
#define LINE_TILE   (FLOOR_TILE + 2)
#define LINE_POOL   192
#define LINE_Y0     3               /* first tile row of line layer */
#define LINE_ROWS   22              /* rows 3..24, above floor row 25 */
#define DRAW_COUNT  27
/* Full detail both fighters: 54 balls + 12 detail overlays
 * (eyes, belt, 2 cuffs, 2 shoes per fighter) + ring.
 * Focus planning: active 27 + 6 detail + ring, opponent 15
 * simplified joint balls. */
#define NUM_SPRITES (DRAW_COUNT * 2 + 13)
#define TURN_STEPS  5   /* Dayset 2026-12-17: 4x shorter turns */
#define FRAMES_PER_STEP 3   /* interp frames per physics step */

/* Drawn balls per fighter. kind 0: physics point a. kind 1: midpoint
 * of points a and b (mid-limb fill). kind 2: head variant of point a.
 * dia is the base diameter in half px at zoom 1.0 and neutral depth
 * (32 = 16 px), so proportion tweaks under 1 px are expressible.
 * V5: actual diameter is continuous, base times zoom times a depth
 * factor, rounded to the nearest of the 1 px sprite sizes 5..32.
 * The old 5-size set (8/12/16/24/32) jumped 33 to 50 percent when
 * rotation or zoom crossed a threshold.
 * V6 proportions (Dayset): shoulders +20% (16 to 19 px), elbows
 * -10% (16 to 14.5), hands/fists +5% (16 to 17), knees -10%
 * (16 to 14.5), feet/toes -10% (16 to 14.5). Mid-limb fill balls
 * unchanged at 12 px: they are filler, not joint balls, and
 * shrinking them with the endpoints would thin the limb chain. */
typedef struct { u8 a, b, dia, kind; } draw_def;
static const draw_def draw_defs[DRAW_COUNT] = {
    { SB_HEAD, 0, 64, 2 },
    { SB_NECK, 0, 24, 0 }, { SB_CHEST, 0, 48, 0 },
    { SB_LUMBAR, 0, 24, 0 }, { SB_PELVIS, 0, 48, 0 },
    { SB_R_SHOULDER, 0, 38, 0 }, { SB_R_ELBOW, 0, 29, 0 },
    { SB_R_HAND, 0, 34, 0 },
    { SB_L_SHOULDER, 0, 38, 0 }, { SB_L_ELBOW, 0, 29, 0 },
    { SB_L_HAND, 0, 34, 0 },
    { SB_R_HIP, 0, 32, 0 }, { SB_R_KNEE, 0, 29, 0 },
    { SB_R_ANKLE, 0, 24, 0 }, { SB_R_FOOT, 0, 29, 0 },
    { SB_L_HIP, 0, 32, 0 }, { SB_L_KNEE, 0, 29, 0 },
    { SB_L_ANKLE, 0, 24, 0 }, { SB_L_FOOT, 0, 29, 0 },
    /* mid-limb balls: upper arm, forearm, thigh, shin, both sides */
    { SB_R_SHOULDER, SB_R_ELBOW, 24, 1 },
    { SB_R_ELBOW, SB_R_WRIST, 24, 1 },
    { SB_L_SHOULDER, SB_L_ELBOW, 24, 1 },
    { SB_L_ELBOW, SB_L_WRIST, 24, 1 },
    { SB_R_HIP, SB_R_KNEE, 24, 1 },
    { SB_R_KNEE, SB_R_ANKLE, 24, 1 },
    { SB_L_HIP, SB_L_KNEE, 24, 1 },
    { SB_L_KNEE, SB_L_ANKLE, 24, 1 }
};

/* Skeleton segments drawn as thin lines under the balls. */
static const u8 segments[][2] = {
    { SB_HEAD, SB_NECK }, { SB_NECK, SB_CHEST },
    { SB_CHEST, SB_LUMBAR }, { SB_LUMBAR, SB_PELVIS },
    { SB_CHEST, SB_R_SHOULDER }, { SB_R_SHOULDER, SB_R_ELBOW },
    { SB_R_ELBOW, SB_R_WRIST }, { SB_R_WRIST, SB_R_HAND },
    { SB_CHEST, SB_L_SHOULDER }, { SB_L_SHOULDER, SB_L_ELBOW },
    { SB_L_ELBOW, SB_L_WRIST }, { SB_L_WRIST, SB_L_HAND },
    { SB_PELVIS, SB_R_HIP }, { SB_R_HIP, SB_R_KNEE },
    { SB_R_KNEE, SB_R_ANKLE }, { SB_R_ANKLE, SB_R_FOOT },
    { SB_PELVIS, SB_L_HIP }, { SB_L_HIP, SB_L_KNEE },
    { SB_L_KNEE, SB_L_ANKLE }, { SB_L_ANKLE, SB_L_FOOT }
};
#define SEGMENT_COUNT (sizeof(segments) / sizeof(segments[0]))

/* Joint names and the point the selection ring sits on. */
static const char *joint_name[SB_JOINT_COUNT] = {
    "neck", "abs",
    "R pec", "R shoulder", "R elbow", "R wrist",
    "L pec", "L shoulder", "L elbow", "L wrist",
    "R glute", "R hip", "R knee", "R ankle",
    "L glute", "L hip", "L knee", "L ankle"
};
static const u8 joint_ring_point[SB_JOINT_COUNT] = {
    SB_HEAD, SB_PELVIS,
    SB_R_SHOULDER, SB_R_SHOULDER, SB_R_ELBOW, SB_R_HAND,
    SB_L_SHOULDER, SB_L_SHOULDER, SB_L_ELBOW, SB_L_HAND,
    SB_R_HIP, SB_R_KNEE, SB_R_KNEE, SB_R_ANKLE,
    SB_L_HIP, SB_L_KNEE, SB_L_KNEE, SB_L_ANKLE
};
/* Base diameter (half px, as draw_defs) of the ball each selection
 * ring sits on, so the ring can be sized to the ball. */
static const u8 joint_ring_dia[SB_JOINT_COUNT] = {
    64, 48,
    38, 38, 29, 34,
    38, 38, 29, 34,
    32, 29, 29, 24,
    32, 29, 29, 24
};
static const char *state_name[4] = { "relax", "hold", "contract", "extend" };

/* Palettes: 1..7 normal ramp, 8..14 dark ramp for far side balls. */
static const u16 pal_red[16] = {
    0x0000,
    RGB3_3_3_TO_VDPCOLOR(2,0,0), RGB3_3_3_TO_VDPCOLOR(3,0,0),
    RGB3_3_3_TO_VDPCOLOR(4,0,0), RGB3_3_3_TO_VDPCOLOR(5,1,1),
    RGB3_3_3_TO_VDPCOLOR(6,2,2), RGB3_3_3_TO_VDPCOLOR(7,3,3),
    RGB3_3_3_TO_VDPCOLOR(7,7,7),
    RGB3_3_3_TO_VDPCOLOR(1,0,0), RGB3_3_3_TO_VDPCOLOR(2,0,0),
    RGB3_3_3_TO_VDPCOLOR(2,0,0), RGB3_3_3_TO_VDPCOLOR(3,0,0),
    RGB3_3_3_TO_VDPCOLOR(4,1,1), RGB3_3_3_TO_VDPCOLOR(5,2,2),
    RGB3_3_3_TO_VDPCOLOR(6,5,5),
    RGB3_3_3_TO_VDPCOLOR(7,7,0)
};
static const u16 pal_blue[16] = {
    0x0000,
    RGB3_3_3_TO_VDPCOLOR(0,0,2), RGB3_3_3_TO_VDPCOLOR(0,0,3),
    RGB3_3_3_TO_VDPCOLOR(0,1,4), RGB3_3_3_TO_VDPCOLOR(1,2,5),
    RGB3_3_3_TO_VDPCOLOR(2,3,6), RGB3_3_3_TO_VDPCOLOR(3,4,7),
    RGB3_3_3_TO_VDPCOLOR(7,7,7),
    RGB3_3_3_TO_VDPCOLOR(0,0,1), RGB3_3_3_TO_VDPCOLOR(0,0,2),
    RGB3_3_3_TO_VDPCOLOR(0,0,2), RGB3_3_3_TO_VDPCOLOR(0,1,3),
    RGB3_3_3_TO_VDPCOLOR(1,2,4), RGB3_3_3_TO_VDPCOLOR(2,3,5),
    RGB3_3_3_TO_VDPCOLOR(5,5,6),
    RGB3_3_3_TO_VDPCOLOR(7,7,0)
};
/* PAL3: yellow selection ring. */
static const u16 pal_flash[16] = {
    0x0000,
    RGB3_3_3_TO_VDPCOLOR(7,7,0), RGB3_3_3_TO_VDPCOLOR(7,7,0),
    RGB3_3_3_TO_VDPCOLOR(7,7,0), RGB3_3_3_TO_VDPCOLOR(7,7,0),
    RGB3_3_3_TO_VDPCOLOR(7,7,0), RGB3_3_3_TO_VDPCOLOR(7,7,0),
    RGB3_3_3_TO_VDPCOLOR(7,7,0),
    RGB3_3_3_TO_VDPCOLOR(7,7,0), RGB3_3_3_TO_VDPCOLOR(7,7,0),
    RGB3_3_3_TO_VDPCOLOR(7,7,0), RGB3_3_3_TO_VDPCOLOR(7,7,0),
    RGB3_3_3_TO_VDPCOLOR(7,7,0), RGB3_3_3_TO_VDPCOLOR(7,7,0),
    RGB3_3_3_TO_VDPCOLOR(7,7,0),
    RGB3_3_3_TO_VDPCOLOR(7,7,7)
};
/* PAL0: background, floor, skeleton lines, text.
 * Index 5 light gray line, 6 dim line for far side, 15 text. */
static const u16 pal_bg[16] = {
    RGB3_3_3_TO_VDPCOLOR(0,0,1),
    RGB3_3_3_TO_VDPCOLOR(1,1,2), RGB3_3_3_TO_VDPCOLOR(1,2,2),
    RGB3_3_3_TO_VDPCOLOR(2,3,3), RGB3_3_3_TO_VDPCOLOR(3,4,4),
    RGB3_3_3_TO_VDPCOLOR(5,5,5), RGB3_3_3_TO_VDPCOLOR(2,2,3),
    RGB3_3_3_TO_VDPCOLOR(0,0,0), RGB3_3_3_TO_VDPCOLOR(0,0,0),
    RGB3_3_3_TO_VDPCOLOR(0,0,0), RGB3_3_3_TO_VDPCOLOR(0,0,0),
    RGB3_3_3_TO_VDPCOLOR(0,0,0), RGB3_3_3_TO_VDPCOLOR(0,0,0),
    RGB3_3_3_TO_VDPCOLOR(0,0,0), RGB3_3_3_TO_VDPCOLOR(0,0,0),
    RGB3_3_3_TO_VDPCOLOR(7,7,7)
};

/* Floor tiles: bright top edge, then dark fill. Palette 0 indices. */
static const u32 floor_tiles[16] = {
    0x44444444, 0x44444444, 0x22222222, 0x22222222,
    0x11111111, 0x11111111, 0x11111111, 0x11111111,
    0x11111111, 0x11111111, 0x11111111, 0x11111111,
    0x11111111, 0x11111111, 0x11111111, 0x11111111
};

static sb_body bodies[2];
/* Previous step positions for interpolation, [body][point][xyz]. */
static fx prev_pos[2][SB_POINT_COUNT][3];

static u16 bench_pair_steps;   /* both bodies stepped, per second */
static u16 bench_line_builds;  /* skeleton line raster builds/s */
static u16 bench_draw_builds;  /* projection+sort+sprite builds/s */
static u16 bench_proj_builds;  /* projection+rotation only, /s */
static u16 worst_scanline;     /* playback/attract, both full */
static u16 worst_scan_focus;   /* focus planning scanline worst */
static u16 bench_focus_draws;  /* focus planning draw builds/s */
static u16 sprite_count;       /* sprites in last draw */
static u16 sprite_count_focus; /* sprites in focus planning draw */
static u8 planning_player;     /* 0 or 1, sequential planning */
static bool in_playback;       /* both full detail when TRUE */
static bool force_scan_count;  /* benchmarks: count every draw */
static u16 worst_line_tiles;   /* max dynamic line tiles in a frame */
static bool lines_dirty = TRUE;
static u32 sim_steps;        /* physics steps simulated this match */
static u16 turn_frame;       /* steps done in current turn, 0..5 */
static u32 match_frames;     /* VBlank frames since match start */
static u32 plan_frames;      /* VBlank frames planning this turn */
/* Camera yaw in 1/64 turns, pitch preset 0 normal, 1 high. */
static u8 cam_yaw = 4;       /* 22.5 degrees, angled default */
static u8 cam_pitch = 0;
static u8 cam_preset = 1;    /* index into preset table, 255 custom */
/* Auto-framing: scale 8.8 (256 = 1.0), clamped 0.5..1.25, and
 * smoothed bounding-box center in base projected pixels. */
static s16 cam_scale = 256;
static s16 cam_cx = 160;
static s16 cam_cy = 120;
static const s16 sin_table[64] = {
    0, 25, 50, 74, 98, 121, 142, 162,
    181, 198, 213, 226, 237, 245, 251, 255,
    256, 255, 251, 245, 237, 226, 213, 198,
    181, 162, 142, 121, 98, 74, 50, 25,
    0, -25, -50, -74, -98, -121, -142, -162,
    -181, -198, -213, -226, -237, -245, -251, -255,
    -256, -255, -251, -245, -237, -226, -213, -198,
    -181, -162, -142, -121, -98, -74, -50, -25
};
static const s16 cos_table[64] = {
    256, 255, 251, 245, 237, 226, 213, 198,
    181, 162, 142, 121, 98, 74, 50, 25,
    0, -25, -50, -74, -98, -121, -142, -162,
    -181, -198, -213, -226, -237, -245, -251, -255,
    -256, -255, -251, -245, -237, -226, -213, -198,
    -181, -162, -142, -121, -98, -74, -50, -25,
    0, 25, 50, 74, 98, 121, 142, 162,
    181, 198, 213, 226, 237, 245, 251, 255
};
static const struct { u8 yaw, pitch; const char *name; } cam_presets[5] = {
    { 0, 0, "side" }, { 4, 0, "angled" }, { 16, 0, "front" },
    { 60, 0, "angled2" }, { 4, 1, "high" }
};

/* Skeleton line layer state. Pool tiles are allocated per redraw to
 * the BG_B cells the lines touch; tilemap rows are DMAed with the
 * tile data in VBlank. Buffers are static so queued DMA sources
 * stay valid until the transfer runs. */
static u32 line_pool[LINE_POOL * 8];
static u8 line_cell[LINE_ROWS * 40];
static u16 line_map[LINE_ROWS][40];
static u16 line_tiles_used;
static u32 line_row_mask;      /* rows with line cells this build */
static u32 line_prev_row_mask; /* rows queued last build, to clear */

static void reset_bodies(void)
{
    u16 i;
    sb_body_init(&bodies[0]);
    sb_body_translate(&bodies[0], FX_MILLI(-800), 0, 0);
    sb_body_init(&bodies[1]);
    /* Mirror player 2 to face -X, then place right of center. */
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        bodies[1].points[i].x = -bodies[1].points[i].x;
        bodies[1].points[i].px = -bodies[1].points[i].px;
    }
    sb_body_translate(&bodies[1], FX_MILLI(800), 0, 0);
    sb_body_set_all_joint_states(&bodies[1], SB_HOLD);
    /* ROM solver budget: fewer passes than host defaults (4x3).
     * Turn playback interpolates, so step rate can stay low. */
    bodies[0].substeps = 4; bodies[0].iterations = 1;
    bodies[1].substeps = 4; bodies[1].iterations = 1;
    lines_dirty = TRUE;
}

static void snapshot_prev(void)
{
    u16 b, i;
    for (b = 0; b < 2; b++)
        for (i = 0; i < SB_POINT_COUNT; i++)
        {
            prev_pos[b][i][0] = bodies[b].points[i].x;
            prev_pos[b][i][1] = bodies[b].points[i].y;
            prev_pos[b][i][2] = bodies[b].points[i].z;
        }
}

/* fx value times a small scale, in pixels: v * scale / 65536.
 * Split into whole units and the next byte so every multiply is
 * 16-bit (muls.w) and no unaligned load can be generated. */
static s16 fx_to_px(fx v, s16 scale)
{
    s16 hi = (s16)(v >> 16);
    u16 lo = (u16)((v >> 8) & 255);
    s32 px = (s32)hi * scale + (((s32)lo * scale) >> 8);
    return (s16)px;
}

/* Project one point. Camera slightly angled: world X across screen,
 * Z (lateral) shifts x and y a little and drives size and order.
 * interp 0..FRAMES_PER_STEP blends prev_pos toward current. */
static void project(u16 body, u16 point, u16 interp,
                    s16 *out_x, s16 *out_y, fx *out_z)
{
    const sb_point *p = &bodies[body].points[point];
    fx x = p->x, y = p->y, z = p->z;
    if (interp < FRAMES_PER_STEP)
    {
        fx t = (fx)(((s32)interp + 1) * FX_ONE / FRAMES_PER_STEP);
        x = prev_pos[body][point][0] +
            fx_mul(p->x - prev_pos[body][point][0], t);
        y = prev_pos[body][point][1] +
            fx_mul(p->y - prev_pos[body][point][1], t);
        z = prev_pos[body][point][2] +
            fx_mul(p->z - prev_pos[body][point][2], t);
    }
    /* Rotate around Y by camera yaw, then project. All 16-bit
     * multiplies: positions to 8.8, sin/cos 8.8, screen px from
     * 8.8. Depth rz drives sort order and far-side darkening. */
    {
        s16 x8 = (s16)(x >> 8);
        s16 z8 = (s16)(z >> 8);
        s16 c = cos_table[cam_yaw & 63];
        s16 sn = sin_table[cam_yaw & 63];
        s16 rx8 = (s16)(((s32)x8 * c + (s32)z8 * sn) >> 8);
        s16 rz8 = (s16)(((s32)z8 * c - (s32)x8 * sn) >> 8);
        s16 y_scale = cam_pitch ? 52 : 88;
        s16 d_scale = cam_pitch ? 44 : 20;
        *out_x = (s16)(160 + (((s32)rx8 * 84) >> 8));
        *out_y = (s16)(196 - fx_to_px(y, y_scale)
                           + (((s32)rz8 * d_scale) >> 8));
        z = (fx)rz8 << 8;
    }
    *out_z = z;
}

/* Projected screen positions cache, [body][point]. */
static s16 proj_x[2][SB_POINT_COUNT];
static s16 proj_y[2][SB_POINT_COUNT];
static fx proj_z[2][SB_POINT_COUNT];

static void compute_proj(u16 interp, bool update_framing)
{
    u16 b, i;
    s16 min_x = 32767, max_x = -32768, min_y = 32767, max_y = -32768;
    for (b = 0; b < 2; b++)
        for (i = 0; i < SB_POINT_COUNT; i++)
        {
            project(b, i, interp, &proj_x[b][i], &proj_y[b][i],
                    &proj_z[b][i]);
            if (proj_x[b][i] < min_x) min_x = proj_x[b][i];
            if (proj_x[b][i] > max_x) max_x = proj_x[b][i];
            if (proj_y[b][i] < min_y) min_y = proj_y[b][i];
            if (proj_y[b][i] > max_y) max_y = proj_y[b][i];
        }
    if (update_framing)
    {
        /* Fit both fighters with margin: 288 px wide, 160 tall
         * (HUD top, floor bottom). Clamp scale so close fighters
         * do not zoom absurdly and far fighters do not shrink to
         * dots; beyond that, center midpoint and accept clipping. */
        s16 w, h;
        if (max_y < 196) max_y = 196; /* keep floor in frame */
        if (min_y > 60) min_y = 60;
        w = max_x - min_x + 16;
        h = max_y - min_y + 16;
        s32 target = (288 * 256) / w;
        s32 target_h = (172 * 256) / h;
        s16 tcx = (min_x + max_x) / 2;
        s16 tcy = (min_y + max_y) / 2;
        if (target_h < target) target = target_h;
        if (target > 320) target = 320;
        if (target < 128) target = 128;
        /* Smooth: move 1/8 toward target each frame. */
        if ((s16)target != cam_scale || tcx != cam_cx || tcy != cam_cy)
            lines_dirty = TRUE;
        cam_scale += (s16)(((s16)target - cam_scale) / 8);
        if (cam_scale == (s16)target - 1 || cam_scale == (s16)target + 1)
            cam_scale = (s16)target;
        cam_cx += (tcx - cam_cx) / 8;
        cam_cy += (tcy - cam_cy) / 8;
    }
    /* Apply scale around smoothed center, screen center 160,120. */
    for (b = 0; b < 2; b++)
        for (i = 0; i < SB_POINT_COUNT; i++)
        {
            proj_x[b][i] = (s16)(160 +
                (((s32)(proj_x[b][i] - cam_cx) * cam_scale) >> 8));
            proj_y[b][i] = (s16)(120 +
                (((s32)(proj_y[b][i] - cam_cy) * cam_scale) >> 8));
        }
}

/* ------------------------------------------------------------------ */
/* Skeleton lines into BG_B dynamic tiles                             */
/* ------------------------------------------------------------------ */

static void line_plot(s16 x, s16 y, u8 color)
{
    u16 row, col, idx;
    u32 *word;
    u16 shift;
    if (x < 0 || x >= 320) return;
    if (y < LINE_Y0 * 8 || y >= (LINE_Y0 + LINE_ROWS) * 8) return;
    row = (y >> 3) - LINE_Y0;
    col = x >> 3;
    idx = line_cell[row * 40 + col];
    if (idx == 255)
    {
        if (line_tiles_used >= LINE_POOL) return;
        idx = line_tiles_used++;
        line_cell[row * 40 + col] = (u8)idx;
        {
            u32 *t = &line_pool[idx * 8];
            t[0] = t[1] = t[2] = t[3] = 0;
            t[4] = t[5] = t[6] = t[7] = 0;
        }
        line_row_mask |= (u32)1 << row;
    }
    word = &line_pool[idx * 8 + (y & 7)];
    shift = (7 - (x & 7)) * 4;
    *word = (*word & ~((u32)0xF << shift)) | ((u32)color << shift);
}

static void line_draw(s16 x0, s16 y0, s16 x1, s16 y1, u8 color)
{
    /* DDA in 8.8, plot every 3rd pixel along the segment. The
     * Bresenham form looped per pixel and measured 16 builds/s;
     * dotted lines do not need per-pixel stepping. */
    s16 dx = x1 - x0;
    s16 dy = y1 - y0;
    s16 adx = dx >= 0 ? dx : -dx;
    s16 ady = dy >= 0 ? dy : -dy;
    s16 steps = (adx > ady ? adx : ady) / 3;
    s32 x = (s32)x0 << 8;
    s32 y = (s32)y0 << 8;
    s32 ix, iy;
    s16 i;
    if (steps < 1) steps = 1;
    ix = ((s32)dx << 8) / steps;
    iy = ((s32)dy << 8) / steps;
    for (i = 0; i <= steps; i++)
    {
        line_plot((s16)(x >> 8), (s16)(y >> 8), color);
        x += ix;
        y += iy;
    }
}

/* Rasterise all skeleton segments and build tilemap rows in RAM.
 * No VRAM writes here, so this is the part the boot benchmark times. */
/* focus -1: both full. 0/1: that player is planning, opponent
 * lines drawn dim (color 6) so the active fighter pops. */
static void build_lines(u16 interp, s8 focus)
{
    u16 b, s, row, col;
    compute_proj(interp, FALSE);
    memset(line_cell, 255, sizeof(line_cell));
    line_tiles_used = 0;
    line_row_mask = 0;
    for (b = 0; b < 2; b++)
    {
        for (s = 0; s < SEGMENT_COUNT; s++)
        {
            u8 color = ((proj_z[b][segments[s][0]] +
                         proj_z[b][segments[s][1]]) / 2 <
                        FX_MILLI(-140)) ? 6 : 5;
            if (focus >= 0 && b != (u16)focus) color = 6;
            line_draw(proj_x[b][segments[s][0]],
                      proj_y[b][segments[s][0]],
                      proj_x[b][segments[s][1]],
                      proj_y[b][segments[s][1]], color);
        }
    }
    /* Clear ALL rows first. Rows that had lines last build but not
     * this one are re-queued to erase them; if their map still held
     * old tile indices, those indices now point at pool tiles reused
     * for other cells and orphan dots appear across the screen.
     * That was the floating-lines bug in Dayset's screenshot. */
    memset(line_map, 0, sizeof(line_map));
    for (row = 0; row < LINE_ROWS; row++)
    {
        if (!(line_row_mask & ((u32)1 << row))) continue;
        for (col = 0; col < 40; col++)
        {
            u8 idx = line_cell[row * 40 + col];
            if (idx != 255)
                line_map[row][col] =
                    TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
                                   LINE_TILE + idx);
        }
    }
    if (line_tiles_used > worst_line_tiles)
        worst_line_tiles = line_tiles_used;
}

/* Queue tile data plus tilemap rows for VBlank DMA. Rows that had
 * lines last build but not this one are queued too, to clear them. */
static void queue_lines(void)
{
    u16 row;
    u32 rows = line_row_mask | line_prev_row_mask;
    if (line_tiles_used > 0)
        DMA_queueDma(DMA_VRAM, line_pool, LINE_TILE * 32,
                     line_tiles_used * 16, 2);
    for (row = 0; row < LINE_ROWS; row++)
    {
        if (rows & ((u32)1 << row))
            DMA_queueDma(DMA_VRAM, line_map[row],
                         VDP_getPlaneAddress(BG_B, 0, row + LINE_Y0),
                         40, 2);
    }
    line_prev_row_mask = line_row_mask;
}

/* ------------------------------------------------------------------ */
/* Benchmarks                                                         */
/* ------------------------------------------------------------------ */

static volatile u16 vint_count;
static void vint_cb(void) { vint_count++; }

static void draw_bodies(u16 interp, u16 sel_joint, bool ring_on, s8 focus);

static void run_benchmarks(void)
{
    static sb_body bench[2];
    u16 start, steps = 0;

    bench[0] = bodies[0];
    bench[1] = bodies[1];
    SYS_setVIntCallback(vint_cb);
    SYS_doVBlankProcess();
    /* Physics bench over 60 frames, not 30: at about 7 pair-steps/s
     * the 30-frame window quantises to 6 or 8 and hides real
     * changes (v6 pec/glute cost read as 8 to 6). 60 frames gives
     * 1/s resolution for half a second more boot time. */
    start = vint_count;
    while ((u16)(vint_count - start) < 60)
    {
        sb_body_step(&bench[0]);
        sb_body_step(&bench[1]);
        steps++;
        if ((steps & 31) == 0)
        {
            bench[0] = bodies[0];
            bench[1] = bodies[1];
        }
    }
    bench_pair_steps = steps; /* pair-steps per 60 frames = per s */

    /* Line raster cost: full skeleton build, no DMA queued. */
    steps = 0;
    start = vint_count;
    while ((u16)(vint_count - start) < 30)
    {
        build_lines(FRAMES_PER_STEP, -1);
        steps++;
    }
    bench_line_builds = steps * 2;

    /* Projection + camera rotation only: 42 points. */
    steps = 0;
    start = vint_count;
    while ((u16)(vint_count - start) < 30)
    {
        compute_proj(FRAMES_PER_STEP, TRUE);
        steps++;
    }
    bench_proj_builds = steps * 2;

    /* Full ball draw: projection, depth sort, sprite table, DMA
     * queue flush. This is the per-frame render cost. */
    /* Scanline worst measured untimed, counting every draw in
     * the timed loops would pollute the draw rate. */
    force_scan_count = TRUE;
    draw_bodies(FRAMES_PER_STEP, 0, FALSE, -1);
    draw_bodies(FRAMES_PER_STEP, 0, TRUE, 0);
    force_scan_count = FALSE;
    steps = 0;
    start = vint_count;
    while ((u16)(vint_count - start) < 30)
    {
        draw_bodies(FRAMES_PER_STEP, 0, FALSE, -1);
        DMA_flushQueue();
        steps++;
    }
    bench_draw_builds = steps * 2;

    /* Focus planning draw: active full, opponent simplified. */
    steps = 0;
    start = vint_count;
    while ((u16)(vint_count - start) < 30)
    {
        draw_bodies(FRAMES_PER_STEP, 0, TRUE, 0);
        DMA_flushQueue();
        steps++;
    }
    bench_focus_draws = steps * 2;
    SYS_setVIntCallback(NULL);
    lines_dirty = TRUE;
}

/* ------------------------------------------------------------------ */
/* Balls                                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    s16 x, y;       /* center */
    fx z;
    u8 dia;         /* diameter px, 5..32 */
    u8 pal;
    u8 dark;        /* ball: far ramp. eyes: offset variant 0..2 */
    u8 head;
    u8 detail;      /* 0 ball, 1 eyes, 2 belt, 4 cuff/shoe ring */
} draw_ball;

/* Simplified opponent in focus planning: joint balls only, no
 * mid-limb fill, no neck/lumbar/ankle. Indices into draw_defs. */
static const u8 simple_defs[15] = {
    0, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 14, 15, 16, 18
};

/* Continuous desired diameter: base px times camera zoom (8.8,
 * clamped 0.50..1.25 by framing) times a depth factor. Depth z is
 * rotated depth, positive near. Factor is 1.0 at z 0, about plus
 * or minus 10 percent at the extremes, clamped 230..282 in 8.8 so
 * rotation grows and shrinks balls smoothly through the 1 px size
 * set instead of one coarse step at a far-side threshold. Rounded
 * to nearest px, clamped to the generated 5..32 range. Base is in
 * half px. Desired ranges: 12 px wants 5..17, 14.5 wants 7..20,
 * 16 wants 7..22, 17 wants 8..23, shoulder 19 wants 9..26 (no
 * clipping at the 32 cap even at max zoom and depth), torso 24
 * wants 11..32, head 32 wants 14..32. */
static u8 desired_dia(u8 base, fx z)
{
    s16 factor = (s16)(256 + ((z >> 8) >> 3));
    s32 dia;
    if (factor < 230) factor = 230;
    if (factor > 282) factor = 282;
    /* 16-bit operands only: base*zoom fits 16 bits (max 64*320),
     * shifted down 5 (base is half px), times factor is one
     * muls.w. The direct 32-bit form is a library call on 68000
     * and cost draw rate. Truncation error under 0.1 px. */
    dia = (((s32)(s16)(((s16)base * cam_scale) >> 5) * factor)
           + 2048) >> 12;
    if (dia < BALL_DIA_MIN) dia = BALL_DIA_MIN;
    if (dia > BALL_DIA_MAX) dia = BALL_DIA_MAX;
    return (u8)dia;
}

/* Detail overlay size bucket for a ball diameter: detail tiles
 * exist at 16/24/32 only, coarse steps are invisible on a stripe
 * or eye pair. Returns bucket 0..2 and container px via dia. */
static u8 detail_bucket(u8 dia)
{
    return (dia <= 20) ? 0 : (dia <= 28) ? 1 : 2;
}

/* Facing vs camera for the eyes overlay. Body frame: up is
 * pelvis to chest, lateral is right to left shoulder, facing is
 * up cross lateral (guard pose faces +X, mirrored body -X).
 * Returns eye offset variant 0 left, 1 center, 2 right, or 255
 * when the fighter faces away and eyes must hide. Screen and
 * toward components use the same yaw rotation as project(). */
static u8 eyes_variant(u16 b)
{
    const sb_point *pel = &bodies[b].points[SB_PELVIS];
    const sb_point *che = &bodies[b].points[SB_CHEST];
    const sb_point *rs = &bodies[b].points[SB_R_SHOULDER];
    const sb_point *ls = &bodies[b].points[SB_L_SHOULDER];
    s16 upx = (s16)((che->x - pel->x) >> 8);
    s16 upy = (s16)((che->y - pel->y) >> 8);
    s16 upz = (s16)((che->z - pel->z) >> 8);
    s16 lx = (s16)((ls->x - rs->x) >> 8);
    s16 ly = (s16)((ls->y - rs->y) >> 8);
    s16 lz = (s16)((ls->z - rs->z) >> 8);
    /* facing = up x lateral, 8.8 components scaled down */
    s16 fx8 = (s16)(((s32)upy * lz - (s32)upz * ly) >> 6);
    s16 fz8 = (s16)(((s32)upx * ly - (s32)upy * lx) >> 6);
    s16 c = cos_table[cam_yaw & 63];
    s16 sn = sin_table[cam_yaw & 63];
    s16 screen = (s16)(((s32)fx8 * c + (s32)fz8 * sn) >> 8);
    s16 toward = (s16)(((s32)fz8 * c - (s32)fx8 * sn) >> 8);
    if (toward < -150 && screen > -90 && screen < 90)
        return 255; /* back of head to camera */
    if (screen < -70) return 0;
    if (screen > 70) return 2;
    return 1;
}

static void add_detail(draw_ball *balls, u16 *n, u16 b, u16 point,
                       u8 detail, u8 variant, u8 base_dia)
{
    draw_ball *ball = &balls[(*n)++];
    u8 dia = desired_dia(base_dia, proj_z[b][point]);
    ball->x = proj_x[b][point];
    ball->y = proj_y[b][point];
    ball->z = proj_z[b][point] + FX_MILLI(12); /* sort over its ball */
    ball->head = 0;
    ball->detail = detail;
    ball->dark = variant;
    if (detail == 4)
    {
        /* Cuff/shoe ring reuses selection ring tiles, black in
         * PAL0. Sized a little over the hand/foot ball. */
        u8 rd = (u8)((dia + 1) & ~1);
        if (rd < RING_DIA_MIN) rd = RING_DIA_MIN;
        if (rd > 32) rd = 32;
        ball->dia = rd;
        ball->pal = PAL0;
    }
    else
    {
        ball->dia = (u8)(16 << detail_bucket(dia));
        if (ball->dia > 32) ball->dia = 32;
        if (detail_bucket(dia) == 1) ball->dia = 24;
        ball->pal = (detail == 2) ? PAL3 : PAL0;
    }
}

static void draw_bodies(u16 interp, u16 sel_joint, bool ring_on,
                        s8 focus)
{
    draw_ball balls[DRAW_COUNT * 2 + 12];
    u16 n = 0, b, d, i, j;
    u16 line_count[224];
    u16 worst = 0;
    bool count_scan;

    compute_proj(interp, TRUE);
    for (b = 0; b < 2; b++)
    {
        bool full = (focus < 0 || b == (u16)focus);
        u16 count = full ? DRAW_COUNT : 15;
        for (d = 0; d < count; d++)
        {
            const draw_def *def = &draw_defs[full ? d : simple_defs[d]];
            draw_ball *ball = &balls[n++];
            fx z = proj_z[b][def->a];
            ball->x = proj_x[b][def->a];
            ball->y = proj_y[b][def->a];
            if (def->kind == 1)
            {
                ball->x = (ball->x + proj_x[b][def->b]) / 2;
                ball->y = (ball->y + proj_y[b][def->b]) / 2;
                z = (z + proj_z[b][def->b]) / 2;
            }
            ball->z = z;
            ball->head = (def->kind == 2) ? 1 : 0;
            ball->detail = 0;
            /* Far side darker. Simplified opponent always dim:
             * present for aiming, clearly not the active fighter.
             * Size continuous in depth and zoom, see desired_dia. */
            ball->dark = (!full || z < FX_MILLI(-140)) ? 1 : 0;
            ball->dia = desired_dia(def->dia, z);
            if (!full)
            {
                ball->dia = (u8)((ball->dia * 3) / 4);
                if (ball->dia < BALL_DIA_MIN) ball->dia = BALL_DIA_MIN;
            }
            if (ball->head && ball->dia < HEAD_DIA_MIN)
                ball->dia = HEAD_DIA_MIN;
            ball->pal = (b == 0) ? PAL1 : PAL2;
        }
        if (full)
        {
            /* Detail overlays, information first: eyes show
             * facing, belt marks pelvis, black rings mark
             * hands and feet so limb
             * ends read at a glance. */
            u8 eyes = eyes_variant(b);
            if (eyes != 255)
                add_detail(balls, &n, b, SB_HEAD, 1, eyes, 64);
            add_detail(balls, &n, b, SB_PELVIS, 2, 0, 48);
            add_detail(balls, &n, b, SB_R_HAND, 4, 0, 34);
            add_detail(balls, &n, b, SB_L_HAND, 4, 0, 34);
            add_detail(balls, &n, b, SB_R_FOOT, 4, 0, 29);
            add_detail(balls, &n, b, SB_L_FOOT, 4, 0, 29);
        }
    }

    /* Depth sort, near first. Sprite 0 is the selection ring, so
     * balls start at sprite 1. */
    for (i = 1; i < n; i++)
    {
        draw_ball tmp = balls[i];
        j = i;
        while (j > 0 && balls[j - 1].z < tmp.z)
        {
            balls[j] = balls[j - 1];
            j--;
        }
        balls[j] = tmp;
    }

    /* Scanline counting is debug only: do it every 30th draw,
     * not every frame. It was a measurable slice of draw cost. */
    {
        static u16 draw_count;
        count_scan = force_scan_count || ((draw_count++ % 30) == 0);
        if (count_scan)
            for (i = 0; i < 224; i++) line_count[i] = 0;
    }

    /* Selection ring over the ball, ball stays readable under it. */
    {
        s16 rx = -32, ry = -32;
        u8 ring_dia = 32;
        u16 ring_px = 32;
        if (ring_on)
        {
            u16 pt = joint_ring_point[sel_joint];
            u16 pb = (focus >= 0) ? (u16)focus : 0;
            u8 dia = desired_dia(joint_ring_dia[sel_joint],
                                 proj_z[pb][pt]);
            ring_dia = (u8)((dia + 7) & ~1);
            if (ring_dia < RING_DIA_MIN) ring_dia = RING_DIA_MIN;
            if (ring_dia > 32) ring_dia = 32;
            ring_px = ball_container_px[ring_dia - BALL_DIA_MIN];
            rx = proj_x[pb][pt] - (ring_dia >> 1) -
                 ((ring_px - ring_dia) >> 1);
            ry = proj_y[pb][pt] - (ring_dia >> 1) -
                 ((ring_px - ring_dia) >> 1);
        }
        VDP_setSpriteFull(0, rx, ry,
                          SPRITE_SIZE(ring_px >> 3, ring_px >> 3),
                          TILE_ATTR_FULL(PAL3, TRUE, FALSE, FALSE,
                                         BALL_TILE +
                                         ring_tile[(ring_dia -
                                                    RING_DIA_MIN) >> 1]),
                          1);
        if (ring_on && count_scan)
        {
            s16 ly;
            for (ly = ry; ly < ry + (s16)ring_px; ly++)
                if (ly >= 0 && ly < 224) line_count[ly]++;
        }
    }

    for (i = 0; i < n; i++)
    {
        draw_ball *ball = &balls[i];
        u16 px = ball_container_px[ball->dia - BALL_DIA_MIN];
        /* Center the ball, not the container: sprite origin is
         * center minus half diameter minus container pad. Detail
         * overlays are container-sized, centered directly. */
        s16 sx = ball->x - (ball->dia >> 1) - ((px - ball->dia) >> 1);
        s16 sy = ball->y - (ball->dia >> 1) - ((px - ball->dia) >> 1);
        u16 tile;
        s16 ly;
        if (ball->detail == 1)
        {
            static const u16 *eyes_tables[3] = {
                eyes_l_tile, eyes_c_tile, eyes_r_tile
            };
            tile = BALL_TILE +
                eyes_tables[ball->dark][detail_bucket(ball->dia)];
            px = ball->dia;
            sx = ball->x - (px >> 1);
            sy = ball->y - (px >> 1);
        }
        else if (ball->detail == 2)
        {
            tile = BALL_TILE + belt_tile[detail_bucket(ball->dia)];
            px = ball->dia;
            sx = ball->x - (px >> 1);
            sy = ball->y - (px >> 1);
        }
        else if (ball->detail == 4)
        {
            tile = BALL_TILE +
                ring_tile[(ball->dia - RING_DIA_MIN) >> 1];
        }
        else if (ball->head)
            tile = BALL_TILE + (ball->dark ?
                head_tile_dark[ball->dia - HEAD_DIA_MIN] :
                head_tile[ball->dia - HEAD_DIA_MIN]);
        else
            tile = BALL_TILE + (ball->dark ?
                sphere_tile_dark[ball->dia - BALL_DIA_MIN] :
                sphere_tile[ball->dia - BALL_DIA_MIN]);
        VDP_setSpriteFull(i + 1, sx, sy,
                          SPRITE_SIZE(px >> 3, px >> 3),
                          TILE_ATTR_FULL(ball->pal, TRUE, FALSE, FALSE,
                                         tile),
                          (i + 2 < n + 1) ? i + 2 : 0);
        if (count_scan)
            for (ly = sy; ly < sy + (s16)px; ly++)
            {
                if (ly >= 0 && ly < 224)
                {
                    line_count[ly]++;
                    if (line_count[ly] > worst) worst = line_count[ly];
                }
            }
    }
    sprite_count = n + 1;
    if (focus >= 0)
    {
        sprite_count_focus = n + 1;
        if (worst > worst_scan_focus) worst_scan_focus = worst;
    }
    else if (worst > worst_scanline) worst_scanline = worst;
    VDP_updateSprites(n + 1, DMA);
}

static void format_time(char *buf, u32 frames)
{
    u32 sec = frames / 60;
    sprintf(buf, "%lu:%02lu.%lu", sec / 60, sec % 60,
            (frames % 60) / 6);
}

static void draw_hud(u16 sel_joint, bool title, u16 turn)
{
    char buf[64];
    char tbuf[16];
    if (title)
    {
        VDP_drawTextFill("", 1, 1, 38);
        VDP_drawTextFill("", 1, 2, 38);
        VDP_drawTextFill("S E G A B A S H", 12, 1, 16);
        VDP_drawTextFill("turn-based ball fighting", 8, 2, 24);
        VDP_drawTextFill("", 1, 3, 38);
        VDP_drawTextFill("", 1, 4, 38);
        return;
    }
    if (in_playback)
        sprintf(buf, "SEGABASH turn %u  playback view %s", turn,
                cam_preset < 5 ? cam_presets[cam_preset].name : "custom");
    else
        sprintf(buf, "SEGABASH turn %u  P%u plan view %s", turn,
                planning_player + 1,
                cam_preset < 5 ? cam_presets[cam_preset].name : "custom");
    VDP_drawTextFill(buf, 1, 1, 38);
    /* Only the active player's joint state is shown. Opponent
     * states stay hidden during sequential planning, fairness. */
    sprintf(buf, "joint: %-10s %s", joint_name[sel_joint],
            state_name[bodies[planning_player].joints[sel_joint].state]);
    VDP_drawTextFill(buf, 1, 2, 38);
    format_time(tbuf, match_frames);
    sprintf(buf, "f %lu  tf %u/%u  time %s",
            sim_steps, turn_frame, TURN_STEPS, tbuf);
    VDP_drawTextFill(buf, 1, 3, 38);
    format_time(tbuf, plan_frames);
    sprintf(buf, "plan %s", tbuf);
    VDP_drawTextFill(buf, 1, 4, 38);
    sprintf(buf, "p%u ln%u dr%u fd%u pj%u scan%u/%u z%u%%",
            bench_pair_steps, bench_line_builds, bench_draw_builds,
            bench_focus_draws, bench_proj_builds,
            worst_scan_focus, worst_scanline,
            (cam_scale * 100) >> 8);
    VDP_drawTextFill(buf, 1, 26, 38);
    VDP_drawText("ud joint lr cam A/B/C Start=next", 1, 27);
}

int main(bool hardReset)
{
    u16 sel = SB_J_R_ELBOW;
    u16 frame = 0;
    u16 turn = 0;
    u16 prev_pad = 0;
    bool start_used_for_cam = FALSE;
    bool title = TRUE;   /* attract replay behind title */
    /* Demo script: punch, back to guard, knee lift, foot down,
     * left punch, back to guard. Moves that keep a readable figure
     * and return to guard, no abs or hip folding (v1 failure). */
    static const u8 demo_script[][2] = {
        { SB_J_R_ELBOW, SB_EXTEND },
        { SB_J_R_ELBOW, SB_CONTRACT },
        { SB_J_R_HIP, SB_CONTRACT },
        { SB_J_R_HIP, SB_EXTEND },
        { SB_J_L_ELBOW, SB_EXTEND },
        { SB_J_L_ELBOW, SB_CONTRACT }
    };
    u16 demo_phase = 0;
    u16 demo_turn = 0;
    u16 play_steps_left = 0;
    u16 play_phase = 0;

    (void)hardReset;

    PAL_setPalette(PAL0, pal_bg, DMA);
    PAL_setPalette(PAL1, pal_red, DMA);
    PAL_setPalette(PAL2, pal_blue, DMA);
    PAL_setPalette(PAL3, pal_flash, DMA);
    VDP_loadTileData(sphere_tiles_all, BALL_TILE, SPHERE_TILE_COUNT, DMA);
    VDP_loadTileData(floor_tiles, FLOOR_TILE, 2, DMA);
    VDP_fillTileMapRect(BG_B, 0, 0, LINE_Y0, 40, LINE_ROWS);
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
                                             FLOOR_TILE), 0, 25, 40, 1);
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
                                             FLOOR_TILE + 1), 0, 26, 40, 2);

    reset_bodies();
    snapshot_prev();
    VDP_drawText("SEGABASH spike2", 1, 1);
    VDP_drawText("benchmarking...", 1, 2);
    draw_bodies(FRAMES_PER_STEP, sel, FALSE, -1);
    build_lines(FRAMES_PER_STEP, -1);
    queue_lines();
    lines_dirty = FALSE;
    SYS_doVBlankProcess();
    run_benchmarks();

    /* Demo starts by extending the right elbow: a punch from guard. */
    sb_body_set_joint_state(&bodies[0], demo_script[0][0],
                            demo_script[0][1]);
    sel = demo_script[0][0];
    demo_phase = 15;
    lines_dirty = TRUE;
    draw_hud(sel, title, turn);

    while (TRUE)
    {
        u16 pad = JOY_readJoypad(JOY_1);
        u16 pressed = pad & ~prev_pad;
        u16 released = prev_pad & ~pad;
        prev_pad = pad;

        /* Camera: Left/Right rotate yaw in 5.625 degree steps,
         * hold to keep rotating. Mode or Z cycles presets. On a
         * 3-button pad, hold Start and tap Left/Right to cycle
         * presets; the turn then starts on Start release only if
         * Start was not used for the camera. */
        if (pressed & (BUTTON_MODE | BUTTON_Z))
        {
            cam_preset = (cam_preset + 1) % 5;
            cam_yaw = cam_presets[cam_preset].yaw;
            cam_pitch = cam_presets[cam_preset].pitch;
            lines_dirty = TRUE;
            if (!title) draw_hud(sel, title, turn);
        }
        else if ((pad & BUTTON_START) && !title &&
                 (pressed & (BUTTON_LEFT | BUTTON_RIGHT)))
        {
            cam_preset = (pressed & BUTTON_RIGHT) ?
                (cam_preset + 1) % 5 : (cam_preset + 4) % 5;
            cam_yaw = cam_presets[cam_preset].yaw;
            cam_pitch = cam_presets[cam_preset].pitch;
            start_used_for_cam = TRUE;
            lines_dirty = TRUE;
            draw_hud(sel, title, turn);
        }
        else if ((pad & (BUTTON_LEFT | BUTTON_RIGHT)) &&
                 ((pressed & (BUTTON_LEFT | BUTTON_RIGHT)) ||
                  (frame % 6) == 0))
        {
            cam_yaw = (cam_yaw + ((pad & BUTTON_RIGHT) ? 1 : 63)) & 63;
            cam_preset = 255;
            lines_dirty = TRUE;
            if (!title && (pressed & (BUTTON_LEFT | BUTTON_RIGHT)))
                draw_hud(sel, title, turn);
        }
        if (released & BUTTON_START)
        {
            if (!title && play_steps_left == 0 && !start_used_for_cam)
            {
                if (planning_player == 0)
                {
                    /* P1 confirmed, focus switches to P2. Same
                     * pad edits P2 for now. P1 states are not
                     * shown in HUD from here, no leak. */
                    planning_player = 1;
                    plan_frames = 0;
                    lines_dirty = TRUE;
                    draw_hud(sel, title, turn);
                }
                else
                {
                    planning_player = 0;
                    in_playback = TRUE;
                    play_steps_left = TURN_STEPS;
                    play_phase = 0;
                    turn_frame = 0;
                    lines_dirty = TRUE;
                    draw_hud(sel, title, turn);
                }
            }
            start_used_for_cam = FALSE;
        }

        if (title && (pressed & BUTTON_START))
        {
            title = FALSE;
            start_used_for_cam = TRUE; /* ignore this Start release */
            reset_bodies();
            snapshot_prev();
            turn = 0;
            planning_player = 0;
            in_playback = FALSE;
            play_steps_left = 0;
            turn_frame = 0;
            sim_steps = 0;
            match_frames = 0;
            plan_frames = 0;
            sel = SB_J_R_ELBOW;
            cam_preset = 1;
            cam_yaw = cam_presets[1].yaw;
            cam_pitch = cam_presets[1].pitch;
            lines_dirty = TRUE;
            VDP_drawTextFill("", 1, 26, 38);
            draw_hud(sel, title, turn);
        }
        else if (!title && play_steps_left == 0 && pressed)
        {
            bool hud = TRUE;
            if (pressed & BUTTON_DOWN)
                sel = (sel + 1) % SB_JOINT_COUNT;
            else if (pressed & BUTTON_UP)
                sel = (sel + SB_JOINT_COUNT - 1) % SB_JOINT_COUNT;
            else if (pressed & BUTTON_A)
                sb_body_set_joint_state(&bodies[planning_player], sel, SB_CONTRACT);
            else if (pressed & BUTTON_B)
                sb_body_set_joint_state(&bodies[planning_player], sel, SB_EXTEND);
            else if (pressed & BUTTON_X)
            {
                /* Debug: shove blue fighter right, zoom test. */
                sb_body_translate(&bodies[1], FX_MILLI(500), 0, 0);
                snapshot_prev();
                lines_dirty = TRUE;
            }
            else if (pressed & BUTTON_C)
            {
                u8 st = bodies[planning_player].joints[sel].state;
                sb_body_set_joint_state(&bodies[planning_player], sel,
                    (st == SB_HOLD) ? SB_RELAX : SB_HOLD);
            }
            else
                hud = FALSE;
            if (hud) draw_hud(sel, title, turn);
        }

        if (title && play_steps_left == 0)
        {
            if (demo_phase > 0)
            {
                demo_phase--;
            }
            else
            {
                play_steps_left = TURN_STEPS;
                play_phase = 0;
            }
        }

        if (play_steps_left > 0)
        {
            if (play_phase == 0)
            {
                snapshot_prev();
                sb_body_step(&bodies[0]);
                sb_body_step(&bodies[1]);
                sim_steps++;
                play_steps_left--;
                turn_frame = TURN_STEPS - play_steps_left;
                if (play_steps_left == 0)
                {
                    turn++;
                    plan_frames = 0;
                    in_playback = FALSE;
                    planning_player = 0;
                    lines_dirty = TRUE;
                    if (title)
                    {
                        demo_turn++;
                        if (demo_turn >= 24)
                        {
                            demo_turn = 0;
                            turn = 0;
                            sim_steps = 0;
                            reset_bodies();
                            snapshot_prev();
                        }
                        /* Each script move held for 4 short turns
                         * (4 x 5 = 20 steps, as before) so moves
                         * still complete and return to guard. */
                        sel = demo_script[demo_turn / 4][0];
                        sb_body_set_joint_state(&bodies[0], sel,
                                                demo_script[demo_turn / 4][1]);
                        demo_phase = 10;
                    }
                    draw_hud(sel, title, turn);
                }
            }
            draw_bodies(play_phase, sel, FALSE, -1);
            /* Lines rebuilt once per physics step, or when camera
             * moved, not every interpolation frame. Balls interp
             * smoothly; line dots lag at most one step under them.
             * Rebuilding every frame was the playback bottleneck. */
            if (play_phase == 0 || lines_dirty)
            {
                build_lines(play_phase, -1);
                queue_lines();
                lines_dirty = FALSE;
            }
            play_phase = (play_phase + 1) % FRAMES_PER_STEP;
        }
        else
        {
            draw_bodies(FRAMES_PER_STEP, sel,
                        !title && ((frame >> 3) & 1),
                        title ? -1 : (s8)planning_player);
            if (lines_dirty)
            {
                build_lines(FRAMES_PER_STEP,
                            title ? -1 : (s8)planning_player);
                queue_lines();
                lines_dirty = FALSE;
            }
        }

        match_frames++;
        if (play_steps_left == 0) plan_frames++;
        if (title && (frame % 8) == 0 &&
            !(pad & (BUTTON_LEFT | BUTTON_RIGHT)))
        {
            /* Attract orbit: full 360 in about 8.5 seconds. */
            cam_yaw = (cam_yaw + 1) & 63;
            cam_preset = 255;
            lines_dirty = TRUE;
        }
        if (title)
        {
            if ((frame & 63) == 0)
                VDP_drawTextFill("PRESS START", 14, 26, 12);
            else if ((frame & 63) == 32)
                VDP_drawTextFill("", 14, 26, 12);
        }
        else if ((frame % 6) == 0)
        {
            draw_hud(sel, title, turn);
        }
        frame++;
        SYS_doVBlankProcess();
    }
    return 0;
}
