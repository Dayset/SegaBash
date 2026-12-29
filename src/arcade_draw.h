/* Screen part of the arcade test, ROM only, included by main.c after
 * duel_draw.h: a camera that keeps the two side by side and the drawing of
 * stored keys without a pose in between. */
static s16 arc_mid_x, arc_mid_z, arc_scale = BOT_ZOOM;
static u16 arc_axis, arc_spin;
static floor_grid arc_view[2];
static u16 arc_late;            /* pictures that took more than 2 VBlanks */

static const sb_pose *arc_pose(const arc_man *m) { return &arc_keys[arc_moves[m->move].first + m->key]; }

static void arc_coef(floor_grid *g, u16 yaw, s16 sc)
{
    s16 c = arc_cos(yaw), s = arc_sin(yaw);
    s16 y_scale = 88 - ((36 * cam_pitch) >> 4), d_scale = 20 + ((24 * cam_pitch) >> 4);
    g->xx = (s16)((m16(c, 84) * sc) >> 14);
    g->zx = (s16)((m16(s, 84) * sc) >> 14);
    g->yy = (s16)(-m16(y_scale, sc));
    g->xy = (s16)(-((m16(s, d_scale) * sc) >> 14));
    g->zy = (s16)((m16(c, d_scale) * sc) >> 14);
}

/* Camera: turns with the line between the two, plus a slow round when
 * nobody plays. */
static void arc_camera(u16 ticks)
{
    s16 dx = arc[1].x - arc[0].x, dz = arc[1].z - arc[0].z, c = arc_cos(arc_axis), s = arc_sin(arc_axis);
    s16 ahead = (s16)((m16(dx, c) - m16(dz, s)) >> 14), side = (s16)((m16(dx, s) + m16(dz, c)) >> 14), turn;
    s16 far = ahead < 0 ? -ahead : ahead, want;
    turn = ahead <= 0 ? 40 : (s16)divs(m16(side, 163), ahead);
    if (turn > 40) turn = 40;
    if (turn < -40) turn = -40;
    arc_axis = (arc_axis - (turn - turn / 4 * 3)) & 1023;
    if (arc[0].cpu && arc[1].cpu) arc_spin += 3 * ticks;
    else if (arc_spin & 1023) arc_spin = (arc_spin + (((arc_spin & 1023) < 512) ? -8 : 8)) & ((arc_spin & 1023) < 9 || (arc_spin & 1023) > 1015 ? 0 : 1023);
    cam_yaw = cam_yaw_t = (0 - arc_axis - 40 + arc_spin) & YAW_MASK;
    want = far > 850 ? (s16)divu(m16(BOT_ZOOM, 850), far) : BOT_ZOOM;
    arc_scale += want > arc_scale ? 1 : want < arc_scale ? -1 : 0;
    cam_scale = arc_scale; cam_scale_q = arc_scale << 4;
    dx = (arc[0].x + arc[1].x) >> 1; dz = (arc[0].z + arc[1].z) >> 1;
    arc_mid_x += (dx - arc_mid_x) >> 2;
    arc_mid_z += (dz - arc_mid_z) >> 2;
}

