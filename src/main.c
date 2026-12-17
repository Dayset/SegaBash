#include "genesis.h"
#include "physics.h"
#include "attract.h"
#include "sphere_tiles.h"
#include "backdrop.h"

/*
 * SegaBash ROM v14 Toribash alignment, v13 looks (part palettes, arena backdrop, contact
 * shadow, clean HUD, gold logo; v11 merge of v10 plus PR #3
 * camera pass, attract
 * basic moves showcase): ONE ball-man in guard pose, pad joint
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
 *
 * Issue #1 render pass: yaw in 1/1024 turns eased every frame (orbit
 * set from the clock), projection folded into one affine map with
 * 16-bit multiplies, framing that settles exactly, lines rebuilt
 * only when the projection changed (off while the planning camera
 * moves), sprites and lines DMA queued for the same VBlank, attract
 * frames drawn inside physics steps. See docs/spike.md issue #1.
 */

#define BALL_TILE   TILE_USER_INDEX
#define LINE_TILE   (BALL_TILE + SPHERE_TILE_COUNT)
#define LINE_POOL   192
#define BACKDROP_TILE (LINE_TILE + LINE_POOL)
/* V13 VRAM: sphere 1144 + line pool 192 + backdrop/logo/shadow
 * 81 = 1417 tiles from TILE_USER_INDEX 16, ends 1433, font at
 * 1440, 7 tiles free (v12: 86 free, floor tiles removed). */
#define LINE_Y0     3               /* first tile row of line layer */
#define LINE_ROWS   22              /* rows 3..24, above floor row 25 */
#define DRAW_COUNT  51
/* Single fighter: 67 balls + 6 detail overlays + selection ring
 * + contact shadow = 75 of 80 sprites (93.8 percent). Eyes hide
 * facing away, so the back view is 74. */
#define NUM_SPRITES (DRAW_COUNT + 4)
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
    u8 frac8, pal;
} draw_def;
/* V15 sphere figure (Dayset: v14 warrior looked bad). Ballz style:
 * every limb is one smooth chain, joint ball plus three evenly
 * spaced fill balls per segment tapering joint to joint, so a limb
 * reads as one rounded volume instead of a lumpy column. Colour by
 * region, not per ball: U crimson top (head, torso, arms), L indigo
 * pants (pelvis, glutes, legs), G gold gloves and boots. Abs,
 * obliques, pelvis sides and head volume balls are gone: they made
 * the lumps and cost 16 sprites. 51 balls, was 67. */
#define U PAL1
#define L PAL2
#define G PAL3
#define J(p, d, c)           { p, 0, d, 0, 0, 0, 0, 0, c }
#define F(a, b, f, d, c)     { a, b, d, 6, 0, 0, 0, f, c }
#define O(p, d, fw, up, lt, c) { p, 0, d, 5, fw, up, lt, 0, c }
static const draw_def draw_defs[DRAW_COUNT] = {
    J(SB_HEAD, 46, U), J(SB_NECK, 24, U), J(SB_CHEST, 44, U),
    J(SB_LUMBAR, 34, U), J(SB_PELVIS, 40, L),
    J(SB_R_SHOULDER, 38, U), J(SB_R_ELBOW, 28, U), J(SB_R_HAND, 30, G),
    J(SB_L_SHOULDER, 38, U), J(SB_L_ELBOW, 28, U), J(SB_L_HAND, 30, G),
    J(SB_R_HIP, 34, L), J(SB_R_KNEE, 28, L),
    J(SB_R_ANKLE, 22, L), J(SB_R_FOOT, 28, G),
    J(SB_L_HIP, 34, L), J(SB_L_KNEE, 28, L),
    J(SB_L_ANKLE, 22, L), J(SB_L_FOOT, 28, G),
    /* torso fill, pecs, traps, glutes */
    F(SB_CHEST, SB_LUMBAR, 4, 40, U), F(SB_LUMBAR, SB_PELVIS, 4, 36, L),
    O(SB_CHEST, 34, 2, -1, -13, U), O(SB_CHEST, 34, 2, -1, 13, U),
    O(SB_NECK, 26, -1, -3, -10, U), O(SB_NECK, 26, -1, -3, 10, U),
    O(SB_PELVIS, 32, -7, 1, -7, L), O(SB_PELVIS, 32, -7, 1, 7, L),
    /* arms: upper 32/30/28 biceps taper, forearm 26/24/22 */
    F(SB_R_SHOULDER, SB_R_ELBOW, 2, 32, U),
    F(SB_R_SHOULDER, SB_R_ELBOW, 4, 30, U),
    F(SB_R_SHOULDER, SB_R_ELBOW, 6, 28, U),
    F(SB_R_ELBOW, SB_R_WRIST, 2, 26, U),
    F(SB_R_ELBOW, SB_R_WRIST, 4, 24, U),
    F(SB_R_ELBOW, SB_R_WRIST, 6, 22, U),
    F(SB_L_SHOULDER, SB_L_ELBOW, 2, 32, U),
    F(SB_L_SHOULDER, SB_L_ELBOW, 4, 30, U),
    F(SB_L_SHOULDER, SB_L_ELBOW, 6, 28, U),
    F(SB_L_ELBOW, SB_L_WRIST, 2, 26, U),
    F(SB_L_ELBOW, SB_L_WRIST, 4, 24, U),
    F(SB_L_ELBOW, SB_L_WRIST, 6, 22, U),
    /* legs: thigh 34/32/30, shin 28/26/22 calf taper */
    F(SB_R_HIP, SB_R_KNEE, 2, 34, L), F(SB_R_HIP, SB_R_KNEE, 4, 32, L),
    F(SB_R_HIP, SB_R_KNEE, 6, 30, L),
    F(SB_R_KNEE, SB_R_ANKLE, 2, 28, L), F(SB_R_KNEE, SB_R_ANKLE, 4, 26, L),
    F(SB_R_KNEE, SB_R_ANKLE, 6, 22, L),
    F(SB_L_HIP, SB_L_KNEE, 2, 34, L), F(SB_L_HIP, SB_L_KNEE, 4, 32, L),
    F(SB_L_HIP, SB_L_KNEE, 6, 30, L),
    F(SB_L_KNEE, SB_L_ANKLE, 2, 28, L), F(SB_L_KNEE, SB_L_ANKLE, 4, 26, L),
    F(SB_L_KNEE, SB_L_ANKLE, 6, 22, L)
};
#undef U
#undef L
#undef G
#undef J
#undef F
#undef O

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
    46, 40,
    34, 36, 28, 30,
    34, 36, 28, 30,
    32, 34, 28, 22,
    32, 34, 28, 22
};
static const char *state_name[4] = { "relax", "hold", "contract", "extend" };

/* V13 palettes, one tile set, color by palette slot per body
 * part: PAL1 crimson torso/head, PAL2 indigo limbs, PAL3 gold
 * gloves/feet. Indices 1..6 ramp dark to bright, 7 is the accent
 * (white headband/specular, cyan cuff rings, yellow selection
 * ring and belt), 8..14 far-side dark ramp, 15 text color for
 * HUD state words (yellow contract, cyan extend, gray relax;
 * hold uses PAL0 white). */
static const u16 pal_red[16] = {
    0x0000,
    RGB3_3_3_TO_VDPCOLOR(1,0,0), RGB3_3_3_TO_VDPCOLOR(2,0,0),
    RGB3_3_3_TO_VDPCOLOR(3,0,1), RGB3_3_3_TO_VDPCOLOR(5,0,1),
    RGB3_3_3_TO_VDPCOLOR(6,1,1), RGB3_3_3_TO_VDPCOLOR(7,3,2),
    RGB3_3_3_TO_VDPCOLOR(7,6,5),
    RGB3_3_3_TO_VDPCOLOR(0,0,0), RGB3_3_3_TO_VDPCOLOR(1,0,0),
    RGB3_3_3_TO_VDPCOLOR(2,0,0), RGB3_3_3_TO_VDPCOLOR(3,0,1),
    RGB3_3_3_TO_VDPCOLOR(4,0,1), RGB3_3_3_TO_VDPCOLOR(5,1,1),
    RGB3_3_3_TO_VDPCOLOR(6,3,3),
    RGB3_3_3_TO_VDPCOLOR(7,7,0)
};
static const u16 pal_limb[16] = {
    0x0000,
    RGB3_3_3_TO_VDPCOLOR(0,0,1), RGB3_3_3_TO_VDPCOLOR(0,1,2),
    RGB3_3_3_TO_VDPCOLOR(1,1,3), RGB3_3_3_TO_VDPCOLOR(1,2,4),
    RGB3_3_3_TO_VDPCOLOR(2,3,5), RGB3_3_3_TO_VDPCOLOR(3,4,6),
    RGB3_3_3_TO_VDPCOLOR(6,7,7),
    RGB3_3_3_TO_VDPCOLOR(0,0,0), RGB3_3_3_TO_VDPCOLOR(0,0,1),
    RGB3_3_3_TO_VDPCOLOR(0,1,2), RGB3_3_3_TO_VDPCOLOR(1,1,2),
    RGB3_3_3_TO_VDPCOLOR(1,2,3), RGB3_3_3_TO_VDPCOLOR(2,3,4),
    RGB3_3_3_TO_VDPCOLOR(4,5,6),
    RGB3_3_3_TO_VDPCOLOR(0,7,7)
};
static const u16 pal_gold[16] = {
    0x0000,
    RGB3_3_3_TO_VDPCOLOR(2,1,0), RGB3_3_3_TO_VDPCOLOR(3,1,0),
    RGB3_3_3_TO_VDPCOLOR(4,2,0), RGB3_3_3_TO_VDPCOLOR(5,3,0),
    RGB3_3_3_TO_VDPCOLOR(6,4,0), RGB3_3_3_TO_VDPCOLOR(7,6,1),
    RGB3_3_3_TO_VDPCOLOR(7,7,4),
    RGB3_3_3_TO_VDPCOLOR(1,0,0), RGB3_3_3_TO_VDPCOLOR(2,1,0),
    RGB3_3_3_TO_VDPCOLOR(3,1,0), RGB3_3_3_TO_VDPCOLOR(3,2,0),
    RGB3_3_3_TO_VDPCOLOR(4,2,0), RGB3_3_3_TO_VDPCOLOR(5,3,0),
    RGB3_3_3_TO_VDPCOLOR(6,5,2),
    RGB3_3_3_TO_VDPCOLOR(4,4,4)
};
/* PAL0: backdrop, floor, skeleton lines, eyes, shadow, text.
 * 0 deep navy, 1 sky low, 2 sky mid, 3 horizon glow, 4 floor
 * light, 5 line light, 6 line dim, 7 black eyes, 8 gold dojo
 * ring, 9 floor dark/grout, 10 floor mid, 11 HUD panel,
 * 12 shadow core, 13 shadow edge, 14 cyan accent, 15 text. */
