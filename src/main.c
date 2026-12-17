#include "genesis.h"
#include "physics.h"
#include "sphere_tiles.h"

/*
 * SegaBash ROM spike: two simplified ball-men, pad joint control,
 * turn advance with interpolated playback, attract demo, and a boot
 * physics benchmark. Sphere sprites only, fewer bigger balls:
 * 15 drawn balls per fighter from 21 physics points.
 *
 * Controls (pad 1): D-pad select joint, A contract, B extend,
 * C hold/relax toggle, Start advance one turn (20 steps).
 * Any button press leaves demo mode and resets to manual planning.
 */

#define BALL_TILE   TILE_USER_INDEX
#define FLOOR_TILE  (BALL_TILE + SPHERE_TILE_COUNT)
#define DRAW_COUNT  15
#define NUM_SPRITES (DRAW_COUNT * 2)
#define TURN_STEPS  20
#define FRAMES_PER_STEP 6

/* Drawn subset of the 21 physics points, with base ball size index
 * 0=16px 1=24px 2=32px. Neck, lumbar, wrists, hips are not drawn. */
static const u8 draw_point[DRAW_COUNT] = {
    SB_HEAD, SB_CHEST, SB_PELVIS,
    SB_R_SHOULDER, SB_R_ELBOW, SB_R_HAND,
    SB_L_SHOULDER, SB_L_ELBOW, SB_L_HAND,
    SB_R_KNEE, SB_R_ANKLE, SB_R_FOOT,
    SB_L_KNEE, SB_L_ANKLE, SB_L_FOOT
};
static const u8 draw_size[DRAW_COUNT] = {
    1, 1, 1,
    0, 0, 0,
    0, 0, 0,
    0, 0, 0,
    0, 0, 0
};
static const u8 size_px[3] = { 16, 24, 32 };
static const u16 size_tile[3] = { SPHERE16_TILE, SPHERE24_TILE, SPHERE32_TILE };
static const u16 size_tile_dark[3] = {
    SPHERE16_DARK_TILE, SPHERE24_DARK_TILE, SPHERE32_DARK_TILE
};

