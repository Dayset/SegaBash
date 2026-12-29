#include "genesis.h"
#include "physics.h"
#include "boxes.h"
#include "target.h"
#include "duel.h"
#include "collide.h"
#include "chord.h"
#include "preview.h"
#include "camera.h"
#include "samples.h"
#include "music.h"
#include <sram.h>
#include "sequence.h"
#include "sphere_tiles.h"

/* The interrupts that change palette 0 down the screen (band_hint) use
 * the VDP ports, so every port write outside VBlank masks them. Else one
 * can land between the two halves of an address. */
#define MASKED(call) do { SYS_disableInts(); call; SYS_enableInts(); } while (0)
#define VDP_drawText(...) MASKED(VDP_drawText(__VA_ARGS__))
/* Row by row, so that a colour change is never held up for long. */
#define VDP_clearTileMapRect(plane, x, y, w, h) \
    for (u16 row_ = 0; row_ < (h); row_++) \
        MASKED(VDP_clearTileMapRect(plane, x, (y) + row_, w, 1))
#define VDP_setTileMapXY(...) MASKED(VDP_setTileMapXY(__VA_ARGS__))
#define VDP_setTileMapDataRow(...) MASKED(VDP_setTileMapDataRow(__VA_ARGS__))
/* SGDK's own holds the ports for 15 lines, long enough to show a band of
 * the picture in the wrong colours. This one builds the row first. */
static void text_fill(const char *t, u16 x, u16 y, u16 w)
{
    u16 m[40], i;
    for (i = 0; i < w; i++)
        m[i] = TILE_ATTR_FULL(VDP_getTextPalette(), TRUE, FALSE, FALSE,
                              TILE_FONT_INDEX + ((*t ? *t++ : ' ') - 32));
    VDP_setTileMapDataRow(BG_A, m, y, x, w, CPU);
}
#define VDP_drawTextFill text_fill

/* One fighter, or two in VS CPU. START advances a turn. Y or A+B+C opens the
 * sequence menu. The title demo never records player commands. */
#define BALL_TILE   TILE_USER_INDEX
#define LINE_TILE   (BALL_TILE + SPHERE_TILE_COUNT)
#define LINE_POOL   145
/* The unused window plane and the end of VRAM hold tiles too. */
#define WINDOW_TILE (0xD000 / 32)
#define SPARE_TILE  (0xF680 / 32)       /* after the sprite table */
#define FLOOR_TILE  SPARE_TILE
#define ROPE_TILE   (FLOOR_TILE + 44)   /* steep, diagonal, flat */
#define FLOOR_TILE_COUNT 47
#define MARKER_TILE (FLOOR_TILE + FLOOR_TILE_COUNT)
#define MARKER_TILE_COUNT 4
#define SHADOW_TILE (MARKER_TILE + MARKER_TILE_COUNT)
/* Picture and logo: as many as fit before the font, the rest from
 * WINDOW_TILE on. */
#define BACKDROP_TILE (LINE_TILE + LINE_POOL)
#define BACKDROP_LOW (0xC000 / 32 - FONT_LEN - BACKDROP_TILE)
#define BACKDROP_VRAM(k) ((k) + ((k) < BACKDROP_LOW ? BACKDROP_TILE : \
                                 WINDOW_TILE - BACKDROP_LOW))
#include "backdrop.h"
/* tools/check_sizes.py checks the generated layout against the font. */
#define LINE_Y0     3               /* first tile row of line layer */
#define LINE_ROWS   22              /* rows 3..24, above floor row 25 */
#define TURN_STEPS SEQ_STEPS
#define MENU_ROW    17              /* title menu, up to 9 rows */

/* One shaded sphere per physics point. Nine capsule sprites
 * join the long bones and trunk. Diameters are half-pixels at neutral depth. */
typedef struct { u8 a, b, dia, pal; } draw_def;
#define J(p, d, c) { p, p, d, c }
#define BONE(side, a, b, c) { SB_##side##_##a, SB_##side##_##b, 0, c }
#define LIMBS(side) \
    J(SB_##side##_SHOULDER, 38, PAL1), J(SB_##side##_ELBOW, 30, PAL1), \
    J(SB_##side##_WRIST, 24, PAL1), J(SB_##side##_HAND, 32, PAL3), \
    J(SB_##side##_HIP, 32, PAL2), J(SB_##side##_KNEE, 28, PAL2), \
    J(SB_##side##_ANKLE, 24, PAL2), J(SB_##side##_FOOT, 30, PAL3), \
    BONE(side, SHOULDER, ELBOW, PAL1), BONE(side, ELBOW, WRIST, PAL1), \
    BONE(side, HIP, KNEE, PAL2), BONE(side, KNEE, ANKLE, PAL2)
/* Older colour scheme (Dayset): red arms and trunk, blue legs,
 * gold hands and feet. */
static const draw_def draw_defs[] = {
    J(SB_HEAD, 58, PAL1), J(SB_NECK, 20, PAL1), J(SB_CHEST, 60, PAL1),
    J(SB_LUMBAR, 50, PAL1), J(SB_PELVIS, 40, PAL2),
    { SB_CHEST, SB_LUMBAR, 0, PAL1 },
    LIMBS(R), LIMBS(L)
};
#undef LIMBS
#undef BONE
#undef J
#define DRAW_COUNT (sizeof(draw_defs) / sizeof(draw_defs[0]))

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
    "pec R", "shoulder R", "elbow R", "wrist R",
    "pec L", "shoulder L", "elbow L", "wrist L",
    "glute R", "hip R", "knee R", "ankle R",
    "glute L", "hip L", "knee L", "ankle L"
};
static const u8 joint_ring_point[SB_JOINT_COUNT] = {
    SB_HEAD, SB_PELVIS,
    SB_R_SHOULDER, SB_R_SHOULDER, SB_R_ELBOW, SB_R_WRIST,
    SB_L_SHOULDER, SB_L_SHOULDER, SB_L_ELBOW, SB_L_WRIST,
    SB_R_HIP, SB_R_HIP, SB_R_KNEE, SB_R_ANKLE,
    SB_L_HIP, SB_L_HIP, SB_L_KNEE, SB_L_ANKLE
};
/* Base diameter (half px, as draw_defs) of the ball each selection
 * ring sits on, so the ring can be sized to the ball. */
static const u8 joint_ring_dia[SB_JOINT_COUNT] = {
    58, 40,
    38, 38, 30, 24,
    38, 38, 30, 24,
    32, 32, 28, 24,
    32, 32, 28, 24
};
static const char *state_name[4] = { "relax", "hold", "contract", "extend" };

/* Crimson core, ceramic limbs and copper joints. Entry 15 is HUD ink. */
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
    RGB3_3_3_TO_VDPCOLOR(5,5,5)
};
/* PAL0 is band_pal in backdrop.h: 5 line light, 6 line dim, 7 gold,
 * 8 text outline, 14 cyan accent, 15 text, the rest is the picture. */
#define GOLD 7

/* Red X collision marker, 16x16 sprite, PAL1 reds. Tiles in
 * sprite order: top-left, bottom-left, top-right, bottom-right. */
static const u32 marker_tiles[MARKER_TILE_COUNT * 8] = {
    0x00000000, 0x00000000, 0x00665000, 0x00666500,
    0x00566650, 0x00056665, 0x00005666, 0x00000566,
    0x00000566, 0x00005666, 0x00056665, 0x00566650,
    0x00666500, 0x00665000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00056600, 0x00566600,
    0x05666500, 0x56665000, 0x66650000, 0x66500000,
    0x66500000, 0x66650000, 0x56665000, 0x05666500,
    0x00566600, 0x00056600, 0x00000000, 0x00000000
};
static sb_body body;
static sb_box_motion motion, bench_motion;
/* The CPU fighter, see duel.h. */
static sb_body bot;
static sb_box_motion bot_motion;
static sb_duel duel;
/* Sampled turn poses and the expanded preview frame. */
static struct {
    sb_point live[SB_POINT_COUNT];
} display;
static const sb_point *view_points = body.points;

static u16 bench_steps;        /* single body steps per second */
static u16 bench_line_builds;  /* skeleton line raster builds/s */
static u16 bench_draw_builds;  /* ball sizes+sort+sprite table, /s */
static u16 bench_proj_builds;  /* projection+rotation+framing, /s */
static u16 bench_hud_lines;    /* one timed HUD line redraw, /s */
static u16 worst_scanline;     /* single fighter worst */
static u16 sprite_count;       /* sprites in last draw */
static bool in_playback;
static sb_sequence sequence;
static u8 power10 = 20, gravity10 = 10, mass10 = 10;
static u8 mode = MODE_ROPE, normal_gravity = 10, jump_gravity = 1;
static const char *const modes[MODE_COUNT] = {
    "TRAINING", "ROPE HIT", "HIGH JUMP", "ADVANCE", "DOJO", "SOCCER", "FREE PLAY",
    "VS CPU"
};
static const char *const goals[MODE_COUNT] = {
    "HIT THE TRAINING BALL", "STRIKE THE HANGING BALL   FORCE 500",
    "RAISE HIPS 5M ABOVE START", "MOVE 5M FORWARD   MAX RISE 1M",
    "BREAK THE PLANK   DOWN FORCE 250", "KICK THE BALL BETWEEN THE POSTS",
    "SANDBOX   NO TARGET", "KNOCK THE CPU DOWN   FIRST TO 3"
};
static sb_target ball;
static sb_target_key ball_view;
static s16 ball_x, ball_y, ball_z;
static sb_combo combos[COMBO_COUNT], draft;
static u16 slot, combo_notice;
static bool editing;

static const u8 *tune_now;   /* a track, planning_tune or none */

static void sound(u8 events)
{
    if (events & SB_LAND) XGM_startPlayPCM(64, 8, SOUND_PCM_CH2);
    /* Twice as loud against a track, in place of its hi-hat. */
    if ((events & SB_LAND) && tune_now && tune_now != planning_tune) XGM_startPlayPCM(64, 8, SOUND_PCM_CH4);
    if (events & SB_BLOCK) XGM_startPlayPCM(65, 8, SOUND_PCM_CH3);
}
static bool preparing, replaying, sequence_menu, at_end, saved;
static u16 replay_pos, choice;
static bool replay_slow;
static u32 replay_clock;   /* steps in 8.8 */
static u32 replay_last_vt;
static u32 replay_dirty;   /* joint rows waiting to redraw */
static u8 replay_hud_stage;
static bool debug_hud;   /* STATS on the title screen */
static bool snap_framing;      /* benchmarks: framing target now */
static u16 scan_bench[4];      /* side, angled, front, back */
static u16 worst_line_tiles;   /* max dynamic line tiles in a frame */
static u16 loop_fps;           /* frames drawn in the last second */
static u16 frames_drawn;       /* sprite tables queued, running count */
static u16 turn_frames;        /* VBlank frames the last turn played,
                                  excluding preparation */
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

#ifdef SB_SCRIPT
static u32 script_phase[PH_N];
#endif
static void prof_mark(u16 phase, u32 *t)
{
    u32 now = prof_now();
    u16 d = (u16)(now - *t);
    /* A VInt held off by a VRAM write can make one sample a frame
     * off; drop those (no phase here runs 15 frames). */
    if (d < 4000 && d > prof_max[phase]) prof_max[phase] = d;
#ifdef SB_SCRIPT
    script_phase[phase] += d;
#endif
    *t = now;
}


#ifdef SB_PROF
/* Sampling profiler (debug build only, make EXTRA_FLAGS=-DSB_PROF).
 * HInt every PROF_EVERY lines records the interrupted PC into a
 * histogram while prof_gate is set; tools/prof_dump.py reads it from
 * a BlastEm GST savestate. Timings in scanlines (488 cycles). */
#ifndef PROF_BASE
#define PROF_BASE 0x200
#endif
#ifndef PROF_SHIFT
#define PROF_SHIFT 8
#endif
#ifndef PROF_NB
#define PROF_NB 768
#endif
#define PROF_STR2(x) #x
#define PROF_STR(x) PROF_STR2(x)
typedef struct {
    u32 magic, base, shift, nb;
    u32 samples, other;
    u32 chunks, chunk_lines, chunk_max, phys_lines, sat_lines;
    u32 steps;
    u32 bench_total, bench_phys, bench_sat;
    u32 play_frames, play_chunks;   /* VBlanks from first to last sample */
    u32 spec_hits, spec_stack;      /* turns taken from the background run */
    u32 spec_done, spec_frames;     /* runs finished, VBlanks they took */
    u32 spec_bg_done, spec_slices;  /* finished before Start, frames used */
    u32 spec_hit_lines, state_hash; /* pause of turns taken from it; hash of
                                       the state after every turn */
    u32 check_n, check_bad;         /* SB_SPEC_CHECK: taken turns re-run */
    u16 hist[PROF_NB];
} prof_dump_t;
__attribute__((used, externally_visible)) prof_dump_t prof_d;
__attribute__((used, externally_visible)) volatile u8 prof_gate;
__asm__(
    ".globl prof_hint\n"
    "prof_hint:\n"
    "  tst.b prof_gate\n"
    "  beq.s 9f\n"
    "  move.l %d0,-(%sp)\n"
    "  move.l 6(%sp),%d0\n"
    "  sub.l #" PROF_STR(PROF_BASE) ",%d0\n"
    "  lsr.l #" PROF_STR(PROF_SHIFT) ",%d0\n"
    "  addq.l #1,prof_d+16\n"
    "  cmp.l #" PROF_STR(PROF_NB) ",%d0\n"
    "  bcc.s 8f\n"
    "  add.l %d0,%d0\n"
    "  move.l %a0,-(%sp)\n"
    "  lea prof_d+108,%a0\n"
    "  addq.w #1,0(%a0,%d0.l)\n"
    "  move.l (%sp)+,%a0\n"
    "  bra.s 7f\n"
    "8: addq.l #1,prof_d+20\n"
    "7: move.l (%sp)+,%d0\n"
    "9: jmp spec_hint\n");
extern void prof_hint(void);
static void prof_start(void)
{
    prof_d.magic = 0x50524F46;
    prof_d.base = PROF_BASE; prof_d.shift = PROF_SHIFT; prof_d.nb = PROF_NB;
    SYS_setHIntCallback(prof_hint);
    VDP_setHIntCounter(7);
    VDP_setHInterrupt(TRUE);
}
#define PROF_GATE(v) (prof_gate = (v))
static u32 prof_last_phys, prof_last_sat, prof_play_start;
#else
#define PROF_GATE(v) ((void)0)
#endif

static u32 sim_steps;        /* physics steps simulated this match */
static u16 turn_frame;       /* steps done in current turn, 0..5 */
static u32 match_frames;     /* VBlank frames since match start */
static u32 plan_frames;      /* VBlank frames planning this turn */
/* Camera yaw in 1/1024 turns (0.35 degrees). In planning it eases
 * toward cam_yaw_t every frame, so taps, holds and presets all move
 * smoothly; the attract orbit sets it from the clock (orbit_yaw).
 * v3..v9 used 64 steps advanced every 6th (hold) or 8th (orbit)
 * loop, so the view moved a few times a second. Pitch runs from 0
 * (level) to CAM_HIGH and eases the same way. */
#define YAW_MASK 1023
static u16 cam_yaw = 960;    /* -22.5 degrees, angled default */
static u16 cam_yaw_t = 960;
#define CAM_HIGH 16
static u8 cam_pitch = 0;
static u8 cam_pitch_t = 0;
static u8 cam_preset = 1;    /* index into preset table, 255 custom */
/* Auto-framing: scale 8.8 (256 = 1.0), clamped 0.5..1.33 (v10), smoothed
 * with 4 extra bits (scale_q >> 4 = scale); center in 1/16 px. The
 * lerp snaps the last unit (ease8), so it stops dead; v3..v9 stalled
 * 1..7 px short and marked the lines dirty every frame forever. */
static s16 cam_scale = 256;
static s16 cam_scale_q = 256 << 4;
static s16 cam_cx = 160 << 4;
static s16 cam_cy = 120 << 4;
static bool cam_manual;       /* B+Up/Down zoom overrides auto */
static s16 cam_manual_scale = 256;
static bool title = TRUE;    /* attract replay behind title */
/* Left alone, the title plays the 3 second loop of film.h with the ball,
 * the rope and the floor, and hides the menu until a button is pressed. */
static bool film;
static u8 film_mode;         /* mode the menu had, back on leaving */
static u16 film_wait, film_start;
#define FILM_WAIT 600        /* VBlanks without a button */
#define PROPS (!title || film)
#define FIGHT (mode == MODE_FIGHT && !title)
/* The blocks of the bot's picture use the RAM of the bones. */
#define BONES (show_bones && !FIGHT)
/* V15 options, set in the title menu: stats HUD (the old Y debug
 * HUD) and skeleton lines, both off by default. */
static bool show_bones;
static bool free_cam;       /* title: no forced orbit, X/Y zoom */
static s16 cam_zoom = 256;  /* 8.8, free cam only */
/* Keep the fighter centred regardless of props or camera yaw. */
#define VIEW_CX (FIGHT ? 192 : 160)
/* Leave the left ten columns for the joint panel after 1.1x spacing. */
#define VIEW_W (title ? 288 : FIGHT ? 216 : 142)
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
    { 0, 0, "side" }, { 960, 0, "angled" }, { 768, 0, "front" },
    { 64, 0, "angled2" }, { 64, CAM_HIGH, "high" }
};

/* Skeleton line layer state. Pool tiles are allocated per redraw to
 * the BG_A cells the lines touch, in front of the scenery on BG_B; the
 * tilemap cells are patched right after the tile data is DMAed in
 * VBlank. Buffers are static so queued DMA sources stay valid until the
 * transfer runs. */
#define BOT_BLOCKS 11                    /* 512 bytes each, duel_draw.h */
#ifdef SB_ARCADE
#define BOT_POOLS 2     /* the next picture starts while one waits for DMA */
#else
#define BOT_POOLS 1
#endif
static u32 line_pool[BOT_POOLS * BOT_BLOCKS * 128];  /* LINE_POOL tiles need less */
static u8 line_cell[LINE_ROWS * 64];     /* pool index, 255 empty;
                                            64 wide: index by shift */
static u16 line_cells[2][LINE_POOL];     /* cell of each pool tile: the
                                            build and the one on screen */
static u16 line_tiles_used, line_tiles_shown;
static u8 line_side;                     /* line_cells index of the build */

/* Floor marks are BG_A map entries, not pixels: every place a mark can
 * have inside a tile exists once in VRAM (FLOOR_TILE), so moving the
 * floor writes one map word per mark and no tile data. */
#define MARK_MAX 200
typedef struct { u16 cell, attr; } floor_mark;
static floor_mark marks[2][MARK_MAX];
static u16 mark_count[2];
static bool map_pending;                 /* build ready, flush in VBlank */
#define LIST_ROW0 3
#define LIST_END 25
static u16 list_text[LIST_END - LIST_ROW0];  /* columns 0..15 with text */
static bool list_changed;                /* rows redrawn over marks */
/* Planning preview, see preview.h. Four frames cycle: live pose,
 * then forecast steps 2, 3 and 5, each held 8 VBlanks. pv_show
 * means the warrior sprite currently shows a predicted frame
 * instead of the live pose. Predicted frames are cached as Q8
 * poses, the projection only ever reads Q8, and expanded into
 * display.live on the flip. Flipping never recomputes physics. */
static u16 prediction_steps;
static pred_key prediction_key;
static bool pv_show;
static u8 pred_mode = PRED_SINGLE;
static u8 pred_frame_now;    /* frame on screen, 0 live .. 3 end */
static u8 pred_hud_frame;    /* 1..4 for the HUD, 0 no indicator */
static u32 pred_epoch;       /* vtimer at cycle start, per edit */
static s16 full_frames[PRED_FRAMES - 1][SB_POINT_COUNT][3];
static s16 single_frames[PRED_FRAMES - 1][SB_POINT_COUNT][3];
static fx centers[TURN_STEPS+1][3];
static bool single_valid, single_moves;
static u8 single_stage;      /* next preview frame to build, 1..3, 0 done */
static u32 single_rest;      /* vtimer of the last selection change */
#define SINGLE_REST 20       /* VBlanks the cursor rests before a preview */
static u16 single_sel, single_count;
static u32 single_step;
static u8 single_state, single_power, single_gravity, single_mode;
/* Predicted collision markers, see collide.h. Fresh contacts
 * accumulate over the forecast steps and are snapshotted per
 * preview frame, so a red X appears on the first frame whose step
 * reaches the contact and stays for later frames. */
static sb_hits hit_base, hit_scan, hit_fresh;
static sb_hit hit_markers[PRED_FRAMES - 1][SB_HIT_MAX];
static u8 hit_count[PRED_FRAMES - 1];
static bool hit_ready;
/* Floor and measures stay anchored to the live pose while the
 * warrior flips to a predicted pose, so they never rebuild or
 * flicker with the preview phase. */
static const sb_point *floor_pelvis(void)
{
    return pv_show ? &body.points[SB_PELVIS] : &view_points[SB_PELVIS];
}

/* The fight's state for the HUD travels in the unused ball position, so
 * every recorded step has it: rounds, who won and struck, time. */
static void duel_key(const sb_duel *d, sb_target *t)
{
    t->pos[0] = (fx)(d->rounds[0] | d->rounds[1] << 4) << 8;
    t->pos[1] = (fx)(d->over | d->from << 4) << 8;
    t->pos[2] = (fx)d->time << 8;
    t->damage = d->force;
    t->result = d->rounds[0] == DUEL_ROUNDS ? CLEARED :
                d->rounds[1] == DUEL_ROUNDS ? MISSED : ACTIVE;
}

/* One step of everything that moves. */
static void world_step(sb_body *b, sb_box_motion *m, sb_target *t, u8 mass,
                       sb_body *cb, sb_box_motion *cm, sb_duel *d)
{
    if (t->mode == MODE_FIGHT)
    {
        u8 was = d->over;
        int hit = duel_step(d, b, m, cb, cm);
        duel_key(d, t);
        if (hit) m->events |= SB_BLOCK;
        if (d->over && !was) m->events |= SB_LAND;
        return;
    }
    sb_boxes_step(b, m);
    if (target_step(t, b, mass)) m->events |= SB_BLOCK;
}

static void reset_body(void)
{
    prediction_steps = 0;
    pv_show = FALSE;
    single_valid = FALSE;
    sb_boxes_init(&body, &motion);
    target_start(&ball, &body, mode);
    target_capture(&ball_view, &ball);
    motion.power10 = power10;
    body.gravity_step = -(fx)((178 * gravity10 + 5) / 10);
    if (mode == MODE_FIGHT && !title)
    {
        bot = body;
        bot_motion = motion;
        duel_start(&duel, &body, &motion, &bot, &bot_motion);
        duel_key(&duel, &ball);
        target_capture(&ball_view, &ball);
    }
}

/* Projected screen positions. x/y are final screen pixels after
 * framing; z is rotated depth in 8.8 units (positive is nearer the
 * camera), it drives sort order, ball size and far-side darkening. */
/* Projected origin and half-metre basis vectors for the ground grid. */
typedef struct { s16 x, y, xx, xy, zx, zy, yy; } floor_grid;
static floor_grid grid;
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

/* The bot on screen, see duel_draw.h: hips, the floor under them, depth
 * and height. */
/* Closest view, 8.8. Here most joints fit 8 pixel sprites and the head
 * and chest 16, which is what lets two bodies share a line. */
#define BOT_ZOOM 144
#define SNUG(dia) ((dia) == 9 || (dia) == 17 ? (dia) - 1 : (dia))
static s16 bot_x, bot_y, bot_z, bot_foot_x, bot_foot_y, bot_h;
static void bot_place(void);

/* s16 x s16 -> s32 as one muls.w. SGDK's muls() is plain C and gcc
 * still picked __mulsi3 for some of these. */
static inline s32 m16(s16 a, s16 b)
{
    s32 r = a;
    __asm__("muls.w %1, %0" : "+d"(r) : "d"(b) : "cc");
    return r;
}

/* In a fight the recording holds both bodies, the bot's poses after the
 * warrior's. */
static u16 replay_limit = 112;
#define REPLAY_INTERVALS 112
#define REPLAY_LIMIT replay_limit
#define FIGHT_INTERVALS 54
#include "replay.h"
#define BOT_KEY(k) movie.pose[FIGHT_INTERVALS + 1 + (k)]
#define RESIM_STEP(b, m, t, mass) resim_step(b, m, t, mass)
static void resim_step(sb_body *b, sb_box_motion *m, sb_target *t, u8 mass);
#include "resim.h"
#include "rom_tables.h"
static sb_replay movie;
/* What he looks like now: two poses and the share of the second. The id
 * changes with it. */
static const sb_pose *bot_from, *bot_to;
static s16 bot_mix;
static u16 bot_look_id;
static void bot_view(const sb_pose *from, const sb_pose *to, s16 mix)
{
    if (mix == 256) { from = to; mix = 0; }
    if (bot_from != from || bot_to != to || bot_mix != mix) bot_look_id++;
    bot_from = from; bot_to = to; bot_mix = mix;
}
static sb_resim resim;
static sb_pose resim_bot[2];
static sb_target_key track[REPLAY_INTERVALS + 1];

static void reset_movie(void)
{
    replay_limit = mode == MODE_FIGHT ? FIGHT_INTERVALS : REPLAY_INTERVALS;
    replay_reset(&movie, &body);
    track[0] = ball_view;
    if (mode == MODE_FIGHT) replay_capture(&BOT_KEY(0), &bot);
}

static void sample_ball(const sb_target_key *a, const sb_target_key *b, u16 weight)
{
    u16 i;
    if (mode == MODE_FIGHT)
    {
        ball_view = weight == 256 ? *b : *a;
        return;
    }
    for (i = 0; i < 3; ++i)
        ball_view.xyz[i] = fx8(replay_axis(a->xyz[i], b->xyz[i], weight));
    ball_view.result = weight == 256 ? b->result : a->result;
    ball_view.result_tick = weight == 256 ? b->result_tick : a->result_tick;
    ball_view.damage = weight == 256 ? b->damage : a->damage;
    ball_view.hit_tick = weight == 256 ? b->hit_tick : a->hit_tick;
}

/* Sub-step movie sample for replay: warrior and prop interpolate
 * together at the fractional tick. */
#ifdef SB_FIGHT_SHOW
/* Test build: 10 idle seconds on the title start a recorded fight, with
 * one turn of the camera. Any button that ends it restarts the game. */
#include "fight_show.h"
static bool show;
static void sample_show(u32 tick_q8)
{
    u16 k = tick_q8 >> 8, i;
    s16 w = tick_q8 & 255;
    const s16 *a, *b;
    if (k >= SHOW_STEPS) { k = SHOW_STEPS; w = 0; }
    else if (show_key[k + 1][2] < show_key[k][2]) w = 0;
    a = show_pose[0][k].xyz[0];
    b = show_pose[0][w ? k + 1 : k].xyz[0];
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        body.points[i].x = replay_axis(*a++, *b++, w);
        body.points[i].y = replay_axis(*a++, *b++, w);
        body.points[i].z = replay_axis(*a++, *b++, w);
    }
    bot_view(&show_pose[1][k], &show_pose[1][w ? k + 1 : k], w);
    for (i = 0; i < 3; i++) ball_view.xyz[i] = show_key[k][i];
    ball_view.damage = show_key[k][3];
    ball_view.result = ACTIVE;
}
#endif

