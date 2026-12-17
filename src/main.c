#include "genesis.h"
#include "physics.h"
#include "sphere_tiles.h"

/*
 * SegaBash ROM v10: ONE ball-man in guard pose, pad joint
 * control, turn advance with interpolated playback, attract demo,
 * boot benchmarks. Dayset ordered the second player removed
 * completely to free resources; the host physics core stays
 * two-body capable for replay work, removal is ROM layer only.
 * V10 spends the sprite budget to 90-95 percent: 67 balls plus
 * 6 detail overlays plus selection ring = 74 of 80 sprites,
 * split L/R pec chest, torso surface and muscle belly balls
 * offset in the body frame, tighter framing with compact HUD.
 *
 * Readability pass after Dayset feedback on v1 (folded column of
 * balls, head not identifiable): guard pose with limbs clear of the
 * torso, 27 balls per fighter including mid-limb balls, thin
 * skeleton lines rasterised into a BG plane under the balls, head
 * ball larger with a headband, selected joint marked by a ring
 * sprite over the ball instead of recoloring it, demo script that
 * punches and returns to guard instead of folding the body.
 *
 * Controls (pad 1): Up/Down select joint, Left/Right camera,
 * A contract, B extend, C hold/relax toggle, Start plays one
 * turn (5 steps) then back to planning. Boot title screen plays
 * the demo script as a single-fighter attract replay with
 * orbiting camera; Start begins planning.
 */

#define BALL_TILE   TILE_USER_INDEX
#define FLOOR_TILE  (BALL_TILE + SPHERE_TILE_COUNT)
#define LINE_TILE   (FLOOR_TILE + 2)
#define LINE_POOL   192
#define LINE_Y0     3               /* first tile row of line layer */
#define LINE_ROWS   22              /* rows 3..24, above floor row 25 */
#define DRAW_COUNT  67
/* Single fighter v10: 67 balls + 6 detail overlays + selection
 * ring = 74 of 80 sprites (92.5 percent). Eyes hide facing away,
 * so the back view is 73 (91 percent), still in target. */
#define NUM_SPRITES (DRAW_COUNT + 7)
#define TURN_STEPS  5   /* Dayset 2026-12-17: 4x shorter turns */
#define FRAMES_PER_STEP 2   /* interp frames per physics step, v9: one body, faster steps */

/* Drawn balls. kind 0: physics point a. kind 1: midpoint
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
/* kind 5: point a plus body-frame offset. kind 6: segment a..b
 * at frac8/8 plus body-frame offset. Offsets are centimetres
 * along frame fwd/up/lat, applied in screen space through a
 * per-draw basis (projection is linear), so surface balls rotate
 * with the body and camera at mul16 cost, no new tiles. */