static const u16 pal_bg[16] = {
    RGB3_3_3_TO_VDPCOLOR(0,0,1),
    RGB3_3_3_TO_VDPCOLOR(0,0,2), RGB3_3_3_TO_VDPCOLOR(0,1,3),
    RGB3_3_3_TO_VDPCOLOR(0,2,3), RGB3_3_3_TO_VDPCOLOR(1,2,3),
    RGB3_3_3_TO_VDPCOLOR(5,5,5), RGB3_3_3_TO_VDPCOLOR(2,2,3),
    RGB3_3_3_TO_VDPCOLOR(0,0,0), RGB3_3_3_TO_VDPCOLOR(7,5,1),
    RGB3_3_3_TO_VDPCOLOR(0,1,2), RGB3_3_3_TO_VDPCOLOR(1,1,2),
    RGB3_3_3_TO_VDPCOLOR(0,0,1), RGB3_3_3_TO_VDPCOLOR(0,0,1),
    RGB3_3_3_TO_VDPCOLOR(0,0,2), RGB3_3_3_TO_VDPCOLOR(0,6,6),
    RGB3_3_3_TO_VDPCOLOR(7,7,7)
};

static sb_body body;
/* Previous step positions for interpolation, [point][xyz]. */
static fx prev_pos[SB_POINT_COUNT][3];

static u16 bench_steps;        /* single body steps per second */
static u16 bench_line_builds;  /* skeleton line raster builds/s */
static u16 bench_draw_builds;  /* ball sizes+sort+sprite table, /s */
static u16 bench_proj_builds;  /* projection+rotation+framing, /s */
static u16 bench_hud_lines;    /* one timed HUD line redraw, /s */
static u16 worst_scanline;     /* single fighter worst */
static u16 sprite_count;       /* sprites in last draw */
static bool in_playback;
static bool debug_hud;   /* Y toggles bench/profile HUD (v13) */
static bool snap_framing;      /* benchmarks: framing target now */
static u16 scan_bench[4];      /* side, angled, front, back */
static u16 worst_line_tiles;   /* max dynamic line tiles in a frame */
static u16 loop_fps;           /* frames drawn in the last second */
static u16 frames_drawn;       /* sprite tables queued, running count */
static u32 drawn_vt;           /* vtimer when the last frame was drawn */
static u16 turn_frames;        /* VBlank frames the last turn played,
                                  Start release to last step done */
static u32 turn_start;

/* Live frame profile: worst scanlines per phase over the last
 * second (262 lines = one NTSC frame): game logic, projection plus
 * balls, lines, HUD, and the whole loop body before the VBlank wait. */
enum { PH_IN, PH_DR, PH_LN, PH_HD, PH_ALL, PH_N };
static u16 prof_max[PH_N], prof_show[PH_N];

/* Scanline clock: lines since boot. vtimer counts VInts (line 224);
 * the NTSC V counter runs 0x00-0xEA then 0xE5-0xFF, the repeated
 * 0xE5-0xEA band is taken as its first pass (at most 6 lines off,
 * inside VBlank). Lines 0xE0-0xE4 are skipped: the VInt may not have
 * bumped vtimer yet. */
static u32 prof_now(void)
{
    u32 vt;
    u16 v;
    do
    {
        vt = vtimer;
        v = GET_VCOUNTER & 0xFF;
    } while (vt != vtimer || (v >= 0xE0 && v < 0xE5));
    v = (v <= 0xEA) ? v : v - 0xE5 + 235;
    return vt * 262 + (v >= 224 ? v - 224 : v + 38);
}

static void prof_mark(u16 phase, u32 *t)
{
    u32 now = prof_now();
    u16 d = (u16)(now - *t);
    /* A VInt held off by a VRAM write can make one sample a frame
     * off; drop those (no phase here runs 15 frames). */
    if (d < 4000 && d > prof_max[phase]) prof_max[phase] = d;
    *t = now;
}

static u32 sim_steps;        /* physics steps simulated this match */
static u16 turn_frame;       /* steps done in current turn, 0..5 */
static u32 match_frames;     /* VBlank frames since match start */
static u32 plan_frames;      /* VBlank frames planning this turn */
/* Camera yaw in 1/1024 turns (0.35 degrees). In planning it eases
 * toward cam_yaw_t every frame, so taps, holds and presets all move
 * smoothly; the attract orbit sets it from the clock (orbit_yaw).
 * v3..v9 used 64 steps advanced every 6th (hold) or 8th (orbit)
 * loop, so the view moved a few times a second. Pitch preset 0
 * normal, 1 high. */
#define YAW_MASK 1023
static u16 cam_yaw = 64;     /* 22.5 degrees, angled default */
static u16 cam_yaw_t = 64;
static u8 cam_pitch = 0;
static u8 cam_preset = 1;    /* index into preset table, 255 custom */
/* Auto-framing: scale 8.8 (256 = 1.0), clamped 0.5..1.33 (v10), smoothed
 * with 4 extra bits (scale_q >> 4 = scale); center in 1/16 px. The
 * lerp snaps the last unit (ease8), so it stops dead; v3..v9 stalled
 * 1..7 px short and marked the lines dirty every frame forever. */
static s16 cam_scale = 256;
static s16 cam_scale_q = 256 << 4;
static s16 cam_cx = 160 << 4;
static s16 cam_cy = 120 << 4;
static bool view_moving;     /* yaw or framing changed this frame */
static bool title = TRUE;    /* attract replay behind title */
/* V15 options, set in the title menu: stats HUD (the old Y debug
 * HUD) and skeleton lines, both off by default. */
static bool show_bones;
/* Planning frames the fighter right of the joint list. */
#define VIEW_CX (title ? 160 : 226)
#define VIEW_W  (title ? 304 : 180)
/* sin over a quarter turn, Q14, 1/1024 turn steps. */
static const s16 sin_q[257] = {
    0, 101, 201, 302, 402, 503, 603, 704, 804, 904, 1005, 1105,
    1205, 1306, 1406, 1506, 1606, 1706, 1806, 1906, 2006, 2105, 2205, 2305,
    2404, 2503, 2603, 2702, 2801, 2900, 2999, 3098, 3196, 3295, 3393, 3492,
    3590, 3688, 3786, 3883, 3981, 4078, 4176, 4273, 4370, 4467, 4563, 4660,
    4756, 4852, 4948, 5044, 5139, 5235, 5330, 5425, 5520, 5614, 5708, 5803,
    5897, 5990, 6084, 6177, 6270, 6363, 6455, 6547, 6639, 6731, 6823, 6914,
    7005, 7096, 7186, 7276, 7366, 7456, 7545, 7635, 7723, 7812, 7900, 7988,
    8076, 8163, 8250, 8337, 8423, 8509, 8595, 8680, 8765, 8850, 8935, 9019,
    9102, 9186, 9269, 9352, 9434, 9516, 9598, 9679, 9760, 9841, 9921, 10001,
    10080, 10159, 10238, 10316, 10394, 10471, 10549, 10625, 10702, 10778, 10853, 10928,
    11003, 11077, 11151, 11224, 11297, 11370, 11442, 11514, 11585, 11656, 11727, 11797,
    11866, 11935, 12004, 12072, 12140, 12207, 12274, 12340, 12406, 12472, 12537, 12601,
    12665, 12729, 12792, 12854, 12916, 12978, 13039, 13100, 13160, 13219, 13279, 13337,
    13395, 13453, 13510, 13567, 13623, 13678, 13733, 13788, 13842, 13896, 13949, 14001,
    14053, 14104, 14155, 14206, 14256, 14305, 14354, 14402, 14449, 14497, 14543, 14589,
    14635, 14680, 14724, 14768, 14811, 14854, 14896, 14937, 14978, 15019, 15059, 15098,
    15137, 15175, 15213, 15250, 15286, 15322, 15357, 15392, 15426, 15460, 15493, 15525,
    15557, 15588, 15619, 15649, 15679, 15707, 15736, 15763, 15791, 15817, 15843, 15868,
    15893, 15917, 15941, 15964, 15986, 16008, 16029, 16049, 16069, 16088, 16107, 16125,
    16143, 16160, 16176, 16192, 16207, 16221, 16235, 16248, 16261, 16273, 16284, 16295,
    16305, 16315, 16324, 16332, 16340, 16347, 16353, 16359, 16364, 16369, 16373, 16376,
    16379, 16381, 16383, 16384, 16384
};
static s16 yaw_sin(u16 a)
{
    u16 i = a & 255;
    switch ((a >> 8) & 3)
    {
        case 0: return sin_q[i];
        case 1: return sin_q[256 - i];
        case 2: return -sin_q[i];
        default: return -sin_q[256 - i];
    }
}
static const struct { u16 yaw; u8 pitch; const char *name; } cam_presets[5] = {
    { 0, 0, "side" }, { 64, 0, "angled" }, { 256, 0, "front" },
    { 960, 0, "angled2" }, { 64, 1, "high" }
};

/* Skeleton line layer state. Pool tiles are allocated per redraw to
 * the BG_B cells the lines touch; tilemap rows are DMAed with the
 * tile data in VBlank. Buffers are static so queued DMA sources
 * stay valid until the transfer runs. */
static u32 line_pool[LINE_POOL * 8];
static u8 line_cell[LINE_ROWS * 64];     /* pool index, 255 empty;
                                            64 wide: index by shift */
static u16 line_map[LINE_ROWS * 40];
static u16 line_cell_of[LINE_POOL];      /* cell each pool tile is in */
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

/* Projected screen positions. x/y are final screen pixels after
 * framing; z is rotated depth in 8.8 units (positive is nearer the
 * camera), it drives sort order, ball size and far-side darkening. */
static s16 shadow_x, shadow_y;  /* pelvis ground projection */
static s16 shadow_h;            /* pelvis height 8.8, shadow size */
static s16 proj_x[SB_POINT_COUNT];
static s16 proj_y[SB_POINT_COUNT];
static s16 proj_z[SB_POINT_COUNT];
#define FAR_Z   (-36)   /* -140 mm in 8.8 */

/* fx 16.16 to 8.8 as s16. The empty asm keeps the full 32-bit load
 * in a register: without it gcc narrows to a word load at an odd
 * offset, an address error on a real 68000. */
static inline s16 fx8(fx v)
{
    __asm__("" : "+d"(v));
    return (s16)(v >> 8);
}

/* s16 x s16 -> s32 as one muls.w. SGDK's muls() is plain C and gcc
 * still picked __mulsi3 for some of these. */
static inline s32 m16(s16 a, s16 b)
{
    s32 r = a;
    __asm__("muls.w %1, %0" : "+d"(r) : "d"(b) : "cc");
    return r;
}

/* Lerp 1/8 toward a target, snapping the last unit. */
static s16 ease8(s16 v, s16 to)
{
    s16 d = to - v;
    return (d > -16 && d < 16) ? to : v + d / 8;
}