static void sample_movie_q8(u32 tick_q8)
{
#ifdef SB_FIGHT_SHOW
    if (show) { sample_show(tick_q8); return; }
#endif
    u32 duration_q8 = (u32)movie.steps << 8;
    u16 key, start, span;
    if (tick_q8 > duration_q8) tick_q8 = duration_q8;
    key = (u16)((tick_q8 >> 8) >> movie.shift);
    start = (u16)(key << movie.shift);
    /* Nothing between the last picture of a round and the next round. */
    if (mode == MODE_FIGHT && track[key + 1].xyz[2] < track[key].xyz[2])
        tick_q8 = (u32)start << 8;
    span = (u16)(1 << movie.shift);
    if (movie.steps - start < span) span = movie.steps - start;
    if (!span || tick_q8 == ((u32)start << 8))
        ball_view = track[key];
    else
    {
        const sb_target_key *next = &track[key+1];
        u16 tick = (u16)(tick_q8 >> 8);
        sample_ball(&track[key], next,
                    (u16)((tick_q8 - ((u32)start << 8)) >> movie.shift));
        if (next->result && tick >= next->result_tick)
        {
            ball_view.result = next->result;
            ball_view.result_tick = next->result_tick;
        }
        if (next->hit_tick && tick >= next->hit_tick)
        {
            ball_view.damage = next->damage;
            ball_view.hit_tick = next->hit_tick;
        }
    }
    replay_sample_q8(&movie, tick_q8, &body);
    if (mode == MODE_FIGHT)
    {
        s16 w = span ? (s16)((tick_q8 - ((u32)start << 8)) >> movie.shift) : 0;
        if (w > 256) w = 256;
        bot_view(&BOT_KEY(key), &BOT_KEY(w ? key + 1 : key), w);
    }
}

/* Two bits per step. Audio keeps exact timing even after pose compaction. */
static u8 cues[(SEQ_CAP * SEQ_STEPS + 3) / 4];

/* Record one simulated step: its sound cue, movie key and ball key. */
static void capture_keys(const sb_pose *pose, const sb_target_key *key,
                         const sb_pose *bot_key_)
{
    u16 i = movie.steps >> 2, shift = (movie.steps & 3) * 2;
    cues[i] = (cues[i] & ~(3 << shift)) | (motion.events << shift);
    /* Mirror the movie's decimation and partial final key. */
    if (movie.steps == (replay_limit << movie.shift))
        for (i = 1; i <= replay_limit/2; ++i)
        {
            track[i] = track[2*i];
            if (mode == MODE_FIGHT) BOT_KEY(i) = BOT_KEY(2*i);
        }
    *replay_next(&movie) = *pose;
    if (mode == MODE_FIGHT) BOT_KEY(1 + ((movie.steps - 1) >> movie.shift)) = *bot_key_;
    ball_view = *key;
    track[1 + ((movie.steps - 1) >> movie.shift)] = ball_view;
}

static void capture_step(void)
{
    sb_pose pose, other;
    sb_target_key key;
    replay_capture(&pose, &body);
    if (mode == MODE_FIGHT) replay_capture(&other, &bot);
    target_capture(&key, &ball);
    capture_keys(&pose, &key, &other);
}

typedef struct {
    sb_box_motion state;
    sb_target target;
    fx x, y, z;
    u16 steps;
    sb_box_motion bot_state;
    sb_duel duel;
    fx bx, by, bz;
} checkpoint;
static checkpoint boundary, undo;

static void remember_pose(void)
{
    const sb_point *p = &body.points[SB_PELVIS];
    undo = boundary;
    boundary.state = motion;
    boundary.target = ball;
    boundary.x = p->x; boundary.y = p->y; boundary.z = p->z;
    boundary.steps = movie.steps;
    if (mode == MODE_FIGHT)
    {
        p = &bot.points[SB_PELVIS];
        boundary.bot_state = bot_motion;
        boundary.duel = duel;
        boundary.bx = p->x; boundary.by = p->y; boundary.bz = p->z;
    }
}

static void restore_pose(void)
{
    prediction_steps = 0;
    single_valid = FALSE;
    motion = boundary.state;
    ball = boundary.target;
    target_capture(&ball_view, &ball);
    track[(boundary.steps + (1 << movie.shift) - 1) >> movie.shift] = ball_view;
    sb_boxes_restore(&body, &motion, boundary.x, boundary.y, boundary.z);
    body.step_count = movie.steps = boundary.steps;
    if (mode == MODE_FIGHT)
    {
        duel = boundary.duel;
        bot_motion = boundary.bot_state;
        if (duel.live) sb_boxes_restore(&bot, &bot_motion, boundary.bx, boundary.by, boundary.bz);
        else duel_show(&duel, &bot);
        replay_capture(&BOT_KEY((movie.steps + (1 << movie.shift) - 1) >> movie.shift), &bot);
    }
    /* A compacted cache may need its last partial key replaced. */
    replay_capture(&movie.pose[(movie.steps + (1 << movie.shift) - 1) >> movie.shift], &body);
}

/* Lerp 1/8 toward a target, snapping the last unit. */
static s16 ease8(s16 v, s16 to)
{
    s16 d = to - v;
    return (d > -16 && d < 16) ? to : v + d / 8;
}

/* Project the current display pose.
 * Yaw rotation, screen scale (84 px/unit across, 88 or 52 up, depth
 * shear 20 or 44) and the auto-framing zoom are one affine map, so
 * they are folded into six per-frame coefficients and each point
 * costs 7 muls.w with the >> 16 done by swap. Positions are 8.8.
 * v9 did fx_mul plus three __mulsi3 per point and a second scale
 * pass. */
static void compute_proj(bool update_framing)
{
    s16 i;
    s16 c = yaw_sin(cam_yaw + 256);
    s16 sn = yaw_sin(cam_yaw);
    s16 y_scale = 88 - ((36 * cam_pitch) >> 4);
    s16 d_scale = 20 + ((24 * cam_pitch) >> 4);
    /* Spread all landmarks and world props 10% farther apart relative
     * to the unchanged sprite sizing scale. Keep physics in metres. */
    s16 sc = (cam_scale*11 + 5)/10;
    /* sx = (x8*ax + z8*az) >> 16 + kx, sy = (x8*yx + y8*yy + z8*yz)
     * >> 16 + ky, rz = (z8*c - x8*sn) >> 14. */
    s16 ax = (s16)((m16(c, 84) * sc) >> 14);
    s16 az = (s16)((m16(sn, 84) * sc) >> 14);
    s16 yy = (s16)(-m16(y_scale, sc));
    s16 yx = (s16)(-((m16(sn, d_scale) * sc) >> 14));
    s16 yz = (s16)((m16(c, d_scale) * sc) >> 14);
    s16 kx = (s16)(VIEW_CX + (m16((160 << 4) - cam_cx, sc) >> 12));
    s16 ky = (s16)(118 + (m16((196 << 4) - cam_cy, sc) >> 12));
    sb_frame_bounds bounds, fighter;
    s16 min_x = 32767, max_x = -32768, min_y = 32767, max_y = -32768;
    const sb_point *p = view_points;

    for (i = 0; i < SB_POINT_COUNT; i++, p++)
    {
        s16 x8 = fx8(p->x), y8 = fx8(p->y), z8 = fx8(p->z);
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
    fighter.min_x = min_x; fighter.max_x = max_x;
    fighter.min_y = min_y; fighter.max_y = max_y;
    bounds = fighter;
    if (PROPS)
    {
        s16 x = ball_view.xyz[0], y = ball_view.xyz[1], z = ball_view.xyz[2];
        ball_x = (s16)((m16(x, ax) + m16(z, az)) >> 16) + kx;
        ball_y = (s16)((m16(x, yx) + m16(y, yy) + m16(z, yz)) >> 16) + ky;
        ball_z = (s16)((m16(z, c) - m16(x, sn)) >> 14);
        if (!title && (mode == MODE_LEGACY || mode == MODE_ROPE ||
            mode == MODE_SOCCER))
            sb_frame_include(&bounds, ball_x, ball_y);
    }
    /* Contact shadow anchor: pelvis x/z projected at ground
     * height y=0 with the same affine map, one extra projection
     * per draw, under 1 percent of frame (v12 estimate). */
    {
        s16 px8 = fx8(view_points[SB_PELVIS].x), pz8 = fx8(view_points[SB_PELVIS].z);
        shadow_x = (s16)((m16(px8, ax) + m16(pz8, az)) >> 16) + kx;
        shadow_y = (s16)((m16(px8, yx) + m16(pz8, yz)) >> 16) + ky;
        shadow_h = fx8(view_points[SB_PELVIS].y);
        grid.x = kx; grid.y = ky;
        grid.xx = ax; grid.xy = yx;
        grid.zx = az; grid.zy = yz; grid.yy = yy;
    }
    if (FIGHT)
    {
        /* Frame a standing body round the bot's hips, whatever he does. */
        bot_place();
        s16 wide = m16(sc, 44) >> 8;
        sb_frame_include(&bounds, bot_foot_x - wide, bot_foot_y);
        sb_frame_include(&bounds, bot_foot_x + wide, bot_foot_y - (s16)(m16(sc, 158) >> 8));
    }
    if (update_framing && !pv_show)
    {
        /* Fit the warrior below the three HUD rows.
         * The box is measured on screen at the current zoom, so
         * the target zoom is sc * fit / size and the center goes
         * back to unzoomed 1/16 px. divu/divs are the 68000
         * 32/16 divides. */
        s16 target, target_h, mx, my;
        s16 top = shadow_y - (s16)(m16(136 << 4, sc) >> 12);
        s16 marg = (s16)(m16(sc, 26) >> 8);
        /* Always frame the floor contact point in play. A jump zooms
         * out and centres between head and shadow, so height reads
         * against the floor ticks instead of the ground leaving the
         * screen. The top anchor keeps a minimum vertical span when
         * crouched, so the camera cannot zoom tight on the body. */
        if (PROPS)
            sb_frame_include_floor(&bounds, shadow_x, shadow_y,
                                   (s16)(marg >> 1));
        if (bounds.min_y > top) bounds.min_y = top;
        target = (s16)divu(m16(VIEW_W, sc),
                           (u16)(bounds.max_x - bounds.min_x + marg));
        /* Fit the title showcase below the logo. Bench snap keeps
         * the planning fit, its scanline numbers are for play. */
        s16 fit_h = title && !snap_framing ? 164 : 168;
        target_h = (s16)divu(m16(fit_h, sc),
                             (u16)(bounds.max_y - bounds.min_y + marg));
        if (target_h < target) target = target_h;
        target = (s16)(m16(target, cam_zoom) >> 8);
        if (!title && mode == MODE_SOCCER && target > 220) target = 220;
        if (!title && target > sb_camera_zoom_cap(shadow_h))
            target = sb_camera_zoom_cap(shadow_h);
        if (target > 330) target = 330;
        if (FIGHT && target > BOT_ZOOM) target = BOT_ZOOM;
        /* Floor is 40, not 80: a hard Rope Hit stretches the rope
         * past three times rest and the ball jumps metres away.
         * Bounds already include the ball, so auto framing zooms
         * out far enough to keep warrior and ball both in frame. */
        if (target < 40) target = 40;
        s16 dx = ((bounds.min_x + bounds.max_x) >> 1) - VIEW_CX;
        s16 dy = ((bounds.min_y + bounds.max_y) >> 1) - 118;
        if (!title && cam_manual)
        {
            /* Manual zoom centres the warrior himself, not the
             * floor-inclusive auto frame. Wide manual scale still
             * shows floor and props around him. */
            target = cam_manual_scale;
            if (FIGHT && target > BOT_ZOOM) target = BOT_ZOOM;
            if (!FIGHT)
            {
                dx = ((fighter.min_x + fighter.max_x) >> 1) - VIEW_CX;
                dy = ((fighter.min_y + fighter.max_y) >> 1) - 118;
            }
        }
        /* One-pixel roundoff must not make a still camera oscillate.
         * A stable grid lets the VDP reuse the board and forecast while
         * the next input is polled. */
        if (!snap_framing && !title)
        {
            if (dx >= -1 && dx <= 1) dx = 0;
            if (dy >= -1 && dy <= 1) dy = 0;
            if (target >= cam_scale-2 && target <= cam_scale+2) target = cam_scale;
        }
        mx = cam_cx + divs((s32)dx * 4096, sc);
        my = cam_cy + divs((s32)dy * 4096, sc);
        if (snap_framing || (!title && target < cam_scale - 5))
        {
            /* Fit a rapidly opening pose on its first frame. Ease back
             * in when the warrior tucks to prevent oscillation. */
            cam_scale_q = target << 4;
            cam_cx = mx;
            cam_cy = my;
        }
        else
        {
            cam_scale_q = ease8(cam_scale_q, target << 4);
            if (!title && (replaying || mode == MODE_JUMP || mode == MODE_STRIDE))
            {
                /* In flight or during a replay the previous frame may be
                 * several ticks behind. Translate this projection together
                 * with its props. Only the zoom needs easing. */
                cam_cx = mx;
                cam_cy = my;
                for (i = 0; i < SB_POINT_COUNT; i++)
                {
                    proj_x[i] -= dx;
                    proj_y[i] -= dy;
                }
                shadow_x -= dx; shadow_y -= dy;
                ball_x -= dx; ball_y -= dy;
                grid.x -= dx; grid.y -= dy;
                bot_x -= dx; bot_y -= dy;
                bot_foot_x -= dx; bot_foot_y -= dy;
            }
            else
            {
                cam_cx = ease8(cam_cx, mx);
                cam_cy = ease8(cam_cy, my);
            }
        }
        cam_scale = cam_scale_q >> 4;
    }
}

/* ------------------------------------------------------------------ */
/* Skeleton lines into BG_A dynamic tiles                             */
/* ------------------------------------------------------------------ */

/* Allocate an empty pool tile for a cell that has none yet. */
static u16 line_alloc(u16 cell)
{
    u16 idx = line_tiles_used++, k;
    u32 *t = &line_pool[idx * 8];
    line_cell[cell] = (u8)idx;
    line_cells[line_side][idx] = cell;
    for (k = 8; k; k--) *t++ = 0;
    return idx;
}

static inline void line_pixel(u16 px, u16 py, u8 color)
{
    u8 hi = color << 4;
    if (px < 320 && py < LINE_ROWS * 8)
    {
        u16 cell = ((py & ~7) << 3) | (px >> 3);
        u16 idx = line_cell[cell];
        u8 *b;
        if (idx == 255)
        {
            if (line_tiles_used >= LINE_POOL) return;
            idx = line_alloc(cell);
        }
        /* Two 4-bit pixels per byte, left one high. */
        b = (u8 *)line_pool + (idx << 5) + ((py & 7) << 2) + ((px & 7) >> 1);
        *b = (px & 1) ? (*b & 0xF0) | color : (*b & 0x0F) | hi;
    }
}

typedef struct { s16 x, y; } screen_pt;
static screen_pt project(s16 x, s16 y, s16 z)
{
    screen_pt p;
    p.x = grid.x + ((m16(x,grid.xx) + m16(z,grid.zx)) >> 16);
    p.y = grid.y + ((m16(x,grid.xy) + m16(y,grid.yy) + m16(z,grid.zy)) >> 16);
    return p;
}

/* DDA in 16.16 with configurable dot spacing. The integer part is a
 * swap, not a shift, and divs is the 68000 32/16 divide. A long line can
 * stop after a number of dots and go on in the next call, so one line is
 * never more than a slice of a frame. */
static struct { s32 x, y, ix, iy; s16 left; u8 color; } pen = { 0, 0, 0, 0, 0, 0 };
static void pen_run(s16 dots)
{
    s32 x = pen.x, y = pen.y, ix = pen.ix, iy = pen.iy;
    s16 last = -1, n = pen.left;
    u8 color = pen.color, hi = color << 4, *tile = NULL;
    if (dots > n) dots = n;
    pen.left = n - dots;
    for (; dots > 0; dots--, x += ix, y += iy)
    {
        /* The tile is looked up only when the line enters it. */
        s16 px = x >> 16, py = y >> 16, cell;
        u8 *b;
        if ((u16)px >= 320 || (u16)py >= LINE_ROWS * 8) continue;
        cell = ((py & 0xF8) << 3) + ((u16)px >> 3);
        if (cell != last)
        {
            u16 idx = line_cell[cell];
            if (idx == 255)
            {
                if (line_tiles_used >= LINE_POOL) { pen.left = 0; return; }
                idx = line_alloc(cell);
            }
            tile = (u8 *)line_pool + (idx << 5);
            last = cell;
        }
        b = tile + (s16)(((py & 7) << 2) + ((px & 7) >> 1));
        *b = (px & 1) ? (*b & 0xF0) | color : (*b & 0x0F) | hi;
    }
    pen.x = x; pen.y = y;
}

static u32 lines_deadline;
#define PEN_SLICE 32
static void stroke(s16 x0, s16 y0, s16 x1, s16 y1, u8 color, u16 spacing)
{
    s16 dx = x1 - x0;
    s16 dy = y1 - y0;
    s16 adx = dx >= 0 ? dx : -dx;
    s16 ady = dy >= 0 ? dy : -dy;
    s16 steps = (adx > ady ? adx : ady) / spacing;
    if (pen.left) pen_run(pen.left);
    if (steps < 1) steps = 1;
    pen.ix = (s32)divs((s32)dx * 256, steps) * 256;
    pen.iy = (s32)divs((s32)dy * 256, steps) * 256;
    pen.x = (s32)x0 * 65536 + 0x8000;
    pen.y = (s32)(y0 - LINE_Y0 * 8) * 65536 + 0x8000;
    pen.left = steps + 1;
    pen.color = color;
    pen_run(lines_deadline ? PEN_SLICE : steps + 1);
}

/* Empty the cells the previous build used (cost follows line length,
 * not screen size; v9 cleared both whole tables per build). The screen
 * keeps them until map_flush. */
static void clear_lines(void)
{
    u16 k;
    line_side ^= 1;
    for (k = 0; k < line_tiles_used; k++)
        line_cell[line_cells[line_side ^ 1][k]] = 255;
    line_tiles_used = 0;
    mark_count[line_side] = 0;
}

/* Floor mark tiles: 16 crosses, 4 + 4 single pixels where a cross spills
 * over the left/top edge, 16 half-metre ticks and 4 tick spills. Flips
 * give the other three quadrants. */
static void init_floor_tiles(void)
{
    u16 r, c, k = 0;
    #define PX(x, y, color) \
        if ((u16)(x) < 8 && (u16)(y) < 8) \
            line_pool[k * 8 + (y)] |= (u32)(color) << (28 - 4 * (x))
    memset(line_pool, 0, sizeof line_pool);
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++, k++)
        {
            PX(c, r, 14); PX(c-1, r, 14); PX(c+1, r, 14);
            PX(c, r-1, 14); PX(c, r+1, 14);
        }
    for (r = 0; r < 4; r++, k++) PX(7, r, 14);
    for (c = 0; c < 4; c++, k++) PX(c, 7, 14);
    for (r = 0; r < 4; r++)
        for (c = 1; c < 5; c++, k++) { PX(c, r, 5); PX(c-1, r, 5); }
    for (r = 0; r < 4; r++, k++) PX(7, r, 5);
    for (r = 0; r < 8; r++)
    {
        /* Gold every second pixel along the rope, white every third
         * beside it. */
        if (!(r & 1)) { PX(3, r, GOLD); k++; PX(r, r, GOLD); k++; PX(r, 3, GOLD); k -= 2; }
        if (!(r % 3)) { PX(4, r, 15); k++; PX(r+1, r, 15); k++; PX(r, 4, 15); k -= 2; }
    }
    #undef PX
    VDP_loadTileData(line_pool, FLOOR_TILE, FLOOR_TILE_COUNT, DMA);
}

/* Tile and flips of a mark at pixel (x, y) of its cell, from FLOOR_TILE.
 * Index y << 3 | x; a tick at x 0 is only its right pixel. SPILL marks
 * the ones that reach into the next cell. */
