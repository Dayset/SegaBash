/* VS mode's own loop, included by main.c. The title calls arcade_run and
 * gets the screen back when it returns. */
static void arc_centre(u16 row, const char *t, u16 pal)
{
    char line[40];
    u16 n = 0, i;
    while (t[n]) n++;
    for (i = 0; i < (38 - n) / 2; i++) line[i] = ' ';
    for (n = 0; (line[i] = t[n]); n++) i++;
    hud_text_pal(row, line, pal);
}

/* Names, rounds won and the clock on top, a bar of 12 cells each below. */
static void arc_hud(void)
{
    static u32 shown;
    static u16 bars;
    u16 sec = (arc_time + 29) / 30, hp = (arc[0].hp << 8) | (u8)arc[1].hp, i;
    u32 now = ((u32)sec << 16) | (arc[0].wins << 8) | (arc[1].wins << 4) | arc[1].cpu | 1UL << 31;
    if (now != shown)
    {
        static char t[] = "RED 1P     0      00      0  CPU GREEN";
        shown = now;
        t[11] = '0' + arc[0].wins;
        t[18] = '0' + divu(sec, 10);
        t[19] = '0' + modu(sec, 10);
        t[26] = '0' + arc[1].wins;
        memcpy(t + 29, arc[1].cpu ? "CPU" : " 2P", 3);
        hud_text(0, t);
        bars = ~hp;
    }
    if (hp == bars) return;
    bars = hp;
    for (i = 0; i < 38; i++)
    {
        bool left = i < 12, right = i > 25, on = left ? i * 8 < arc[0].hp : right && (37 - i) * 8 < arc[1].hp;
        /* Tiles 0 to 15 are plain colours. */
        hud_rows[1][i] = !left && !right ? TILE_ATTR_FULL(PAL0, TRUE, FALSE, FALSE, TILE_FONT_INDEX) :
                         TILE_ATTR_FULL(on ? (left ? PAL1 : PAL3) : PAL0, TRUE, FALSE, FALSE, on ? (left ? 5 : 12) : 1);
    }
    DMA_queueDma(DMA_VRAM, hud_rows[1], VDP_getPlaneAddress(BG_A, 1, hud_y[1]), 38, 2);
}

/* The line under the bars and the two at the bottom, when they change. */
static void arc_say(bool paused, bool waits)
{
    static const char *shown[3];
    static const char *const round[4] = { "ROUND 1", "ROUND 2", "ROUND 3", "LAST ROUND" };
    static const char *const win[3] = { "RED WINS", "GREEN WINS", "DRAW" };
    static char level[] = "LEVEL 1";
    const char *say = "", *keys = "A PUNCH  B KICK  C JUMP  BACK BLOCKS", *more = "";
    if (paused) { say = "PAUSE"; keys = "START GO ON   B TITLE"; }
    else if (waits) { say = arc_winner == 1 ? "RED WINS THE MATCH" : arc_winner == 2 ? "GREEN WINS THE MATCH" : "DRAW"; keys = "A FIGHT AGAIN   B TITLE"; }
    else if (arc_over > 25) say = win[arc_winner - 1];
    else if (arc_over) say = arc_time ? "KO" : "TIME";
    else if (arc_ready > 12) say = round[arc_round < 4 ? arc_round - 1 : 3];
    else if (arc_ready || arc_time > ARC_TIME - 15) say = "FIGHT";
    if (arc[1].cpu)
    {
        level[6] = '0' + arc_level;
        more = arc_ready > 12 || waits ? level : "2P  PRESS START";
    }
    if (shown[0] != say) { shown[0] = say; arc_centre(2, say, PAL2); }
    if (shown[1] != keys) { shown[1] = keys; arc_centre(3, keys, PAL0); }
    if (shown[2] != more) { shown[2] = more; arc_centre(4, more, PAL1); }
}

static u8 arc_buttons(u16 pad, bool right)
{
    return (pad & (right ? BUTTON_LEFT : BUTTON_RIGHT) ? ARC_FWD : 0) | (pad & (right ? BUTTON_RIGHT : BUTTON_LEFT) ? ARC_BACK : 0) |
           (pad & (right ? BUTTON_DOWN : BUTTON_UP) ? ARC_UP : 0) | (pad & (right ? BUTTON_UP : BUTTON_DOWN) ? ARC_DOWN : 0) |
           (pad & BUTTON_A ? ARC_A : 0) | (pad & BUTTON_B ? ARC_B : 0) | (pad & BUTTON_C ? ARC_C : 0);
}