/* ------------------------------------------------------------------ */
/* V11 visual rig: drawn balls decoupled from physics points.        */
/* Dayset idea: align the balls nicely for the eye, calculate        */
/* physics assuming the ball is wherever physics put it, so the     */
/* simulation stays stable and working. Physics core is untouched:   */
/* hashes, host tests and replay samples are identical. Only the     */
/* positions fed to projection change, so balls, skeleton lines,    */
/* detail overlays and the selection ring all follow the rig.        */
/*                                                                   */
/* Rules, all in 8.8 world units, strength RIG_ALIGN/256:            */
/* - knee/elbow: projected toward the hip-ankle / shoulder-wrist     */
/*   line, keeping only the bend offset along body facing (knee      */
/*   forward, elbow back), so lateral jitter off the segment line    */
/*   is removed but the natural bend stays.                          */
/* - hand: along the forearm line from the wrist. Foot: flat at      */
/*   ground contact height pointing along body facing when near      */
/*   the ground, along the shin line in the air.                     */
/* - spine: lumbar/chest/neck pulled toward a smooth curve through   */
/*   pelvis and head. Hips and shoulders levelled: symmetric around  */
/*   pelvis/chest centre in body frame, blended, so real twist       */
/*   still shows at reduced amplitude.                               */
/* - temporal smoothing: drawn positions lerp RIG_SMOOTH/256 toward  */
/*   the aligned target each draw, snapping when close (planning     */
/*   settles exactly) or far (reset/teleport).                        */
#define RIG_ALIGN  160   /* 62.5 percent toward aligned target;
                             192 stacked balls on worst scanline */
#define RIG_SMOOTH 160   /* 62.5 percent per draw toward target */
static s16 rig_raw[SB_POINT_COUNT][3];
static s16 rig_tgt[SB_POINT_COUNT][3];
static s16 rig_sm[SB_POINT_COUNT][3];
static bool rig_init;
static s16 rig_fwd[3], rig_up[3], rig_lat[3];

static s16 rig_lerp(s16 a, s16 b, s16 str)
{
    return a + (s16)(m16(b - a, str) >> 8);
}
static void rig_blend(u16 p, const s16 *to, s16 str)
{
    u16 k;
    for (k = 0; k < 3; k++)
        rig_tgt[p][k] = rig_lerp(rig_raw[p][k], to[k], str);
}
static s32 rig_dot(const s16 *a, const s16 *b)
{
    return m16(a[0], b[0]) + m16(a[1], b[1]) + m16(a[2], b[2]);
}
/* Vector length approx from components: max + mid/2 + min/4,
 * within a few percent, visual only. A real isqrt loop eight
 * times per draw cost measurable projection rate. */
static u16 rig_len(const s16 *v)
{
    s16 a = v[0] >= 0 ? v[0] : -v[0];
    s16 b = v[1] >= 0 ? v[1] : -v[1];
    s16 c = v[2] >= 0 ? v[2] : -v[2];
    s16 mx = a, md, mn;
    if (b > mx) mx = b;
    if (c > mx) mx = c;
    mn = a;
    if (b < mn) mn = b;
    if (c < mn) mn = c;
    md = a + b + c - mx - mn;
    return (u16)(mx + (md >> 1) + (mn >> 2));
}
/* Joint j aligned to segment a..b: closest point on the line plus
 * the bend offset along body facing only, sign +1 knee (forward),
 * -1 elbow (back). Lateral and vertical deviation from the line,
 * the part that reads as bent/strange, is blended out. */
static void rig_align_joint(u16 j, u16 a, u16 b, s16 sign)
{
    s16 ab[3], aj[3], close_[3], dev[3], to[3];
    s32 len2, t;
    s16 dev_fwd;
    u16 k;
    for (k = 0; k < 3; k++)
    {
        ab[k] = rig_raw[b][k] - rig_raw[a][k];
        aj[k] = rig_raw[j][k] - rig_raw[a][k];
    }
    len2 = rig_dot(ab, ab);
    if (len2 < 256) return;
    /* t in 8.8: dot/len2 * 256, as dot / (len2 >> 8). */
    t = divs(rig_dot(aj, ab), (s16)(len2 >> 8));
    if (t < 0) t = 0;
    if (t > 256) t = 256;
    for (k = 0; k < 3; k++)
    {
        close_[k] = rig_raw[a][k] + (s16)(m16(ab[k], (s16)t) >> 8);
        dev[k] = rig_raw[j][k] - close_[k];
    }
    dev_fwd = (s16)(rig_dot(dev, rig_fwd) >> 8);
    if (sign > 0 && dev_fwd < 0) dev_fwd = 0;
    if (sign < 0 && dev_fwd > 0) dev_fwd = 0;
    for (k = 0; k < 3; k++)
        to[k] = close_[k] + (s16)(m16(rig_fwd[k], dev_fwd) >> 8);
    rig_blend(j, to, RIG_ALIGN);
}
/* End point p (hand/foot) placed from joint j along direction
 * dir (not normalised) at the physics segment length. */
static void rig_align_end(u16 p, u16 j, const s16 *dir)
{
    s16 seg[3], to[3];
    u16 len, dlen, k;
    for (k = 0; k < 3; k++) seg[k] = rig_raw[p][k] - rig_raw[j][k];
    len = rig_len(seg);
    dlen = rig_len(dir);
    if (dlen < 16) return;
    {
        s16 scale = (s16)divs((s32)len << 8, (s16)dlen);
        for (k = 0; k < 3; k++)
            to[k] = rig_raw[j][k] + (s16)(m16(dir[k], scale) >> 8);
    }
    rig_blend(p, to, RIG_ALIGN);
}
/* Level a left/right pair around centre c in body frame: averaged
 * fwd/up, mirrored lateral, blended so twist still shows. */
static void rig_level_pair(u16 centre, u16 r, u16 l, s16 str)
{
    s16 rel_r[3], rel_l[3], to[3];
    s16 f, u, lat;
    u16 k;
    for (k = 0; k < 3; k++)
    {
        rel_r[k] = rig_raw[r][k] - rig_raw[centre][k];
        rel_l[k] = rig_raw[l][k] - rig_raw[centre][k];
    }
    f = (s16)(((rig_dot(rel_r, rig_fwd) + rig_dot(rel_l, rig_fwd)) >> 8) / 2);
    u = (s16)(((rig_dot(rel_r, rig_up) + rig_dot(rel_l, rig_up)) >> 8) / 2);
    lat = (s16)(((rig_dot(rel_l, rig_lat) - rig_dot(rel_r, rig_lat)) >> 8) / 2);
    if (lat < 0) lat = -lat;
    for (k = 0; k < 3; k++)
        to[k] = rig_raw[centre][k] +
            (s16)((m16(rig_fwd[k], f) + m16(rig_up[k], u) -
                   m16(rig_lat[k], lat)) >> 8);
    rig_blend(r, to, str);
    for (k = 0; k < 3; k++)
        to[k] = rig_raw[centre][k] +
            (s16)((m16(rig_fwd[k], f) + m16(rig_up[k], u) +
                   m16(rig_lat[k], lat)) >> 8);
    rig_blend(l, to, str);
}
static void rig_align(void)
{
    const fx *axes[3];
    u16 i, k;
    axes[0] = body.frame_fwd;
    axes[1] = body.frame_up;
    axes[2] = body.frame_lat;
    for (i = 0; i < 3; i++)
    {
        /* Volatile copies: odd-address word load trap, as basis. */
        volatile fx ax = axes[i][0];
        volatile fx ay = axes[i][1];
        volatile fx az = axes[i][2];
        s16 *dst = (i == 0) ? rig_fwd : (i == 1) ? rig_up : rig_lat;
        dst[0] = (s16)(ax >> 8);
        dst[1] = (s16)(ay >> 8);
        dst[2] = (s16)(az >> 8);
    }
    for (i = 0; i < SB_POINT_COUNT; i++)
        for (k = 0; k < 3; k++) rig_tgt[i][k] = rig_raw[i][k];

    /* Spine curve: interior points toward neighbour midpoint. */
    {
        static const u8 spine[3][3] = {
            { SB_LUMBAR, SB_PELVIS, SB_CHEST },
            { SB_CHEST, SB_LUMBAR, SB_NECK },
            { SB_NECK, SB_CHEST, SB_HEAD }
        };
        for (i = 0; i < 3; i++)
        {
            s16 to[3];
            for (k = 0; k < 3; k++)
                to[k] = (rig_raw[spine[i][1]][k] +
                         rig_raw[spine[i][2]][k]) >> 1;
            rig_blend(spine[i][0], to, 96);
        }
    }
    rig_level_pair(SB_PELVIS, SB_R_HIP, SB_L_HIP, 96);
    rig_level_pair(SB_CHEST, SB_R_SHOULDER, SB_L_SHOULDER, 64);

    rig_align_joint(SB_R_KNEE, SB_R_HIP, SB_R_ANKLE, 1);
    rig_align_joint(SB_L_KNEE, SB_L_HIP, SB_L_ANKLE, 1);
    rig_align_joint(SB_R_ELBOW, SB_R_SHOULDER, SB_R_WRIST, -1);
    rig_align_joint(SB_L_ELBOW, SB_L_SHOULDER, SB_L_WRIST, -1);

    /* Hands along forearm line. */
    {
        s16 dir[3];
        for (k = 0; k < 3; k++)
            dir[k] = rig_raw[SB_R_WRIST][k] - rig_raw[SB_R_ELBOW][k];
        rig_align_end(SB_R_HAND, SB_R_WRIST, dir);
        for (k = 0; k < 3; k++)
            dir[k] = rig_raw[SB_L_WRIST][k] - rig_raw[SB_L_ELBOW][k];
        rig_align_end(SB_L_HAND, SB_L_WRIST, dir);
    }
    /* Feet: flat on ground pointing along facing when low, along
     * shin line in the air. */
    {
        static const u8 foot[2][3] = {
            { SB_R_FOOT, SB_R_ANKLE, SB_R_KNEE },
            { SB_L_FOOT, SB_L_ANKLE, SB_L_KNEE }
        };
        for (i = 0; i < 2; i++)
        {
            u16 f = foot[i][0], an = foot[i][1], kn = foot[i][2];
            if (rig_raw[f][1] < 38 && rig_raw[an][1] < 64)
            {
                s16 dir[3], to[3];
                dir[0] = rig_fwd[0]; dir[1] = 0; dir[2] = rig_fwd[2];
                rig_align_end(f, an, dir);
                for (k = 0; k < 3; k++) to[k] = rig_tgt[f][k];
                to[1] = 18;   /* 70 mm contact height, flat */
                rig_blend(f, to, RIG_ALIGN);
            }
            else
            {
                s16 dir[3];
                for (k = 0; k < 3; k++)
                    dir[k] = rig_raw[an][k] - rig_raw[kn][k];
                rig_align_end(f, an, dir);
            }
        }
    }
    /* Temporal smoothing toward aligned target. */
    for (i = 0; i < SB_POINT_COUNT; i++)
        for (k = 0; k < 3; k++)
        {
            s16 d = rig_tgt[i][k] - rig_sm[i][k];
            if (!rig_init || (d > -3 && d < 3) || d > 128 || d < -128)
                rig_sm[i][k] = rig_tgt[i][k];
            else
                rig_sm[i][k] += (s16)(m16(d, RIG_SMOOTH) >> 8);
        }
    rig_init = TRUE;
}