#define SPILL TILE_ATTR_PRIORITY_MASK
#define FLIP(x, y) (((x) > 3 ? TILE_ATTR_HFLIP_MASK : 0) | ((y) > 3 ? TILE_ATTR_VFLIP_MASK : 0))
#define FOLD(v) ((v) > 3 ? 7 - (v) : (v))
#define CROSS(x, y) (FOLD(y) * 4 + FOLD(x)) | FLIP(x, y) | (FOLD(x) && FOLD(y) ? 0 : SPILL)
#define TICK(x, y) (!(x) ? 40 + FOLD(y) : 24 + FOLD(y) * 4 + ((x) > 4 ? 7 - (x) : (x) - 1)) | \
    FLIP(!(x) || (x) > 4 ? 7 : 0, y) | ((x) ? 0 : SPILL)
#define ROW8(M, y) M(0,y), M(1,y), M(2,y), M(3,y), M(4,y), M(5,y), M(6,y), M(7,y)
#define CELL64(M) ROW8(M,0), ROW8(M,1), ROW8(M,2), ROW8(M,3), ROW8(M,4), ROW8(M,5), ROW8(M,6), ROW8(M,7)
static const u16 tick_attr[64] = { CELL64(TICK) }, cross_attr[64] = { CELL64(CROSS) };

/* Joint list or title menu text in a cell of the text plane. */
static bool text_cell(s16 cell)
{
    s16 col = cell & 63, row = cell >> 6;
    if (title) return !PROPS && col >= 27 && row >= MENU_ROW - LINE_Y0;
    return col < 16 && (list_text[row] & (1 << col));
}

/* A cell already used by a prop or by text keeps it. */
static bool cell_free(s16 cell)
{
    return line_cell[cell] == 255 && !text_cell(cell);
}

/* The one or two pixels a mark has in the next cells. */
static NO_INLINE floor_mark *spill_mark(floor_mark *m, s16 cell, s16 at,
                                        const u16 *table)
{
    s16 c = at & 7, r = at >> 3, to;
    u16 v = r > 3 ? TILE_ATTR_VFLIP_MASK : 0, h = c > 3 ? TILE_ATTR_HFLIP_MASK : 0;
    to = c ? cell + 1 : cell - 1;
    if ((!c || (c == 7 && table == cross_attr)) && cell_free(to))
    {
        m->cell = to;
        m++->attr = FLOOR_TILE + (table == cross_attr ? 16 : 40) + (FOLD(r) | v | h);
    }
    to = r ? cell + 64 : cell - 64;
    if ((!r || r == 7) && table == cross_attr && cell_free(to))
    {
        m->cell = to;
        m++->attr = FLOOR_TILE + 20 + (FOLD(c) | v | h);
    }
    return m;
}

/* n marks along a line, 16.16 screen steps, none over the lake. Kept small and signed: the
 * 68000 has registers for exactly this and indexes by a signed word. */
#define PIER_Y (160 - LINE_Y0*8)        /* where the picture's floor starts */
static NO_INLINE floor_mark *put_marks(floor_mark *m, s32 sx, s32 sy, s32 ix,
                                       s32 iy, s16 n, const u16 *table)
{
    const u8 *used = line_cell;
    for (; n; n--, sx += ix, sy += iy)
    {
        s16 px = sx >> 16, py = sy >> 16, cell, at;
        u16 attr;
        if ((u16)px >= 320 || (u16)(py - PIER_Y) >= LINE_ROWS*8 - PIER_Y) continue;
        cell = ((py & 0xF8) << 3) + ((u16)px >> 3);
        at = ((py & 7) << 3) + (px & 7);
        if (used[cell] != 255) continue;
        attr = table[at];
        if (attr & SPILL)
        {
            attr ^= SPILL;
            m = spill_mark(m, cell, at, table);
        }
        if ((cell & 63) < 16 && !cell_free(cell)) continue;
        m->cell = cell;
        m++->attr = attr + FLOOR_TILE;
    }
    return m;
}

/* Marks stay on world coordinates as the fighter moves. Crosses at
 * metre intersections, small ticks at half metres and gold at zero.
 * Use the existing background pool, with no extra sprite slots.
 * One row of marks (constant z) per call, so a rebuild can be spread
 * over several frames; g, cx and cz are fixed for the whole rebuild.
 * While the camera moves only the metre crosses are drawn. */
static void build_floor_row(const floor_grid *g, s16 cx, s16 z, bool moving)
{
    /* 16.16 steps, so the integer part is a swap. */
    s32 ix = (s32)g->xx << 7, iy = (s32)g->xy << 7;
    s32 sx = ((m16(2*cx-6, g->xx) + m16(z, g->zx)) << 7) + ((s32)g->x << 16);
    s32 sy = ((m16(2*cx-6, g->xy) + m16(z, g->zy)) << 7) +
             ((s32)(g->y - LINE_Y0*8) << 16);
    floor_mark *m = &marks[line_side][mark_count[line_side]];
    if (mark_count[line_side] > MARK_MAX - 33 || (moving && (z & 1))) return;
    if (z & 1) m = put_marks(m, sx, sy, 2*ix, 2*iy, 7, tick_attr);
    else
    {
        if (!moving) m = put_marks(m, sx + ix, sy + iy, 2*ix, 2*iy, 6, tick_attr);
        /* The origin cross takes its colour from another palette. */
        if (!z)
        {
            floor_mark *o = m;
            s16 cell = ((((g->y - LINE_Y0*8) & ~7) << 3)) | (g->x >> 3);
            m = put_marks(m, sx, sy, 2*ix, 2*iy, 7, cross_attr);
            for (; o < m; o++) if (o->cell == cell) o->attr |= TILE_ATTR_PALETTE_MASK;
        }
        else m = put_marks(m, sx, sy, 2*ix, 2*iy, 7, cross_attr);
    }
    mark_count[line_side] = m - marks[line_side];
}

static s16 floor_cx(void) { return (fx8(floor_pelvis()->x) + 128) >> 8; }
static s16 floor_cz(void) { return (fx8(floor_pelvis()->z) + 128) >> 8; }

static void build_floor(bool moving)
{
    s16 z, cx = floor_cx(), cz = floor_cz();
    for (z = 2*cz-6; z <= 2*cz+6; z++) build_floor_row(&grid, cx, z, moving);
}

static void segment(screen_pt a, screen_pt b, u8 color, u16 spacing)
{
    stroke(a.x, a.y, b.x, b.y, color, spacing);
}

/* Fill a projected wooden board once per scanline. The two halves
 * stay convex even when hanging from the trestles after a break. */
static void plank_face(const screen_pt corner[4])
{
    s16 low = corner[0].y, high = low;
    for (u16 i = 1; i < 4; ++i)
    {
        if (corner[i].y < low) low = corner[i].y;
        if (corner[i].y > high) high = corner[i].y;
    }
    if (low < LINE_Y0*8) low = LINE_Y0*8;
    if (high > (LINE_Y0+LINE_ROWS)*8) high = (LINE_Y0+LINE_ROWS)*8;
    for (s16 y = low; y < high; ++y)
    {
        s16 left = 320, right = -1;
        for (u16 i = 0; i < 4; ++i)
        {
            screen_pt a = corner[i], b = corner[(i+1)&3];
            if ((a.y > y) == (b.y > y)) continue;
            s16 x = a.x + divs(m16(y-a.y,b.x-a.x), b.y-a.y);
            if (x < left) left = x;
            if (x > right) right = x;
        }
        if (left < 0) left = 0;
        if (right > 319) right = 319;
        u16 row = y - LINE_Y0*8;
        /* One store per tile for the solid interior of a scanline. */
        for (s16 x = left; x <= right; )
        {
            if (!(x & 7) && x+7 <= right)
            {
                u16 cell = ((row & ~7) << 3) | (x >> 3);
                u16 idx = line_cell[cell];
                if (idx == 255)
                {
                    if (line_tiles_used >= LINE_POOL) break;
                    idx = line_alloc(cell);
                }
                line_pool[idx*8 + (row & 7)] = GOLD * 0x11111111;
                x += 8;
            }
            else line_pixel(x++, row, GOLD);
        }
    }
}

/* One piece of the challenge's props per call, so a rebuild can be spread
 * over several frames. FALSE after the last piece. */
static bool draw_prop(u16 part)
{
    if (mode == MODE_PLANK)
    {
        /* Two trestles, four pieces each. Split the board at its centre
         * on a clean hit. */
        s16 side = part & 4 ? 1 : -1, z = side*BOARD_HALF;
        bool broken = ball_view.result == CLEARED;
        s16 inner = broken ? 24*side : 0;
        s16 h = broken ? BOARD_Y-74 : BOARD_Y;
        s16 left = BOARD_X-BOARD_DEPTH, right = BOARD_X+BOARD_DEPTH;
        if (!(part & 2))
        {
            screen_pt edge = project(BOARD_X, BOARD_Y, z);
            screen_pt base = project(BOARD_X, 0, z);
            if (part & 1)
            {
                ++edge.x; ++base.x;
                segment(project(BOARD_X-24, 0, z), project(BOARD_X+24, 0, z), 5, 1);
            }
            segment(edge, base, part & 1 ? 5 : 6, 1);
        }
        else
        {
            screen_pt face[4] = {
                project(left,BOARD_Y,z), project(right,BOARD_Y,z),
                project(right,h,inner), project(left,h,inner)
            };
            if (!(part & 1)) plank_face(face);
            else
            {
                segment(face[0], face[1], 15, 1);
                segment(face[1], face[2], 5, 1);
                segment(face[0], face[3], 5, 1);
                if (broken)
                    for (s16 x = left+6; x < right; x += 12)
                        segment(project(x,h,inner), project(x-2,h-9,inner), GOLD, 1);
            }
        }
        return part < 7;
    }
    if (mode == MODE_SOCCER)
    {
        if (part < 10)
        {
            /* Posts and net verticals, then the cross lines. */
            s16 i = part >> 1;
            s16 z = -NET_HALF + i*(NET_HALF/2);
            s16 h = (NET_H*i)/4;
            bool post = !i || i == 4;
            if (!(part & 1))
                segment(project(NET_X,0,z), project(NET_X,NET_H,z),
                        post ? 15 : 5, post ? 1 : 4);
            else
                segment(project(NET_X,h,-NET_HALF), project(NET_X,h,NET_HALF),
                        i == 4 ? 15 : i ? 5 : 14, i == 4 ? 1 : 4);
        }
        else
        {
            s16 z = part & 1 ? NET_HALF : -NET_HALF;
            screen_pt back = project(NET_X+50, 0, z);
            if (part < 12) segment(project(NET_X,0,z), back, 5, 1);
            else segment(project(NET_X,NET_H,z), back, 5, 2);
        }
        return part < 13;
    }
    return FALSE;
}

/* Rasterise all skeleton segments from the current projection (the
 * one the balls were drawn from) into RAM tiles and tilemap rows. */
static void build_lines(void)
{
    u16 s;
    bool moving = title || replaying || in_playback ||
                  cam_yaw != cam_yaw_t || cam_pitch != cam_pitch_t;
    clear_lines();
    if (!title) for (s = 0; draw_prop(s); s++) ;
    for (s = 0; (BONES || title) && s < SEGMENT_COUNT; s++)
    {
        u8 a0 = segments[s][0], a1 = segments[s][1];
        u8 color = (proj_z[a0] + proj_z[a1] < 2 * FAR_Z) ? 6 : 5;
        stroke(proj_x[a0], proj_y[a0], proj_x[a1], proj_y[a1], color, 3);
    }
    if (!title) build_floor(moving);
    if (line_tiles_used > worst_line_tiles)
        worst_line_tiles = line_tiles_used;
}

/* Queue the tile data for VBlank DMA, split over frames when it is
 * several KB: spilling it past VBlank cost replay about 6 fps. After
 * the last part map_flush patches the map in the same VBlank. */
static u16 line_dma_pos;
static bool line_dma_active;
static void service_line_dma(void)
{
    u16 n = line_tiles_used - line_dma_pos;
    if (n > 80) n = 80;
    if (n) DMA_queueDmaFast(DMA_VRAM, line_pool + line_dma_pos * 8,
                            (LINE_TILE + line_dma_pos) * 32, n * 16, 2);
    line_dma_pos += n;
    line_dma_active = line_dma_pos < line_tiles_used;
    map_pending = !line_dma_active;
}
static void queue_lines(void)
{
    line_dma_pos = 0;
    service_line_dma();
}

/* One map word: address bits 0-13 with the VRAM write code, bits 14-15,
 * then the tile. */
#define PATCH(plane, cell, attr) \
    (*(vu16 *)VDP_CTRL_PORT = 0x4000 | (((plane) & 0x3FFF) + LINE_Y0*128 + (cell)*2), \
     *(vu16 *)VDP_CTRL_PORT = (plane) >> 14, *(vu16 *)VDP_DATA_PORT = (attr))

/* Take the floor marks off the text plane now, before the title uses it. */
static void marks_off(void)
{
    u16 side, k;
    SYS_disableInts();
    for (side = 0; side < 2; side++)
    {
        for (k = 0; k < mark_count[side]; k++) PATCH(VDP_BG_A, marks[side][k].cell, 0);
        mark_count[side] = 0;
    }
    SYS_enableInts();
}

/* Swap the last build onto both maps, cell by cell. */
static void map_flush(void)
{
    const u16 *cell;
    const floor_mark *m;
    u16 k;
    if (!map_pending) return;
    map_pending = FALSE;
    SYS_disableInts();
    for (cell = line_cells[line_side ^ 1], k = line_tiles_shown; k; k--, cell++)
        if (line_cell[*cell] == 255 && !text_cell(*cell)) PATCH(VDP_BG_A, *cell, 0);
    for (m = marks[line_side ^ 1], k = mark_count[line_side ^ 1]; k; k--, m++)
        if (!text_cell(m->cell)) PATCH(VDP_BG_A, m->cell, 0);
    for (cell = line_cells[line_side], k = 0; k < line_tiles_used; k++, cell++)
        if (!text_cell(*cell))
            PATCH(VDP_BG_A, *cell, TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE, LINE_TILE + k));
    line_tiles_shown = line_tiles_used;
    for (m = marks[line_side], k = mark_count[line_side]; k; k--, m++)
        PATCH(VDP_BG_A, m->cell, m->attr);
    SYS_enableInts();
}

/* The sun's edge, as in classic Elite: both ends of every line get the
 * same random extra length. Another ready-made set of the edge tiles
 * every second frame, never the same twice in a row. The game loop queues
 * them; while it calculates for longer, the VBlank handler sends them, so
 * the sun never stands still. */
static u16 sun_at;
static void sun_edge(TransferMethod how)
{
    static u8 look;
    if ((u16)((u16)vtimer - sun_at) < 2) return;
    sun_at = vtimer;
    look = (look + 1 + (random() & 3)) % SUN_FRAMES;
    DMA_transfer(how, DMA_VRAM, (void *)(sun_frames + look * SUN_TILE_COUNT * 8),
                 BACKDROP_VRAM(SUN_FIRST) * 32, SUN_TILE_COUNT * 16, 2);
}

/* The scenery turns with the camera. The far rows are a ring of 128
 * columns, one pixel per yaw step, so a full turn is 1024 pixels; the
 * plane holds 64 of them. The camera circles the warrior, so the nearer a
 * thing stands to the ring, the less it slides when the camera turns and
 * the more it slides when the warrior moves: see near_speed. */
static u16 scenery_left;    /* first ring column in the plane */
static void scenery_column(u16 c)
{
    const u16 *t = scenery_map[c & 127];
    u16 k;
    SYS_disableInts();
    *(vu16 *)VDP_CTRL_PORT = 0x8F80;        /* one map row per word */
    *(vu32 *)VDP_CTRL_PORT = VDP_WRITE_VRAM_ADDR((u32)VDP_BG_B + (c & 63) * 2);
    for (k = FAR_ROWS; k; k--) *(vu16 *)VDP_DATA_PORT = *t++;
    *(vu16 *)VDP_CTRL_PORT = 0x8F02;
    SYS_enableInts();
}

static void scenery_scroll(void)
{
    /* Quarters of the far speed: terrace, trees and lake, floor edge. */
    static const u8 near_speed[NEAR_ROWS] = { 3, 2, 2, 2, 2, 1, 1 };
    static s16 scroll[FAR_ROWS + NEAR_ROWS], pan;
    s16 x = cam_presets[1].yaw - cam_yaw, p = ((160 << 4) - cam_cx) >> 4;
    u16 k;
    if (scroll[0] == x && pan == p) return;
    pan = p;
    for (k = 0; k < FAR_ROWS; k++) scroll[k] = x;
    for (; k < FAR_ROWS + NEAR_ROWS; k++)
    {
        s16 v = near_speed[k - FAR_ROWS];
        scroll[k] = (x * v + p * (4 - v)) >> 2;
    }
    DMA_queueDma(DMA_VRAM, scroll, VDP_HSCROLL_TABLE + 2, FAR_ROWS + NEAR_ROWS, 32);
}

/* New columns go in 11 columns before they come into view. */
static void scenery_load(void)
{
    s16 d = ((((cam_yaw - cam_presets[1].yaw) >> 3) - 11 - scenery_left + 64) & 127) - 64;
    for (; d > 0; d--) scenery_column(scenery_left++ + 64);
    for (; d < 0; d++) scenery_column(--scenery_left);
}

static bool music_off;       /* MUSIC on the title screen */

/* XGM_startPlay also rebuilds its sample table, 65 lines without interrupts,
 * and the colour change at line 56 would be late. All tunes share the
 * samples, so here it is only the address and the play command. */
static void music_address(const u8 *at, bool play)
{
    vu8 *arg = (vu8 *)Z80_DRV_PARAMS, *command = (vu8 *)Z80_DRV_COMMAND;
    SYS_disableInts();
    Z80_requestBus(TRUE);
    arg[0] = (u32)at;
    arg[1] = (u32)at >> 8;
    arg[2] = (u32)at >> 16;
    if (play) *command = (*command & 0x0F) | (1 << 6);
    Z80_releaseBus();
    SYS_enableInts();
}

/* Track 1 on the title. A replay or a cleared goal gets the next track, and
 * a track whose turn comes again starts from its next take. The light tune
 * runs while planning and for single turns. */
static void update_music(void)
{
    enum { OFF, TITLE, SHOW, PLAN };
    static u8 scene, shows, rebase;
    const u8 now = music_off ? OFF : title ? TITLE :
        replaying || ball_view.result == CLEARED ? SHOW : PLAN;
    /* The driver adds the loop's offset to the address it was given, so
     * after a start from a later take it gets the track's own. */
    if (rebase && !--rebase) music_address(tune_now, FALSE);
    if (now == scene || preparing) return;
    scene = now;
    rebase = 0;
    tune_now = now == OFF ? NULL : now == PLAN ? planning_tune : tracks[0].data;
    if (now == OFF)
        XGM_stopPlay();
    else if (now == SHOW)
    {
        const u8 n = sizeof tracks / sizeof *tracks, i = ++shows % n;
        tune_now = tracks[i].data;
        music_address(tune_now + tracks[i].start[shows / n % 3], TRUE);
        rebase = 60;
    }
    else
        music_address(tune_now, TRUE);
}

/* End of a frame: the queued DMA, then the map cells that go with it. */
static void next_frame(void)
{
    sun_edge(DMA_QUEUE);
    scenery_scroll();
    SYS_doVBlankProcess();
    map_flush();
    scenery_load();
    update_music();
}

/* Time slicing (adaptive floor rate). A rebuild of this layer is a job
 * of steps: clear, props, one row of floor marks per step (13 rows),
 * the skeleton lines, then the queue. The main loop sets lines_deadline
 * to the scanline clock value by which the frame's remaining work must
 * start; a step runs only if it should end before that, and the job
 * carries on next frame. The pool, cell map and tilemap rows are RAM
 * until the queue step, so the screen keeps the last complete layer.
 * Balls are drawn every frame, so while the camera turns they move at
 * the full display rate and this layer updates as fast as time allows.
 * Each step sees the grid and target view the job started from.
 * lines_deadline 0 finishes the job at once (one-off calls). */
static u16 floor_builds, floor_rate;   /* rebuilds done, per second */
#ifdef SB_SCRIPT
static u16 floor_total;
#include "bench_script.h"
#endif
static struct {
    bool active, moving;
    u8 part;            /* next piece of the props */
    bool more;          /* ... and whether there is one */
    u8 waited;          /* frames the next step has not fitted in */
    u8 step;            /* 0 clear, 1 props, 2..14 rows, 15 bones, 16 queue */
    s16 cx, cz;
    floor_grid g;
    sb_target_key view;
    s16 x[SB_POINT_COUNT], y[SB_POINT_COUNT], z[SB_POINT_COUNT];
} lj;
#define LJ_ROWS 13

/* What each step took last time, in scanlines, the prop pieces after the
 * plain steps: a step starts only if it should end before the deadline,
 * because running past VBlank costs a whole frame. One that never fits
 * runs anyway after 8 frames, so the layer cannot freeze. */
static u8 lj_cost[LJ_ROWS + 4 + 14];

static bool lines_job_run(void)
{
    floor_grid live_grid;
    sb_target_key live_view;
    bool first = TRUE;
    if (!lj.active) return TRUE;
    live_grid = grid;
    live_view = ball_view;
    grid = lj.g;                /* project() and props read these */
    ball_view = lj.view;
    while (lj.active)
    {
        u32 t0 = prof_now(), t1;
        u8 *cost = lj_cost + (lj.step == 1 && !pen.left ? LJ_ROWS + 4 + lj.part : lj.step);
        if (lines_deadline && t0 + *cost + 2 >= lines_deadline)
        {
            if (first) lj.waited++;
            if (!first || lj.waited < 9) break;
        }
        first = FALSE;
        lj.waited = 0;
        if (lj.step == 0) { clear_lines(); pen.left = 0; }
        else if (lj.step == 1)
        {
            /* Stay on this step while a line or piece is left. */
            if (pen.left) { pen_run(PEN_SLICE); if (pen.left || lj.more) lj.step--; }
            else if (PROPS)
            {
                lj.more = draw_prop(lj.part++);
                if (pen.left || lj.more) lj.step--;
            }
        }
        else if (lj.step <= LJ_ROWS + 1)
        {
            if (PROPS) build_floor_row(&lj.g, lj.cx, 2 * lj.cz - 8 + lj.step, lj.moving);
        }
        else if (lj.step == LJ_ROWS + 2)
        {
            u16 k;
            for (k = 0; (show_bones || !PROPS) && k < SEGMENT_COUNT; k++)
            {
                u8 a0 = segments[k][0], a1 = segments[k][1];
                u8 color = (lj.z[a0] + lj.z[a1] < 2 * FAR_Z) ? 6 : 5;
                stroke(lj.x[a0], lj.y[a0], lj.x[a1], lj.y[a1], color, 3);
            }
            if (line_tiles_used > worst_line_tiles)
                worst_line_tiles = line_tiles_used;
        }
        else
        {
            queue_lines();
            lj.active = FALSE;
            floor_builds++;
#ifdef SB_SCRIPT
            floor_total++;
#endif
        }
        t1 = prof_now();
        *cost = t1 - t0 > 255 ? 255 : t1 - t0;
        if (!lj.active) break;
        /* Half-metre rows (odd steps) are empty while the camera moves. */
        lj.step += lj.moving && lj.step > 1 && lj.step <= LJ_ROWS ? 2 : 1;
    }
    grid = live_grid;
    ball_view = live_view;
    return !lj.active;
}