static void arcade_run(void)
{
    u32 last, start;
    u16 was[2], floor_last, i;
    bool paused = FALSE, waits = FALSE, saved_bones = show_bones;
    for (i = 0; i < 28; i++) VDP_drawTextFill("", 0, i, 40);
    title = show_bones = FALSE;
    arcade = replaying = in_playback = TRUE;    /* a full track, not the planning tune */
    ball_view.result = ACTIVE;
    arc_seed = (u16)vtimer | 1;
    arc_level = 1;
    arc[0].cpu = FALSE; arc[1].cpu = TRUE;
    arc_new_match();
    arc_axis = arc_mid_x = arc_mid_z = 0;
    arc_scale = ARC_ZOOM;
    cam_pitch = cam_pitch_t = cam_presets[1].pitch;
    cam_cx = 160 << 4;                          /* the far scenery's middle */
    arc_vram();
    floor_last = bot_pictures;
    last = vtimer;
    was[0] = was[1] = 0xFFFF;
#ifdef SB_SCRIPT
    arc[0].cpu = TRUE;                          /* tools/bench.sh */
#endif
    arc_camera(0);
    arc_project();
    bot_job(0);
    while (TRUE)
    {
        u16 pad[2] = { JOY_readJoypad(JOY_1), JOY_readJoypad(JOY_2) }, both, ticks;
        u8 in[2], events = 0;
        start = prof_now();
        for (i = 0; i < 2; i++) in[i] = arc_buttons(pad[i], i);
        both = pad[0] & ~was[0];
        if (arc[1].cpu && (pad[1] & ~was[1] & BUTTON_START))
        {
            arc[1].cpu = paused = waits = FALSE;    /* a second player */
            arc_new_match();
        }
        else if (!arc[1].cpu) both |= pad[1] & ~was[1];
        was[0] = pad[0]; was[1] = pad[1];
        if ((paused || waits) && (both & BUTTON_B)) break;
        if (waits && (both & (BUTTON_A | BUTTON_START)))
        {
            if (arc[1].cpu && arc_winner == 1 && arc_level < ARC_LEVELS) arc_level++;
            waits = FALSE;
            arc_new_match();
        }
        else if (!waits && (both & BUTTON_START)) paused = !paused;
        /* The fight keeps its speed when a picture is late. */
        ticks = (u16)(vtimer - last) >> 1;
        if (ticks > 4) ticks = 4;
        if (!ticks) ticks = 1;
        last = vtimer;
        if (!paused)
            for (i = 0; i < ticks; i++) { waits = !arc_tick(in); events |= arc_events; }
        if (events) sound(events);
        arc_camera(paused ? 0 : ticks);
        body.points[SB_PELVIS].x = (fx)arc_mid_x << 8;     /* middle of the floor marks */
        body.points[SB_PELVIS].z = (fx)arc_mid_z << 8;
        view_points = body.points;
        draw_fighter(0, FALSE);
        arc_hud();
        arc_say(paused, waits);
        lines_deadline = 1;
        update_lines(TRUE);
        /* Two frames for a picture: the floor ahead of every third picture
         * of the second fighter, then he, then the floor again. */
        lines_deadline = (start / 262 + 2) * 262 - 32;
        if ((u16)(bot_pictures - floor_last) >= 3 && lines_job_run()) floor_last = bot_pictures;
        bot_job(lines_deadline + 16);
        lines_job_run();
        lines_deadline = 0;
#ifdef SB_SCRIPT
        if (vtimer >= 3000)
        {
            char t[80], *p = put_u(put_s(t, "vs: vbl "), vtimer);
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
    title = TRUE;
    show_bones = saved_bones;
    arcade = replaying = in_playback = FALSE;
    arc_vram();
    for (i = 0; i < 28; i++) VDP_drawTextFill("", 0, i, 40);
    reset_body();
    reset_movie();
    remember_pose();
    orbit_base = cam_yaw - 2 * (u16)vtimer;
}