/* Project every point. interp 0..FRAMES_PER_STEP-1 blends prev_pos
 * toward current (playback), FRAMES_PER_STEP means current pose,
 * POSE_PREV the snapshot alone (safe while a step is running: the
 * half-updated body is multiplied by 0).
 *
 * Yaw rotation, screen scale (84 px/unit across, 88 or 52 up, depth
 * shear 20 or 44) and the auto-framing zoom are one affine map, so
 * they are folded into six per-frame coefficients and each point
 * costs 7 muls.w with the >> 16 done by swap. Positions are 8.8.
 * v9 did fx_mul plus three __mulsi3 per point and a second scale
 * pass. */
#define POSE_PREV 255
static void compute_proj(u16 interp, bool update_framing)
{
    u16 i;
    s16 c = yaw_sin(cam_yaw + 256);
    s16 sn = yaw_sin(cam_yaw);
    s16 y_scale = cam_pitch ? 52 : 88;
    s16 d_scale = cam_pitch ? 44 : 20;
    s16 sc = cam_scale;
    /* sx = (x8*ax + z8*az) >> 16 + kx, sy = (x8*yx + y8*yy + z8*yz)
     * >> 16 + ky, rz = (z8*c - x8*sn) >> 14. */
    s16 ax = (s16)((m16(c, 84) * sc) >> 14);
    s16 az = (s16)((m16(sn, 84) * sc) >> 14);
    s16 yy = (s16)(-m16(y_scale, sc));
    s16 yx = (s16)(-((m16(sn, d_scale) * sc) >> 14));
    s16 yz = (s16)((m16(c, d_scale) * sc) >> 14);
    s16 kx = (s16)(VIEW_CX + (m16((160 << 4) - cam_cx, sc) >> 12));
    s16 ky = (s16)(120 + (m16((196 << 4) - cam_cy, sc) >> 12));
    s16 t = (interp == POSE_PREV) ? 0 : (interp < FRAMES_PER_STEP) ?
        (s16)((interp + 1) * 256 / FRAMES_PER_STEP) : 256;
    s16 min_x = 32767, max_x = -32768, min_y = 32767, max_y = -32768;

    /* V11 rig: raw interpolated physics positions into rig_raw,
     * aligned and smoothed into rig_sm, projection reads rig_sm.
     * Lines, balls, overlays and ring all use proj_*, so every
     * drawn element follows the aligned positions. */
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        const sb_point *p = &body.points[i];
        s16 x8 = fx8(p->x), y8 = fx8(p->y), z8 = fx8(p->z);
        if (t < 256)
        {
            s16 px = fx8(prev_pos[i][0]);
            s16 py = fx8(prev_pos[i][1]);
            s16 pz = fx8(prev_pos[i][2]);
            x8 = px + (s16)(m16(x8 - px, t) >> 8);
            y8 = py + (s16)(m16(y8 - py, t) >> 8);
            z8 = pz + (s16)(m16(z8 - pz, t) >> 8);
        }
        rig_raw[i][0] = x8;
        rig_raw[i][1] = y8;
        rig_raw[i][2] = z8;
    }
    rig_align();
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        s16 x8 = rig_sm[i][0], y8 = rig_sm[i][1], z8 = rig_sm[i][2];
        s16 sx, sy;
        sx = (s16)((m16(x8, ax) + m16(z8, az)) >> 16) + kx;
        sy = (s16)((m16(x8, yx) + m16(y8, yy) + m16(z8, yz)) >> 16) + ky;
        proj_x[i] = sx;
        proj_y[i] = sy;
        proj_z[i] = (s16)((m16(z8, c) - m16(x8, sn)) >> 14);
        if (sx < min_x) min_x = sx;
        if (sx > max_x) max_x = sx;
        if (sy < min_y) min_y = sy;
        if (sy > max_y) max_y = sy;
    }
    /* Contact shadow anchor: pelvis x/z projected at ground
     * height y=0 with the same affine map, one extra projection
     * per draw, under 1 percent of frame (v12 estimate). */
    {
        s16 px8 = rig_sm[SB_PELVIS][0], pz8 = rig_sm[SB_PELVIS][2];
        shadow_x = (s16)((m16(px8, ax) + m16(pz8, az)) >> 16) + kx;
        shadow_y = (s16)((m16(px8, yx) + m16(pz8, yz)) >> 16) + ky;
        shadow_h = rig_sm[SB_PELVIS][1];
    }
    if (update_framing)
    {
        /* Fit the fighter with margin. V10 tighter fit with the
         * compact HUD: 304 px wide, 182 tall, margin 14 (PR #3
         * structure, v10 constants; PR had 288x172 margin 16).
         * The box is measured on screen at the current zoom, so
         * the target zoom is sc * fit / size; the center goes
         * back to unzoomed 1/16 px. divu/divs are the 68000
         * 32/16 divides. */
        static u16 last_yaw;
        s16 target, target_h, mx, my;
        s16 q = cam_scale_q, ocx = cam_cx, ocy = cam_cy;
        s16 top = ky - (s16)(m16(136 << 4, sc) >> 12);
        s16 marg = (s16)((m16(sc, 14)) >> 8);
        if (max_y < ky) max_y = ky;          /* keep floor in frame */
        if (min_y > top) min_y = top;
        target = (s16)divu(m16(VIEW_W, sc), (u16)(max_x - min_x + marg));
        /* Title fits shorter (164) so the head stays below the
         * subtitle and feet above PRESS START. Bench snap keeps
         * the planning fit, its scanline numbers are for play. */
        target_h = (s16)divu(m16(title && !snap_framing ? 164 : 182, sc),
                             (u16)(max_y - min_y + marg));
        if (target_h < target) target = target_h;
        if (target > 340) target = 340;
        if (target < 128) target = 128;
        mx = cam_cx + divs((s32)(((min_x + max_x) >> 1) - VIEW_CX) << 12, sc);
        my = cam_cy + divs((s32)(((min_y + max_y) >> 1) - 120) << 12, sc);
        if (snap_framing)
        {
            /* Bench: settled scale for this view now, not a lerp
             * in transit. Caller draws twice, first snap then
             * measure, since projection folds the zoom in. */
            cam_scale_q = target << 4;
            cam_cx = mx;
            cam_cy = my;
        }
        else
        {
            cam_scale_q = ease8(cam_scale_q, target << 4);
            cam_cx = ease8(cam_cx, mx);
            cam_cy = ease8(cam_cy, my);
        }
        cam_scale = cam_scale_q >> 4;
        view_moving = q != cam_scale_q || ocx != cam_cx ||
                      ocy != cam_cy || last_yaw != cam_yaw;
        last_yaw = cam_yaw;
    }
}

/* ------------------------------------------------------------------ */
/* Skeleton lines into BG_B dynamic tiles                             */
/* ------------------------------------------------------------------ */

/* Allocate a zeroed pool tile for a cell that has none yet. */
static u16 line_alloc(u16 cell)
{
    u16 idx = line_tiles_used++;
    u16 row = cell >> 6;
    u32 *t = &line_pool[idx * 8];
    const u32 *bg;
    u16 k;
    line_cell[cell] = (u8)idx;
    line_cell_of[idx] = cell;
    line_map[row * 40 + (cell & 63)] =
        TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE, LINE_TILE + idx);
    line_row_mask |= (u32)1 << row;
    /* V13: line tile starts as a copy of the backdrop tile under
     * it, dots draw over, so the backdrop has no square holes
     * where skeleton lines pass. 32 byte copy per allocated
     * cell, line build rate measured in spike.md. */
    bg = &backdrop_tiles[backdrop_map[(row + LINE_Y0) * 40 +
                                       (cell & 63)] * 8];
    for (k = 0; k < 8; k++) t[k] = bg[k];
    return idx;
}

static void line_draw(s16 x0, s16 y0, s16 x1, s16 y1, u8 color)
{
    /* DDA in 16.16, a dot every 3rd pixel; the integer part is a
     * swap, not a shift. divs is the 68000 32/16 divide (v9 called
     * __divsi3 twice per segment), cells are 64 wide so the index is
     * shifts (v9 multiplied by 40 per dot), and a pixel is one byte
     * read-modify-write. */
    s16 dx = x1 - x0;
    s16 dy = y1 - y0;
    s16 adx = dx >= 0 ? dx : -dx;
    s16 ady = dy >= 0 ? dy : -dy;
    s16 steps = (adx > ady ? adx : ady) / 3;
    s32 x, y, ix, iy;
    u8 hi = color << 4;
    if (steps < 1) steps = 1;
    ix = (s32)divs((s32)dx << 8, steps) << 8;
    iy = (s32)divs((s32)dy << 8, steps) << 8;
    x = ((s32)x0 << 16) + 0x8000;
    y = ((s32)(y0 - LINE_Y0 * 8) << 16) + 0x8000;
    do
    {
        u16 px = (u16)(x >> 16), py = (u16)(y >> 16);
        x += ix;
        y += iy;
        if (px < 320 && py < LINE_ROWS * 8)
        {
            u16 cell = ((py & ~7) << 3) | (px >> 3);
            u16 idx = line_cell[cell];
            u8 *b;
            if (idx == 255)
            {
                if (line_tiles_used >= LINE_POOL) continue;
                idx = line_alloc(cell);
            }
            /* Two 4-bit pixels per byte, left one high. */
            b = (u8 *)line_pool + (idx << 5) + ((py & 7) << 2) + ((px & 7) >> 1);
            *b = (px & 1) ? (*b & 0xF0) | color : (*b & 0x0F) | hi;
        }
    } while (steps-- > 0);
}

/* Empty the cells the previous build used (cost follows line length,
 * not screen size; v9 cleared both whole tables per build). */
static void clear_lines(void)
{
    u16 k;
    for (k = 0; k < line_tiles_used; k++)
    {
        u16 cell = line_cell_of[k];
        u16 row = cell >> 6;
        line_cell[cell] = 255;
        /* Restore the backdrop tile, not empty (v13). */
        line_map[row * 40 + (cell & 63)] =
            TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE, BACKDROP_TILE +
                backdrop_map[(row + LINE_Y0) * 40 + (cell & 63)]);
    }
    line_tiles_used = 0;
    line_row_mask = 0;
}

/* Rasterise all skeleton segments from the current projection (the
 * one the balls were drawn from) into RAM tiles and tilemap rows. */
static void build_lines(void)
{
    u16 s;
    clear_lines();
    for (s = 0; s < SEGMENT_COUNT; s++)
    {
        u8 a0 = segments[s][0], a1 = segments[s][1];
        u8 color = (proj_z[a0] + proj_z[a1] < 2 * FAR_Z) ? 6 : 5;
        line_draw(proj_x[a0], proj_y[a0], proj_x[a1], proj_y[a1], color);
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
            DMA_queueDma(DMA_VRAM, &line_map[row * 40],
                         VDP_getPlaneAddress(BG_B, 0, row + LINE_Y0),
                         40, 2);
    }
    line_prev_row_mask = line_row_mask;
}