/* The floor follows the live camera even when bones are hidden. */
static bool update_lines(bool may_hide)
{
    static s16 last[3][SB_POINT_COUNT];
    static bool shown, had_bones;
    static u16 previous_mode, previous_result;
    static floor_grid previous;
    static s16 cell_x, cell_z;
    s16 cx = floor_cx();
    s16 cz = floor_cz();
    u16 i, n = SB_POINT_COUNT;
    bool same = TRUE;
    bool hide = !PROPS && (may_hide || !BONES);
    if (line_dma_active)
    {
        service_line_dma();
        return TRUE;
    }
    if (list_changed)
    {
        list_changed = FALSE;
        shown = FALSE;
    }
    /* A limb swing alone doesn't change the floor tiles. Compare
     * the actual projection, including the final eased frame. */
    same = shown && had_bones == BONES && cx == cell_x && cz == cell_z &&
           grid.x == previous.x && grid.y == previous.y &&
           grid.xx == previous.xx && grid.xy == previous.xy &&
           grid.zx == previous.zx && grid.zy == previous.zy && grid.yy == previous.yy &&
           previous_mode == mode && previous_result == ball_view.result;
    if (hide && !shown && !line_tiles_used && !mark_count[line_side] && !lj.active)
        return FALSE;            /* already off, skip the compare */
    if (BONES)
        for (i = 0; i < n; i++)
            if (last[0][i] != proj_x[i] || last[1][i] != proj_y[i] ||
                last[2][i] != proj_z[i])
            {
                same = FALSE;
                last[0][i] = proj_x[i]; last[1][i] = proj_y[i];
                last[2][i] = proj_z[i];
            }
    if (hide)
    {
        lj.active = FALSE;
        if (shown || line_tiles_used || mark_count[line_side])
        {
            clear_lines();
            queue_lines();
        }
        shown = FALSE;
        return FALSE;
    }
    if (!same && !lj.active)
    {
        /* Start a rebuild from this frame's view. A change seen while
         * a rebuild runs is picked up when it ends. */
        previous_mode = mode;
        previous_result = ball_view.result;
        previous = grid;
        cell_x = cx; cell_z = cz;
        had_bones = BONES;
        lj.active = TRUE;
        lj.step = lj.part = 0;
        /* Metre crosses only: also from far, where marks share cells. */
        lj.moving = title || replaying || in_playback || cam_yaw != cam_yaw_t ||
                    cam_pitch != cam_pitch_t || cam_scale < 110;
        lj.cx = cx; lj.cz = cz;
        lj.g = grid;
        lj.view = ball_view;
        memcpy(lj.x, proj_x, sizeof(lj.x));
        memcpy(lj.y, proj_y, sizeof(lj.y));
        memcpy(lj.z, proj_z, sizeof(lj.z));
        shown = TRUE;
    }
    if (lj.active)
    {
        lines_job_run();
        return FALSE;
    }
    return same;
}

/* ------------------------------------------------------------------ */
/* Benchmarks                                                         */
/* ------------------------------------------------------------------ */

static volatile u16 vint_count;
#define BAND_LINE 55    /* first HInt; band_hint sets the later ones */
/* Back to the palette and interrupt line of the top band. */
static void vint_cb(void)
{
    const u32 *c = (const u32 *)band_pal[0];
    vint_count++;
#ifndef SB_PROF
    *(vu16 *)VDP_CTRL_PORT = 0x8A00 | BAND_LINE;
#endif
    *(vu16 *)VDP_CTRL_PORT = 0x8F02;
    *(vu32 *)VDP_CTRL_PORT = 0xC0000000;
    for (u16 i = 8; i; i--) *(vu32 *)VDP_DATA_PORT = *c++;
    if ((u16)((u16)vtimer - sun_at) > 3) sun_edge(DMA);
}

static void draw_fighter(u16 sel_joint, bool ring_on);
static void count_scanlines(void);
static void draw_hud_line(u16 line, u16 sel_joint, u16 turn);

/* A turn uses the same RAM as the benchmark / full replay backup.
 * Only the step poses are kept: playback draws each frame live. */
typedef struct {
    sb_pose pose[TURN_STEPS + 1], bot[TURN_STEPS + 1];
    sb_target_key ball[TURN_STEPS + 1];
} turn_cache;
static union {
    sb_body backup;
    turn_cache live;
} scratch;
/* ------------------------------------------------------------------ */
/* Background turn                                                    */
/* ------------------------------------------------------------------ */
/* While the player plans, the next turn's five steps run on a stack of
 * their own in whatever is left of each idle frame. An HInt at
 * SPEC_LINE hands the CPU back to the game loop 6 lines before VBlank,
 * so planning stays at 60 fps. The steps work on copies (scratch.backup,
 * spec_motion, spec_ball). Start takes the result when a hash of body,
 * motion and ball still matches; a run that is part done finishes in
 * the pause, so it can only shorten it. Any physics call from the game
 * loop (sb_boxes_guard) drops a background run: the pose cache and step
 * scratch in boxes.c are shared, and the cache is exact, so forgetting
 * it never changes a result. */
enum { SPEC_IDLE, SPEC_RUNNING, SPEC_DONE };
#define SPEC_STACK 1536        /* bytes; measured use is in prof_d */
#define SPEC_LINE 218          /* HInt line that ends a slice (handler
                                  accepts 206..223) */
#define SPEC_START_MAX 200     /* no slice starts this late in a frame */
static u16 spec_stack[SPEC_STACK / 2];
static sb_pose spec_pose[TURN_STEPS + 1], spec_bot_pose[TURN_STEPS + 1];
static sb_body spec_bot;
static sb_box_motion spec_bot_motion;
static sb_duel spec_duel;
static sb_target_key spec_key[TURN_STEPS + 1];
static u8 spec_events[TURN_STEPS + 1];
static sb_box_motion spec_motion;
static sb_target spec_ball;
static u8 spec_state, spec_mass10;
static bool spec_dirty = TRUE, spec_hashed;
static u32 spec_hash;
#ifdef SB_PROF
static u32 spec_t0;
#endif
/* Read by the switch code below, so kept out of LTO renaming. */
__attribute__((used, externally_visible)) volatile u8 spec_running, spec_hold;
__attribute__((used, externally_visible)) u32 spec_sp, spec_main_sp;

/* spec_resume: from the game loop, save its registers and SR under the
 * return address (an exception frame) and continue the background run.
 * spec_yield: from the run, the same frame the other way round.
 * spec_hint: HInt, leaves the run at SPEC_LINE unless spec_hold. Higher
 * up the screen it is one of the lines where the picture changes band.
 * Interrupts stay masked while the stack pointer changes hands; rte
 * restores each side's own SR. */
__asm__(
    ".globl spec_resume\n"
    "spec_resume:\n"
    "  move.w %sr,-(%sp)\n"
    "  ori.w #0x0700,%sr\n"
    "  movem.l %d2-%d7/%a2-%a6,-(%sp)\n"
    "  move.l %sp,spec_main_sp\n"
    "  move.l spec_sp,%sp\n"
    "  st spec_running\n"
    "  movem.l (%sp)+,%d0-%d7/%a0-%a6\n"
    "  rte\n"
    ".globl spec_yield\n"
    "spec_yield:\n"
    "  move.w %sr,-(%sp)\n"
    "  ori.w #0x0700,%sr\n"
    "  movem.l %d0-%d7/%a0-%a6,-(%sp)\n"
    "spec_out:\n"
    "  move.l %sp,spec_sp\n"
    "  sf spec_running\n"
    "  move.l spec_main_sp,%sp\n"
    "  movem.l (%sp)+,%d2-%d7/%a2-%a6\n"
    "  rte\n"
    ".globl spec_hint\n"
    "spec_hint:\n"
#ifndef SB_PROF
    "  cmp.b #200,0xC00008\n"
    "  bcs.s band_hint\n"
#endif
    "  tst.b spec_running\n"
    "  beq.s 1f\n"
    "  tst.b spec_hold\n"
    "  bne.s 1f\n"
    "  move.w %d0,-(%sp)\n"
    "  move.w 0xC00008,%d0\n"
    "  lsr.w #8,%d0\n"
    "  cmp.w #206,%d0\n"
    "  bcs.s 2f\n"
    "  cmp.w #224,%d0\n"
    "  bcc.s 2f\n"
    "  move.w (%sp)+,%d0\n"
    "  movem.l %d0-%d7/%a0-%a6,-(%sp)\n"
    "  bra.s spec_out\n"
    "2: move.w (%sp)+,%d0\n"
    "1: rte\n"
/* HInts at lines 55, 111 and 151 load entries 0-4 and 9-11 of the next
 * band's palette 0. The counter written here takes effect one HInt later:
 * 56 lines, then 40, then 66 to SPEC_LINE. A colour written while a line
 * is drawn shows as a dot, and one HBlank takes four, so it needs two. */
    "band_hint:\n"
    "  movem.l %d0-%d6/%a0-%a2,-(%sp)\n"
    "  lea 0xC00004,%a1\n"
    "  lea 0xC00000,%a2\n"
    "  lea band_pal+32,%a0\n"
    "  move.w #0x8A27,%d0\n"
    "  cmp.b #100,4(%a1)\n"
    "  bcs.s 3f\n"
    "  lea 32(%a0),%a0\n"
    "  move.w #0x8A41,%d0\n"
    "  cmp.b #144,4(%a1)\n"
    "  bcs.s 3f\n"
    "  lea 32(%a0),%a0\n"
    "3: move.w %d0,(%a1)\n"
    "  move.w #0x8F02,(%a1)\n"
    "  movem.l (%a0),%d0-%d1\n"
    "  move.w 8(%a0),%d2\n"
    "  move.w 18(%a0),%d3\n"
    "  move.l 20(%a0),%d4\n"
    "  move.l #0xC0000000,%d5\n"
    "  move.l #0xC0120000,%d6\n"
    "4: btst #2,1(%a1)\n"
    "  bne.s 4b\n"
    "5: btst #2,1(%a1)\n"
    "  beq.s 5b\n"
    "  move.l %d5,(%a1)\n"
    "  move.l %d0,(%a2)\n"
    "  move.l %d1,(%a2)\n"
    "6: btst #2,1(%a1)\n"
    "  bne.s 6b\n"
    "7: btst #2,1(%a1)\n"
    "  beq.s 7b\n"
    "  move.w %d2,(%a2)\n"
    "  move.l %d6,(%a1)\n"
    "  move.w %d3,(%a2)\n"
    "  move.l %d4,(%a2)\n"
    "  movem.l (%sp)+,%d0-%d6/%a0-%a2\n"
    "  rte\n");
extern void spec_resume(void);
extern void spec_yield(void);
extern void spec_hint(void);

static u32 spec_mix(u32 h, const void *p, u16 bytes)
{
    const u16 *w = (const u16 *)p;
    for (bytes >>= 1; bytes; bytes--)
        h = ((h << 5) | (h >> 27)) ^ *w++;
    return h;
}

/* Everything a turn's steps read: body, motion, ball and mass. */
static u32 spec_state_hash(const sb_body *b, const sb_box_motion *m,
                           const sb_target *t, u8 mass)
{
    u32 h = spec_mix(mass, b, sizeof *b);
    h = spec_mix(h, m, sizeof *m);
    return spec_mix(h, t, sizeof *t);
}

static __attribute__((noreturn, noinline, used)) void spec_entry(void)
{
    u16 i;
    spec_hash = spec_state_hash(&scratch.backup, &spec_motion, &spec_ball,
                                spec_mass10);
    spec_hashed = TRUE;
    for (i = 1; i <= TURN_STEPS; i++)
    {
        world_step(&scratch.backup, &spec_motion, &spec_ball, spec_mass10,
                   &spec_bot, &spec_bot_motion, &spec_duel);
        spec_events[i] = spec_motion.events;
        target_capture(&spec_key[i], &spec_ball);
        replay_capture(&spec_pose[i], &scratch.backup);
        if (spec_ball.mode == MODE_FIGHT) replay_capture(&spec_bot_pose[i], &spec_bot);
    }
#ifdef SB_PROF
    prof_d.spec_done++;
    prof_d.spec_frames += vtimer - spec_t0;
    if (!spec_hold) prof_d.spec_bg_done++;
#endif
    spec_state = SPEC_DONE;
    for (;;) spec_yield();
}

static void spec_abort(void)
{
    if (spec_state == SPEC_IDLE) return;
    spec_state = SPEC_IDLE;
    spec_dirty = TRUE;
    sb_boxes_forget();
}

static void spec_guard(void)
{
    if (!spec_running) spec_abort();
}

static void spec_start(void)
{
    u16 *sp = spec_stack + SPEC_STACK / 2;
    u16 sr, i;
    __asm__ volatile("move.w %%sr,%0" : "=d"(sr));
    spec_abort();
#if defined SB_PROF || defined SB_STACK
    for (i = 0; i < SPEC_STACK / 2; i++) spec_stack[i] = 0xA5A5;
#endif
    scratch.backup = body;
    spec_motion = motion;
    spec_ball = ball;
    spec_mass10 = mass10;
    if (mode == MODE_FIGHT)
    {
        spec_bot = bot;
        spec_bot_motion = bot_motion;
        spec_duel = duel;
    }
    replay_capture(&spec_pose[0], &body);
    /* An exception frame that rte enters spec_entry from. */
    *--sp = (u16)(u32)spec_entry;
    *--sp = (u16)((u32)spec_entry >> 16);
    *--sp = sr;
    for (i = 0; i < 30; i++) *--sp = 0;
    spec_sp = (u32)sp;
    spec_hashed = FALSE;
    spec_dirty = FALSE;
    spec_state = SPEC_RUNNING;
#ifdef SB_PROF
    spec_t0 = vtimer;
#endif
    prediction_steps = 0;     /* the full forecast lived in scratch.backup */
}

/* End of an idle planning frame: start or continue the background turn.
 * frame_end is the scanline clock at the next VBlank. A short loop ends
 * before line 0, so the V counter alone cannot tell early from late. */
static void spec_idle(bool idle, u32 frame_end)
{
#ifdef SB_NO_SPEC
    idle = FALSE;
#endif
    if (!idle)
    {
        spec_dirty = TRUE;
        return;
    }
    if (spec_dirty)
        spec_start();
    else if (spec_state == SPEC_RUNNING &&
             prof_now() + (224 - SPEC_START_MAX) < frame_end)
    {
#ifdef SB_PROF
        prof_d.spec_slices++;
#endif
        spec_resume();
    }
}

/* Start of a turn: take the background result if it matches. */
static bool spec_take(void)
{
    u16 i;
    if (spec_state == SPEC_IDLE || !spec_hashed ||
        spec_hash != spec_state_hash(&body, &motion, &ball, mass10))
    {
        spec_abort();
        return FALSE;
    }
    if (spec_state == SPEC_RUNNING)
    {
        spec_hold = 1;
        while (spec_state != SPEC_DONE) spec_resume();
        spec_hold = 0;
    }
#ifdef SB_PROF
    for (i = 0; i < SPEC_STACK / 2 && spec_stack[i] == 0xA5A5; i++) ;
    if (SPEC_STACK - i * 2 > prof_d.spec_stack) prof_d.spec_stack = SPEC_STACK - i * 2;
    prof_d.spec_hits++;
#endif
    /* scratch.live shares RAM with scratch.backup: final state first. */
    body = scratch.backup;
    motion = spec_motion;
    ball = spec_ball;
    if (mode == MODE_FIGHT)
    {
        replay_capture(&scratch.live.bot[0], &bot);
        bot = spec_bot;
        bot_motion = spec_bot_motion;
        duel = spec_duel;
    }
    scratch.live.ball[0] = ball_view;
    scratch.live.pose[0] = spec_pose[0];
    for (i = 1; i <= TURN_STEPS; i++)
    {
        motion.events = spec_events[i];
        capture_keys(&spec_pose[i], &spec_key[i], &spec_bot_pose[i]);
        if (mode == MODE_FIGHT) scratch.live.bot[i] = spec_bot_pose[i];
        scratch.live.ball[i] = ball_view;
        scratch.live.pose[i] = spec_pose[i];
    }
    spec_state = SPEC_IDLE;
    spec_dirty = TRUE;
    return TRUE;
}

/* Planning, benchmarks and replay never run together. Reuse their
 * scratch body for the full forecast, one real step per idle input
 * poll, then cache the final pose. The warrior itself flips to it.
 * Single mode caches the selected limb pose the same way. */

/* Collision scan helpers. The prop ball is not forecast, so its
 * current centre is the reference in both preview modes. */
static s16 hit_pts[SB_POINT_COUNT][3];
static void hit_load(const sb_point *pts)
{
    u16 i;
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        hit_pts[i][0] = fx8(pts[i].x);
        hit_pts[i][1] = fx8(pts[i].y);
        hit_pts[i][2] = fx8(pts[i].z);
    }
}
static s16 hit_ball_r(void)
{
    return mode == MODE_SOCCER ? FOOTBALL_R :
           (mode == MODE_LEGACY || mode == MODE_ROPE) ? TARGET_RADIUS : 0;
}
static void hit_scan_pose(sb_hits *h)
{
    sb_collide_scan(h, hit_pts, mode, ball_view.xyz, hit_ball_r());
}
static void hit_baseline(void)
{
    /* Moving the joint cursor keeps the pose, so keep the baseline
     * scan unless the pose, mode or ball changed. */
    static s16 base_pts[SB_POINT_COUNT][3], base_ball[3];
    static u8 base_mode = 0xFF;
    bool same = base_mode == mode;
    u16 i;
    hit_load(body.points);
    for (i = 0; same && i < 3; i++) same = base_ball[i] == ball_view.xyz[i];
    for (i = 0; same && i < SB_POINT_COUNT; i++)
        same = base_pts[i][0] == hit_pts[i][0] &&
               base_pts[i][1] == hit_pts[i][1] && base_pts[i][2] == hit_pts[i][2];
    if (!same)
    {
        base_mode = mode;
        memcpy(base_pts, hit_pts, sizeof(hit_pts));
        memcpy(base_ball, ball_view.xyz, sizeof(base_ball));
        hit_scan_pose(&hit_base);
    }
    sb_hits_clear(&hit_fresh);
    for (i = 0; i < PRED_FRAMES - 1; i++) hit_count[i] = 0;
    hit_ready = FALSE;
}
/* Freeze the contacts found so far as one preview frame's markers.
 * Slot 0..2 is frames 1..3, steps 2, 3 and 5. */
static void hit_snapshot(u16 slot)
{
    hit_count[slot] = sb_hits_markers(&hit_fresh, hit_markers[slot]);
}
/* One forecast step: geometric contacts new against the starting
 * pose, plus solver signals the geometry cannot see. A jammed
 * joint is stopped by the body, a landing is floor impact after
 * being airborne. Resting contact raises neither. */
static void hit_forecast_step(void)
{
    static const u8 box_point[BOX_COUNT] = {
        SB_PELVIS, SB_LUMBAR, SB_CHEST, SB_HEAD,
        SB_R_ELBOW, SB_R_WRIST, SB_R_HAND,
        SB_L_ELBOW, SB_L_WRIST, SB_L_HAND,
        SB_R_KNEE, SB_R_ANKLE, SB_R_FOOT,
        SB_L_KNEE, SB_L_ANKLE, SB_L_FOOT
    };
    u16 i;
    hit_load(scratch.backup.points);
    hit_scan_pose(&hit_scan);
    sb_hits_new(&hit_fresh, &hit_scan, &hit_base);
    for (i = 0; i < SB_JOINT_COUNT; i++)
        if (bench_motion.jam[i])
        {
            const sb_point *pt =
                &scratch.backup.points[joint_ring_point[i]];
            sb_hits_add(&hit_fresh, (u16)(0x400 + i),
                        fx8(pt->x), fx8(pt->y), fx8(pt->z), 60);
        }
    if (bench_motion.events & SB_LAND)
        for (i = 0; i < bench_motion.contacts; i++)
        {
            const sb_point *pt = &scratch.backup.points[
                box_point[bench_motion.contact[i].box]];
            sb_hits_add(&hit_fresh,
                        (u16)(0x500 + bench_motion.contact[i].box),
                        fx8(pt->x), 0, fx8(pt->z), 56);
        }
}
/* Expand one cached Q8 frame into the display pose. Only x/y/z are
 * read by projection, and only at Q8, so this is exact. */
static void expand_frame(const s16 pose[][3])
{
    u16 i;
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        display.live[i].x = (fx)pose[i][0] << 8;
        display.live[i].y = (fx)pose[i][1] << 8;
        display.live[i].z = (fx)pose[i][2] << 8;
    }
    view_points = display.live;
    pv_show = TRUE;
}

static void preview_pose(u16 sel, bool idle)
{
    u16 frame;
    pv_show = FALSE;
    pred_frame_now = 0;
    pred_hud_frame = 0;
    view_points = body.points;
    if (pred_mode == PRED_FULL)
    {
        pred_key key;
        key.count = sequence.count;
        key.step = body.step_count;
        key.mode = mode;
        key.power = power10;
        key.gravity = gravity10;
        key.mass = mass10;
        if (!pred_key_same(&key, &prediction_key))
        {
            prediction_key = key;
            prediction_steps = 0;
            hit_baseline();
        }
        if (prediction_steps < TURN_STEPS && idle)
        {
            int slot;
            spec_abort();
            sb_boxes_forecast_step(&body, &motion, &scratch.backup,
                                   &bench_motion, centers,
                                   prediction_steps++);
            hit_forecast_step();
            slot = pred_frame_slot(prediction_steps);
            if (slot >= 0)
            {
                u16 i;
                for (i = 0; i < SB_POINT_COUNT; i++)
                {
                    const sb_point *pt = &scratch.backup.points[i];
                    full_frames[slot][i][0] = fx8(pt->x);
                    full_frames[slot][i][1] = fx8(pt->y);
                    full_frames[slot][i][2] = fx8(pt->z);
                }
                hit_snapshot((u16)slot);
            }
            if (prediction_steps == TURN_STEPS)
            {
                hit_ready = TRUE;
                pred_epoch = vtimer;
            }
        }
        if (prediction_steps == TURN_STEPS)
        {
            frame = (u16)pred_frame(vtimer - pred_epoch);
            pred_frame_now = (u8)frame;
            pred_hud_frame = (u8)(frame + 1);
            if (frame) expand_frame(full_frames[frame - 1]);
        }
        return;
    }
    if (!single_valid || single_sel != sel ||
        single_count != sequence.count || single_step != body.step_count ||
        single_state != body.joints[sel].state ||
        single_power != power10 || single_gravity != gravity10 ||
        single_mode != mode)
    {
        /* New selection or edit: show the live pose and start over.
         * The preview waits until the cursor rests, so scrolling
         * through the joint list computes nothing. */
        u16 slot;
        single_valid = TRUE;
        single_sel = sel;
        single_count = sequence.count;
        single_step = body.step_count;
        single_state = body.joints[sel].state;
        single_power = power10;
        single_gravity = gravity10;
        single_mode = mode;
        single_moves = FALSE;
        single_stage = 1;
        single_rest = vtimer;
        hit_ready = FALSE;
        for (slot = 0; slot < PRED_FRAMES - 1; slot++) hit_count[slot] = 0;
    }
    /* Once the cursor has rested, build the preview a piece per
     * refresh: stage 1 fits frame 1, stage 2 scans it for contacts,
     * stages 3 and 4 fit frames 2 and 3 and scan only the parts that
     * moved since the frame before. Each frame then snapshots its
     * markers. */
    if (single_stage && idle && (u32)(vtimer - single_rest) >= SINGLE_REST)
    {
        u16 slot = single_stage < 3 ? 0 : single_stage - 2;
        if (single_stage != 2 &&
            !sb_boxes_preview_frame(&body, &motion, sel, slot,
                                    single_frames[slot]))
        {
            single_stage = 0;
            hit_ready = TRUE;
        }
        else if (single_stage == 1)
            single_stage = 2;
        else
        {
            if (single_stage == 2) hit_baseline();
            sb_collide_scan_parts(&hit_scan, single_frames[slot],
                                  slot ? (const s16 (*)[3])single_frames[slot - 1] : 0,
                                  mode, ball_view.xyz, hit_ball_r());
            sb_hits_new(&hit_fresh, &hit_scan, &hit_base);
            hit_snapshot(slot);
            if (++single_stage > PRED_FRAMES)
            {
                single_stage = 0;
                single_moves = TRUE;
                hit_ready = TRUE;
                pred_epoch = vtimer;
            }
        }
    }
    if (single_moves)
    {
        frame = (u16)pred_frame(vtimer - pred_epoch);
        pred_frame_now = (u8)frame;
        pred_hud_frame = (u8)(frame + 1);
        if (frame) expand_frame(single_frames[frame - 1]);
    }
}