/* Joint names and the drawn point that flashes for each joint. */
static const char *joint_name[SB_JOINT_COUNT] = {
    "neck", "abs",
    "R shoulder", "R elbow", "R wrist",
    "L shoulder", "L elbow", "L wrist",
    "R hip", "R knee", "R ankle",
    "L hip", "L knee", "L ankle"
};
static const u8 joint_flash_point[SB_JOINT_COUNT] = {
    SB_HEAD, SB_PELVIS,
    SB_R_SHOULDER, SB_R_ELBOW, SB_R_HAND,
    SB_L_SHOULDER, SB_L_ELBOW, SB_L_HAND,
    SB_R_KNEE, SB_R_ANKLE, SB_R_FOOT,
    SB_L_KNEE, SB_L_ANKLE, SB_L_FOOT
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
/* PAL3: white/yellow flash for the selected ball. */
static const u16 pal_flash[16] = {
    0x0000,
    RGB3_3_3_TO_VDPCOLOR(3,3,0), RGB3_3_3_TO_VDPCOLOR(4,4,0),
    RGB3_3_3_TO_VDPCOLOR(5,5,0), RGB3_3_3_TO_VDPCOLOR(6,6,1),
    RGB3_3_3_TO_VDPCOLOR(7,7,2), RGB3_3_3_TO_VDPCOLOR(7,7,4),
    RGB3_3_3_TO_VDPCOLOR(7,7,7),
    RGB3_3_3_TO_VDPCOLOR(3,3,0), RGB3_3_3_TO_VDPCOLOR(4,4,0),
    RGB3_3_3_TO_VDPCOLOR(5,5,0), RGB3_3_3_TO_VDPCOLOR(6,6,1),
    RGB3_3_3_TO_VDPCOLOR(7,7,2), RGB3_3_3_TO_VDPCOLOR(7,7,4),
    RGB3_3_3_TO_VDPCOLOR(7,7,7),
    RGB3_3_3_TO_VDPCOLOR(7,7,7)
};
/* PAL0: background, floor, text. Index 15 is text color in SGDK. */
static const u16 pal_bg[16] = {
    RGB3_3_3_TO_VDPCOLOR(0,0,1),
    RGB3_3_3_TO_VDPCOLOR(1,1,2), RGB3_3_3_TO_VDPCOLOR(1,2,2),
    RGB3_3_3_TO_VDPCOLOR(2,3,3), RGB3_3_3_TO_VDPCOLOR(3,4,4),
    RGB3_3_3_TO_VDPCOLOR(0,0,0), RGB3_3_3_TO_VDPCOLOR(0,0,0),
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
static u16 worst_scanline;     /* max sprites on one scanline seen */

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
    bodies[0].substeps = 2; bodies[0].iterations = 1;
    bodies[1].substeps = 2; bodies[1].iterations = 1;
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

/* Boot benchmark: step both bodies for 60 vertical interrupts.
 * Result is pair-steps per second, the real turn precompute budget.
 * A scanline counter cannot be used: one pair-step may take longer
 * than a whole frame, which aliases the delta. */
static volatile u16 vint_count;
static void vint_cb(void) { vint_count++; }

static void run_benchmark(void)
{
    static sb_body bench[2];
    u16 start, steps = 0;
    u16 fps = SYS_isPAL() ? 50 : 60;

    bench[0] = bodies[0];
    bench[1] = bodies[1];
    SYS_setVIntCallback(vint_cb);
    SYS_doVBlankProcess();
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
    SYS_setVIntCallback(NULL);
    bench_pair_steps = steps; /* pair-steps per 60 frames = per second at 60Hz */
    (void)fps;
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
    /* 76 px per unit across, 88 up, Z angled 48 across and 16 down. */
    *out_x = (s16)(160 + (s16)((x * 76) >> 16) + (s16)((z * 48) >> 16));
    *out_y = (s16)(196 - (s16)((y * 88) >> 16) + (s16)((z * 16) >> 16));
    *out_z = z;
}

typedef struct {
    s16 x, y;       /* center */
    fx z;
    u8 size;        /* size index */
    u8 pal;
    u8 dark;
    u8 flash;
} draw_ball;

static void draw_bodies(u16 interp, u16 sel_joint, bool flash_on)
{
    draw_ball balls[NUM_SPRITES];
    u16 n = 0, b, d, i, j;
    u16 line_count[224];
    u16 worst = 0;

    for (b = 0; b < 2; b++)
    {
        for (d = 0; d < DRAW_COUNT; d++)
        {
            u16 point = draw_point[d];
            draw_ball *ball = &balls[n++];
            fx z;
            project(b, point, interp, &ball->x, &ball->y, &z);
            ball->z = z;
            ball->size = draw_size[d];
            ball->dark = 0;
            /* Far side: smaller and darker. Near side keeps size. */
            if (z < FX_MILLI(-140))
            {
                ball->dark = 1;
                if (ball->size > 0) ball->size--;
            }
            ball->pal = (b == 0) ? PAL1 : PAL2;
            ball->flash = (b == 0 && flash_on &&
                           point == joint_flash_point[sel_joint]) ? 1 : 0;
        }
    }

    /* Depth sort, near first: sprite 0 has highest priority. */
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

    for (i = 0; i < 224; i++) line_count[i] = 0;
    for (i = 0; i < n; i++)
    {
        draw_ball *ball = &balls[i];
        u16 px = size_px[ball->size];
        s16 sx = ball->x - (px >> 1);
        s16 sy = ball->y - (px >> 1);
        u16 tile = BALL_TILE + (ball->dark ? size_tile_dark[ball->size]
                                           : size_tile[ball->size]);
        u16 pal = ball->flash ? PAL3 : ball->pal;
        s16 ly;
        VDP_setSpriteFull(i, sx, sy,
                          SPRITE_SIZE(px >> 3, px >> 3),
                          TILE_ATTR_FULL(pal, TRUE, FALSE, FALSE, tile),
                          (i + 1 < n) ? i + 1 : 0);
        for (ly = sy; ly < sy + (s16)px; ly++)
        {
            if (ly >= 0 && ly < 224)
            {
                line_count[ly]++;
                if (line_count[ly] > worst) worst = line_count[ly];
            }
        }
    }
    if (worst > worst_scanline) worst_scanline = worst;
    VDP_updateSprites(n, DMA);
}

static void draw_hud(u16 sel_joint, bool demo, u16 turn)
{
    char buf[40];
    sprintf(buf, "SEGABASH spike  turn %u%s", turn, demo ? "  DEMO" : "");
    VDP_drawTextFill(buf, 1, 1, 38);
    sprintf(buf, "joint: %-10s %s", joint_name[sel_joint],
            state_name[bodies[0].joints[sel_joint].state]);
    VDP_drawTextFill(buf, 1, 2, 38);
    sprintf(buf, "phys %u pair-steps/s  scan %u/20",
            bench_pair_steps, worst_scanline);
    VDP_drawTextFill(buf, 1, 3, 38);
    VDP_drawText("dpad select  A contr  B ext", 1, 27);
}

int main(bool hardReset)
{
    u16 sel = SB_J_R_KNEE;
    u16 frame = 0;
    u16 turn = 0;
    u16 prev_pad = 0;
    bool demo = TRUE;
    /* Demo script: joint, state, applied at each planning phase. */
    static const u8 demo_script[][2] = {
        { SB_J_R_KNEE, SB_CONTRACT },
        { SB_J_R_HIP, SB_CONTRACT },
        { SB_J_R_KNEE, SB_EXTEND },
        { SB_J_ABS, SB_CONTRACT },
        { SB_J_R_SHOULDER, SB_CONTRACT },
        { SB_J_R_ELBOW, SB_CONTRACT }
    };
    u16 demo_phase = 0;      /* frames left in planning, or 0 */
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
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
                                             FLOOR_TILE), 0, 25, 40, 1);
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
                                             FLOOR_TILE + 1), 0, 26, 40, 2);

    reset_bodies();
    snapshot_prev();
    VDP_drawText("SEGABASH spike", 1, 1);
    VDP_drawText("benchmarking physics...", 1, 2);
    draw_bodies(FRAMES_PER_STEP, sel, FALSE);
    SYS_doVBlankProcess();
    run_benchmark();

    /* Demo starts by contracting the right knee. */
    sb_body_set_joint_state(&bodies[0], demo_script[0][0],
                            demo_script[0][1]);
    sel = demo_script[0][0];
    demo_phase = 100;
    draw_hud(sel, demo, turn);

    while (TRUE)
    {
        u16 pad = JOY_readJoypad(JOY_1);
        u16 pressed = pad & ~prev_pad;
        prev_pad = pad;

        if (demo && pressed)
        {
            demo = FALSE;
            reset_bodies();
            snapshot_prev();
            turn = 0;
            play_steps_left = 0;
            sel = SB_J_R_KNEE;
            draw_hud(sel, demo, turn);
        }
        else if (!demo && play_steps_left == 0 && pressed)
        {
            bool hud = TRUE;
            if (pressed & (BUTTON_RIGHT | BUTTON_DOWN))
                sel = (sel + 1) % SB_JOINT_COUNT;
            else if (pressed & (BUTTON_LEFT | BUTTON_UP))
                sel = (sel + SB_JOINT_COUNT - 1) % SB_JOINT_COUNT;
            else if (pressed & BUTTON_A)
                sb_body_set_joint_state(&bodies[0], sel, SB_CONTRACT);
            else if (pressed & BUTTON_B)
                sb_body_set_joint_state(&bodies[0], sel, SB_EXTEND);
            else if (pressed & BUTTON_C)
            {
                u8 st = bodies[0].joints[sel].state;
                sb_body_set_joint_state(&bodies[0], sel,
                    (st == SB_HOLD) ? SB_RELAX : SB_HOLD);
            }
            else if (pressed & BUTTON_START)
            {
                play_steps_left = TURN_STEPS;
                play_phase = 0;
            }
            else
                hud = FALSE;
            if (hud) draw_hud(sel, demo, turn);
        }

        if (demo && play_steps_left == 0)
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
                play_steps_left--;
                if (play_steps_left == 0)
                {
                    turn++;
                    if (demo)
                    {
                        demo_turn++;
                        if (demo_turn >= 6)
                        {
                            demo_turn = 0;
                            turn = 0;
                            reset_bodies();
                            snapshot_prev();
                        }
                        sel = demo_script[demo_turn][0];
                        sb_body_set_joint_state(&bodies[0], sel,
                                                demo_script[demo_turn][1]);
                        demo_phase = 70;
                    }
                    draw_hud(sel, demo, turn);
                }
            }
            draw_bodies(play_phase, sel, FALSE);
            play_phase = (play_phase + 1) % FRAMES_PER_STEP;
        }
        else
        {
            draw_bodies(FRAMES_PER_STEP, sel, (frame >> 3) & 1);
        }

        frame++;
        SYS_doVBlankProcess();
    }
    return 0;
}