/* Keep the line layer in step with the projection: rebuild when it
 * changed, nothing when it did not (exact compare, so dots are never
 * stale and a still view costs nothing; v9 rebuilt every frame from
 * a framing lerp that never settled). With may_hide (planning,
 * attract) the layer is switched off while the camera eases (yaw or
 * framing), so balls keep their rate, and rebuilt on the first frame
 * it is still. The attract orbit never stops, so there it stays off.
 * Returns TRUE if the view was still and nothing had to be done. */
static bool update_lines(bool may_hide)
{
    static s16 last[3][SB_POINT_COUNT];
    static bool shown;
    s16 *l = &last[0][0];
    u16 i, n = SB_POINT_COUNT;
    bool same = TRUE;
    bool hide = !show_bones || (may_hide && (view_moving || title));
    if (hide && !shown && !line_tiles_used)
        return FALSE;            /* already off, skip the compare */
    for (i = 0; i < n; i++)
        if (l[i] != proj_x[i] || l[n + i] != proj_y[i] ||
            l[2 * n + i] != proj_z[i])
        {
            same = FALSE;
            l[i] = proj_x[i]; l[n + i] = proj_y[i];
            l[2 * n + i] = proj_z[i];
        }
    if (same && shown) return TRUE;
    if (hide)
    {
        if (shown || line_tiles_used)
        {
            clear_lines();
            queue_lines();
        }
        shown = FALSE;
        return FALSE;
    }
    build_lines();
    queue_lines();
    shown = TRUE;
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Benchmarks                                                         */
/* ------------------------------------------------------------------ */

static volatile u16 vint_count;
static volatile bool vint_flush;   /* frame rendered inside a step */
/* VInt: count frames for the benches, and send a frame that was
 * rendered inside a physics step (the main loop is not at
 * SYS_doVBlankProcess then). */
static void vint_cb(void)
{
    vint_count++;
    if (vint_flush)
    {
        DMA_flushQueue();
        vint_flush = FALSE;
    }
}

static void draw_fighter(u16 interp, u16 sel_joint, bool ring_on);
static void count_scanlines(void);
static void draw_hud_line(u16 line, u16 sel_joint, u16 turn);

static sb_body bench;
static u16 bench_count;
static void bench_physics(void)
{
    sb_body_step(&bench);
    if ((++bench_count & 31) == 0) bench = body;
}
static void bench_proj(void) { compute_proj(FRAMES_PER_STEP, TRUE); }
static void bench_lines(void) { build_lines(); }
/* Benches that queue DMA drop it each call: SGDK's queue holds 80
 * transfers, past that it refuses them with a KDebug alert each. */
static void bench_draw(void)
{
    draw_fighter(FRAMES_PER_STEP, 0, TRUE);
    DMA_clearQueue();
}
static void bench_hud(void) { draw_hud_line(3, 0, 0); DMA_clearQueue(); }

/* Calls per second of fn, timed over n VBlanks (30 or 60). Per-call
 * cost in percent of a 60 Hz frame is 6000 / result. */
static u16 bench_run(void (*fn)(void), u16 n)
{
    u16 start, calls = 0;
    start = vint_count;
    while ((u16)(vint_count - start) < n) { fn(); calls++; }
    return calls * (60 / n);
}

static void run_benchmarks(void)
{
    bench = body;
    SYS_setVIntCallback(vint_cb);
    SYS_doVBlankProcess();
    /* Physics over 60 frames for 1/s resolution, single body 6x1. */
    bench_steps = bench_run(bench_physics, 60);
    bench_proj_builds = bench_run(bench_proj, 30);
    bench_line_builds = bench_run(bench_lines, 30);
    bench_draw();
    count_scanlines();
    bench_draw_builds = bench_run(bench_draw, 30);
    bench_hud_lines = bench_run(bench_hud, 30);

    /* V10 per-view worst scanline, measured at boot in guard
     * pose with ring on: side, angled, front, back (title orbit
     * sample). Yaw values are PR 1/1024 turns (v10 used 64-step
     * yaw 0/4/16/32). Framing snaps per view and the draw runs
     * twice, first to snap then to measure at settled scale. */
    {
        static const u16 scan_yaw[4] = { 0, 64, 256, 512 };
        u16 v;
        snap_framing = TRUE;
        for (v = 0; v < 4; v++)
        {
            cam_yaw = scan_yaw[v];
            cam_pitch = 0;
            draw_fighter(FRAMES_PER_STEP, 0, TRUE);
            DMA_clearQueue();
            worst_scanline = 0;
            draw_fighter(FRAMES_PER_STEP, 0, TRUE);
            DMA_clearQueue();
            count_scanlines();
            scan_bench[v] = worst_scanline;
        }
        snap_framing = FALSE;
        cam_yaw = cam_yaw_t = cam_presets[1].yaw;
        cam_pitch = cam_presets[1].pitch;
        worst_scanline = scan_bench[1];
        draw_fighter(FRAMES_PER_STEP, 0, TRUE);
        DMA_clearQueue();
    }
}

/* ------------------------------------------------------------------ */
/* Balls                                                              */
/* ------------------------------------------------------------------ */


/* Continuous desired diameter: base px times camera zoom (8.8,
 * clamped 0.50..1.33 by framing, v10) times a depth factor. Depth z is
 * rotated depth, positive near. Factor is 1.0 at z 0, about plus
 * or minus 10 percent at the extremes, clamped 230..282 in 8.8 so
 * rotation grows and shrinks balls smoothly through the 1 px size
 * set instead of one coarse step at a far-side threshold. Rounded
 * to nearest px, clamped to the generated 5..32 range. Base is in
 * half px. Desired ranges: 12 px wants 5..17, 14.5 wants 7..20,
 * 16 wants 7..22, 17 wants 8..23, shoulder 19 wants 9..26 (no
 * clipping at the 32 cap even at max zoom and depth), torso 24
 * wants 11..32, head 32 wants 14..32. */
static u8 desired_dia(u8 base, s16 z)
{
    s16 factor = (s16)(256 + (z >> 3));
    s32 dia;
    if (factor < 230) factor = 230;
    if (factor > 282) factor = 282;
    /* 16-bit operands only: base*zoom fits 16 bits (max 64*340),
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
    s16 fx_ = (s16)(((s32)upy * lz - (s32)upz * ly) >> 6);
    s16 fz_ = (s16)(((s32)upx * ly - (s32)upy * lx) >> 6);
    s16 c = yaw_sin(cam_yaw + 256);
    s16 sn = yaw_sin(cam_yaw);
    s16 screen = (s16)((m16(fx_, c) + m16(fz_, sn)) >> 14);
    s16 toward = (s16)((m16(fz_, c) - m16(fx_, sn)) >> 14);
    if (toward < -150 && screen > -90 && screen < 90)
        return 255; /* back of head to camera */
    if (screen < -70) return 0;
    if (screen > 70) return 2;
    return 1;
}

/* Sprite placement per ball diameter 5..32: container offset from
 * the ball center (half diameter plus container pad) and the size
 * byte, filled once at boot. */
static s16 dia_off[BALL_DIA_MAX - BALL_DIA_MIN + 1];
static u16 dia_size[BALL_DIA_MAX - BALL_DIA_MIN + 1];

static void init_dia_tables(void)
{
    u16 d;
    for (d = BALL_DIA_MIN; d <= BALL_DIA_MAX; d++)
    {
        u16 px = ball_container_px[d - BALL_DIA_MIN];
        dia_off[d - BALL_DIA_MIN] = (d >> 1) + ((px - d) >> 1);
        dia_size[d - BALL_DIA_MIN] = SPRITE_SIZE(px >> 3, px >> 3) << 8;
    }
}

/* Screen-space body-frame basis for offset balls (v10). Projection
 * is linear, so a world offset along frame fwd/up/lat maps to a
 * fixed screen dx/dy/depth per centimetre at a given camera.
 * Basis is recomputed once per draw from body frame and yaw;
 * each offset ball then costs three mul16 per component.
 * basis_dx/dy: framed px per cm in 8.8. basis_dz: depth (proj_z
 * 8.8 units) per cm. Axes order fwd, up, lat. Merge note: yaw is
 * PR 1/1024 turns with Q14 sin, proj_z is 8.8 not fx, so the
 * rotation shift is 14 and basis_dz divides by 100 (41/4096),
 * where v10 used 64-step Q8 tables and fx depth. */
static s16 basis_dx[3], basis_dy[3], basis_dz[3];
static void compute_basis(void)
{
    const fx *axes[3];
    s16 c = yaw_sin(cam_yaw + 256);
    s16 sn = yaw_sin(cam_yaw);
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
        s16 rx8 = (s16)((m16(vx8, c) + m16(vz8, sn)) >> 14);
        s16 rz8 = (s16)((m16(vz8, c) - m16(vx8, sn)) >> 14);
        /* px per metre, 8.8, framed, then per cm. Reciprocal
         * multiply instead of /100: __divsi3 nine times per draw
         * is measurable at 74 sprites. 41/4096 = 0.01001. */
        basis_dx[i] = (s16)((((s32)rx8 * 84 * cam_scale) >> 8) * 41 >> 12);
        basis_dy[i] = (s16)((((-(s32)vy8 * y_scale +
                                (s32)rz8 * d_scale) * cam_scale)
                              >> 8) * 41 >> 12);
        basis_dz[i] = (s16)(((s32)rz8 * 41) >> 12);
    }
}

/* Draw slots: 67 balls, then eyes, belt, 4 rings, fixed, so the
 * depth order is kept between frames and the insertion sort is
 * nearly linear (v9 sorted 12-byte structs from scratch, about 650
 * moves a frame). Each slot's sprite words are made once here and
 * copied in depth order; v9 looked tiles and offsets up again in
 * the write loop through a 12-byte stride. */
#define NSLOT (DRAW_COUNT + 3)
#define SLOT_EYES DRAW_COUNT
#define SLOT_SHADOW (DRAW_COUNT + 2)
static VDPSprite slot_spr[NSLOT];
static s16 slot_z[NSLOT];

static void set_slot(u16 k, s16 x, s16 y, s16 z, s16 off, u16 size,
                     u16 attr)
{
    VDPSprite *sp = &slot_spr[k];
    slot_z[k] = z;
    sp->y = y - off + 0x80;
    sp->size_link = size;
    sp->attribut = attr;
    sp->x = x - off + 0x80;
}

/* Detail overlay on a point. Rings (detail 4) reuse the selection
 * ring tiles, teal in the PAL2 accent palette, ball-container sized;
 * eyes (1, variant 0..2) and belt (2) exist at 16/24/32 px. */