/* Everything build_sat needs, from the two keys. */
static void arc_project(void)
{
    s16 sc = (cam_scale*11 + 5)/10, c = arc_cos(cam_yaw), s = arc_sin(cam_yaw);
    u16 k, i;
    arc_coef(&grid, cam_yaw, sc);
    grid.x = 160 - (s16)((m16(arc_mid_x, grid.xx) + m16(arc_mid_z, grid.zx)) >> 16);
    grid.y = 186 - (s16)((m16(arc_mid_x, grid.xy) + m16(arc_mid_z, grid.zy)) >> 16);
    for (k = 0; k < 2; k++)
    {
        const arc_man *m = &arc[k];
        const sb_pose *pose = arc_pose(m);
        floor_grid *g = &arc_view[k];
        const s16 *at = pose->xyz[SB_PELVIS];
        s16 deep = (s16)((m16(m->z, c) - m16(m->x, s)) >> 14), x, y, z, rc, rs;
        u16 yaw = (cam_yaw + m->face) & YAW_MASK;
        arc_coef(g, yaw, sc);
        rc = arc_cos(yaw); rs = arc_sin(yaw);
        g->x = grid.x + (s16)((m16(m->x, grid.xx) + m16(m->z, grid.zx)) >> 16);
        g->y = grid.y + (s16)((m16(m->x, grid.xy) + m16(m->z, grid.zy)) >> 16);
        x = at[0]; y = at[1]; z = at[2];
        if (m->move == A_STEP || m->move == A_BACK)
        {
            /* Walking on the spot, the rules move him. */
            g->x -= (s16)((m16(x, g->xx) + m16(z, g->zx)) >> 16);
            g->y -= (s16)((m16(x, g->xy) + m16(z, g->zy)) >> 16);
        }
        if (k)
        {
            bot_yaw = m->face; bot_grid = g; bot_deep = deep;
            bot_view(pose, pose, 0);
            bot_foot_x = g->x + (s16)((m16(x, g->xx) + m16(z, g->zx)) >> 16);
            bot_foot_y = g->y + (s16)((m16(x, g->xy) + m16(z, g->zy)) >> 16);
            bot_x = bot_foot_x;
            bot_y = g->y + (s16)((m16(x, g->xy) + m16(y, g->yy) + m16(z, g->zy)) >> 16);
            bot_h = y;
            bot_z = deep + (s16)((m16(z, rc) - m16(x, rs)) >> 14);
        }
        else
        {
            const s16 *p = pose->xyz[0];
            shadow_x = g->x + (s16)((m16(x, g->xx) + m16(z, g->zx)) >> 16);
            shadow_y = g->y + (s16)((m16(x, g->xy) + m16(z, g->zy)) >> 16);
            shadow_h = y;
            for (i = 0; i < SB_POINT_COUNT; i++)
            {
                x = *p++; y = *p++; z = *p++;
                proj_x[i] = g->x + (s16)((m16(x, g->xx) + m16(z, g->zx)) >> 16);
                proj_y[i] = g->y + (s16)((m16(x, g->xy) + m16(y, g->yy) + m16(z, g->zy)) >> 16);
                proj_z[i] = deep + (s16)((m16(z, rc) - m16(x, rs)) >> 14);
            }
        }
    }
}

/* As eyes_variant, from the key. */
static u8 arc_eyes(void)
{
    const s16 (*p)[3] = arc_pose(&arc[0])->xyz;
    s16 u[3], l[3], fx_, fz, c, s, across;
    u16 i, yaw = (cam_yaw + arc[0].face) & YAW_MASK;
    for (i = 0; i < 3; i++)
    {
        u[i] = p[SB_CHEST][i] - p[SB_PELVIS][i];
        l[i] = p[SB_L_SHOULDER][i] - p[SB_R_SHOULDER][i];
    }
    fx_ = (m16(u[1], l[2]) - m16(u[2], l[1])) >> 6;
    fz = (m16(u[0], l[1]) - m16(u[1], l[0])) >> 6;
    c = arc_cos(yaw); s = arc_sin(yaw);
    if ((s16)((m16(fz, c) - m16(fx_, s)) >> 14) < -20) return 255;
    across = (m16(fx_, c) + m16(fz, s)) >> 14;
    return across < -70 ? 0 : across > 70 ? 2 : 1;
}

/* Two names, wins and energy bars of 12 cells in the top two rows. */
static void arc_hud(void)
{
    static u16 shown[2] = { 0xFFFF, 0xFFFF };
    u16 a = (arc[0].hp << 8) | (u8)arc[1].hp, b = (arc[0].wins << 12) | (arc[1].wins << 8) | (arc[0].cpu << 1) | arc[1].cpu | (arc_over ? 4 : 0);
    char t[40], *p = t;
    u16 i;
    if (b != shown[1])
    {
        shown[1] = b;
        p = put_s(p, arc[0].cpu ? "RED CPU  " : "RED 1P   ");
        p = put_u(p, arc[0].wins);
        p = put_s(p, !arc_over ? (arc[0].cpu ? " PRESS A BUTTON  " : "                 ") : arc[1].hp ? "   GREEN WINS    " : "    RED WINS     ");
        p = put_u(p, arc[1].wins);
        p = put_s(p, arc[1].cpu ? " CPU GREEN" : "  2P GREEN");
        *p = 0;
        hud_text(0, t);
    }
    if (a == shown[0]) return;
    shown[0] = a;
    for (i = 0; i < 38; i++)
    {
        bool left = i < 12, right = i >= 26, on = left ? i * 8 < arc[0].hp : right && (37 - i) * 8 < arc[1].hp;
        hud_rows[1][i] = !left && !right ? TILE_ATTR_FULL(PAL0, TRUE, FALSE, FALSE, TILE_FONT_INDEX) :
                         TILE_ATTR_FULL(on ? (left ? PAL1 : PAL3) : PAL0, TRUE, FALSE, FALSE, on ? (left ? 5 : 12) : 1);
    }
    DMA_queueDma(DMA_VRAM, hud_rows[1], VDP_getPlaneAddress(BG_A, 1, 1), 38, 2);
}