static u16 bench_count;
static void bench_physics(void)
{
    sb_boxes_step(&scratch.backup, &bench_motion);
    if ((++bench_count & 31) == 0) {
        spec_abort();
        scratch.backup = body;
        bench_motion = motion;
        sb_body_set_all_joint_states(&scratch.backup, SB_CONTRACT);
    }
}
static void bench_proj(void) { compute_proj(TRUE); }
static void bench_lines(void) { build_lines(); }
/* Benches that queue DMA drop it each call: SGDK's queue holds 80
 * transfers, past that it refuses them with a KDebug alert each. */
static void bench_draw(void)
{
    draw_fighter(0, TRUE);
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
    spec_abort();
    scratch.backup = body;
    bench_motion = motion;
    /* Every motor running: a held pose costs next to nothing. */
    sb_body_set_all_joint_states(&scratch.backup, SB_CONTRACT);
    next_frame();
    /* Physics over 60 frames for 1/s resolution, one articulated warrior. */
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
            draw_fighter(0, TRUE);
            DMA_clearQueue();
            worst_scanline = 0;
            draw_fighter(0, TRUE);
            DMA_clearQueue();
            count_scanlines();
            scan_bench[v] = worst_scanline;
        }
        snap_framing = FALSE;
        cam_yaw = cam_yaw_t = cam_presets[1].yaw;
        cam_pitch = cam_pitch_t = cam_presets[1].pitch;
        worst_scanline = scan_bench[1];
        draw_fighter(0, TRUE);
        DMA_clearQueue();
    }
}

/* ------------------------------------------------------------------ */
/* Balls                                                              */
/* ------------------------------------------------------------------ */


/* Quarter-pixel base times camera zoom and depth factor (both 8.8),
 * rounded to the nearest available sphere in the 5..32 px set. */
static u8 desired_dia(u16 quarter_px, s16 z)
{
    s16 factor = (s16)(256 + (z >> 3));
    s32 dia;
    if (factor < 230) factor = 230;
    if (factor > 282) factor = 282;
    /* Quarter-pixel input preserves the waist's 18.75 px diameter
     * until the final depth and zoom rounding. */
    dia = (m16((s16)(m16(quarter_px, cam_scale) >> 6), factor) + 2048) >> 12;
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
    const sb_point *pel = &view_points[SB_PELVIS];
    const sb_point *che = &view_points[SB_CHEST];
    const sb_point *rs = &view_points[SB_R_SHOULDER];
    const sb_point *ls = &view_points[SB_L_SHOULDER];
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
    if (toward < -20)
        return 255; /* back half of the head to camera */
    if (screen < -70) return 0;
    if (screen > 70) return 2;
    return 1;
}

/* Sprite placement per ball diameter 5..32: container offset from
 * the ball center (half diameter plus container pad) and the size
 * byte, filled once at boot. */
static s16 dia_off[BALL_DIA_MAX - BALL_DIA_MIN + 1];
static u16 dia_size[BALL_DIA_MAX - BALL_DIA_MIN + 1];
/* The same per diameter with both shades' tiles, one entry per ball. */
static struct { s16 off; u16 size, tile, dark; } ball_look[BALL_DIA_MAX + 1];

static void init_dia_tables(void)
{
    u16 d;
    for (d = BALL_DIA_MIN; d <= BALL_DIA_MAX; d++)
    {
        u16 px = ball_container_px[d - BALL_DIA_MIN];
        dia_off[d - BALL_DIA_MIN] = (d >> 1) + ((px - d) >> 1);
        dia_size[d - BALL_DIA_MIN] = SPRITE_SIZE(px >> 3, px >> 3) << 8;
        ball_look[d].off = 0x80 - dia_off[d - BALL_DIA_MIN];
        ball_look[d].size = dia_size[d - BALL_DIA_MIN];
        ball_look[d].tile = BALL_TILE + sphere_tile[d - BALL_DIA_MIN];
        ball_look[d].dark = BALL_TILE + sphere_tile_dark[d - BALL_DIA_MIN];
    }
}

/* Stable slots for spheres, eyes and contact shadow. */
#define NSLOT (DRAW_COUNT + 3 + SB_HIT_MAX)
#define SLOT_TARGET (DRAW_COUNT + 2)
#define SLOT_EYES DRAW_COUNT
#define SLOT_SHADOW (DRAW_COUNT + 1)
#define SLOT_HIT0 (DRAW_COUNT + 3)
static VDPSprite slot_spr[NSLOT];
static s16 slot_z[NSLOT + 1];

static void set_slot(s16 k, s16 x, s16 y, s16 z, s16 off, u16 size,
                     u16 attr)
{
    VDPSprite *sp = &slot_spr[k];
    slot_z[k] = z;
    sp->y = y - off + 0x80;
    sp->size_link = size;
    sp->attribut = attr;
    sp->x = x - off + 0x80;
}

/* Eyes use three facing variants and three sprite sizes. */
static void add_eyes(u8 variant)
{
    static const u16 *eyes_tables[3] = {
        eyes_l_tile, eyes_c_tile, eyes_r_tile
    };
    u8 b = detail_bucket(desired_dia(2*draw_defs[0].dia, proj_z[SB_HEAD]));
    u16 px = (b == 0) ? 16 : (b == 1) ? 24 : 32;
    set_slot(SLOT_EYES, proj_x[SB_HEAD], proj_y[SB_HEAD], proj_z[SB_HEAD] + 3,
             px >> 1, SPRITE_SIZE(px >> 3, px >> 3) << 8,
             TILE_ATTR_FULL(PAL1, FALSE, FALSE, FALSE, BALL_TILE + eyes_tables[variant][b]));
}

/* Select the nearest 15-degree axis. A mirrored sprite covers the
 * opposite slope. Avoid spending scanline width on foreshortened bones. */
static void add_capsule(s16 d, const draw_def *def)
{
    s16 a = def->a, b = def->b;
    s16 dx = proj_x[b]-proj_x[a], dy = proj_y[b]-proj_y[a];
    bool flip = (dx < 0) != (dy < 0);
    s16 x = dx < 0 ? -dx : dx, y = dy < 0 ? -dy : dy;
    s16 k, len;
    if (x < CAPSULE_TABLE && y < CAPSULE_TABLE)
    {
        /* Same rules as below, precomputed in ROM (tools/gen_tables.py). */
        k = capsule_k[(x << 6) | y];
        len = capsule_len[(x << 6) | y];
    }
    else
    {
        s16 major = x > y ? x : y, minor = x > y ? y : x;
        u16 angle = minor*100 < major*13 ? 0 : minor*100 < major*41 ? 1 :
                    minor*100 < major*77 ? 2 : 3;
        len = major + ((3*minor) >> 3);
        /* Capsule width follows screen length, so wide zoom limbs
         * thin with the balls instead of staying 10 px fat or
         * vanishing under the old 11 px cull. */
        u16 group = len < 8 ? 0 : len < 11 ? 1 : len < 15 ? 2 :
                    len < 20 ? 3 : len < 27 ? 4 : 5;
        k = group * 7 + (x > y ? angle : 6-angle);
    }
    u16 w = capsule_w[k], h = capsule_h[k];
    if (len < 5) { slot_z[d] = -32768; return; }
    s16 z = proj_z[a] < proj_z[b] ? proj_z[a] : proj_z[b];
    set_slot(d, proj_x[a] + dx/2 - 4*w, proj_y[a] + dy/2 - 4*h, z-1,
             0, SPRITE_SIZE(w,h) << 8,
             TILE_ATTR_FULL(def->pal, FALSE, FALSE, flip, BALL_TILE + capsule_tile[k]));
}

#include "duel_draw.h"
#ifdef SB_ARCADE
#include "arcade.h"
static void arc_project(void);
static u8 arc_eyes(void);
#else
#define arc_project()
#define arc_eyes() 0
#endif

/* The rope is a chain of 8x8 sprites after everything else in the table,
 * so it follows the ball every frame, and on a full row it is what the
 * VDP drops. One of three tiles is chosen by slope. */
#define ROPE_MAX 24
static u16 add_rope(VDPSprite **last, u16 n)
{
    VDPSprite *sp = *last;
    screen_pt a = project(ROPE_X, ROPE_Y+ROPE_LENGTH, 0);
    s16 dx = ball_x - a.x, dy = ball_y - a.y;
    u16 ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    u16 k = ((ax > ay ? ax : ay) + 7) >> 3;
    u16 attr = TILE_ATTR_FULL(PAL0, FALSE, FALSE, (dx < 0) != (dy < 0),
                              ROPE_TILE + (ay > 2*ax ? 0 : ax > 2*ay ? 2 : 1));
    s32 x, y, ix, iy;
    if (!k) return n;
    if (k > ROPE_MAX) k = ROPE_MAX;
    ix = (s32)divs((s32)dx << 8, k) << 8;
    iy = (s32)divs((s32)dy << 8, k) << 8;
    x = ((s32)(a.x + 0x80 - 4) << 16) + (ix >> 1);
    y = ((s32)(a.y + 0x80 - 4) << 16) + (iy >> 1);
    for (; k; k--, x += ix, y += iy)
    {
        s16 px = x >> 16, py = y >> 16;
        if (px <= 0x78 || px >= 0x80 + 320 || py < 0x80 + LINE_Y0*8 || py >= 0x80 + 224) continue;
        sp++;
        sp->y = py;
        sp->size_link = ++n;
        sp->attribut = attr;
        sp->x = px;
    }
    *last = sp;
    return n;
}