static void add_detail(u16 k, u16 point, u8 detail, u8 variant,
                       u8 base_dia)
{
    u8 dia = desired_dia(base_dia, proj_z[point]);
    s16 z = proj_z[point] + 3;   /* 12 mm: sort over its ball */
    if (detail == 4)
    {
        u8 rd = (u8)((dia + 1) & ~1);
        if (rd < RING_DIA_MIN) rd = RING_DIA_MIN;
        if (rd > 32) rd = 32;
        set_slot(k, proj_x[point], proj_y[point], z,
                 dia_off[rd - BALL_DIA_MIN], dia_size[rd - BALL_DIA_MIN],
                 TILE_ATTR_FULL(PAL2, TRUE, FALSE, FALSE, BALL_TILE +
                                ring_tile[(rd - RING_DIA_MIN) >> 1]));
    }
    else
    {
        static const u16 *eyes_tables[3] = {
            eyes_l_tile, eyes_c_tile, eyes_r_tile
        };
        u8 b = detail_bucket(dia);
        u16 px = (b == 0) ? 16 : (b == 1) ? 24 : 32;
        u16 tile = (detail == 1) ? eyes_tables[variant][b] : belt_tile[b];
        set_slot(k, proj_x[point], proj_y[point], z, px >> 1,
                 SPRITE_SIZE(px >> 3, px >> 3) << 8,
                 TILE_ATTR_FULL(detail == 2 ? PAL3 : PAL0, TRUE, FALSE,
                                FALSE, BALL_TILE + tile));
    }
}

/* Draw the fighter: project (interp as compute_proj), size, depth
 * sort and write the sprite table straight into the SGDK cache. */