static void arcade_run(void)
{
    u32 last, start;
    u16 floor_last = 0, both = BUTTON_A | BUTTON_B | BUTTON_C | BUTTON_START;
    title = FALSE;
    mode = MODE_FIGHT;
    replaying = in_playback = TRUE;          /* a full track, not the planning tune */
    ball_view.result = ACTIVE;
    arcade = TRUE;
    arc[0].cpu = arc[1].cpu = TRUE;
    arc_new_round();
    duel_vram();
    for (u16 i = 0; i < 28; i++) VDP_drawTextFill("", 0, i, 40);
    hud_text(4, "A PUNCH B KICK C UPPERCUT BACK BLOCK");
    last = vtimer;
    while (TRUE)
    {
        u16 pad[2] = { JOY_readJoypad(JOY_1), JOY_readJoypad(JOY_2) }, ticks, i;
        u8 in[2], events = 0;
        start = prof_now();
        for (i = 0; i < 2; i++)
        {
            if (arc[i].cpu && (pad[i] & both)) { arc[i].cpu = FALSE; arc[i].wait = 0; }
            in[i] = (pad[i] & (i ? BUTTON_LEFT : BUTTON_RIGHT) ? ARC_FWD : 0) |
                    (pad[i] & (i ? BUTTON_RIGHT : BUTTON_LEFT) ? ARC_AWAY : 0) |
                    (pad[i] & (i ? BUTTON_DOWN : BUTTON_UP) ? ARC_UP : 0) |
                    (pad[i] & (i ? BUTTON_UP : BUTTON_DOWN) ? ARC_DOWN : 0) |
                    (pad[i] & BUTTON_A ? ARC_A : 0) | (pad[i] & BUTTON_B ? ARC_B : 0) | (pad[i] & BUTTON_C ? ARC_C : 0);
        }
        /* The fight keeps its speed when a picture is late. */
        ticks = (u16)(vtimer - last) >> 1;
        if (ticks > 2) arc_late++;
        if (ticks > 4) ticks = 4;
        if (!ticks) ticks = 1;
        last = vtimer;
        for (i = 0; i < ticks; i++) { arc_tick(in); events |= arc_events; }
        if (events) sound(events);
        arc_camera(ticks);
        body.points[SB_PELVIS].x = (fx)arc_mid_x << 8;
        body.points[SB_PELVIS].z = (fx)arc_mid_z << 8;
        view_points = body.points;
        if (!bot_pictures) { arc_project(); bot_job(0); }
        draw_fighter(0, FALSE);
        arc_hud();
        lines_deadline = 1;
        update_lines(TRUE);
        lines_deadline = (start / 262 + 2) * 262 - 32;
        if ((u16)(bot_pictures - floor_last) >= 3 && lines_job_run()) floor_last = bot_pictures;
        bot_job(lines_deadline + 16);
        lines_job_run();
        lines_deadline = 0;
#ifdef SB_SCRIPT
        /* tools/bench.sh: 50 seconds of the CPU against itself. */
        if (vtimer >= 3000)
        {
            char t[80], *p = put_u(put_s(t, "arcade: vbl "), vtimer);
            p = put_u(put_s(p, " pictures "), frames_drawn);
            p = put_u(put_s(p, " second fighter "), bot_pictures);
            p = put_u(put_s(p, " floors "), floor_builds);
            *p = 0;
            KDebug_Alert(t);
            KDebug_Alert("script end");
            while (TRUE);
        }
#endif
        while ((u16)(vtimer - last) < 1) ;
        next_frame();
    }
}