/* Build a complete, independently linked hardware sprite table. */
static u16 build_sat(VDPSprite *spr, u16 sel_joint, bool ring_on)
{
    /* Slot numbers doubled, near first, after a sentinel that is nearer
     * than everything. */
    static s16 order[NSLOT + 1], zoomed[DRAW_COUNT], zoom_done;
    static bool order_init;
    #define SLOT_Z(o) (*(s16 *)((u8 *)slot_z + (o)))
    u16 n;
    s16 d, i;
    u8 eyes;
    s16 last_scale = cam_scale;
    const bool fight = FIGHT;
    /* Replay framing eases at half rate; projection still runs
     * every refresh so the warrior interpolates at 60. */
    static u8 replay_frame;
    if (arcade) { arc_project(); last_scale = cam_scale; }
    else compute_proj(!replaying || ((replay_frame++ & 1) == 0));
    if (last_scale - cam_scale > 5) compute_proj(FALSE);
    /* desired_dia() for every ball, with its zoom half kept while the
     * zoom stands still and 4 more fraction bits, so the result is the
     * high word of the product. */
    if (zoom_done != cam_scale)
    {
        zoom_done = cam_scale;
        for (d = 0; d < DRAW_COUNT; d++)
            zoomed[d] = (m16(draw_defs[d].a == SB_LUMBAR ? (3*draw_defs[d].dia)/2 :
                             2*draw_defs[d].dia, cam_scale) >> 6) << 4;
    }
    {
        const draw_def *def = draw_defs;
        VDPSprite *sp = slot_spr;
        s16 *slot = slot_z;
        for (d = 0; d < (s16)DRAW_COUNT; d++, def++, sp++, slot++)
        {
            s16 a = def->a, z, factor, dia;
            /* Parts that the ones round them hide, see bot_make_parts. */
            if (fight && (a == SB_NECK || (a != def->b && (a == SB_R_SHOULDER || a == SB_L_SHOULDER))))
            {
                *slot = -32768;
                continue;
            }
            if (a != def->b)
            {
                add_capsule(d, def);
                continue;
            }
            z = proj_z[a];
            if (a == SB_NECK && z > proj_z[SB_HEAD] - 8) z = proj_z[SB_HEAD] - 8;
            factor = 256 + (z >> 3);
            if (factor < 230) factor = 230;
            if (factor > 282) factor = 282;
            dia = (m16(zoomed[d], factor) + 32768) >> 16;
            if (dia < BALL_DIA_MIN) dia = BALL_DIA_MIN;
            if (dia > BALL_DIA_MAX) dia = BALL_DIA_MAX;
            if (fight) dia = SNUG(dia);
            *slot = z;
            sp->y = proj_y[a] + ball_look[dia].off;
            sp->size_link = ball_look[dia].size;
            /* In a fight the dark golds are the bot's greens. */
            sp->attribut = (z < FAR_Z && !(fight && def->pal == PAL3) ? ball_look[dia].dark : ball_look[dia].tile) +
                           ((u16)def->pal << TILE_ATTR_PALETTE_SFT);
            sp->x = proj_x[a] + ball_look[dia].off;
        }
    }
    /* Sort the ball with the warrior. Cull
     * before writing the hardware coordinates to avoid wrapping. */
    slot_z[SLOT_TARGET] = -32768;
    if (PROPS && (mode == MODE_LEGACY || mode == MODE_ROPE || mode == MODE_SOCCER)
        && ball_x > -16 && ball_x < 336 && ball_y > -16 && ball_y < 240)
    {
        u8 dia = desired_dia(mode == MODE_SOCCER ? 96 : 128, ball_z);
        u16 k = dia - BALL_DIA_MIN;
        bool soccer = mode == MODE_SOCCER;
        u16 tile = soccer ? football_tile[k] : sphere_tile[k];
        set_slot(SLOT_TARGET, ball_x, ball_y, ball_z, dia_off[k], dia_size[k],
                 TILE_ATTR_FULL((soccer ? PAL2 : PAL3), FALSE, FALSE, FALSE, BALL_TILE + tile));
    }
    /* Eyes show facing. */
    eyes = arcade ? arc_eyes() : eyes_variant();
    add_eyes(eyes == 255 ? 1 : eyes);
    /* The smallest visor sprite is 16 px; on a wide-zoom head
     * under 12 px it would swallow the skull. */
    if (eyes == 255 ||
        desired_dia(2*draw_defs[0].dia, proj_z[SB_HEAD]) < 12)
        slot_z[SLOT_EYES] = -32768;
    /* Contact shadow: one sprite, 32x16 at normal pelvis height,
     * 16x8 when airborne high (jump apex pelvis about 1.09 in
     * guard units, suplex crouch lower). Sorts behind every ball
     * (z very far), drawn over the floor only. */
    {
        VDPSprite *sp = &slot_spr[SLOT_SHADOW];
        bool big = shadow_h < 300 && cam_scale >= 140;
        /* In a fight a body on the floor covers its shadow, and the line
         * needs the room. */
        slot_z[SLOT_SHADOW] = shadow_y >= 232 || shadow_y < -8 || (fight && shadow_h < 90) ? -32768 : -30000;
        sp->y = shadow_y - (big ? 8 : 4) + 0x80;
        sp->size_link = (big ? SPRITE_SIZE(4, 2) : SPRITE_SIZE(2, 1)) << 8;
        sp->attribut = TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
            SHADOW_TILE + (big ? 0 : SHADOW16_TILE - SHADOW32_TILE));
        sp->x = shadow_x - (big ? 16 : 8) + 0x80;
    }

    /* Red X markers on predicted collisions, predicted frames
     * only, the set snapshotted for the frame on screen,
     * frontmost so the spot reads over the warrior. */
    for (i = 0; i < SB_HIT_MAX; i++)
    {
        slot_z[SLOT_HIT0 + i] = -32768;
        if (!pv_show || title || in_playback ||
            i >= hit_count[pred_frame_now - 1]) continue;
        {
            const sb_hit *mark = &hit_markers[pred_frame_now - 1][i];
            screen_pt mp = project(mark->x, mark->y, mark->z);
            if (mp.x < -8 || mp.x > 328 || mp.y < -8 || mp.y > 232)
                continue;
            set_slot(SLOT_HIT0 + i, mp.x, mp.y, 30000 - i, 8,
                     SPRITE_SIZE(2, 2) << 8,
                     TILE_ATTR_FULL(PAL1, TRUE, FALSE, FALSE,
                                    MARKER_TILE));
        }
    }
    /* Depth sort, near first, over the previous frame's order. */
    if (!order_init)
    {
        for (i = 0; i < NSLOT; i++) order[i + 1] = 2*i;
        order[0] = 2*NSLOT;
        slot_z[NSLOT] = 32767;
        order_init = TRUE;
    }
    for (i = 2; i <= (s16)NSLOT; i++)
    {
        s16 *at = order + i, o = *at, tz = SLOT_Z(o);
        for (; SLOT_Z(at[-1]) < tz; at--) *at = at[-1];
        *at = o;
    }

    /* Sprite 0: selection ring over the ball, ball stays readable. */
    {
        s16 rx = -32, ry = -32;
        u8 ring_dia = 32;
        if (ring_on)
        {
            u16 pt = joint_ring_point[sel_joint];
            u8 dia = desired_dia(2*joint_ring_dia[sel_joint], proj_z[pt]);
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
    if (fight && bot_z > proj_z[SB_PELVIS]) spr = bot_sprites(spr, &n);
    for (i = 0; i < NSLOT; i++)
    {
        s16 o = order[i + 1];
        if (SLOT_Z(o) == -32768) break;     /* the rest is hidden */
        *++spr = *(VDPSprite *)((u8 *)slot_spr + 4*o);
        spr->link = ++n;
    }
    if (fight)
    {
        bool big = bot_h < 300 && cam_scale >= 140;
        if (bot_z <= proj_z[SB_PELVIS]) spr = bot_sprites(spr, &n);
        if (bot_h >= 90 && bot_foot_y > -8 && bot_foot_y < 232 && bot_foot_x > -16 && bot_foot_x < 336)
            *++spr = (VDPSprite){ .y = bot_foot_y - (big ? 8 : 4) + 0x80,
                .size = big ? SPRITE_SIZE(4, 2) : SPRITE_SIZE(2, 1), .link = ++n,
                .x = bot_foot_x - (big ? 16 : 8) + 0x80,
                .attribut = SHADOW_TILE + (big ? 0 : SHADOW16_TILE - SHADOW32_TILE) };
    }
    if (PROPS && mode == MODE_ROPE) n = add_rope(&spr, n);
    /* Light of the sun on the lake. It stays under the sun, the lake
     * does not. */
    i = ((SUN_X - 16 + 32 + cam_presets[1].yaw - cam_yaw) & YAW_MASK) - 32;
    if (i < 320)
    {
        *++spr = (VDPSprite){ .y = 136 + 0x80, .size = SPRITE_SIZE(4, 2), .link = ++n, .x = i + 0x80,
                              .attribut = SHADOW_TILE + GLINT_TILE - SHADOW32_TILE };
    }
    spr->link = 0;
    return n;
}

static void draw_fighter(u16 sel_joint, bool ring_on)
{
    bot_follow();
    sprite_count = build_sat(vdpSpriteCache, sel_joint, ring_on);
    VDP_updateSprites(sprite_count, DMA_QUEUE);
    frames_drawn++;
}

/* The long movie may already be downsampled. Keep all five local
 * endpoints so even late turns get an exact midpoint and landing. */
static void sample_turn(u16 index)
{
    const sb_target_key *a = &scratch.live.ball[index / TURN_SAMPLES_PER_STEP];
    sample_ball(a, a+1, (index % TURN_SAMPLES_PER_STEP + 1)*256 / TURN_SAMPLES_PER_STEP);
    replay_turn_sample(scratch.live.pose, index, display.live, 0);
    view_points = display.live;
    if (mode == MODE_FIGHT)
        bot_view(&scratch.live.bot[index / TURN_SAMPLES_PER_STEP],
                 &scratch.live.bot[index / TURN_SAMPLES_PER_STEP + 1],
                 (index % TURN_SAMPLES_PER_STEP + 1)*256 / TURN_SAMPLES_PER_STEP);
}

/* Between turns. */
static void bot_rest(void)
{
    if (mode != MODE_FIGHT) return;
    replay_capture(&bot_pose, &bot);
    bot_view(&bot_pose, &bot_pose, 0);
    bot_look_id++;
}

/* Slow replay, see resim.h: keeps the bot's last two poses as it
 * does the warrior's. */
static void resim_step(sb_body *b, sb_box_motion *m, sb_target *t, u8 mass)
{
    if (mode == MODE_FIGHT) replay_capture(&resim_bot[0], &bot);
    world_step(b, m, t, mass, &bot, &bot_motion, &duel);
    if (mode == MODE_FIGHT) replay_capture(&resim_bot[1], &bot);
}

static void bot_slow(u32 tick)
{
    if (!resim.done) bot_rest();
    else if (mode == MODE_FIGHT)
    {
        u32 w = tick - ((u32)(resim.done - 1) << 8);
        bot_view(&resim_bot[0], &resim_bot[1], w > 256 ? 256 : (s16)w);
    }
}

/* Simulate one chunk of at most TURN_STEPS and keep its step poses.
 * A run of any length plays as consecutive chunks. Playback draws each
 * sample live (display_turn), so the sprite tables are built while the
 * turn plays instead of in the pause before it. */
static void chunk_steps(u16 chunk)
{
    u16 i;
    scratch.live.ball[0] = ball_view;
    replay_capture(&scratch.live.pose[0], &body);
    if (mode == MODE_FIGHT) replay_capture(&scratch.live.bot[0], &bot);
    for (i = 1; i <= chunk; i++)
    {
        world_step(&body, &motion, &ball, mass10, &bot, &bot_motion, &duel);
        capture_step();
        scratch.live.ball[i] = ball_view;
        replay_capture(&scratch.live.pose[i], &body);
        if (mode == MODE_FIGHT) replay_capture(&scratch.live.bot[i], &bot);
    }
}

#ifdef SB_SPEC_CHECK
/* Test build: every turn taken from the background run is computed again
 * the normal way from the same start, and everything a turn writes is
 * compared. */
static sb_body ck_body; static sb_box_motion ck_motion; static sb_target ck_ball;
static sb_target_key ck_view, ck_track[REPLAY_INTERVALS + 1];
static sb_replay ck_movie; static u8 ck_cues[sizeof cues];
static u32 turn_hash(void)
{
    u32 h = spec_state_hash(&body, &motion, &ball, 0);
    h = spec_mix(h, &ball_view, sizeof ball_view);
    h = spec_mix(h, &scratch.live, sizeof scratch.live);
    h = spec_mix(h, &movie, sizeof movie);
    h = spec_mix(h, track, sizeof track);
    return spec_mix(h, cues, sizeof cues);
}
#endif

static void prepare_chunk(u16 chunk)
{
#ifdef SB_PROF
    u32 t0 = prof_now(), t1;
#endif
    PROF_GATE(1);
#ifdef SB_SPEC_CHECK
    ck_body = body; ck_motion = motion; ck_ball = ball; ck_view = ball_view;
    ck_movie = movie; memcpy(ck_track, track, sizeof track);
    memcpy(ck_cues, cues, sizeof cues);
#endif
    if (chunk == TURN_STEPS && spec_take())
    {
#ifdef SB_PROF
        prof_d.spec_hit_lines += prof_now() - t0;
#endif
#ifdef SB_SPEC_CHECK
        {
            u32 h = turn_hash();
            body = ck_body; motion = ck_motion; ball = ck_ball; ball_view = ck_view;
            movie = ck_movie; memcpy(track, ck_track, sizeof track);
            memcpy(cues, ck_cues, sizeof cues);
            chunk_steps(chunk);
            prof_d.check_n++;
            if (h != turn_hash()) prof_d.check_bad++;
        }
#endif
    }
    else
        chunk_steps(chunk);
#ifdef SB_PROF
    t1 = prof_now();
    prof_last_phys = t1 - t0;
    prof_d.phys_lines += t1 - t0;
    prof_d.chunk_lines += t1 - t0;
    if (t1 - t0 > prof_d.chunk_max) prof_d.chunk_max = t1 - t0;
    prof_d.steps += chunk;
    prof_d.chunks++;
#endif
    PROF_GATE(0);
    view_points = body.points;
}


#if defined(SB_PROF) && !defined(SB_SPEC_CHECK)
/* Fixed workload for before/after timing: on the first turn, four
 * 5-step chunks from the same state with every joint contracted, then
 * extended, alternately. Everything a chunk touches is put back. */
static sb_body pb_body; static sb_box_motion pb_motion; static sb_target pb_ball;
static sb_target_key pb_view; static sb_replay pb_movie; static floor_grid pb_grid;
static void prof_bench(u16 sel)
{
    static bool done;
    u16 r;
    s16 sq = cam_scale_q, cx = cam_cx, cy = cam_cy;
    if (done) return;
    done = TRUE;
    pb_body = body; pb_motion = motion; pb_ball = ball; pb_view = ball_view;
    pb_movie = movie; pb_grid = grid;
    for (r = 0; r < 4; r++)
    {
        sb_body_set_all_joint_states(&body, (r & 1) ? SB_EXTEND : SB_CONTRACT);
        sb_boxes_forget();
        prepare_chunk(TURN_STEPS);
        prof_d.bench_phys += prof_last_phys;
        prof_d.bench_sat += prof_last_sat;
        prof_d.bench_total += prof_last_phys + prof_last_sat;
        body = pb_body; motion = pb_motion; ball = pb_ball; ball_view = pb_view;
        movie = pb_movie; grid = pb_grid;
        cam_scale_q = sq; cam_scale = sq >> 4; cam_cx = cx; cam_cy = cy;
        view_points = body.points;
    }
    prof_d.chunks = prof_d.steps = prof_d.phys_lines = prof_d.sat_lines = 0;
    prof_d.chunk_lines = prof_d.chunk_max = 0;
}
#endif

static void display_turn(u16 index, u16 sel)
{
    sample_turn(index);
    draw_fighter(sel, FALSE);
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

/* Text for HUD rows 0..5 straight into the BG_A map row (columns
 * 1..38, padded with spaces) through the DMA queue: font tiles,
 * high priority, as SGDK text. Palette picks the text color via
 * palette index 15. VDP_drawTextFill cost about a tenth of a
 * frame per line, this is a few scanlines. */
/* Logical rows 3 and 4 hold controls and objectives, 5 holds the forecast. */
static const u8 hud_y[] = {0, 1, 2, 26, 27, 25};
static u16 hud_rows[6][38];
static bool measures_stale;       /* row 2 was cleared */
static const char *goal_shown;   /* text of row 4 when it is the goal */
static void hud_text_pal(u16 row, const char *t, u16 pal)
{
    u16 *m = hud_rows[row], i;
    if (row == 4) goal_shown = NULL;
    for (i = 0; i < 38; i++)
        m[i] = TILE_ATTR_FULL(pal, TRUE, FALSE, FALSE,
                              TILE_FONT_INDEX + ((*t ? *t++ : ' ') - 32));
    DMA_queueDma(DMA_VRAM, m, VDP_getPlaneAddress(BG_A, 1, hud_y[row]), 38, 2);
}
static void hud_text(u16 row, const char *t)
{
    hud_text_pal(row, t, PAL0);
}
/* Horizontal displacement from the guard pelvis, independent of yaw.
 * Q8 lengths, integer square root. Cached replay uses the same units. */
static u16 ground_distance(s16 x, s16 z)
{
    u32 n = (u32)m16(x,x) + (u32)m16(z,z);
    u32 root = 0, bit = 1UL << 30;
    while (bit)
    {
        if (n >= root + bit)
        {
            n -= root + bit;
            root = (root >> 1) + bit;
        }
        else root >>= 1;
        bit >>= 2;
    }
    return (u16)root;
}

static char *put_metres(char *p, u16 value)
{
    u32 cm = ((u32)value * 100 + 128) >> 8;
    u16 fraction = modu(cm, 100);
    p = put_u(p, divu(cm, 100));
    *p++ = '.';
    *p++ = '0' + fraction / 10;
    *p++ = '0' + fraction % 10;
    *p++ = 'M';
    return p;
}

/* Preview workflow line, with the frame indicator n/4 and the
 * marker count of the frame on screen. Full shows computing until
 * the cached frames are ready, then the approve and edit keys. */
static void draw_prediction_hud(bool active)
{
    static u16 visible;   /* 0 blank, 1 single, 2 full computing, 3 full */
    static u16 visible_hits, visible_frame;
    char buf[40];
    char *end;
    u16 hits = hit_ready && pred_frame_now ?
               hit_count[pred_frame_now - 1] : 0;
    u16 show = !active || debug_hud ? 0 :
               pred_mode == PRED_SINGLE ? 1 :
               prediction_steps < TURN_STEPS ? 2 : 3;
    if (visible == show && visible_hits == hits &&
        visible_frame == pred_hud_frame) return;
    visible = show;
    visible_hits = hits;
    visible_frame = pred_hud_frame;
    if (show == 1)
    {
        end = put_s(buf, "PRED SINGLE");
        if (pred_hud_frame)
        {
            end = put_s(end, " ");
            *end++ = '0' + pred_hud_frame;
            end = put_s(end, "/4");
        }
        end = put_s(end, " A+B FULL");
    }
    else if (show == 2)
        end = put_s(buf, "PRED FULL ... A+B EDIT");
    else if (show == 3)
    {
        end = put_s(buf, "PRED FULL ");
        *end++ = '0' + pred_hud_frame;
        end = put_s(end, "/4 OK A+B EDIT");
    }
    else
    {
        if (!title) hud_text(5, "");
        return;
    }
    if (hits)
    {
        end = put_s(end, " HIT X");
        *end++ = '0' + hits;
    }
    *end = 0;
    hud_text_pal(5, buf, show == 1 ? PAL2 : show == 2 ? PAL3 : PAL1);
}

static void draw_measures(bool prompt)
{
    static u32 shown[3];
    const sb_point *p = floor_pelvis();
    s16 x = fx8(p->x) - movie.pose[0].xyz[SB_PELVIS][0];
    s16 z = fx8(p->z) - movie.pose[0].xyz[SB_PELVIS][2];
    u32 now[3] = { ((u32)(u16)x << 16) | (u16)z,
                   ((u32)ball_view.damage << 16) | (u16)fx8(p->y),
                   ((u32)slot << 16) | (editing << 8) | mode };
    if (FIGHT)
    {
        now[0] = ((u32)(u16)ball_view.xyz[0] << 16) | (u16)ball_view.xyz[1];
        now[1] = (u32)ball_view.damage << 16;
    }
    /* Formatting costs about 17 scanlines, so only when a value moved. */
    if (measures_stale || now[0] != shown[0] || now[1] != shown[1] ||
        now[2] != shown[2])
    {
        char buf[64];
        char *end = buf;
        if (FIGHT)
        {
            u16 over = ball_view.xyz[1] & 15, from = ball_view.xyz[1] >> 4;
            end = put_u(put_s(end, "YOU "), ball_view.xyz[0] & 15);
            end = put_u(put_s(end, "  CPU "), ball_view.xyz[0] >> 4);
            if (over)
                end = put_s(end, over == DUEL_YOU ? "  YOU WIN THE ROUND" :
                                 over == DUEL_CPU ? "  CPU WINS THE ROUND" : "  DRAW");
            else if (from)
                end = put_u(put_s(end, from == DUEL_YOU ? "  YOU HIT " : "  CPU HITS "), ball_view.damage);
        }
        else
        {
            end = put_metres(put_s(end, "D "), ground_distance(x,z));
            end = put_metres(put_s(end, " H "), p->y < 0 ? 0 : fx8(p->y));
        }
        if (FIGHT) ;
        else if (mode == MODE_JUMP || mode == MODE_STRIDE)
            end = put_metres(put_s(end, " BEST "), ball_view.damage);
        else if (mode != MODE_FREE)
            end = put_u(put_s(end, mode == MODE_LEGACY ? " DMG " : " FORCE "), ball_view.damage);
        end = put_s(end, " C");
        *end++ = '1' + slot;
        if (editing) end = put_s(end, " REC");
        *end = 0;
        hud_text(2, buf);
        memcpy(shown, now, sizeof now);
        measures_stale = FALSE;
    }
    if (!prompt && !sequence_menu && !replaying && !editing && !combo_notice)
    {
        const char *msg = goals[mode];
        if (ball_view.result == CLEARED) msg = FIGHT ? "YOU WIN THE FIGHT   ABC/Y MENU" :
            "GOAL CLEARED  ABC/Y FOR NEW SEQUENCE";
        if (ball_view.result == MISSED) msg = FIGHT ? "CPU WINS THE FIGHT   ABC/Y MENU" : mode == MODE_STRIDE ?
            "ABOVE 1M   ABC/Y TO UNDO" : "WIDE OR HIGH   ABC/Y TO UNDO";
        if (goal_shown != msg)
        {
            hud_text_pal(4, msg, ball_view.result == CLEARED ? PAL1 : PAL2);
            goal_shown = msg;
        }
    }
}

static void draw_run_prompt(u16 amount, u16 max)
{
    static char buf[48] __attribute__((aligned(2)));
    char *end = put_u(put_s(buf, "RUN "), amount);
    end = put_s(end, amount == 1 ? " STEP" : " STEPS");
    *end = 0;
    hud_text(0, buf);
    hud_text(3, "UP/DN +1 TO 10, THEN +10");
    end = put_u(put_s(buf, "0 CANCEL  MAX "), max);
    end = put_s(end, "  RELEASE START");
    *end = 0;
    hud_text(4, buf);
}

static void draw_run_progress(u16 done, u16 total)
{
    static char buf[32] __attribute__((aligned(2)));
    run_progress_text(buf, done, total);
    hud_text(3, buf);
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

/* Player HUD shows turn, mode, selected joint, measurements and
 * footer controls. The debug HUD uses row 0 for the
 * live profile, row 2 counters and clocks, rows 26-27 bench
 * rates and scan bench, as v10-v12. */
static void draw_hud_line(u16 line, u16 sel_joint, u16 turn)
{
    static char buf[80] __attribute__((aligned(2)));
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
            p = put_u(put_s(p, " fl"), floor_rate);
        }
        else
        {
            p = put_u(put_s(p, "TURN "), turn);
            p = put_s(p, replaying ? (replay_slow ? "  REPLAY SLOW  " : "  REPLAY NORMAL  ") : in_playback ? "  PLAYING  " : "  PLAN  ");
            p = put_s(p, modes[mode]);
            p = put_s(p, cam_manual ? " CAM MAN" : " CAM AUTO");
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
            static char tail[24] __attribute__((aligned(2)));
            sprintf(buf, "%s", joint_name[sel_joint]);
            /* Uppercase joint name for the player HUD. */
            for (p = buf; *p; p++)
                if (*p >= 'a' && *p <= 'z') *p -= 32;
            sprintf(tail, "%s %s", state_icon[st], state_name[st]);
            for (p = tail; *p; p++)
                if (*p >= 'a' && *p <= 'z') *p -= 32;
            hud_text_tail(1, buf, 16, tail, state_pal[st]);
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
            hud_text(3, buf);
            sprintf(buf, "sc%u/%u/%u/%u sp%u z%u%% ud lr A/B/C",
                    scan_bench[0], scan_bench[1], scan_bench[2],
                    scan_bench[3], sprite_count, (cam_scale * 100) >> 8);
            hud_text(4, buf);
        }
        else
        {
            VDP_setTextPalette(PAL0);
            hud_text(3, "START STEP   HOLD RUN   ABC/Y MENU");
            hud_text(4, "");
        }
        break;
    }
}

/* One aligned word row for both the ABC panel and the joint list.
 * No stack string copies or transient buffers passed to DMA. */
static u16 panel[16] __attribute__((aligned(2)));
static void panel_row(u16 y, const char *name, u16 pal, bool cursor, int state)
{
    u16 i;
    u16 width = sequence_menu ? 16 : 10, text = 0;
    for (i = 0; i < width; ++i)
    {
        char c = ' ';
        u16 color = pal;
        if (!i) c = cursor ? '>' : ' ';
        else if (state >= 0 && i == 9)
        {
            c = state_icon[state][0];
            color = state_pal[state];
        }
        else if (*name)
        {
            c = *name++;
            if (c >= 'a' && c <= 'z') c -= 32;
        }
        if (c != ' ') text |= 1 << i;
        panel[i] = TILE_ATTR_FULL(color, TRUE, FALSE, FALSE, TILE_FONT_INDEX + (c - 32));
    }
    list_text[y - LIST_ROW0] = text;
    list_changed = TRUE;
    VDP_setTileMapDataRow(BG_A, panel, y, 0, width, CPU);
}

static void draw_joint_row(u16 j, u16 sel_joint)
{
    u16 row = joint_row(j);
    u16 y = LIST_ROW0 + 1 + row + (row >= LOWER_ROW) + (row >= EXTRA_ROW);
    static const char *const short_name[SB_JOINT_COUNT] = {
        "NECK", "ABS", "PEC R", "SHLDR R", "ELBOW R", "WRIST R",
        "PEC L", "SHLDR L", "ELBOW L", "WRIST L", "GLUTE R",
        "HIP R", "KNEE R", "ANKLE R", "GLUTE L", "HIP L", "KNEE L", "ANKLE L"
    };
    panel_row(y, short_name[j], j == sel_joint ? PAL0 : PAL3,
              j == sel_joint, body.joints[j].state);
}

static void draw_joint_list(u16 sel_joint)
{
    u16 j;
    panel_row(LIST_ROW0, "TOP B+LR", PAL2, FALSE, -1);
    panel_row(LIST_ROW0+1+LOWER_ROW, "LOW B+LR", PAL2, FALSE, -1);
    panel_row(LIST_ROW0+2+EXTRA_ROW, "EXT B+LR", PAL2, FALSE, -1);
    for (j = 0; j < SB_JOINT_COUNT; j++) draw_joint_row(j, sel_joint);
}

/* Presets store simultaneous joint commands, independent of pose. */
static void combo_action(u16 key, u16 sel)
{
    static char label[48] __attribute__((aligned(2)));
    const char *status = "EMPTY";
    if (key & BUTTON_DOWN)
    {
        /* Prefer an unused slot. Never overwrite until an explicit save. */
        for (u16 n = 0; n < COMBO_COUNT; ++n)
        {
            u16 candidate = (slot + n) % COMBO_COUNT;
            if (!combos[candidate].mask) { slot = candidate; break; }
        }
        draft.mask = 0;
        editing = TRUE;
        status = "NEW - EDIT JOINTS THEN C+RIGHT";
    }
    else if (key & BUTTON_RIGHT)
    {
        if (editing && draft.mask)
        {
            combos[slot] = draft;
            editing = FALSE;
            SRAM_enable();
            status = combo_store(slot, &draft) ? "SAVED - C+UP TO DEPLOY" : "RAM ONLY";
            SRAM_disable();
        }
        else status = "NO EDITS";
    }
    else if (combos[slot].mask)
    {
        if (!combo_apply(&combos[slot], &sequence, &body)) status = "RECORDING FULL";
        else
        {
            editing = (key & BUTTON_LEFT) != 0;
            if (editing) draft = combos[slot];
            status = editing ? "EDIT - C+RIGHT TO SAVE" : "APPLIED";
            draw_joint_list(sel);
            draw_hud_line(1, sel, 0);
        }
    }
    sprintf(label, "COMBO %u %s", (unsigned)slot+1, status);
    combo_notice = 100;
    hud_text(4, label);
    sound(SB_LAND);
}

static void draw_sequence_menu(void)
{
    static const char *const labels[] = {
        "FINISH & PLAY", "CONTINUE", "", "UNDO TURN", "NEW SEQUENCE"
    };
    static const char *const filled[] = {"COMBO 1", "COMBO 2", "COMBO 3", "COMBO 4"};
    static const char *const empty[] = {
        "COMBO 1 EMPTY", "COMBO 2 EMPTY", "COMBO 3 EMPTY", "COMBO 4 EMPTY"
    };
    u16 i, count = (at_end || movie.steps) ? 6 : 4;
    for (i = LIST_ROW0; i < LIST_END; ++i) panel_row(i, "", PAL0, FALSE, -1);
    panel_row(5, at_end ? "REPLAY" : "SEQUENCE", PAL2, FALSE, -1);
    if (at_end || !sequence.count || sequence.count >= SEQ_CAP-1)
        panel_row(7, at_end ? (saved ? "FINAL SAVED" : "RAM ONLY") :
                  !sequence.count ? "NO STEPS YET" : "RECORDING FULL", PAL0, FALSE, -1);
    for (i = 0; i < count; ++i)
    {
        const char *label = i == count-1 ? "MAIN MENU" : labels[i];
        if (i == 0 && at_end) label = "REPLAY AGAIN";
        if (i == 2) label = combos[slot].mask ? filled[slot] : empty[slot];
        panel_row(10+2*i, label, i == choice ? PAL1 : PAL0, i == choice, -1);
    }
    hud_text(3, "A SELECT   B BACK");
    hud_text(4, choice == count-1 ? "LEAVE AND DISCARD UNSAVED STEPS" :
                     choice == 2 ? "L/R SLOT" : choice == 3 ? "UNDO SEGMENT AND PENDING EDITS" :
                     choice == 0 && !at_end ? "SAVE FINAL AND PLAY" : "");
}

#define MENU_ITEMS (saved ? 9 : 8)
static u16 menu_sel;
static void draw_menu(void)
{
    static const char *item[9] = { "", "STATS", "BONES", "FREE CAM", "MUSIC",
                                   "POWER ", "GRAVITY ", "MASS ", "PLAY FINAL" };
    static char buf[20] __attribute__((aligned(2)));
    u16 i;
    if (film)
    {
        VDP_clearTileMapRect(BG_A, 27, MENU_ROW, 13, 9);
        return;
    }
    for (i = 0; i < MENU_ITEMS; i++)
    {
        char *p = put_s(buf, i == menu_sel ? ">" : " ");
        p = put_s(p, i == 0 ? modes[mode] : item[i]);
        if (i >= 5 && i <= 7)
        {
            p = put_u(p, 10 * (i == 5 ? power10 : i == 6 ? gravity10 : mass10));
            *p++ = '%';
        }
        if (i > 0 && i < 5)
        {
            while (p < buf + 10) *p++ = ' ';
            p = put_s(p, (i == 1 ? debug_hud : i == 2 ? show_bones :
                           i == 3 ? free_cam : !music_off) ? "ON" : "OFF");
        }
        *p = 0;
        VDP_setTextPalette(i == menu_sel ? PAL1 : PAL0);
        VDP_drawTextFill(buf, 27, MENU_ROW + i, 13);
    }
    VDP_setTextPalette(PAL0);
    if (!debug_hud)
    {
        VDP_setTextPalette(PAL2);
        VDP_drawTextFill(goals[mode], 1, 26, 38);
        VDP_setTextPalette(PAL0);
        VDP_drawTextFill(!menu_sel ? "LEFT/RIGHT MODE     A / START PLAY" :
                         menu_sel >= 5 && menu_sel <= 7 ? "LEFT/RIGHT  -/+10%" :
                         "A SELECT     START PLAY", 1, 27, 38);
    }
}

static void draw_hud(u16 sel_joint, u16 turn)
{
    goal_shown = NULL;
    measures_stale = TRUE;
    if (title)
    {
        u16 i, q;
        marks_off();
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
                        BACKDROP_VRAM(logo_letter_tiles[i][q])),
                    8 + i * 3 + (q & 1), q >> 1);
        VDP_drawTextFill("", 1, 3, 38);
        VDP_drawTextFill("", 1, 4, 38);
        VDP_drawTextFill("", 1, 26, 38);
        VDP_drawTextFill("", 1, 27, 38);
        if (debug_hud) draw_hud_line(5, sel_joint, turn);
        draw_menu();
        return;
    }
    VDP_clearTileMapRect(BG_A, 0, LIST_ROW0, 16, LIST_END-LIST_ROW0);
    VDP_drawTextFill("", 1, 3, 38);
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

#include "attract_poses.h"
#include "film.h"
/* One full turn of the camera per loop, slow round the kick (frame 76,
 * seen from the side) and fast behind. */
static u16 film_yaw(u16 f)
{
    u16 turn = divu((f + 180 - 76) * 1024UL, 180);
    return (960 + turn - (((s32)yaw_sin(turn) * 114) >> 14)) & YAW_MASK;
}

/* Frame f of the loop, two per step. */
static void show_film(u16 f)
{
    u16 a = f >> 1, i;
    s16 weight = (f & 1) << 7;
    for (i = 0; i < SB_POINT_COUNT; ++i)
    {
        sb_point *p = &body.points[i];
        const s16 *u = film_pose[a].xyz[i], *v = film_pose[a+1].xyz[i];
        p->x = replay_axis(u[0], v[0], weight);
        p->y = replay_axis(u[1], v[1], weight);
        p->z = replay_axis(u[2], v[2], weight);
    }
    for (i = 0; i < 3; i++)
        ball_view.xyz[i] = (film_ball[a][i] * (128 - (weight >> 1)) +
                            film_ball[a+1][i] * (weight >> 1)) >> 7;
    cam_yaw = cam_yaw_t = film_yaw(f);
}

/* Swap between the menu and the film. Both ways the camera goes on from
 * the angle it has, so the sky never jumps. */
static void film_set(bool on, u16 sel)
{
    u16 f = 0;
    film_wait = 0;
    film = on;
    if (on)
    {
        while (f < 2 * FILM_STEPS - 1 && ((film_yaw(f) - cam_yaw) & YAW_MASK) > 12) f++;
        film_start = (u16)vtimer - f;
        film_mode = mode;
        mode = MODE_ROPE;
        ball_view.result = 0;
    }
    else
    {
        mode = film_mode;
        orbit_base = cam_yaw - 2 * (u16)vtimer;
    }
    draw_hud(sel, 0);
}

/* Three 120-step takes, shown at half speed. The previous 30 Hz
 * throttle is gone. Interpolate the ROM keys at the display clock. */
static void show_attract(u16 tick)
{
    u16 clip = tick / 240, f = tick % 240;
    const sb_pose *a = &showcase[clip][f >> 2];
    const sb_pose *b = a + 1;
    s16 weight = (f & 3) << 6;
    u16 i;
    for (i = 0; i < SB_POINT_COUNT; ++i)
    {
        sb_point *p = &body.points[i];
        p->x = replay_axis(a->xyz[i][0], b->xyz[i][0], weight);
        p->y = replay_axis(a->xyz[i][1], b->xyz[i][1], weight);
        p->z = replay_axis(a->xyz[i][2], b->xyz[i][2], weight);
    }
}

/* Dark outline (entry 8 of every palette) round the SGDK font, so text
 * reads over the picture. */
static void outline_font(void)
{
    u32 *ink = line_pool, *out = line_pool + FONT_LEN * 8;
    u16 i;
    *(vu32 *)VDP_CTRL_PORT = VDP_READ_VRAM_ADDR(TILE_FONT);
    for (i = 0; i < FONT_LEN * 8; i++) ink[i] = *(vu32 *)VDP_DATA_PORT;
    for (i = 0; i < FONT_LEN * 8; i++)
    {
        u32 m = ink[i], near;
        if (i & 7) m |= ink[i - 1];
        if ((i & 7) < 7) m |= ink[i + 1];
        near = m | m << 4 | m >> 4;
        out[i & 7] = ink[i] | (~ink[i] & near & 0x88888888);
        if ((i & 7) == 7) VDP_loadTileData(out, TILE_FONT_INDEX + (i >> 3), 1, CPU);
    }
}