static void draw_fighter(u16 interp, u16 sel_joint, bool ring_on)
{
    static u8 order[NSLOT];
    static bool order_init;
    u16 n, d, i, j;
    u8 eyes;
    VDPSprite *spr = vdpSpriteCache;

    compute_proj(interp, TRUE);
    compute_basis();
    for (d = 0; d < DRAW_COUNT; d++)
    {
        const draw_def *def = &draw_defs[d];
        s16 x = proj_x[def->a], y = proj_y[def->a], z = proj_z[def->a];
        u8 dia;
        u16 tile;
        if (def->kind == 6)
        {
            /* v10 muscle belly: segment a..b at frac8/8, offset
             * applied below with the kind 5 surface balls. */
            x = (s16)(x + (((proj_x[def->b] - x) * def->frac8) >> 3));
            y = (s16)(y + (((proj_y[def->b] - y) * def->frac8) >> 3));
            z = (s16)(z + (((proj_z[def->b] - z) * def->frac8) >> 3));
        }
        else if (def->kind == 1)
        {
            x = (x + proj_x[def->b]) >> 1;
            y = (y + proj_y[def->b]) >> 1;
            z = (z + proj_z[def->b]) >> 1;
        }
        else if (def->kind == 3 || def->kind == 4)
        {
            /* kind 3 quarter, 4 three-quarter of the way a to b. v9
             * multiplied by kind, which put "quarter" balls at 3/4
             * and "three-quarter" balls exactly on joint b. */
            s16 dx = proj_x[def->b] - x, dy = proj_y[def->b] - y;
            s16 dz = proj_z[def->b] - z;
            if (def->kind == 3)
            {
                x += dx >> 2; y += dy >> 2; z += dz >> 2;
            }
            else
            {
                x += dx - (dx >> 2); y += dy - (dy >> 2);
                z += dz - (dz >> 2);
            }
        }
        if (def->kind >= 5 &&
            (def->off_fwd | def->off_up | def->off_lat))
        {
            /* v10 surface ball: body-frame offset in cm through
             * the per-draw screen basis. Split pecs, abs, traps,
             * glutes, muscle bellies, jaw and skull. */
            x = (s16)(x + ((basis_dx[0] * def->off_fwd +
                            basis_dx[1] * def->off_up +
                            basis_dx[2] * def->off_lat) >> 8));
            y = (s16)(y + ((basis_dy[0] * def->off_fwd +
                            basis_dy[1] * def->off_up +
                            basis_dy[2] * def->off_lat) >> 8));
            z = (s16)(z + basis_dz[0] * def->off_fwd +
                          basis_dz[1] * def->off_up +
                          basis_dz[2] * def->off_lat);
        }
        dia = desired_dia(def->dia, z);
        tile = (z < FAR_Z) ? sphere_tile_dark[dia - BALL_DIA_MIN]
                               : sphere_tile[dia - BALL_DIA_MIN];
        /* Joint balls sort ahead of fill balls: on the T-pose arm
         * scanline the hardware 20 sprite limit otherwise drops
         * the far hand and forearm, fill is expendable, joints
         * are the figure. */
        /* V15: plain depth order, no joint bias: with 51 balls the
         * scanline load is lower and a true painter's order is what
         * makes the figure read as solid 3D. */
        set_slot(d, x, y, z,
                 dia_off[dia - BALL_DIA_MIN],
                 dia_size[dia - BALL_DIA_MIN],
                 TILE_ATTR_FULL(def->pal, TRUE, FALSE, FALSE,
                           BALL_TILE + tile));
    }
    /* Detail overlays, information first: eyes show facing, belt
     * marks pelvis, teal rings mark hands and feet. Eyes facing
     * away keep their slot and are skipped below. */
    eyes = eyes_variant();
    add_detail(SLOT_EYES, SB_HEAD, 1, eyes == 255 ? 1 : eyes, 46);
    if (eyes == 255) slot_z[SLOT_EYES] = -32768;
    add_detail(SLOT_EYES + 1, SB_PELVIS, 2, 0, 40);
    /* Contact shadow: one sprite, 32x16 at normal pelvis height,
     * 16x8 when airborne high (jump apex pelvis about 1.09 in
     * guard units, suplex crouch lower). Sorts behind every ball
     * (z very far), drawn over the floor only. */
    {
        VDPSprite *sp = &slot_spr[SLOT_SHADOW];
        bool big = shadow_h < 300;
        slot_z[SLOT_SHADOW] = -30000;
        sp->y = shadow_y - (big ? 8 : 4) + 0x80;
        sp->size_link = (big ? SPRITE_SIZE(4, 2) : SPRITE_SIZE(2, 1)) << 8;
        sp->attribut = TILE_ATTR_FULL(PAL0, TRUE, FALSE, FALSE,
            BACKDROP_TILE + (big ? SHADOW32_TILE : SHADOW16_TILE));
        sp->x = shadow_x - (big ? 16 : 8) + 0x80;
    }

    /* Depth sort, near first, over the previous frame's order. */
    if (!order_init)
    {
        for (i = 0; i < NSLOT; i++) order[i] = i;
        order_init = TRUE;
    }
    for (i = 1; i < NSLOT; i++)
    {
        u8 tmp = order[i];
        s16 tz = slot_z[tmp];
        j = i;
        while (j > 0 && slot_z[order[j - 1]] < tz)
        {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = tmp;
    }

    /* Sprite 0: selection ring over the ball, ball stays readable. */
    {
        s16 rx = -32, ry = -32;
        u8 ring_dia = 32;
        if (ring_on)
        {
            u16 pt = joint_ring_point[sel_joint];
            u8 dia = desired_dia(joint_ring_dia[sel_joint], proj_z[pt]);
            ring_dia = (u8)((dia + 7) & ~1);
            if (ring_dia < RING_DIA_MIN) ring_dia = RING_DIA_MIN;
            if (ring_dia > 32) ring_dia = 32;
            rx = proj_x[pt] - dia_off[ring_dia - BALL_DIA_MIN];
            ry = proj_y[pt] - dia_off[ring_dia - BALL_DIA_MIN];
        }
        spr->y = ry + 0x80;
        spr->size_link = dia_size[ring_dia - BALL_DIA_MIN] | 1;
        spr->attribut = TILE_ATTR_FULL(PAL3, TRUE, FALSE, FALSE, BALL_TILE +
                            ring_tile[(ring_dia - RING_DIA_MIN) >> 1]);
        spr->x = rx + 0x80;
    }
    n = 1;
    for (i = 0; i < NSLOT; i++)
    {
        u8 o = order[i];
        if (o == SLOT_EYES && eyes == 255) continue;
        *++spr = slot_spr[o];
        spr->link = ++n;
    }
    spr->link = 0;
    sprite_count = n;
    /* Queued, so the table lands in the same VBlank as the line
     * tiles. v3..v9 sent it with immediate DMA in the middle of the
     * frame: balls a frame ahead of their lines, and torn mid-screen. */
    VDP_updateSprites(n, DMA_QUEUE);
    frames_drawn++;
    drawn_vt = vtimer;
}

/* Worst sprites on one scanline (hardware limit 20), debug stat,
 * from the sprite table, only on still frames and at boot. */
static void count_scanlines(void)
{
    u16 line_count[224], worst = 0, i;
    const VDPSprite *spr = vdpSpriteCache;
    memset(line_count, 0, sizeof(line_count));
    for (i = 0; i < sprite_count; i++, spr++)
    {
        s16 y0 = spr->y - 0x80, h = ((spr->size & 3) + 1) * 8, ly;
        for (ly = y0 < 0 ? 0 : y0; ly < y0 + h && ly < 224; ly++)
            if (++line_count[ly] > worst) worst = line_count[ly];
    }
    if (worst > worst_scanline) worst_scanline = worst;
}

/* Small text helpers for the timed HUD lines: sprintf costs about
 * a sixth of a frame on the 68000, these use divu only. Values clamp
 * at 655359 (divu quotient must fit 16 bits). */
static char *put_s(char *p, const char *t)
{
    while (*t) *p++ = *t++;
    return p;
}

static char *put_u(char *p, u32 v)
{
    char t[6];
    u16 n = 0;
    if (v > 655359) v = 655359;
    do
    {
        u32 qr = divmodu(v, 10);
        t[n++] = '0' + (qr >> 16);
        v = (u16)qr;
    } while (v);
    while (n) *p++ = t[--n];
    return p;
}

/* m:ss.t from VBlank frames. */
static char *put_time(char *p, u32 frames)
{
    u16 sec, ss;
    if (frames > 3600000) frames = 3600000;
    sec = divu(frames, 60);
    p = put_u(p, divu(sec, 60));
    *p++ = ':';
    ss = modu(sec, 60);
    *p++ = '0' + ss / 10;
    *p++ = '0' + ss % 10;
    *p++ = '.';
    *p++ = '0' + modu(frames, 60) / 6;
    return p;
}

/* Text for HUD rows 0..4 straight into the BG_A map row (columns
 * 1..38, padded with spaces) through the DMA queue: font tiles,
 * high priority, as SGDK text. Palette picks the text color via
 * palette index 15. VDP_drawTextFill cost about a tenth of a
 * frame per line, this is a few scanlines. */
static u16 hud_rows[5][38];
static void hud_text_pal(u16 row, const char *t, u16 pal)
{
    u16 *m = hud_rows[row], i;
    for (i = 0; i < 38; i++)
        m[i] = TILE_ATTR_FULL(pal, TRUE, FALSE, FALSE,
                              TILE_FONT_INDEX + ((*t ? *t++ : ' ') - 32));
    DMA_queueDma(DMA_VRAM, m, VDP_getPlaneAddress(BG_A, 1, row), 38, 2);
}
static void hud_text(u16 row, const char *t)
{
    hud_text_pal(row, t, PAL0);
}
/* Row with a colored tail: head in white, tail in pal, for the
 * joint state word. Head is padded to col chars. */
static void hud_text_tail(u16 row, const char *head, u16 col,
                          const char *tail, u16 pal)
{
    u16 *m = hud_rows[row], i;
    bool head_done = FALSE, tail_done = FALSE;
    for (i = 0; i < 38; i++)
    {
        char c = ' ';
        u16 p = PAL0;
        if (i < col && !head_done)
        {
            if (head[i]) c = head[i]; else head_done = TRUE;
        }
        else if (i >= col && !tail_done)
        {
            if (tail[i - col]) { c = tail[i - col]; p = pal; }
            else tail_done = TRUE;
        }
        m[i] = TILE_ATTR_FULL(p, TRUE, FALSE, FALSE,
                              TILE_FONT_INDEX + (c - 32));
    }
    DMA_queueDma(DMA_VRAM, m, VDP_getPlaneAddress(BG_A, 1, row), 38, 2);
}

/* State word color and icon: contract yellow <, extend cyan >,
 * hold white =, relax gray ~. */
static const u16 state_pal[4] = { PAL3, PAL0, PAL1, PAL2 };
static const char *state_icon[4] = { "~", "=", "<", ">" };

/* One HUD text line. Player HUD (v13): row 0 turn, mode, view,
 * plan clock; row 1 joint and colored state; row 2 blank;
 * rows 26-27 controls hint on the panel. Debug HUD (Y): row 0
 * live profile, row 2 counters and clocks, rows 26-27 bench
 * rates and scan bench, as v10-v12. */
static void draw_hud_line(u16 line, u16 sel_joint, u16 turn)
{
    char buf[64];
    char *p = buf;
    switch (line)
    {
    case 0:
        if (debug_hud)
        {
            p = put_u(put_s(p, "fps"), loop_fps);
            p = put_u(put_s(p, " in"), prof_show[PH_IN]);
            p = put_u(put_s(p, " dr"), prof_show[PH_DR]);
            p = put_u(put_s(p, " ln"), prof_show[PH_LN]);
            p = put_u(put_s(p, " hd"), prof_show[PH_HD]);
            p = put_u(put_s(p, " all"), prof_show[PH_ALL]);
        }
        else
        {
            p = put_u(put_s(p, "TURN "), turn);
            p = put_s(p, in_playback ? "  PLAYING  " : "  PLAN  ");
            p = put_s(p, cam_preset < 5 ?
                      cam_presets[cam_preset].name : "custom");
        }
        *p = 0;
        hud_text(0, buf);
        break;
    case 1:
    case 2:
        if (line == 2 && debug_hud)
        {
            p = put_u(put_s(p, "f "), sim_steps);
            p = put_u(put_s(p, " tf "), turn_frame);
            p = put_u(put_s(p, "/"), TURN_STEPS);
            p = put_time(put_s(p, " time "), match_frames);
            p = put_time(put_s(p, " plan "), plan_frames);
            *p = 0;
            hud_text(2, buf);
            break;
        }
        {
            u8 st = body.joints[sel_joint].state;
            char tail[24];
            sprintf(buf, "%s", joint_name[sel_joint]);
            /* Uppercase joint name for the player HUD. */
            for (p = buf; *p; p++)
                if (*p >= 'a' && *p <= 'z') *p -= 32;
            sprintf(tail, "%s %s", state_icon[st], state_name[st]);
            for (p = tail; *p; p++)
                if (*p >= 'a' && *p <= 'z') *p -= 32;
            hud_text_tail(1, buf, 16, tail, state_pal[st]);
            if (line == 1 && !debug_hud) hud_text(2, "");
        }
        break;
    case 3:
    case 4:
        if (debug_hud) draw_hud_line(2, sel_joint, turn);
        else draw_hud_line(0, sel_joint, turn);   /* plan clock */
        break;
    default:
        if (debug_hud)
        {
            sprintf(buf, "p%u ln%u dr%u pj%u hd%u t%uf",
                    bench_steps, bench_line_builds, bench_draw_builds,
                    bench_proj_builds, bench_hud_lines, turn_frames);
            VDP_drawTextFill(buf, 1, 26, 38);
            sprintf(buf, "sc%u/%u/%u/%u sp%u z%u%% ud lr A/B/C",
                    scan_bench[0], scan_bench[1], scan_bench[2],
                    scan_bench[3], sprite_count, (cam_scale * 100) >> 8);
            VDP_drawTextFill(buf, 1, 27, 38);
        }
        else
        {
            VDP_setTextPalette(PAL0);
            VDP_drawTextFill("UD JOINT A CONTRACT B EXTEND C HOLD",
                             1, 26, 38);
            VDP_drawTextFill("LR CAMERA  MODE VIEW  START PLAY",
                             1, 27, 38);
        }
        break;
    }
}

/* V15 numbered joint list (Dayset: joint navigation was hard to
 * follow). Rows 4..21, one per joint, cols 1..16:
 * cursor, number, name, state icon in the state colour. The
 * selected row is white with a cursor, the rest gray. */
#define LIST_ROW0 4
static u16 list_row[16];
static void draw_joint_row(u16 j, u16 sel_joint)
{
    char t[17];
    u8 st = body.joints[j].state;
    bool on = j == sel_joint;
    u16 i, pal = on ? PAL0 : PAL3;
    const char *n = joint_name[j];
    t[0] = on ? '>' : ' ';
    t[1] = (j + 1) >= 10 ? '1' : ' ';
    t[2] = '0' + (j + 1) % 10;
    t[3] = ' ';
    for (i = 4; i < 14; i++)
    {
        char c = *n ? *n++ : ' ';
        t[i] = (c >= 'a' && c <= 'z') ? c - 32 : c;
    }
    t[14] = ' ';
    t[15] = state_icon[st][0];
    for (i = 0; i < 16; i++)
        list_row[i] = TILE_ATTR_FULL(i == 15 ? state_pal[st] : pal, TRUE,
                                     FALSE, FALSE,
                                     TILE_FONT_INDEX + (t[i] - 32));
    /* Immediate: list rows are redrawn one or two at a time on a
     * key press, the shared buffer must not be queued twice. */
    VDP_setTileMapDataRow(BG_A, list_row, LIST_ROW0 + j, 1, 16, CPU);
}
static void draw_joint_list(u16 sel_joint)
{
    u16 j;
    for (j = 0; j < SB_JOINT_COUNT; j++)
        draw_joint_row(j, sel_joint);
}

/* V15 title menu, rows 22..24 right of the fighter: start, stats
 * and bones toggles. Up/Down pick, A/B/C toggle, Start or A on
 * START GAME begins. */
#define MENU_ITEMS 3
static u16 menu_sel;
static void draw_menu(void)
{
    static const char *item[MENU_ITEMS] = { "START GAME", "STATS", "BONES" };
    bool val[MENU_ITEMS] = { FALSE, debug_hud, show_bones };
    char buf[16];
    u16 i;
    for (i = 0; i < MENU_ITEMS; i++)
    {
        char *p = put_s(buf, i == menu_sel ? ">" : " ");
        p = put_s(p, item[i]);
        if (i > 0)
        {
            while (p < buf + 8) *p++ = ' ';
            p = put_s(p, val[i] ? "ON" : "OFF");
        }
        *p = 0;
        VDP_setTextPalette(i == menu_sel ? PAL1 : PAL0);
        VDP_drawTextFill(buf, 27, 22 + i, 12);
    }
    VDP_setTextPalette(PAL0);
}

static void draw_hud(u16 sel_joint, u16 turn)
{
    if (title)
    {
        u16 i, q;
        VDP_drawTextFill("", 1, 0, 38);
        VDP_drawTextFill("", 1, 1, 38);
        VDP_drawTextFill("", 1, 2, 38);
        /* Gold block logo, 16x16 letters with a column gap,
         * rows 0-1, cols 8..30, palette 3. Subtitle on row 2,
         * clear of the fighter head in title framing. */
        for (i = 0; i < 8; i++)
            for (q = 0; q < 4; q++)
                VDP_setTileMapXY(BG_A,
                    TILE_ATTR_FULL(PAL3, TRUE, FALSE, FALSE,
                        BACKDROP_TILE + logo_letter_tiles[i][q]),
                    8 + i * 3 + (q & 1), q >> 1);
        VDP_setTextPalette(PAL2);
        VDP_drawTextFill("turn-based ball fighting", 8, 2, 24);
        VDP_setTextPalette(PAL0);
        VDP_drawTextFill("", 1, 3, 38);
        VDP_drawTextFill("", 1, 4, 38);
        VDP_drawTextFill("", 1, 26, 38);
        VDP_drawTextFill("", 1, 27, 38);
        if (debug_hud) draw_hud_line(5, sel_joint, turn);
        draw_menu();
        return;
    }
    VDP_drawTextFill("", 1, 3, 38);   /* title subtitle */
    draw_joint_list(sel_joint);
    draw_hud_line(0, sel_joint, turn);
    draw_hud_line(1, sel_joint, turn);
    draw_hud_line(5, sel_joint, turn);
}

/* Attract orbit: 2 steps per VBlank (360 degrees in 8.5 s), set
 * from the VBlank the frame will be shown on, so every frame shows
 * exactly the angle for its moment whatever the frame cadence.
 * Left/Right on the title shift orbit_base. */
static u16 orbit_base;
static void orbit_yaw(void)
{
    cam_yaw = cam_yaw_t = (orbit_base + 2 * (u16)(vtimer + 1)) & YAW_MASK;
}

/* Called after each physics substep (6 per step). In attract, once
 * per VBlank at most, draw a frame from the pre-step snapshot so the
 * orbit keeps turning through the step instead of freezing for it.
 * The VInt sends it. Player turns do not use it: that would slow
 * their playback. */
static void step_hook(void)
{
    if (!title || vint_flush || vtimer == drawn_vt) return;
    orbit_yaw();
    draw_fighter(POSE_PREV, 0, FALSE);
    update_lines(TRUE);
    vint_flush = TRUE;
}

/* Ease yaw toward its target along the short way round: 1/4 of the
 * gap per frame, at least one step, so motion starts and stops
 * without a jump. */
static void ease_yaw(void)
{
    s16 d = (s16)(((cam_yaw_t - cam_yaw + 512) & YAW_MASK) - 512);
    s16 step = d >> 2;
    if (step == 0) step = (d > 0) - (d < 0);
    cam_yaw = (cam_yaw + step) & YAW_MASK;
}

/* Attract move name, small text inset from the left edge on
 * row 25, above the PRESS START row and clear of the ring. */
static u16 attract_move_shown = 255;
static void draw_move_name(u16 move)
{
    if (move == attract_move_shown) return;
    attract_move_shown = move;
    VDP_drawTextFill("", 1, 25, 16);
    VDP_setTextPalette(PAL1);
    VDP_drawText(sb_move_name[move], 2, 25);
    VDP_setTextPalette(PAL0);
}

/* Apply one attract phase from src/attract.h. A new move resets
 * to guard first, so the showcase loop stays human forever.
 * Returns the first joint, for the selection ring state. */
static u16 apply_attract_phase(u16 idx, bool force_reset)
{
    const sb_attract_phase *phase = &sb_attract_phases[idx];
    u16 j;
    if (force_reset ||
        (idx > 0 && phase->move != sb_attract_phases[idx - 1].move) ||
        idx == 0)
    {
        reset_body();
        snapshot_prev();
    }
    for (j = 0; j < SB_ATTRACT_MAX_JOINTS &&
                phase->joints[j][0] != 255; j++)
        sb_body_set_joint_state(&body, phase->joints[j][0],
                                phase->joints[j][1]);
    draw_move_name(phase->move);
    return phase->joints[0][0];
}

int main(bool hardReset)
{
    u16 sel = SB_J_R_ELBOW;
    u16 frame = 0;
    u16 turn = 0;
    u16 prev_pad = 0;
    bool start_used_for_cam = FALSE;
    /* Attract basic moves showcase: punch, noobclap, kick,
     * shovel, suplex, shared table in src/attract.h, each move
     * resets to guard, name shown on title. */
    u16 demo_phase = 0;  /* pause loops between attract turns */
    u16 demo_turn = 0;   /* turns done in current phase */
    u16 demo_idx = 0;    /* current attract phase */
    u16 play_steps_left = 0;
    u16 play_phase = 0;
    u32 last_vt, fps_mark, t_mark, t_start;

    (void)hardReset;

    PAL_setPalette(PAL0, pal_bg, DMA);
    PAL_setPalette(PAL1, pal_red, DMA);
    PAL_setPalette(PAL2, pal_limb, DMA);
    PAL_setPalette(PAL3, pal_gold, DMA);
    VDP_loadTileData(sphere_tiles_all, BALL_TILE, SPHERE_TILE_COUNT, DMA);
    VDP_loadTileData(backdrop_tiles, BACKDROP_TILE,
                     BACKDROP_TILE_COUNT, DMA);
    /* V13 backdrop: gradient sky, checker arena floor, dojo ring,
     * HUD panel, all static BG_B. Line tiles composite over it. */
    {
        u16 bx, by;
        for (by = 0; by < 28; by++)
            for (bx = 0; bx < 40; bx++)
                VDP_setTileMapXY(BG_B,
                    TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
                        BACKDROP_TILE + backdrop_map[by * 40 + bx]),
                    bx, by);
        /* Line map rows start as backdrop, clear restores it. */
        for (by = 0; by < LINE_ROWS; by++)
            for (bx = 0; bx < 40; bx++)
                line_map[by * 40 + bx] =
                    TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
                        BACKDROP_TILE +
                        backdrop_map[(by + LINE_Y0) * 40 + bx]);
    }
    memset(line_cell, 255, sizeof(line_cell));
    init_dia_tables();

    reset_body();
    snapshot_prev();
    VDP_drawText("SEGABASH", 1, 1);
    VDP_drawText("benchmarking...", 1, 2);
    run_benchmarks();
    sb_substep_hook = step_hook;
    orbit_base = cam_yaw - 2 * (u16)vtimer;

    sel = apply_attract_phase(0, TRUE);
    demo_phase = 15;
    draw_hud(sel, turn);
    last_vt = fps_mark = vtimer;

    while (TRUE)
    {
        u16 pad = JOY_readJoypad(JOY_1);
        u16 pressed = pad & ~prev_pad;
        u16 released = prev_pad & ~pad;
        /* VBlanks since last loop: 1 at full rate, more after a
         * physics step. Camera hold speed and clocks scale by it. */
        u16 dt;
        t_start = t_mark = prof_now();
        dt = (u16)(vtimer - last_vt);
        last_vt = vtimer;
        if (dt > 8) dt = 8;
        prev_pad = pad;

        /* Camera: Left/Right rotate, a tap is one 5.625 degree notch,
         * holding keeps turning about 63 degrees/s. Mode or Z cycles
         * presets. On a 3-button pad, hold Start and tap Left/Right
         * to cycle presets; the turn then starts on Start release
         * only if Start was not used for the camera. The view eases
         * to every new target, presets included. */
        if (title && (pressed & (BUTTON_UP | BUTTON_DOWN)))
        {
            menu_sel = (pressed & BUTTON_DOWN) ? (menu_sel + 1) % MENU_ITEMS
                : (menu_sel + MENU_ITEMS - 1) % MENU_ITEMS;
            draw_menu();
        }
        if (title && menu_sel > 0 &&
            (pressed & (BUTTON_A | BUTTON_B | BUTTON_C)))
        {
            if (menu_sel == 1) debug_hud = !debug_hud;
            else show_bones = !show_bones;
            draw_hud(sel, turn);
        }
        if (pressed & (BUTTON_MODE | BUTTON_Z))
        {
            cam_preset = (cam_preset + 1) % 5;
            cam_yaw_t = cam_presets[cam_preset].yaw;
            cam_pitch = cam_presets[cam_preset].pitch;
            if (!title) draw_hud_line(1, sel, turn);
        }
        else if ((pad & BUTTON_START) && !title &&
                 (pressed & (BUTTON_LEFT | BUTTON_RIGHT)))
        {
            cam_preset = (pressed & BUTTON_RIGHT) ?
                (cam_preset + 1) % 5 : (cam_preset + 4) % 5;
            cam_yaw_t = cam_presets[cam_preset].yaw;
            cam_pitch = cam_presets[cam_preset].pitch;
            start_used_for_cam = TRUE;
            draw_hud_line(1, sel, turn);
        }
        else if (pad & (BUTTON_LEFT | BUTTON_RIGHT))
        {
            s16 v = (pressed & (BUTTON_LEFT | BUTTON_RIGHT)) ? 16 : 3 * dt;
            if (pad & BUTTON_LEFT) v = -v;
            cam_yaw_t = (cam_yaw_t + v) & YAW_MASK;
            orbit_base += v - 2 * dt;    /* title: orbit holds meanwhile */
            if (!title && cam_preset != 255)
            {
                cam_preset = 255;
                draw_hud_line(1, sel, turn);
            }
            cam_preset = 255;
        }
        if (title)
        {
            orbit_yaw();
            cam_preset = 255;
        }
        else
            ease_yaw();
        if (released & BUTTON_START)
        {
            if (!title && play_steps_left == 0 && !start_used_for_cam)
            {
                in_playback = TRUE;
                play_steps_left = TURN_STEPS;
                play_phase = 0;
                turn_frame = 0;
                turn_start = vtimer;
                draw_hud_line(1, sel, turn);
            }
            start_used_for_cam = FALSE;
        }

        if (title && ((pressed & BUTTON_START) ||
                      (menu_sel == 0 && (pressed & BUTTON_A))))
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
            cam_yaw_t = cam_presets[1].yaw;
            cam_pitch = cam_presets[1].pitch;
            for (play_phase = 22; play_phase < 27; play_phase++)
                VDP_drawTextFill("", 1, play_phase, 38);
            play_phase = 0;
            attract_move_shown = 255;
            draw_hud(sel, turn);
        }
        else if (!title && play_steps_left == 0 && pressed)
        {
            bool hud = TRUE;
            u16 old_sel = sel;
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
            }
            else if (pressed & BUTTON_C)
            {
                u8 st = body.joints[sel].state;
                sb_body_set_joint_state(&body, sel,
                    (st == SB_HOLD) ? SB_RELAX : SB_HOLD);
            }
            else
                hud = FALSE;
            if (hud)
            {
                draw_hud_line(1, sel, turn);
                if (old_sel != sel) draw_joint_row(old_sel, sel);
                draw_joint_row(sel, sel);
            }
        }

        /* Attract is paced at 30 Hz: an attract frame is close to a
         * whole frame of work, so free running it would mix 60 and
         * 30 Hz frames and judder. Planning and player turns run as
         * fast as they can. */
        if (title && vtimer - drawn_vt < 2)
        {
            frame++;
            SYS_doVBlankProcess();
            continue;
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
                while (vint_flush) ;  /* hook frame not sent yet */
                sim_steps++;
                play_steps_left--;
                turn_frame = TURN_STEPS - play_steps_left;
                if (play_steps_left == 0)
                {
                    turn++;
                    plan_frames = 0;
                    in_playback = FALSE;
                    if (title)
                    {
                        demo_turn++;
                        if (demo_turn >= sb_attract_phases[demo_idx].turns)
                        {
                            demo_turn = 0;
                            demo_idx++;
                            if (demo_idx >= SB_ATTRACT_PHASE_COUNT)
                            {
                                demo_idx = 0;
                                turn = 0;
                                sim_steps = 0;
                            }
                            sel = apply_attract_phase(demo_idx, FALSE);
                        }
                        demo_phase = 10;
                    }
                    else
                    {
                        turn_frames = (u16)(vtimer - turn_start);
                        draw_hud_line(1, sel, turn);
                        draw_hud_line(5, sel, turn);
                    }
                }
            }
            prof_mark(PH_IN, &t_mark);
            draw_fighter(play_phase, sel, FALSE);
            play_phase = (play_phase + 1) % FRAMES_PER_STEP;
        }
        else
        {
            prof_mark(PH_IN, &t_mark);
            draw_fighter(FRAMES_PER_STEP, sel,
                         !title && ((frame >> 3) & 1));
        }
        prof_mark(PH_DR, &t_mark);
        /* Balls and lines from one projection, both queued for the
         * same VBlank: lines never lag or lead the balls. While the
         * planning camera moves, and in attract, the layer is off;
         * in playback it follows every interpolated frame. */
        if (update_lines(play_steps_left == 0 || title) &&
            (frame % 30) == 0)
            count_scanlines();   /* debug stat, only on still frames */
        prof_mark(PH_LN, &t_mark);

        match_frames += dt;
        if (play_steps_left == 0) plan_frames += dt;
        if (vtimer - fps_mark >= 60)
        {
            fps_mark = vtimer;
            loop_fps = frames_drawn;
            frames_drawn = 0;
            memcpy(prof_show, prof_max, sizeof(prof_max));
            memset(prof_max, 0, sizeof(prof_max));
            if (!title) draw_hud_line(0, sel, turn);   /* not over the logo */
        }
        /* V15: the title menu replaced the PRESS START blink. */
        if (!title && debug_hud && (frame % 6) == 0)
            draw_hud_line(3, sel, turn);    /* clocks, staggered */
        else if (!title && debug_hud && (frame % 6) == 3)
            draw_hud_line(4, sel, turn);
        prof_mark(PH_HD, &t_mark);
        prof_mark(PH_ALL, &t_start);
        frame++;
        SYS_doVBlankProcess();
    }
    return 0;
}