typedef struct {
    u8 a, b, dia, kind;
    s8 off_fwd, off_up, off_lat;
    u8 frac8;
} draw_def;
static const draw_def draw_defs[DRAW_COUNT] = {
    { SB_HEAD, 0, 64, 2 },
    { SB_NECK, 0, 24, 0 },
    /* V10 split chest: small centre ball, pecs are offset balls
     * at the end of the table (L/R, lateral +-10.5 cm, forward
     * 9 cm), so the chest reads as two pecs, not one big ball.
     * Physics chest point unchanged. */
    { SB_CHEST, 0, 30, 0 },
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
    { SB_L_KNEE, SB_L_ANKLE, 24, 1 },
    /* v9 quarter-point limb balls (kind 3 = 1/4 a to b, kind 4 =
     * 3/4), smaller than mid balls so the chain tapers in and out
     * of each joint instead of reading as dotted beads. */
    { SB_R_SHOULDER, SB_R_ELBOW, 20, 3 }, { SB_R_SHOULDER, SB_R_ELBOW, 20, 4 },
    { SB_R_ELBOW, SB_R_WRIST, 20, 3 }, { SB_R_ELBOW, SB_R_WRIST, 20, 4 },
    { SB_L_SHOULDER, SB_L_ELBOW, 20, 3 }, { SB_L_SHOULDER, SB_L_ELBOW, 20, 4 },
    { SB_L_ELBOW, SB_L_WRIST, 20, 3 }, { SB_L_ELBOW, SB_L_WRIST, 20, 4 },
    { SB_R_HIP, SB_R_KNEE, 20, 3 }, { SB_R_HIP, SB_R_KNEE, 20, 4 },
    { SB_R_KNEE, SB_R_ANKLE, 20, 3 }, { SB_R_KNEE, SB_R_ANKLE, 20, 4 },
    { SB_L_HIP, SB_L_KNEE, 20, 3 }, { SB_L_HIP, SB_L_KNEE, 20, 4 },
    { SB_L_KNEE, SB_L_ANKLE, 20, 3 }, { SB_L_KNEE, SB_L_ANKLE, 20, 4 },
    /* torso fill */
    { SB_CHEST, SB_LUMBAR, 36, 1 }, { SB_LUMBAR, SB_PELVIS, 36, 1 },
    /* V10 split pecs: two chest balls, body-frame offset */
    { SB_CHEST, 0, 36, 5, 9, 1, -11, 0 },
    { SB_CHEST, 0, 36, 5, 9, 1, 11, 0 },
    /* V10 torso surface: abs rows, obliques, traps, glutes */
    { SB_LUMBAR, 0, 22, 5, 9, 6, -7, 0 },
    { SB_LUMBAR, 0, 22, 5, 9, 6, 7, 0 },
    { SB_LUMBAR, 0, 22, 5, 9, -5, -7, 0 },
    { SB_LUMBAR, 0, 22, 5, 9, -5, 7, 0 },
    { SB_PELVIS, 0, 26, 5, 4, 2, -13, 0 },
    { SB_PELVIS, 0, 26, 5, 4, 2, 13, 0 },
    { SB_NECK, 0, 24, 5, -2, -2, -12, 0 },
    { SB_NECK, 0, 24, 5, -2, -2, 12, 0 },
    { SB_PELVIS, 0, 28, 5, -9, -1, -9, 0 },
    { SB_PELVIS, 0, 28, 5, -9, -1, 9, 0 },
    /* V10 muscle bellies: offset from segment axis, proximal
     * third where the belly sits, bicep/forearm/thigh front,
     * calf back. frac8 is position along a..b in eighths. */
    { SB_R_SHOULDER, SB_R_ELBOW, 24, 6, 5, 0, 0, 3 },
    { SB_R_ELBOW, SB_R_WRIST, 20, 6, 4, 0, 0, 3 },
    { SB_L_SHOULDER, SB_L_ELBOW, 24, 6, 5, 0, 0, 3 },
    { SB_L_ELBOW, SB_L_WRIST, 20, 6, 4, 0, 0, 3 },
    { SB_R_HIP, SB_R_KNEE, 28, 6, 6, 0, 0, 3 },
    { SB_R_KNEE, SB_R_ANKLE, 24, 6, -5, 0, 0, 2 },
    { SB_L_HIP, SB_L_KNEE, 28, 6, 6, 0, 0, 3 },
    { SB_L_KNEE, SB_L_ANKLE, 24, 6, -5, 0, 0, 2 },
    /* V10 head volume: jaw front-low, skull back-high */
    { SB_HEAD, 0, 20, 5, 7, -7, 0, 0 },
    { SB_HEAD, 0, 26, 5, -7, 3, 0, 0 }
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
/* PAL2 was the blue fighter. V9 repurposes the slot as an accent
 * palette: index 7 teal for hand cuffs and shoe rings, so limb
 * ends read in color instead of black. Other indices unused. */
static const u16 pal_accent[16] = {
    0x0000,
    RGB3_3_3_TO_VDPCOLOR(0,3,3), RGB3_3_3_TO_VDPCOLOR(0,3,3),
    RGB3_3_3_TO_VDPCOLOR(0,4,4), RGB3_3_3_TO_VDPCOLOR(0,4,4),
    RGB3_3_3_TO_VDPCOLOR(0,5,5), RGB3_3_3_TO_VDPCOLOR(0,5,5),
    RGB3_3_3_TO_VDPCOLOR(0,6,6),
    RGB3_3_3_TO_VDPCOLOR(0,2,2), RGB3_3_3_TO_VDPCOLOR(0,2,2),
    RGB3_3_3_TO_VDPCOLOR(0,3,3), RGB3_3_3_TO_VDPCOLOR(0,3,3),
    RGB3_3_3_TO_VDPCOLOR(0,4,4), RGB3_3_3_TO_VDPCOLOR(0,4,4),
    RGB3_3_3_TO_VDPCOLOR(0,5,5),
    RGB3_3_3_TO_VDPCOLOR(7,7,7)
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

static sb_body body;
/* Previous step positions for interpolation, [point][xyz]. */
static fx prev_pos[SB_POINT_COUNT][3];

static u16 bench_steps;        /* single body steps per second */
static u16 bench_line_builds;  /* skeleton line raster builds/s */
static u16 bench_draw_builds;  /* projection+sort+sprite builds/s */
static u16 bench_proj_builds;  /* projection+rotation only, /s */
static u16 worst_scanline;     /* single fighter worst */
static u16 sprite_count;       /* sprites in last draw */
static bool in_playback;
static bool force_scan_count;  /* benchmarks: count every draw */
static bool snap_framing;      /* benchmarks: framing target now */
static u16 scan_bench[4];      /* side, angled, front, back */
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

static void reset_body(void)
{
    sb_body_init(&body);
    /* ROM solver budget v9: one body, so 6 substeps x 1 iteration
     * costs about 1.5x the old per-body 4x1 and still steps faster
     * than the old pair. Host measured: demo 3 loops end head
     * 1.620, min head-pelvis 0.632 (4x1: 1.493, 0.613); hold-all
     * 600 steps head 1.607 (4x1 falls to 1.037). 4x2 was stabler
     * still (drift 2.0 vs 5.2 units) but steps at the old pair
     * rate, so 6x1 is the rate/stability balance. */
    body.substeps = 6; body.iterations = 1;
    lines_dirty = TRUE;
}

static void snapshot_prev(void)
{
    u16 i;
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        prev_pos[i][0] = body.points[i].x;
        prev_pos[i][1] = body.points[i].y;
        prev_pos[i][2] = body.points[i].z;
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
static void project(u16 point, u16 interp,
                    s16 *out_x, s16 *out_y, fx *out_z)
{
    const sb_point *p = &body.points[point];
    fx x = p->x, y = p->y, z = p->z;
    if (interp < FRAMES_PER_STEP)
    {
        fx t = (fx)(((s32)interp + 1) * FX_ONE / FRAMES_PER_STEP);
        x = prev_pos[point][0] +
            fx_mul(p->x - prev_pos[point][0], t);
        y = prev_pos[point][1] +
            fx_mul(p->y - prev_pos[point][1], t);
        z = prev_pos[point][2] +
            fx_mul(p->z - prev_pos[point][2], t);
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

/* Projected screen positions cache. */
static s16 proj_x[SB_POINT_COUNT];
static s16 proj_y[SB_POINT_COUNT];
static fx proj_z[SB_POINT_COUNT];

static void compute_proj(u16 interp, bool update_framing)
{
    u16 i;
    s16 min_x = 32767, max_x = -32768, min_y = 32767, max_y = -32768;
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        project(i, interp, &proj_x[i], &proj_y[i], &proj_z[i]);
        if (proj_x[i] < min_x) min_x = proj_x[i];
        if (proj_x[i] > max_x) max_x = proj_x[i];
        if (proj_y[i] < min_y) min_y = proj_y[i];
        if (proj_y[i] > max_y) max_y = proj_y[i];
    }
    if (update_framing)
    {
        /* V10 tighter fit, compact HUD: fit point bbox into
         * 304x182 with small margin. HUD is now 2 rows at top
         * (to y 24) and profile at row 26 (y 208), floor at
         * y 200, so the fighter can use y 24..200. Bbox is
         * point centres; head and foot ball radii extend about
         * 16 and 8 px past it, which the 182 fit against a
         * 176 px window absorbs at the measured scale.
         * Clamp scale so a close pose does not zoom absurdly. */
        s16 w, h;
        if (max_y < 196) max_y = 196; /* keep floor in frame */
        if (min_y > 60) min_y = 60;
        w = max_x - min_x + 14;
        h = max_y - min_y + 14;
        s32 target = (304 * 256) / w;
        s32 target_h = (182 * 256) / h;
        s16 tcx = (min_x + max_x) / 2;
        s16 tcy = (min_y + max_y) / 2;
        if (target_h < target) target = target_h;
        if (target > 340) target = 340;
        if (target < 128) target = 128;
        if ((s16)target != cam_scale || tcx != cam_cx || tcy != cam_cy)
            lines_dirty = TRUE;
        if (snap_framing)
        {
            cam_scale = (s16)target;
            cam_cx = tcx;
            cam_cy = tcy;
        }
        else
        {
            cam_scale += (s16)(((s16)target - cam_scale) / 8);
            if (cam_scale == (s16)target - 1 ||
                cam_scale == (s16)target + 1)
                cam_scale = (s16)target;
            cam_cx += (tcx - cam_cx) / 8;
            cam_cy += (tcy - cam_cy) / 8;
        }
    }
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        proj_x[i] = (s16)(160 +
            (((s32)(proj_x[i] - cam_cx) * cam_scale) >> 8));
        proj_y[i] = (s16)(120 +
            (((s32)(proj_y[i] - cam_cy) * cam_scale) >> 8));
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

/* Rasterise skeleton segments and build tilemap rows in RAM.
 * No VRAM writes here, so this is the part the boot benchmark times. */
static void build_lines(u16 interp)
{
    u16 s, row, col;
    compute_proj(interp, FALSE);
    memset(line_cell, 255, sizeof(line_cell));
    line_tiles_used = 0;
    line_row_mask = 0;
    for (s = 0; s < SEGMENT_COUNT; s++)
    {
        u8 color = ((proj_z[segments[s][0]] +
                     proj_z[segments[s][1]]) / 2 <
                    FX_MILLI(-140)) ? 6 : 5;
        line_draw(proj_x[segments[s][0]], proj_y[segments[s][0]],
                  proj_x[segments[s][1]], proj_y[segments[s][1]], color);
    }
    /* Clear ALL rows first, see v3 floating-lines bug: stale row
     * indices pointing at reused pool tiles make orphan dots. */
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

static void draw_fighter(u16 interp, u16 sel_joint, bool ring_on);

static void run_benchmarks(void)
{
    static sb_body bench;
    u16 start, steps = 0;

    bench = body;
    SYS_setVIntCallback(vint_cb);
    SYS_doVBlankProcess();
    /* Physics bench over 60 frames for 1/s resolution. Single
     * body at 6x1; v8 pair at 4x1 measured 7 pair-steps/s. */
    start = vint_count;
    while ((u16)(vint_count - start) < 60)
    {
        sb_body_step(&bench);
        steps++;
        if ((steps & 31) == 0) bench = body;
    }
    bench_steps = steps; /* steps per 60 frames = per s */

    steps = 0;
    start = vint_count;
    while ((u16)(vint_count - start) < 30)
    {
        build_lines(FRAMES_PER_STEP);
        steps++;
    }
    bench_line_builds = steps * 2;

    /* Projection + camera rotation only: 21 points. */
    steps = 0;
    start = vint_count;
    while ((u16)(vint_count - start) < 30)
    {
        compute_proj(FRAMES_PER_STEP, TRUE);
        steps++;
    }
    bench_proj_builds = steps * 2;

    force_scan_count = TRUE;
    draw_fighter(FRAMES_PER_STEP, 0, TRUE);
    force_scan_count = FALSE;
    steps = 0;
    start = vint_count;
    while ((u16)(vint_count - start) < 30)
    {
        draw_fighter(FRAMES_PER_STEP, 0, TRUE);
        DMA_flushQueue();
        steps++;
    }
    bench_draw_builds = steps * 2;

    /* V10 per-view worst scanline, measured at boot in guard
     * pose with ring on: side, angled, front, back (title orbit
     * sample). Framing snaps per view so scale is the settled
     * scale for that view, not a lerp in transit. */
    {
        static const u8 scan_yaw[4] = { 0, 4, 16, 32 };
        u16 v;
        snap_framing = TRUE;
        force_scan_count = TRUE;
        for (v = 0; v < 4; v++)
        {
            cam_yaw = scan_yaw[v];
            cam_pitch = 0;
            worst_scanline = 0;
            draw_fighter(FRAMES_PER_STEP, 0, TRUE);
            scan_bench[v] = worst_scanline;
        }
        force_scan_count = FALSE;
        snap_framing = FALSE;
        cam_yaw = cam_presets[1].yaw;
        cam_pitch = cam_presets[1].pitch;
        worst_scanline = scan_bench[1];
        draw_fighter(FRAMES_PER_STEP, 0, TRUE);
    }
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
 * up cross lateral (guard pose faces +X).
 * Returns eye offset variant 0 left, 1 center, 2 right, or 255
 * when the fighter faces away and eyes must hide. Screen and
 * toward components use the same yaw rotation as project(). */
static u8 eyes_variant(void)
{
    const sb_point *pel = &body.points[SB_PELVIS];
    const sb_point *che = &body.points[SB_CHEST];
    const sb_point *rs = &body.points[SB_R_SHOULDER];
    const sb_point *ls = &body.points[SB_L_SHOULDER];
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

static void add_detail(draw_ball *balls, u16 *n, u16 point,
                       u8 detail, u8 variant, u8 base_dia)
{
    draw_ball *ball = &balls[(*n)++];
    u8 dia = desired_dia(base_dia, proj_z[point]);
    ball->x = proj_x[point];
    ball->y = proj_y[point];
    ball->z = proj_z[point] + FX_MILLI(12); /* sort over its ball */
    ball->head = 0;
    ball->detail = detail;
    ball->dark = variant;
    if (detail == 4)
    {
        /* Cuff/shoe ring reuses selection ring tiles, teal in
         * the repurposed PAL2 accent palette. */
        u8 rd = (u8)((dia + 1) & ~1);
        if (rd < RING_DIA_MIN) rd = RING_DIA_MIN;
        if (rd > 32) rd = 32;
        ball->dia = rd;
        ball->pal = PAL2;
    }
    else
    {
        ball->dia = (u8)(16 << detail_bucket(dia));
        if (ball->dia > 32) ball->dia = 32;
        if (detail_bucket(dia) == 1) ball->dia = 24;
        ball->pal = (detail == 2) ? PAL3 : PAL0;
    }
}

/* Screen-space body-frame basis for offset balls. Projection is
 * linear, so a world offset along frame fwd/up/lat maps to a
 * fixed screen dx/dy/depth per centimetre at a given camera.
 * Basis is recomputed once per draw from body frame and yaw;
 * each offset ball then costs three mul16 per component.
 * basis_dx/dy: framed px per cm in 8.8. basis_dz: depth fx
 * per cm. Axes order fwd, up, lat. */
static s16 basis_dx[3], basis_dy[3], basis_dz[3];
static void compute_basis(void)
{
    const fx *axes[3];
    s16 c = cos_table[cam_yaw & 63];
    s16 sn = sin_table[cam_yaw & 63];
    s16 y_scale = cam_pitch ? 52 : 88;
    s16 d_scale = cam_pitch ? 44 : 20;
    u16 i;
    axes[0] = body.frame_fwd;
    axes[1] = body.frame_up;
    axes[2] = body.frame_lat;
    for (i = 0; i < 3; i++)
    {
        /* Volatile copies force full 32-bit loads. Plain fx>>8
         * lets the compiler emit a word load at an odd address,
         * which traps on 68000 (measured ADDRESS ERROR here,
         * same trap class as v4 plane_offset). */
        volatile fx ax = axes[i][0];
        volatile fx ay = axes[i][1];
        volatile fx az = axes[i][2];
        s16 vx8 = (s16)(ax >> 8);
        s16 vy8 = (s16)(ay >> 8);
        s16 vz8 = (s16)(az >> 8);
        s16 rx8 = (s16)(((s32)vx8 * c + (s32)vz8 * sn) >> 8);
        s16 rz8 = (s16)(((s32)vz8 * c - (s32)vx8 * sn) >> 8);
        /* px per metre, 8.8, framed, then per cm. Reciprocal
         * multiply instead of /100: __divsi3 nine times per draw
         * is measurable at 74 sprites. 41/4096 = 0.01001. */
        basis_dx[i] = (s16)((((s32)rx8 * 84 * cam_scale) >> 8) * 41 >> 12);
        basis_dy[i] = (s16)((((-(s32)vy8 * y_scale +
                                (s32)rz8 * d_scale) * cam_scale)
                              >> 8) * 41 >> 12);
        basis_dz[i] = (s16)(((s32)rz8 * 41) >> 4);
    }
}

static void draw_fighter(u16 interp, u16 sel_joint, bool ring_on)
{
    draw_ball balls[DRAW_COUNT + 6];
    u8 order[DRAW_COUNT + 6];
    u16 n = 0, d, i, j;
    u16 line_count[224];
    u16 worst = 0;
    bool count_scan;

    compute_proj(interp, TRUE);
    compute_basis();
    for (d = 0; d < DRAW_COUNT; d++)
    {
        const draw_def *def = &draw_defs[d];
        draw_ball *ball = &balls[n++];
        fx z = proj_z[def->a];
        ball->x = proj_x[def->a];
        ball->y = proj_y[def->a];
        if (def->kind == 6)
        {
            /* segment a..b at frac8/8, then body-frame offset */
            ball->x = (s16)(ball->x +
                (((proj_x[def->b] - ball->x) * def->frac8) >> 3));
            ball->y = (s16)(ball->y +
                (((proj_y[def->b] - ball->y) * def->frac8) >> 3));
            z = z + (((proj_z[def->b] - z) * def->frac8) >> 3);
        }
        else if (def->kind >= 1 && def->kind <= 4 && def->kind != 2)
        {
            /* kind 1 midpoint, 3 quarter, 4 three-quarter a to b */
            s16 num = (def->kind == 1) ? 2 : def->kind;
            ball->x = (s16)(ball->x +
                ((proj_x[def->b] - ball->x) * num) / 4);
            ball->y = (s16)(ball->y +
                ((proj_y[def->b] - ball->y) * num) / 4);
            z = z + ((proj_z[def->b] - z) * num) / 4;
        }
        if (def->kind >= 5)
        {
            ball->x = (s16)(ball->x +
                ((basis_dx[0] * def->off_fwd +
                  basis_dx[1] * def->off_up +
                  basis_dx[2] * def->off_lat) >> 8));
            ball->y = (s16)(ball->y +
                ((basis_dy[0] * def->off_fwd +
                  basis_dy[1] * def->off_up +
                  basis_dy[2] * def->off_lat) >> 8));
            z = z + basis_dz[0] * def->off_fwd +
                    basis_dz[1] * def->off_up +
                    basis_dz[2] * def->off_lat;
        }
        ball->z = z;
        ball->head = (def->kind == 2) ? 1 : 0;
        ball->detail = 0;
        ball->dark = (z < FX_MILLI(-140)) ? 1 : 0;
        ball->dia = desired_dia(def->dia, z);
        if (ball->head && ball->dia < HEAD_DIA_MIN)
            ball->dia = HEAD_DIA_MIN;
        ball->pal = PAL1;
    }
    {
        /* Detail overlays, information first: eyes show facing,
         * belt marks pelvis, teal rings mark hands and feet. */
        u8 eyes = eyes_variant();
        if (eyes != 255)
            add_detail(balls, &n, SB_HEAD, 1, eyes, 64);
        add_detail(balls, &n, SB_PELVIS, 2, 0, 48);
        add_detail(balls, &n, SB_R_HAND, 4, 0, 34);
        add_detail(balls, &n, SB_L_HAND, 4, 0, 34);
        add_detail(balls, &n, SB_R_FOOT, 4, 0, 29);
        add_detail(balls, &n, SB_L_FOOT, 4, 0, 29);
    }

    /* Depth sort, near first, by index: at 73 balls, insertion
     * sort shifting 16-byte structs was a measurable slice of
     * draw cost (v10 first cut draw 16/s). Shifting u8 indices
     * is the same algorithm with 1-byte moves. Sprite 0 is the
     * selection ring, so balls start at sprite 1. */
    for (i = 0; i < n; i++) order[i] = (u8)i;
    for (i = 1; i < n; i++)
    {
        u8 tmp = order[i];
        fx tz = balls[tmp].z;
        j = i;
        while (j > 0 && balls[order[j - 1]].z < tz)
        {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = tmp;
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
            u8 dia = desired_dia(joint_ring_dia[sel_joint],
                                 proj_z[pt]);
            ring_dia = (u8)((dia + 7) & ~1);
            if (ring_dia < RING_DIA_MIN) ring_dia = RING_DIA_MIN;
            if (ring_dia > 32) ring_dia = 32;
            ring_px = ball_container_px[ring_dia - BALL_DIA_MIN];
            rx = proj_x[pt] - (ring_dia >> 1) -
                 ((ring_px - ring_dia) >> 1);
            ry = proj_y[pt] - (ring_dia >> 1) -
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
        draw_ball *ball = &balls[order[i]];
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
    if (worst > worst_scanline) worst_scanline = worst;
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
    /* V10 compact HUD, 2 top rows instead of 4, so the fighter
     * gets the screen height. All counters kept: turn, mode,
     * view, joint, state, sim frame, turn frame, match time,
     * plan time. Profile row carries per-view scanline bench
     * side/angled/front/back and sprite count. */
    if (in_playback)
        sprintf(buf, "turn %u playback %s %s %s", turn,
                cam_preset < 5 ? cam_presets[cam_preset].name : "custom",
                joint_name[sel_joint],
                state_name[body.joints[sel_joint].state]);
    else
        sprintf(buf, "turn %u plan %s %s %s", turn,
                cam_preset < 5 ? cam_presets[cam_preset].name : "custom",
                joint_name[sel_joint],
                state_name[body.joints[sel_joint].state]);
    VDP_drawTextFill(buf, 1, 1, 38);
    format_time(tbuf, match_frames);
    sprintf(buf, "f %lu tf %u/%u time %s", sim_steps, turn_frame,
            TURN_STEPS, tbuf);
    VDP_drawTextFill(buf, 1, 2, 38);
    format_time(tbuf, plan_frames);
    sprintf(buf, "plan %s sc%u/%u/%u/%u ud lr A/B/C",
            tbuf, scan_bench[0], scan_bench[1], scan_bench[2],
            scan_bench[3]);
    VDP_drawTextFill(buf, 1, 27, 38);
    sprintf(buf, "p%u ln%u dr%u pj%u sp%u z%u%%",
            bench_steps, bench_line_builds, bench_draw_builds,
            bench_proj_builds, sprite_count,
            (cam_scale * 100) >> 8);
    VDP_drawTextFill(buf, 1, 26, 38);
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
    PAL_setPalette(PAL2, pal_accent, DMA);
    PAL_setPalette(PAL3, pal_flash, DMA);
    VDP_loadTileData(sphere_tiles_all, BALL_TILE, SPHERE_TILE_COUNT, DMA);
    VDP_loadTileData(floor_tiles, FLOOR_TILE, 2, DMA);
    VDP_fillTileMapRect(BG_B, 0, 0, LINE_Y0, 40, LINE_ROWS);
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
                                             FLOOR_TILE), 0, 25, 40, 1);
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
                                             FLOOR_TILE + 1), 0, 26, 40, 2);

    reset_body();
    snapshot_prev();
    VDP_drawText("SEGABASH", 1, 1);
    VDP_drawText("benchmarking...", 1, 2);
    draw_fighter(FRAMES_PER_STEP, sel, FALSE);
    build_lines(FRAMES_PER_STEP);
    queue_lines();
    lines_dirty = FALSE;
    SYS_doVBlankProcess();
    run_benchmarks();

    /* Demo starts by extending the right elbow: a punch from guard. */
    sb_body_set_joint_state(&body, demo_script[0][0],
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
                in_playback = TRUE;
                play_steps_left = TURN_STEPS;
                play_phase = 0;
                turn_frame = 0;
                lines_dirty = TRUE;
                draw_hud(sel, title, turn);
            }
            start_used_for_cam = FALSE;
        }

        if (title && (pressed & BUTTON_START))
        {
            title = FALSE;
            start_used_for_cam = TRUE; /* ignore this Start release */
            reset_body();
            snapshot_prev();
            turn = 0;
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
                sb_body_set_joint_state(&body, sel, SB_CONTRACT);
            else if (pressed & BUTTON_B)
                sb_body_set_joint_state(&body, sel, SB_EXTEND);
            else if (pressed & BUTTON_X)
            {
                /* Debug: shove fighter right, zoom/framing test. */
                sb_body_translate(&body, FX_MILLI(500), 0, 0);
                snapshot_prev();
                lines_dirty = TRUE;
            }
            else if (pressed & BUTTON_C)
            {
                u8 st = body.joints[sel].state;
                sb_body_set_joint_state(&body, sel,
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
                sb_body_step(&body);
                sim_steps++;
                play_steps_left--;
                turn_frame = TURN_STEPS - play_steps_left;
                if (play_steps_left == 0)
                {
                    turn++;
                    plan_frames = 0;
                    in_playback = FALSE;
                    lines_dirty = TRUE;
                    if (title)
                    {
                        demo_turn++;
                        if (demo_turn >= 24)
                        {
                            demo_turn = 0;
                            turn = 0;
                            sim_steps = 0;
                            reset_body();
                            snapshot_prev();
                        }
                        /* Each script move held for 4 short turns
                         * (4 x 5 = 20 steps, as before) so moves
                         * still complete and return to guard. */
                        sel = demo_script[demo_turn / 4][0];
                        sb_body_set_joint_state(&body, sel,
                                                demo_script[demo_turn / 4][1]);
                        demo_phase = 10;
                    }
                    draw_hud(sel, title, turn);
                }
            }
            draw_fighter(play_phase, sel, FALSE);
            /* V9: one skeleton, lines rebuilt every playback
             * frame at the interpolated positions, no one-step
             * lag under the balls. Cost measured in bench ln. */
            build_lines(play_phase);
            queue_lines();
            lines_dirty = FALSE;
            play_phase = (play_phase + 1) % FRAMES_PER_STEP;
        }
        else
        {
            draw_fighter(FRAMES_PER_STEP, sel,
                         !title && ((frame >> 3) & 1));
            if (lines_dirty)
            {
                build_lines(FRAMES_PER_STEP);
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