#ifdef SB_ARCADE
#include "arcade_draw.h"
#endif
int main(bool hardReset)
{
    u16 sel = SB_J_R_ELBOW;
    u16 frame = 0;
    u16 turn = 0;
    u16 repeat_wait = 0, adjust_wait = 0;
    u16 prev_pad = 0, pending_button = 0;
    const u16 abc = BUTTON_A | BUTTON_B | BUTTON_C;
    const u16 dpad = BUTTON_UP | BUTTON_DOWN | BUTTON_LEFT | BUTTON_RIGHT;
    bool b_turned = FALSE;   /* B was used as a modifier */
    int ab_armed = 0;        /* A+B chord held, toggle on release */
    bool wait_release = FALSE;
    u16 recorded = 0, prep_left = 0, cue_pos = 0;
    bool rewinding = FALSE;
    u32 movie_start = 0;
    bool start_used_for_cam = FALSE;
    u16 demo_tick = 0;
    u16 play_steps_left = 0;
    u16 play_total = 0;
    bool play_run = FALSE, run_counter = FALSE;
    u16 chunk_left = 0, chunk_steps = 0;
    bool chunk_pending = FALSE;
    bool start_armed = FALSE, run_prompt = FALSE;
    u16 start_hold = 0, run_amount = 1, run_max_amt = 0;
    u16 dir_held = 0;
    s16 dir_wait = 0;
    u16 replay_seg_end = 0, prep_total = 0;
    u16 play_phase = 0;
    u32 last_vt, fps_mark, t_mark, t_start;

    (void)hardReset;

#ifdef SB_PROF
    prof_start();
#endif
#ifndef SB_NO_SPEC
    sb_boxes_guard = spec_guard;
#endif
    PAL_setPalette(PAL0, band_pal[0], DMA);
    PAL_setPalette(PAL1, pal_red, DMA);
    PAL_setPalette(PAL2, pal_limb, DMA);
    PAL_setPalette(PAL3, pal_gold, DMA);
    VDP_loadTileData(sphere_tiles_all, BALL_TILE, SPHERE_TILE_COUNT, DMA);
    VDP_loadTileData(backdrop_tiles, BACKDROP_TILE, BACKDROP_LOW, DMA);
    VDP_loadTileData(backdrop_tiles + BACKDROP_LOW * 8, WINDOW_TILE,
                     SHADOW32_TILE - BACKDROP_LOW, DMA);
    VDP_loadTileData(backdrop_tiles + SHADOW32_TILE * 8, SHADOW_TILE,
                     BACKDROP_TILE_COUNT - SHADOW32_TILE, DMA);
    VDP_loadTileData(marker_tiles, MARKER_TILE, MARKER_TILE_COUNT, DMA);
    {
        u16 bx, by;
        VDP_setScrollingMode(HSCROLL_TILE, VSCROLL_PLANE);
        for (bx = 0; bx < 64; bx++) scenery_column(bx);
        for (by = FAR_ROWS; by < 28; by++)
            for (bx = 0; bx < 64; bx++)
                VDP_setTileMapXY(BG_B, near_map[by - FAR_ROWS][bx], bx, by);
    }
    init_floor_tiles();
    outline_font();
#ifndef SB_PROF
    SYS_setHIntCallback(spec_hint);
    VDP_setHInterrupt(TRUE);
#endif
    SYS_setVIntCallback(vint_cb);
    memset(line_cell, 255, sizeof(line_cell));
    init_dia_tables();

    reset_body();

    {
        const u8 *at = drums;
        for (u16 i = 0; i < sizeof drum_pages; at += drum_pages[i++] << 8)
            XGM_setPCM(i + 1, at, drum_pages[i] << 8);
    }
    XGM_setPCM(64, pcm_land, sizeof pcm_land);
    XGM_setPCM(65, pcm_block, sizeof pcm_block);
    orbit_base = cam_yaw - 2 * (u16)vtimer;

    SRAM_enableRO();
    {
        int bank = seq_latest();
        for (u16 i = 0; i < COMBO_COUNT; i++) combo_load(i, &combos[i]);
        saved = bank >= 0 && seq_read((u16)bank, &sequence);
    }
    SRAM_disable();
#ifdef SB_ARCADE
    arcade_run();
#endif
    show_attract(0);
    draw_hud(sel, turn);
    last_vt = fps_mark = vtimer;

    while (TRUE)
    {
        bool restart = FALSE, watch = FALSE, cut = FALSE, orbit, b_tap;
        bool planning, group, combo, zoom_input, reset_input;
#ifdef SB_SCRIPT
        u16 pad = script_pad();
#else
        u16 pad = JOY_readJoypad(JOY_1);
#endif
        u16 pressed = pad & ~prev_pad;
        u16 released = prev_pad & ~pad;
        /* VBlanks since last loop: 1 at full rate, more after a
         * physics step. Camera hold speed and clocks scale by it. */
        u16 dt;
        t_start = t_mark = prof_now();
        dt = (u16)(vtimer - last_vt);
        last_vt = vtimer;
        if (dt > 8) dt = 8;
        combo_notice = combo_notice > dt ? combo_notice - dt : 0;
        prev_pad = pad;
        if (pad) film_wait = 0;
        if (film && pressed)
        {
            film_set(FALSE, sel);
            cut = TRUE;
            pressed = 0;
        }

        planning = !title && !sequence_menu && !replaying && !preparing && !play_steps_left;
        group = planning && !run_prompt && (pad & abc) == BUTTON_B &&
                (pad & (BUTTON_LEFT | BUTTON_RIGHT));
        combo = planning && !run_prompt && (pad & abc) == BUTTON_C && (pad & dpad);
        zoom_input = !title && !sequence_menu && !replaying && !preparing &&
                     !run_prompt && (pad & abc) == BUTTON_B &&
                     (pad & (BUTTON_UP | BUTTON_DOWN));
        reset_input = !title && !sequence_menu && !replaying && !preparing &&
                      !run_prompt && !(pad & dpad) &&
                      sb_camera_reset_input(
                          ((pad & BUTTON_A) ? 1 : 0) |
                          ((pad & BUTTON_B) ? 2 : 0) |
                          ((pad & BUTTON_C) ? 4 : 0));
        orbit = (replaying && (pad & BUTTON_B) && (pad & dpad)) ||
                (planning && !run_prompt && (pad & abc) == BUTTON_A && (pad & (BUTTON_UP | BUTTON_DOWN)));
        if (pressed & BUTTON_B) b_turned = FALSE;
        if (orbit || group || zoom_input || reset_input) b_turned = TRUE;
        b_tap = (released & BUTTON_B) && !b_turned;

        /* Hold Start in planning to run N steps with the current
         * commands. A tap still advances one normal turn on release.
         * The prompt starts at 1 step; Up adds, Down subtracts,
         * releasing Start runs, 0 cancels. Start+Left/Right view
         * cycling and any other button disarm the hold. */
        if (pressed & BUTTON_START)
        {
            start_armed = planning && !(pad & abc);
            start_hold = 0;
        }
        if (!planning && !run_prompt) start_armed = FALSE;
        if (start_armed && !run_prompt &&
            (pressed & (abc | BUTTON_LEFT | BUTTON_RIGHT | BUTTON_X | BUTTON_Y)))
            start_armed = FALSE;
        if (start_armed && planning && !run_prompt && (pad & BUTTON_START))
        {
            start_hold += dt;
            if (start_hold >= 18)
            {
                run_prompt = TRUE;
                run_max_amt = seq_run_max(&sequence);
                run_amount = run_max_amt ? 1 : 0;
                dir_held = 0;
                dir_wait = 16;
                start_used_for_cam = TRUE;
                pv_show = FALSE;
                run_counter = FALSE;
                draw_run_prompt(run_amount, run_max_amt);
                sound(SB_BLOCK);
            }
        }
        if (run_prompt && (pad & BUTTON_START))
        {
            int dir = (pad & BUTTON_UP) && !(pad & BUTTON_DOWN) ? 1 :
                      (pad & BUTTON_DOWN) && !(pad & BUTTON_UP) ? -1 : 0;
            u16 before = run_amount;
            if (dir && (pressed & (BUTTON_UP | BUTTON_DOWN)))
            {
                run_amount = run_amount_adjust(run_amount, dir, 0, run_max_amt);
                dir_held = 0;
                dir_wait = 16;
            }
            else if (dir)
            {
                dir_held += dt;
                if (dir_held >= 16)
                {
                    dir_wait -= dt;
                    if (dir_wait <= 0)
                    {
                        run_amount = run_amount_adjust(run_amount, dir,
                                                       dir_held, run_max_amt);
                        dir_wait = run_repeat_wait(dir_held);
                    }
                }
            }
            else dir_held = 0;
            if (run_amount != before)
                draw_run_prompt(run_amount, run_max_amt);
        }

        /* Manual camera: B+Up zooms to the warrior, B+Down slides
         * back wide, held repeats. B+C resets auto framing. A+B
         * stays preview, A+B+C stays menu, and the chord swallow
         * below stops B+C editing a joint or starting a run.
         * Works in planning, preview and run playback. */
        if (reset_input && (pressed & (BUTTON_B | BUTTON_C)))
        {
            if (cam_manual)
            {
                cam_manual = FALSE;
                draw_hud_line(0, sel, turn);
                sound(SB_BLOCK);
            }
        }
        if (zoom_input)
        {
            if ((pad & (BUTTON_UP | BUTTON_DOWN)) !=
                (BUTTON_UP | BUTTON_DOWN))
            {
                int dir = (pad & BUTTON_UP) ? 1 : -1;
                s16 step = (pressed & (BUTTON_UP | BUTTON_DOWN)) ?
                           12 : (s16)(3 * dt);
                if (!cam_manual)
                {
                    cam_manual = TRUE;
                    cam_manual_scale = cam_scale;
                }
                cam_manual_scale = sb_camera_manual_scale(
                    cam_manual_scale, dir, step);
                if (pressed & (BUTTON_UP | BUTTON_DOWN))
                    draw_hud_line(0, sel, turn);
            }
        }

        /* D-pad repeat is timed in VBlanks, independent of render cost. */
        {
            u16 nav = pad & (BUTTON_UP | BUTTON_DOWN);
            if (!nav || nav == (BUTTON_UP | BUTTON_DOWN) || preparing || orbit || group || combo || zoom_input ||
                replaying || (!title && play_steps_left) || (pressed & nav) ||
                (planning && (pad & BUTTON_START)))
                repeat_wait = 16;
            else if (dt >= repeat_wait)
            {
                pressed |= nav;
                repeat_wait = 4;
            }
            else repeat_wait -= dt;
        }

        /* Defer a joint edit until release: staggered A+B+C must
         * never alter the pose before the third button arrives.
         * Swallow the chord until all three buttons are up. */
        if (group || combo || zoom_input || reset_input || (planning && orbit))
        {
            ab_armed = 0;
            pending_button = 0;
            wait_release = TRUE;
            pressed &= ~abc;
            if (combo && (pressed & dpad))
            {
                pred_mode = PRED_SINGLE;
                combo_action(pressed, sel);
            }
            if (combo || orbit || zoom_input) pressed &= ~dpad;
        }
        else if (wait_release)
        {
            pressed &= ~abc;
            if (!(pad & abc)) wait_release = FALSE;
        }
        else if (!title && !sequence_menu && !replaying && !preparing && !play_steps_left && !run_prompt)
        {
            /* A+B toggles prediction on release. C joining turns
             * it into the ABC menu with no toggle, see chord.h. */
            unsigned bits = ((pad & BUTTON_A) ? 1 : 0) |
                            ((pad & BUTTON_B) ? 2 : 0) |
                            ((pad & BUTTON_C) ? 4 : 0);
            unsigned pbits = ((pressed & BUTTON_A) ? 1 : 0) |
                             ((pressed & BUTTON_B) ? 2 : 0) |
                             ((pressed & BUTTON_C) ? 4 : 0);
            unsigned rbits = ((released & BUTTON_A) ? 1 : 0) |
                             ((released & BUTTON_B) ? 2 : 0) |
                             ((released & BUTTON_C) ? 4 : 0);
            int chord = (pressed & BUTTON_START) ? CHORD_NONE
                        : ab_chord(&ab_armed, bits, pbits, rbits);
            if (pressed & BUTTON_START) ab_armed = 0;
            if (chord == CHORD_TOGGLE)
            {
                pred_mode = pred_toggle_mode(pred_mode);
                /* Hit markers belong to one preview mode. Force
                 * both caches to recompute on the next poll. */
                single_valid = FALSE;
                prediction_key.count = 0xFFFF;
                hit_ready = FALSE;
                hit_count[0] = hit_count[1] = hit_count[2] = 0;
                pred_frame_now = 0;
                pred_hud_frame = 0;
                pv_show = FALSE;
                view_points = body.points;
                pending_button = 0;
                wait_release = TRUE;
                pressed &= ~abc;
                sound(pred_mode == PRED_FULL ? SB_LAND : SB_BLOCK);
            }
            else if (chord == CHORD_MENU)
            {
                pending_button = 0;
                wait_release = TRUE;
                pressed = BUTTON_Y;
            }
            else if (chord == CHORD_SWALLOW)
            {
                pending_button = 0;
                pressed &= ~abc;
            }
            else if ((pad & abc) == abc || (pressed & BUTTON_Y))
            {
                pending_button = 0;
                wait_release = TRUE;
                pressed = BUTTON_Y;
            }
            else
            {
                if (!pending_button) pending_button = pressed & abc;
                pressed &= ~abc;
                if (pending_button && ((released & pending_button) ||
                    (pressed & BUTTON_START) ||
                    ((pressed & (BUTTON_UP | BUTTON_DOWN)) && !(pad & BUTTON_START))))
                {
                    pressed = pending_button;
                    pending_button = 0;
                }
            }
        }

        /* Plain Left/Right rotates. Modifiers consume their directions. */
        if (title || sequence_menu)
        {
            if (pressed & (BUTTON_UP | BUTTON_DOWN | BUTTON_B)) sound(SB_BLOCK);
            else if (pressed & (BUTTON_A | BUTTON_START | BUTTON_C)) sound(SB_LAND);
        }
        if (title && (pressed & (BUTTON_UP | BUTTON_DOWN)))
        {
            menu_sel = (pressed & BUTTON_DOWN) ? (menu_sel + 1) % MENU_ITEMS
                : (menu_sel + MENU_ITEMS - 1) % MENU_ITEMS;
            draw_menu();
        }
        if (title && !menu_sel && (pressed & (BUTTON_LEFT | BUTTON_RIGHT)))
        {
            if (mode == MODE_JUMP) jump_gravity = gravity10;
            else normal_gravity = gravity10;
            mode = (pressed & BUTTON_RIGHT) ?
                   (mode >= MODE_COUNT-1 ? MODE_ROPE : mode+1) :
                   (mode <= MODE_ROPE ? MODE_COUNT-1 : mode-1);
            gravity10 = mode == MODE_JUMP ? jump_gravity : normal_gravity;
            sound(SB_BLOCK);
            draw_menu();
        }
        if (title && (menu_sel >= 5 && menu_sel <= 7))
        {
            u16 lr = pad & (BUTTON_LEFT | BUTTON_RIGHT);
            u16 change = pressed & (BUTTON_LEFT | BUTTON_RIGHT | BUTTON_A | BUTTON_B);
            if (!lr) adjust_wait = 0;
            else if (!change && adjust_wait > dt) adjust_wait -= dt;
            else if (!change) change = lr;
            if (change)
            {
                u8 *setting = menu_sel == 5 ? &power10 : menu_sel == 6 ? &gravity10 : &mass10;
                *setting = adjust10(*setting + (change & (BUTTON_LEFT | BUTTON_B) ? -1 : 1));
                adjust_wait = pressed & lr ? 14 : 4;
                if (pressed & lr) sound(SB_BLOCK);
                draw_menu();
            }
        }
        if (title && menu_sel > 0 && menu_sel < 5 &&
            (pressed & (BUTTON_A | BUTTON_B | BUTTON_C)))
        {
            if (menu_sel == 1)
            {
                debug_hud = !debug_hud;
                if (debug_hud && !bench_steps)
                {
                    VDP_drawText("BENCHMARKING", 1, 26);
                    reset_body();
                    run_benchmarks();
                }
            }
            else if (menu_sel == 2) show_bones = !show_bones;
            else if (menu_sel == 4) music_off = !music_off;
            else
            {
                free_cam = !free_cam;
                cam_zoom = 256;
                orbit_base = cam_yaw - 2 * (u16)vtimer;
            }
            draw_hud(sel, turn);
        }
        if (!run_prompt && (pressed & (BUTTON_MODE | BUTTON_Z)))
        {
            cam_preset = (cam_preset + 1) % 5;
            cam_yaw_t = cam_presets[cam_preset].yaw;
            cam_pitch_t = cam_presets[cam_preset].pitch;
            if (!title) draw_hud_line(1, sel, turn);
        }
        else if ((pad & BUTTON_START) && !title && !run_prompt &&
                 (pressed & (BUTTON_LEFT | BUTTON_RIGHT)))
        {
            cam_preset = (pressed & BUTTON_RIGHT) ?
                (cam_preset + 1) % 5 : (cam_preset + 4) % 5;
            cam_yaw_t = cam_presets[cam_preset].yaw;
            cam_pitch_t = cam_presets[cam_preset].pitch;
            start_used_for_cam = TRUE;
            draw_hud_line(1, sel, turn);
        }
        else if ((pad & (BUTTON_LEFT | BUTTON_RIGHT)) &&
                 !(title && (!menu_sel || (menu_sel >= 5 && menu_sel <= 7))) &&
                 !group && !combo && !sequence_menu && !(pad & BUTTON_START))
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
        if (orbit)
        {
            if ((pad & BUTTON_UP) && cam_pitch_t < CAM_HIGH) cam_pitch_t++;
            if ((pad & BUTTON_DOWN) && cam_pitch_t) cam_pitch_t--;
            pressed &= ~dpad;
        }
        if (title && free_cam && (pad & (BUTTON_X | BUTTON_Y)))
        {
            s16 z = (s16)(cam_zoom + ((pad & BUTTON_Y) ? 3 : -3) * (s16)dt);
            cam_zoom = z < 100 ? 100 : z > 330 ? 330 : z;
        }
        if (title && !free_cam)
        {
            orbit_yaw();
            cam_preset = 255;
        }
        else
            ease_yaw();
        cam_pitch += (cam_pitch_t > cam_pitch) - (cam_pitch_t < cam_pitch);
        if (title)
        {
            if ((pressed & BUTTON_START) ||
                ((menu_sel == 0 || menu_sel == 8) && (pressed & BUTTON_A)))
            {
                restart = TRUE;
                watch = menu_sel == 8;
            }
        }
        else if (sequence_menu)
        {
            u16 count = (at_end || movie.steps) ? 6 : 4;
            if (pressed & (BUTTON_UP | BUTTON_DOWN))
            {
                choice = (choice + ((pressed & BUTTON_DOWN) ? 1 : count - 1)) % count;
                draw_sequence_menu();
            }
            else if (choice == 2 && (pressed & (BUTTON_LEFT | BUTTON_RIGHT)))
            {
                slot = (slot + ((pressed & BUTTON_RIGHT) ? 1 : COMBO_COUNT-1)) % COMBO_COUNT;
                editing = FALSE;
                sound(SB_BLOCK);
                draw_sequence_menu();
            }
            else if ((pressed & BUTTON_B) || ((pressed & BUTTON_A) && (choice == 1 || choice == 2)))
            {
                sequence_menu = at_end = FALSE;
                draw_hud(sel, turn);
            }
            else if (pressed & BUTTON_A)
            {
                if (choice == count-1)
                {
                    /* Restore the saved final, never the abandoned edit buffer. */
                    int bank;
                    SRAM_enableRO();
                    bank = seq_latest();
                    saved = bank >= 0 && seq_read((u16)bank, &sequence);
                    SRAM_disable();
                    if (!saved) sequence.count = 0;
                    sequence_menu = at_end = editing = FALSE;
                    pending_button = menu_sel = demo_tick = 0;
                    title = TRUE;
                    duel_vram();
                    orbit_base = cam_yaw - 2 * (u16)vtimer;
                    VDP_clearTileMapRect(BG_A, 0, LIST_ROW0, 16, LIST_END-LIST_ROW0);
                    draw_hud(sel, 0);
                }
                else if (choice == 4)
                    restart = TRUE;
                else if (choice == 3 && recorded)
                {
                    sequence.count = seq_before_turn(&sequence, recorded);
                    sequence_menu = at_end = editing = FALSE;
                    pred_mode = PRED_SINGLE;
                    if (movie.steps == boundary.steps && undo.steps < movie.steps)
                    {
                        boundary = undo;
                        restore_pose();
                        bot_rest();
                        recorded = sequence.count;
                        sim_steps = movie.steps;
                        turn = seq_segments(&sequence, recorded);
                        draw_hud(sel, turn);
                    }
                    else
                    {
                        /* Deeper undo rebuilds silently from commands. */
                        reset_body();
                        reset_movie();
                        remember_pose();
                        recorded = prep_left = 0;
                        preparing = rewinding = TRUE;
                    }
                }
                else if (seq_finish(&sequence))
                {
                    if (!at_end)
                    {
                        SRAM_enable();
                        saved = seq_save(&sequence);
                        SRAM_disable();
                    }
                    watch = restart = TRUE;
                }
            }
            if (released & BUTTON_START) start_used_for_cam = TRUE;
            pressed = 0;
        }
        else if (!preparing && !replaying && !play_steps_left && !run_prompt && (pressed & BUTTON_Y))
        {
            sequence_menu = TRUE;
            choice = sequence.count ? 0 : 1;
            draw_sequence_menu();
            pressed = 0;
        }
        if (sequence_menu || preparing || replaying || play_steps_left)
        {
            if (pad & BUTTON_START) start_used_for_cam = TRUE;
        }
        if (released & BUTTON_START)
        {
            u16 total = 0;
            bool attempted = FALSE, run_selected = run_prompt;
            if (run_prompt)
            {
                run_prompt = FALSE;
                start_armed = FALSE;
                attempted = run_amount > 0;
                if (attempted && seq_run_commit(&sequence, run_amount))
                    total = run_amount;
                else if (!attempted)
                    draw_hud(sel, turn);   /* 0 cancels, pose untouched */
            }
            else if (!title && !sequence_menu && !preparing && !replaying && !play_steps_left && !start_used_for_cam && !restart)
            {
                attempted = TRUE;
                /* After a fall one press goes on to the next round. */
                if (FIGHT && duel.over && ball.result == ACTIVE &&
                    seq_run_commit(&sequence, DUEL_AFTER + 1 - duel.after))
                    total = DUEL_AFTER + 1 - duel.after;
                else if (seq_commit(&sequence)) total = TURN_STEPS;
            }
            if (total)
            {
#ifdef SB_PROF
#ifndef SB_SPEC_CHECK
                prof_bench(sel);
#endif
#endif
                in_playback = TRUE;
                play_steps_left = play_total = total;
                play_run = run_counter = run_selected;
                chunk_left = chunk_steps = 0;
                chunk_pending = TRUE;
                play_phase = turn_frame = 0;
                pv_show = FALSE;
                pred_mode = PRED_SINGLE;
                single_valid = FALSE;
                prediction_steps = 0;
                combo_notice = 0;
                draw_prediction_hud(FALSE);
                hud_text(0, "CALCULATING");
                draw_fighter(sel, FALSE);
                update_lines(TRUE);
                next_frame();
                turn_start = vtimer;
                draw_hud_line(0, sel, turn);
                if (play_run) draw_run_progress(0, play_total);
            }
            else if (attempted)
            {
                sequence_menu = TRUE;
                choice = 0;
                draw_sequence_menu();
            }
            start_used_for_cam = FALSE;
        }

#ifdef SB_FIGHT_SHOW
        if (show && title) restart = watch = TRUE;
#endif
        if (restart)
        {
            bool from_title = title;
            combo_notice = 0;
            pv_show = FALSE;
            pred_mode = PRED_SINGLE;
            single_valid = FALSE;
            prediction_steps = 0;
            title = sequence_menu = at_end = FALSE;
            pending_button = 0;
            replay_pos = 0;
            replay_seg_end = 0;
            run_prompt = start_armed = FALSE;
            play_run = run_counter = FALSE;
            cam_manual = FALSE;
            chunk_pending = FALSE;
            chunk_left = chunk_steps = 0;
            if (!watch || from_title)
            {
                if (watch)
                {
                    mode = sequence.mode;
                    power10 = sequence.power10;
                    gravity10 = sequence.gravity10;
                    mass10 = sequence.mass10;
                }
                else
                {
                    sequence.mode = mode;
                    sequence.power10 = power10;
                    sequence.gravity10 = gravity10;
                    sequence.mass10 = mass10;
                }
                editing = FALSE;
                reset_body();
                reset_movie();
                remember_pose();
                recorded = 0;
                if (!watch) sequence.count = 0;
            }
            /* Live edits are already applied. Only an unplayed final
             * turn or a command-only SRAM load needs preparation. */
            preparing = watch;
            prep_left = watch && !from_title && recorded < sequence.count ? TURN_STEPS : 0;
            prep_total = prep_left;
            if (prep_left) recorded = sequence.count;
            start_used_for_cam = (pad & BUTTON_START) != 0;
            turn = 0;
            in_playback = FALSE;
            play_steps_left = 0;
            turn_frame = 0;
            sim_steps = 0;
            match_frames = 0;
            plan_frames = 0;
            sel = SB_J_R_ELBOW;
            if (!watch || from_title)
            {
                cam_preset = 1;
                cam_yaw = cam_yaw_t = cam_presets[1].yaw;
                cam_pitch = cam_pitch_t = cam_presets[1].pitch;
                snap_framing = TRUE;
                compute_proj(TRUE);
                snap_framing = FALSE;
            }
            duel_vram();
            bot_rest();
            for (play_phase = MENU_ROW; play_phase < 27; play_phase++)
                VDP_drawTextFill("", 1, play_phase, 39);
            play_phase = 0;
            draw_hud(sel, turn);
            if (watch && (prep_left || recorded < sequence.count))
            {
                draw_fighter(sel, FALSE);
                update_lines(TRUE);
                hud_text(0, "PREPARING REPLAY");
                hud_text(3, modes[mode]);
                hud_text(4, "CACHING POSES");
                next_frame();
            }
        }
        else if (!title && !sequence_menu && !preparing && !replaying && play_steps_left == 0 && !run_prompt && pressed)
        {
            bool hud = TRUE;
            int code = -1;
            u16 old_sel = sel;
            if (run_counter)
            {
                run_counter = play_run = FALSE;
                draw_hud_line(5, sel, turn);
            }
            if (group && (pressed & (BUTTON_LEFT | BUTTON_RIGHT)))
            {
                pred_mode = PRED_SINGLE;
                u16 row = (u16)sb_camera_group_row(
                    (s16)joint_row(sel),
                    (pressed & BUTTON_RIGHT) ? 1 : -1);
                sel = joint_rows[row];
            }
            else if ((pressed & (BUTTON_UP | BUTTON_DOWN)) && !(pad & BUTTON_START))
            {
                pred_mode = PRED_SINGLE;
                u16 delta = pressed & BUTTON_DOWN ? 1 : SB_JOINT_COUNT-1;
                sel = joint_rows[(joint_row(sel) + delta) % SB_JOINT_COUNT];
            }
            else if (pressed & BUTTON_A)
                code = sel * 4 + SB_CONTRACT;
            else if (pressed & BUTTON_B)
                code = sel * 4 + SB_EXTEND;
            else if ((pressed & BUTTON_X) && (mode == MODE_FREE || mode == MODE_LEGACY))
            {
                code = SEQ_MOVE;
            }
            else if (pressed & BUTTON_C)
            {
                u8 st = body.joints[sel].state;
                code = sel * 4 + ((st == SB_HOLD) ? SB_RELAX : SB_HOLD);
            }
            else
                hud = FALSE;
            if (code >= 0)
            {
                pred_mode = PRED_SINGLE;
                if (!seq_edit(&sequence, &body, (u8)code))
                {
                    hud = FALSE;
                    choice = 0;
                    sequence_menu = TRUE;
                    draw_sequence_menu();
                }
                else if (editing && code != SEQ_MOVE)
                {
                    draft.mask |= (u32)1 << sel;
                    draft.state[sel] = code & 3;
                }
            }
            if (hud)
            {
                draw_hud_line(1, sel, turn);
                if (old_sel != sel) draw_joint_row(old_sel, sel);
                draw_joint_row(sel, sel);
            }
        }

        if (title)
        {
            demo_tick += dt;
            if (demo_tick >= 720) demo_tick -= 720;
            show_attract(demo_tick);
            film_wait += dt;
#ifdef SB_FIGHT_SHOW
            if (film_wait >= FILM_WAIT)
            {
                show = TRUE;
                sequence.mode = MODE_FIGHT;
                sequence.power10 = 20;
                sequence.gravity10 = sequence.mass10 = 10;
                sequence.count = SHOW_CODES;
                memcpy(sequence.code, show_code, SHOW_CODES);
                memcpy(cues, show_cues, sizeof show_cues);
            }
            else
#endif
            if (!film && film_wait >= FILM_WAIT)
            {
                film_set(TRUE, sel);
                cut = TRUE;
            }
            if (film) show_film(modu((u16)(vtimer - film_start), 2 * FILM_STEPS));
            if (cut)
            {
                snap_framing = TRUE;
                compute_proj(TRUE);
                snap_framing = FALSE;
            }
        }

        if (preparing)
        {
#ifdef SB_FIGHT_SHOW
            if (show) { recorded = sequence.count; movie.steps = SHOW_STEPS; }
#endif
            if (!prep_left && recorded < sequence.count)
            {
                recorded = seq_next_steps(&sequence, &body, recorded, &prep_left);
                prep_total = prep_left;
            }
            if (prep_left)
            {
                if (prep_left == prep_total)
                {
                    char progress[40];
                    sprintf(progress, "CACHING TURN %u",
                            (unsigned)seq_segments(&sequence, recorded));
                    VDP_drawTextFill(progress, 1, 27, 38);
                }
                world_step(&body, &motion, &ball, mass10, &bot, &bot_motion, &duel);
                capture_step();
                if (!--prep_left) remember_pose();
                next_frame();
                continue;
            }

            if (rewinding)
            {
                preparing = rewinding = FALSE;
                bot_rest();
                sim_steps = movie.steps;
                turn = seq_segments(&sequence, recorded);
                draw_hud(sel, turn);
                next_frame();
                continue;
            }

            /* Reuse the idle benchmark body for the
             * exact continuation state, including previous positions,
             * motor targets and axes. Only the display copy changes. */
            spec_abort();
            scratch.backup = body;
            bench_motion = motion;
            if (mode == MODE_FIGHT)
            {
                spec_bot = bot;
                spec_bot_motion = bot_motion;
                spec_duel = duel;
            }
            reset_body();
            if (replay_slow)
                resim_init(&resim, &sequence, &body, &ball);
            preparing = FALSE;
            replaying = in_playback = TRUE;
            pv_show = FALSE;
            VDP_clearTileMapRect(BG_A, 0, LIST_ROW0, 16, LIST_END-LIST_ROW0);
            draw_joint_list(sel);
            hud_text(3, saved ? "FINAL SAVED" : "RAM ONLY");
            hud_text(4, "A SPEED  L/R VIEW  B MENU");
            replay_clock = 0;
            replay_last_vt = vtimer;
            /* Start framed on guard even after a long translation. */
            snap_framing = TRUE;
            compute_proj(TRUE);
            snap_framing = FALSE;
            bot_cut();
            cue_pos = 0;
            replay_pos = 0;
            replay_seg_end = 0;
            turn = replay_slow ? resim.turn : 0;
            replay_dirty = replay_slow ? resim.dirty : 0;
            resim.dirty = 0;
            replay_hud_stage = 1;
            movie_start = vtimer;
        }

        if (replaying)
        {
            /* Interpolated replay clock, steps in 8.8. Normal is
             * half a step per refresh, matching turn playback,
             * Slow is an eighth. Both draw a fresh interpolated
             * pose every refresh, up to 60 per second. A or Start
             * toggles speed. */
            u16 duration = movie.steps;
            bool stop = !duration || b_tap || (pressed & BUTTON_Y) ||
                        (pad & abc) == abc;
            u16 tick;
            u32 period = ((u32)duration + 1) << 8;
            if (!stop && (pressed & (BUTTON_A | BUTTON_START)) &&
                (pad & abc) != abc)
            {
                replay_slow = !replay_slow;
                if (replay_slow)
                {
                    /* Exact Slow re-simulates from the start.
                     * Fast-forwarding the solver to the current
                     * tick would pause for seconds on a long run,
                     * and decimated keys are what cut limb range. */
                    replay_clock = 0;
                    cue_pos = 0;
                    reset_body();
                    resim_init(&resim, &sequence, &body, &ball);
                    turn = resim.turn;
                    replay_dirty = (1UL << SB_JOINT_COUNT) - 1;
                    resim.dirty = 0;
                    replay_hud_stage = 1;
                    snap_framing = TRUE;
                }
                else
                {
                    replay_pos = 0;
                    replay_seg_end = 0;
                    turn = 0;
                    for (u16 j = 0; j < SB_JOINT_COUNT; j++)
                        body.joints[j].state = SB_HOLD;
                    replay_dirty = (1UL << SB_JOINT_COUNT) - 1;
                    replay_hud_stage = 1;
                }
                draw_hud_line(0, sel, turn);
                sound(replay_slow ? SB_BLOCK : SB_LAND);
            }
            if (!stop)
            {
                if (replay_slow)
                    /* One eighth step per drawn frame. Following
                     * VBlank time here would demand extra solver
                     * steps after a missed refresh and spiral. */
                    replay_clock += 32;
                else
                {
                    u32 adv = vtimer - replay_last_vt;
                    if (adv > 8) adv = 8;
                    replay_clock += adv * 128;
                }
            }
            replay_last_vt = vtimer;
            /* Include the final pose briefly. Wrap the display
             * clock and command cursor only. Keep the live camera and
             * the exact continuation snapshot through every loop. */
            if (!stop && replay_clock >= period)
            {
                replay_clock %= period;
                cue_pos = 0;
                replay_pos = 0;
                replay_seg_end = 0;
                if (replay_slow)
                {
                    reset_body();
                    resim_init(&resim, &sequence, &body, &ball);
                    turn = resim.turn;
                    resim.dirty = 0;
                }
                else
                {
                    turn = 0;
                    for (u16 j = 0; j < SB_JOINT_COUNT; j++)
                        body.joints[j].state = SB_HOLD;
                }
                replay_dirty = (1UL << SB_JOINT_COUNT) - 1;
                replay_hud_stage = 1;
                snap_framing = TRUE;
                if (replay_slow)
                {
                    resim_sample(&resim, &body, &motion, &ball, mass10,
                                 replay_clock, display.live, &ball_view);
                    bot_slow(replay_clock);
                    view_points = display.live;
                }
                else
                {
                    sample_movie_q8(0);
                    view_points = body.points;
                }
                compute_proj(TRUE);
                snap_framing = FALSE;
            }
            tick = stop ? duration :
                   (u16)((replay_clock >> 8) > duration ? duration :
                         (replay_clock >> 8));
            if (!stop && replay_slow)
            {
                /* Exact trajectory: simulate every step, interpolate
                 * only between adjacent steps, full limb range. */
                resim_sample(&resim, &body, &motion, &ball, mass10,
                             replay_clock, display.live, &ball_view);
                bot_slow(replay_clock);
                view_points = display.live;
                if (resim.turn != turn)
                {
                    turn = resim.turn;
                    replay_hud_stage = 1;
                }
                if (resim.dirty)
                {
                    replay_dirty |= resim.dirty;
                    resim.dirty = 0;
                    replay_hud_stage = 1;
                }
            }
            /* Follow VBlank time rather than slowing down when a draw
             * misses a refresh. Commands update only the state icons.
             * Segment lengths vary, so track the tick each segment
             * ends instead of dividing by the turn length. */
            while (!replay_slow && tick >= replay_seg_end &&
                   replay_pos < sequence.count)
            {
                u32 dirty = 0;
                u16 j;
                while (replay_pos < sequence.count)
                {
                    u8 code = sequence.code[replay_pos++];
                    if (code == SEQ_END)
                    {
                        replay_seg_end += TURN_STEPS;
                        break;
                    }
                    if (code == SEQ_RUN)
                    {
                        replay_seg_end += 1 + sequence.code[replay_pos] +
                                          73 * sequence.code[replay_pos+1];
                        replay_pos += 3;
                        break;
                    }
                    if (code < SEQ_MOVE)
                    {
                        j = code >> 2;
                        body.joints[j].state = code & 3;
                        dirty |= 1UL << j;
                    }
                }
                ++turn;
                /* Redrawing every changed row plus two HUD lines
                 * in the segment frame missed VBlank six times a
                 * second at Normal speed. Spread it over the
                 * frames before the next segment. */
                replay_dirty |= dirty;
                replay_hud_stage = 1;
            }
            if (!stop && replay_dirty)
            {
                u16 j, drawn = 0;
                for (j = 0; j < SB_JOINT_COUNT && drawn < 2; j++)
                    if (replay_dirty & (1UL << j))
                    {
                        replay_dirty &= ~(1UL << j);
                        draw_joint_row(j, sel);
                        drawn++;
                    }
            }
            else if (!stop && replay_hud_stage == 1)
            {
                draw_hud_line(0, sel, turn);
                replay_hud_stage = 2;
            }
            else if (!stop && replay_hud_stage == 2)
            {
                draw_hud_line(1, sel, turn);
                replay_hud_stage = 0;
            }
            if (!stop)
            {
                u8 events = 0;
                while (cue_pos < tick)
                {
                    events |= (cues[cue_pos >> 2] >> ((cue_pos & 3) * 2)) & 3;
                    ++cue_pos;
                }
                sound(events);
            }
            sim_steps = tick;
            turn_frame = sim_steps % TURN_STEPS;
            prof_mark(PH_IN, &t_mark);
#ifdef SB_FIGHT_SHOW
            if (show && stop) SYS_hardReset();
            if (show) cam_yaw = cam_yaw_t = (cam_presets[1].yaw + divu(replay_clock, 75)) & YAW_MASK;
#endif
            if (stop)
            {
                wait_release = (pad & abc) != 0;
                body = scratch.backup;
                view_points = body.points;
                motion = bench_motion;
                if (mode == MODE_FIGHT)
                {
                    bot = spec_bot;
                    bot_motion = spec_bot_motion;
                    duel = spec_duel;
                    bot_rest();
                }
                ball = boundary.target;
                target_capture(&ball_view, &ball);
                replaying = in_playback = FALSE;
                sequence_menu = at_end = TRUE;
                choice = 0;
                turn_frame = TURN_STEPS;
                plan_frames = 0;
                draw_hud_line(0, sel, turn);
                draw_sequence_menu();
            }
            else if (!replay_slow)
            {
                s16 was = ball_view.xyz[2];
                /* A fight shows whole steps, 30 a second. */
                sample_movie_q8(FIGHT ? replay_clock & ~255UL : replay_clock);
                view_points = body.points;
                if (FIGHT && ball_view.xyz[2] < was)
                {
                    for (u16 j = 0; j < SB_JOINT_COUNT; j++) body.joints[j].state = SB_HOLD;
                    replay_dirty = (1UL << SB_JOINT_COUNT) - 1;
                }
            }
            draw_fighter(sel, FALSE);
        }
        else if (play_steps_left > 0)
        {
            if (chunk_pending)
            {
                /* Calculate the next chunk while the previous final
                 * pose stays on screen, then play its samples. */
                chunk_steps = play_steps_left > TURN_STEPS ?
                              TURN_STEPS : play_steps_left;
                chunk_left = chunk_steps;
                chunk_pending = FALSE;
                play_phase = 0;
                prepare_chunk(chunk_steps);
                last_vt = vtimer;
#ifdef SB_PROF
                prof_play_start = vtimer;
#endif
            }
            prof_mark(PH_IN, &t_mark);
            if (FIGHT) play_phase++;     /* 30 pictures a second, a whole step each */
            display_turn(play_phase++, sel);
            if (play_phase % TURN_SAMPLES_PER_STEP == 0)
            {
                u16 step = movie.steps - chunk_left;
                sound((cues[step >> 2] >> ((step & 3) * 2)) & 3);
                sim_steps++;
                play_steps_left--;
                chunk_left--;
                turn_frame = chunk_steps - chunk_left;
#ifdef SB_PROF
                if (chunk_left == 0)
                {
                    prof_d.play_frames += vtimer - prof_play_start;
                    prof_d.play_chunks++;
                }
#endif
                if (play_steps_left == 0)
                {
                    turn++;
                    plan_frames = 0;
                    in_playback = FALSE;
                    turn_frames = (u16)(vtimer - turn_start) + 1;
#ifdef SB_PROF
                    prof_d.state_hash = spec_state_hash(&body, &motion, &ball,
                        (u8)prof_d.state_hash) ^ (prof_d.state_hash << 1);
#endif
                    recorded = sequence.count;
                    remember_pose();
                    bot_rest();
                    draw_hud_line(1, sel, turn);
                    draw_hud_line(0, sel, turn);
                    draw_hud_line(5, sel, turn);
                    /* A new round starts with every joint on hold. */
                    if (FIGHT && duel.time < play_total) draw_joint_list(sel);
                    if (play_run)
                        draw_run_progress(play_total, play_total);
                }
                else if (chunk_left == 0)
                {
                    chunk_pending = TRUE;
                    if (play_run)
                        draw_run_progress(
                            (u16)(play_total - play_steps_left), play_total);
                }
            }
        }
        else
        {
            /* Settled planning: pose, camera and ring unchanged
             * means the sprite table in VRAM is already exact.
             * Skip projection, sort and sprite DMA until a key
             * field moves. Framing ease must have stopped, shown
             * by a draw that left scale and centre untouched. */
            static bool sat_settled;
            static u16 sat_sel, sat_yaw, sat_pitch, sat_mode, sat_count;
            static s16 sat_scale_q, sat_cx, sat_cy;
            static s16 sat_manual_scale;
            static bool sat_manual;
            static s16 sat_ball[3];
            static u32 sat_step;
            static bool sat_ring;
            static u16 sat_bot;
            static u8 sat_pv;
            static u8 sat_pred, sat_state;
            /* Ring phase offset by half a frame hold so it is
             * visible in every preview frame. */
            bool ring = !title && !sequence_menu && !run_prompt &&
                        (((vtimer + 4) >> 3) & 1);
            bool can_cache = !title && !sequence_menu && !run_prompt &&
                             !replaying && !preparing &&
                             cam_yaw == cam_yaw_t && cam_pitch == cam_pitch_t;
            pv_show = FALSE;
            view_points = body.points;
            if (!title && !sequence_menu && !run_prompt)
                preview_pose(sel, !pad);
            prof_mark(PH_IN, &t_mark);
            if (can_cache && sat_settled && sat_sel == sel &&
                sat_pv == pred_frame_now && sat_pred == pred_mode &&
                sat_count == sequence.count &&
                sat_state == body.joints[sel].state &&
                sat_ring == ring && sat_yaw == cam_yaw &&
                sat_pitch == cam_pitch && sat_mode == mode &&
                sat_scale_q == cam_scale_q && sat_cx == cam_cx &&
                sat_cy == cam_cy && sat_manual == cam_manual &&
                sat_manual_scale == cam_manual_scale &&
                sat_step == body.step_count &&
                (!FIGHT || sat_bot == bot_pictures) &&
                sat_ball[0] == ball_view.xyz[0] &&
                sat_ball[1] == ball_view.xyz[1] &&
                sat_ball[2] == ball_view.xyz[2])
                frames_drawn++;
            else
            {
                s16 pre_scale_q = cam_scale_q, pre_cx = cam_cx,
                    pre_cy = cam_cy;
                draw_fighter(sel, ring);
                sat_settled = can_cache && pre_scale_q == cam_scale_q &&
                              pre_cx == cam_cx && pre_cy == cam_cy;
                sat_sel = sel; sat_ring = ring; sat_yaw = cam_yaw;
                sat_pv = pred_frame_now; sat_pred = pred_mode;
                sat_count = sequence.count;
                sat_state = body.joints[sel].state;
                sat_pitch = cam_pitch; sat_mode = mode;
                sat_scale_q = cam_scale_q; sat_cx = cam_cx;
                sat_cy = cam_cy; sat_manual = cam_manual;
                sat_manual_scale = cam_manual_scale;
                sat_step = body.step_count;
                sat_bot = bot_pictures;
                sat_ball[0] = ball_view.xyz[0];
                sat_ball[1] = ball_view.xyz[1];
                sat_ball[2] = ball_view.xyz[2];
            }
        }
        prof_mark(PH_DR, &t_mark);
        /* Check the floor and start a rebuild from this frame's view if it
         * changed; its steps run at the end of the loop (see below). */
        lines_deadline = 1;
        if (update_lines(play_steps_left == 0 || title) && debug_hud && !replaying && view_points == body.points &&
            (frame % 30) == 0)
            count_scanlines();   /* debug stat, only on still frames */
        lines_deadline = 0;

        draw_prediction_hud(!title && !sequence_menu && !replaying &&
                            !preparing && !play_steps_left && !run_prompt);
        if (!title && !debug_hud &&
            (!replaying || (frame & 3) == 0))
            draw_measures(run_prompt);
        view_points = body.points;
        match_frames += dt;
        if (!replaying && play_steps_left == 0) plan_frames += dt;
        if (vtimer - fps_mark >= 60)
        {
            fps_mark = vtimer;
            loop_fps = frames_drawn;
            frames_drawn = 0;
            floor_rate = floor_builds;
            floor_builds = 0;
            memcpy(prof_show, prof_max, sizeof(prof_max));
            memset(prof_max, 0, sizeof(prof_max));
            if (!title && !run_prompt) draw_hud_line(0, sel, turn);   /* not over the logo */
            if (replaying && !debug_hud)
            {
                static char buf[28] __attribute__((aligned(2)));
                char *p = put_s(buf, saved ? "FINAL SAVED " : "RAM ONLY ");
                p = put_u(p, loop_fps);
                p = put_s(p, "FPS");
                *p = 0;
                hud_text(3, buf);
            }
        }
        if (!title && debug_hud && (frame % 6) == 0)
            draw_hud_line(3, sel, turn);    /* clocks, staggered */
        else if (!title && debug_hud && (frame % 6) == 3)
            draw_hud_line(4, sel, turn);
        if (!title && debug_hud && run_counter && (frame % 6) == 0)
            draw_run_progress((u16)(play_total - play_steps_left),
                              play_total);
        prof_mark(PH_HD, &t_mark);
        {
            /* Idle planning: the rest of the frame goes to the next turn. */
            bool idle = !pad && !title && !sequence_menu && !run_prompt &&
                        !replaying && !preparing && !in_playback &&
                        !play_steps_left &&
                        pred_mode == PRED_SINGLE && single_stage == 0;

            u32 frame_end = (t_start / 262 + 1) * 262;
            /* The floor rebuild gets what is left of this frame and carries
             * on next frame; the screen keeps the last whole floor meanwhile. */
            lines_deadline = frame_end - 16;
            if (FIGHT)
            {
                /* Two frames for everything that moves in a fight: the
                 * player, the bot's picture, and the floor ahead of every
                 * third one. */
                static u16 floor_last;
                if (bot_stale() || lj.active) lines_deadline += 262 - 8;
                if ((u16)(bot_pictures - floor_last) >= 4 && lines_job_run())
                    floor_last = bot_pictures;
                bot_job(lines_deadline + 16);
            }
            lines_job_run();
            lines_deadline = 0;
            prof_mark(PH_LN, &t_mark);
#ifdef SB_SCRIPT
            script_loop(t_start);
#endif
            prof_mark(PH_ALL, &t_start);
            spec_idle(idle, frame_end);
        }
        frame++;
        next_frame();
    }
    return 0;
}
