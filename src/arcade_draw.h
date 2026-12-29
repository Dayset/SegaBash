/* Screen of VS mode, included by main.c: the second fighter's picture and
 * the camera. Rules are in arcade.h, the loop in arcade_loop.h.
 *
 * Two bodies of 30 sprites would break the VDP's limits of 20 sprites and
 * 320 pixels a line in most poses. So the second one is drawn in software:
 * his parts go back to front into 32x32 pixel blocks in RAM, in the 15
 * colours of palette 3, and the finished blocks are sprites. He takes 1 to
 * 4 on a line. The parts exist shifted by every number of pixels in
 * bot_art.bin (tools/gen_bot_art.py), so a part is only masked in.
 *
 * A picture is a job of small steps that runs in what is left of each
 * frame, like the floor. The screen keeps the last whole picture, which
 * follows the camera meanwhile. */

__asm__(".section .rodata\n.balign 4\n.globl bot_art\nbot_art: .incbin \"src/bot_art.bin\"\n"
        ".balign 4\n.text\n");
extern const u8 bot_art[];
#define ART_BALL(hue, d, s) (((hue)*22 + (d) - 3)*8 + (s))
#define ART_BONE(hue, k, flip, s) (2*22*8 + (((hue)*42 + (k))*2 + (flip))*8 + (s))
#define ART_VISOR(v, b, s) (2*22*8 + 2*42*2*8 + ((v)*2 + (b))*8 + (s))

/* The football's tiles and the unused prop pool after them hold two sets
 * of blocks. arc_vram loads the football again. */
#define FOOTBALL_FIRST 874       /* football_tile[0] */
#define BOT_TILE (BALL_TILE + FOOTBALL_FIRST)
#define BOT_GW 6
#define BOT_GH 5

static const u16 pal_green[7] = {        /* palette 3, entries 8 to 14 */
    RGB3_3_3_TO_VDPCOLOR(0,0,0), RGB3_3_3_TO_VDPCOLOR(0,1,0),
    RGB3_3_3_TO_VDPCOLOR(0,2,1), RGB3_3_3_TO_VDPCOLOR(0,3,1),
    RGB3_3_3_TO_VDPCOLOR(1,5,2), RGB3_3_3_TO_VDPCOLOR(2,6,3),
    RGB3_3_3_TO_VDPCOLOR(5,7,5)
};

/* Per block its place in the grid, first used column and columns. */
typedef struct { u8 n, cell[BOT_BLOCKS], from[BOT_BLOCKS], wide[BOT_BLOCKS]; s16 x, y; } bot_picture;
static bot_picture bot_shown;    /* x, y: first block from his hips */

static struct {
    u8 step;                     /* 0 idle, 1 points, 2 parts, 3.. draw, 255 send */
    u8 set;                      /* half of the tiles to write */
    u8 used;
    bool wide;                   /* he may not fit the block grid */
    s16 yaw, pitch, scale;       /* view of the last picture */
    s16 left, top;               /* screen corner of the block grid */
    s16 hips_x, hips_y;
    u8 cell[BOT_BLOCKS];
    s16 x[SB_POINT_COUNT], y[SB_POINT_COUNT], z[SB_POINT_COUNT];
} bj;
#define BOT_PARTS (DRAW_COUNT + 1)
typedef struct { const s16 *art; s16 x, y; } bot_part_t;
__attribute__((externally_visible)) bot_part_t bot_part[BOT_PARTS];
__attribute__((externally_visible)) u32 *bot_cells[BOT_GW * BOT_GH];   /* column by column */
static s16 bot_depth[BOT_PARTS];
static u8 bot_order[BOT_PARTS];
/* His key, and the projection of a body standing where he does. */
static const sb_pose *bot_pose, *bot_drawn;
static floor_grid bot_grid;
static u16 bot_yaw;              /* camera against his facing */
static s16 bot_deep, bot_x, bot_y, bot_z, bot_foot_x, bot_foot_y, bot_h;
static u16 bot_pictures, bot_clipped;   /* counters for the tests */

/* Two pools of blocks, one drawn while the other waits for its DMA. They
 * lie in the recording, which this mode does not use. */
#define BOT_POOL ((u32 *)movie.pose + (bj.set ? BOT_BLOCKS * 128 : 0))
typedef char bot_pools_fit[sizeof movie.pose >= 2 * BOT_BLOCKS * 512 ? 1 : -1];
u32 *bot_block(u32 **at);
/* An empty block from the pool, or NULL.
 * Called from bot_draw with the place of its pointer in bj.block. */
__attribute__((used, externally_visible)) u32 *bot_block(u32 **at)
{
    u32 *b;
    if (bj.used >= BOT_BLOCKS) { bot_clipped++; return NULL; }
    b = BOT_POOL + bj.used * 128;
    bj.cell[bj.used++] = at - bot_cells;
    /* The top byte of an address is not wired up on a 68000. It collects
     * which of the four 8 pixel columns have pixels. */
    *at = (u32 *)((u32)b & 0xFFFFFF);
    b += 128;
    __asm__ volatile(
        "moveq #0,%%d1\n\tmoveq #0,%%d2\n\tmoveq #0,%%d3\n\tmoveq #0,%%d4\n\tmoveq #0,%%d5\n\t"
        "moveq #0,%%d6\n\tmoveq #0,%%d7\n\tmove.l %%d1,%%a1\n\tmove.l %%d1,%%a2\n\tmove.l %%d1,%%a3\n\t"
        ".rept 12\n\tmovem.l %%d1-%%d7/%%a1-%%a3,-(%0)\n\t.endr\n\tmovem.l %%d1-%%d7/%%a1,-(%0)"
        : "+a"(b) : : "d1", "d2", "d3", "d4", "d5", "d6", "d7", "a1", "a2", "a3", "memory");
    return b;
}

/* Mask the images of n parts into the blocks, in bot_draw.s. An image is
 * 8 pixel columns: first row and rows, then per row the mask of what
 * stays and the new pixels. */
void bot_draw(const u8 *order, u32 n);

static inline const s16 *bot_image(u16 k)
{
    return (const s16 *)(bot_art + ((const u32 *)bot_art)[k]);
}

/* Which visor a key shows, 255 from behind. As eyes_variant. */
static u8 arc_eyes(const sb_pose *pose, u16 yaw)
{
    const s16 (*p)[3] = pose->xyz;
    s16 u[3], l[3], fx_, fz, c = arc_cos(yaw), s = arc_sin(yaw), across;
    u16 i;
    for (i = 0; i < 3; i++)
    {
        u[i] = p[SB_CHEST][i] - p[SB_PELVIS][i];
        l[i] = p[SB_L_SHOULDER][i] - p[SB_R_SHOULDER][i];
    }
    fx_ = (m16(u[1], l[2]) - m16(u[2], l[1])) >> 6;
    fz = (m16(u[0], l[1]) - m16(u[1], l[0])) >> 6;
    if ((s16)((m16(fz, c) - m16(fx_, s)) >> 14) < -20) return 255;
    across = (m16(fx_, c) + m16(fz, s)) >> 14;
    return across < -70 ? 0 : across > 70 ? 2 : 1;
}

/* The same parts, sizes and order as the warrior's in build_sat, except
 * that all of him is as large as his distance makes his hips, and without
 * the neck and the upper arm bones, which the parts round them hide. */
static void bot_make_parts(void)
{
    const draw_def *def = draw_defs;
    static u8 ball_half[DRAW_COUNT];
    static const u32 *ball_image[DRAW_COUNT];
    static s16 ball_size;
    u16 d, head;
    s16 i = 256 + (bj.z[SB_PELVIS] >> 3), size;
    size = m16(bj.scale, i < 230 ? 230 : i > 282 ? 282 : i) >> 8;
    if (size != ball_size)
    {
        ball_size = size;
        for (d = 0; d < DRAW_COUNT; d++)
        {
            s16 dia = (m16(def[d].a == SB_LUMBAR ? (3*def[d].dia)/2 : 2*def[d].dia, size) + 512) >> 10;
            if (dia < 3) dia = 3;
            if (dia > 24) dia = 24;
            if (dia == 9 || dia == 17) dia--;       /* as arc_vram */
            ball_half[d] = dia >> 1;
            ball_image[d] = (const u32 *)bot_art + ART_BALL(def[d].pal == PAL2, dia, 0);
        }
    }
    head = m16(116, size) >> 10;
    for (d = 0; d < DRAW_COUNT; d++, def++)
    {
        s16 a = def->a, b = def->b, z = bj.z[a], x = bj.x[a], y = bj.y[a];
        u16 hue = def->pal == PAL2;       /* gold legs, all else green */
        bot_depth[d] = z;
        if (a == SB_NECK) continue;
        if (a == b)
        {
            bot_part[d].x = x -= ball_half[d];
            bot_part[d].y = y - ball_half[d];
            bot_part[d].art = (const s16 *)(bot_art + ball_image[d][x & 7]);
        }
        else
        {
            s16 dx = bj.x[b] - x, dy = bj.y[b] - y, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
            u16 k;
            bot_part[d].art = NULL;
            if (a == SB_R_SHOULDER || a == SB_L_SHOULDER) continue;
            bot_depth[d] = (z < bj.z[b] ? z : bj.z[b]) - 1;
            if (ax >= CAPSULE_TABLE || ay >= CAPSULE_TABLE || capsule_len[(ax << 6) | ay] < 5) continue;
            k = capsule_k[(ax << 6) | ay];
            bot_part[d].x = x += dx/2 - 4*capsule_w[k];
            bot_part[d].y = y + dy/2 - 4*capsule_h[k];
            bot_part[d].art = bot_image(ART_BONE(hue, k, (dx < 0) != (dy < 0), x & 7));
        }
    }
    /* Visor, as eyes_variant() and add_eyes(). */
    bot_part[d].art = NULL;
    bot_depth[d] = bj.z[SB_HEAD] + 3;
    if (head >= 12)
    {
        u8 v = arc_eyes(bot_pose, bot_yaw);
        if (v != 255)
        {
            u16 big = head > 20, x = bj.x[SB_HEAD] - (big ? 12 : 8);
            bot_part[d].x = x;
            bot_part[d].y = bj.y[SB_HEAD] - (big ? 12 : 8);
            bot_part[d].art = bot_image(ART_VISOR(v, big, x & 7));
        }
    }
    if (bj.wide)
        for (d = 0; d < BOT_PARTS; d++)
            if (bot_part[d].art && ((u16)bot_part[d].x > BOT_GW*32 - 40 || (u16)bot_part[d].y > BOT_GH*32 - 32))
            {
                bot_part[d].art = NULL;
                bot_clipped++;
            }
    /* Far to near, over the order of the last picture. */
    for (i = 1; i < (s16)BOT_PARTS; i++)
    {
        u8 *to = bot_order + i, o = *to;
        s16 z = bot_depth[o];
        for (; to != bot_order && bot_depth[to[-1]] > z; to--) *to = to[-1];
        *to = o;
    }
}

/* A key on the screen: x, y, and depth towards the camera. */
static void arc_points(const sb_pose *pose, const floor_grid *g, u16 yaw, s16 deep, s16 *sx, s16 *sy, s16 *sz)
{
    s16 c = arc_cos(yaw), s = arc_sin(yaw), ax = g->xx, az = g->zx, yx = g->xy, yy = g->yy, yz = g->zy;
    s16 kx = g->x, ky = g->y;
    const s16 *p = pose->xyz[0];
    u16 i;
    for (i = SB_POINT_COUNT; i; i--)
    {
        s16 x = *p++, y = *p++, z = *p++;
        *sz++ = (s16)((m16(z, c) - m16(x, s)) >> 14) + deep;
        *sy++ = (s16)((m16(x, yx) + m16(y, yy) + m16(z, yz)) >> 16) + ky;
        *sx++ = (s16)((m16(x, ax) + m16(z, az)) >> 16) + kx;
    }
}

static void bot_points(void)
{
    s16 low_x = 32767, high_x = -32768, low_y = 32767, high_y = -32768;
    u16 i;
    bot_drawn = bot_pose;
    bj.yaw = bot_yaw; bj.pitch = cam_pitch; bj.scale = cam_scale;
    arc_points(bot_pose, &bot_grid, bot_yaw, bot_deep, bj.x, bj.y, bj.z);
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        s16 x = bj.x[i], y = bj.y[i];
        if (x < low_x) low_x = x;
        if (x > high_x) high_x = x;
        if (y < low_y) low_y = y;
        if (y > high_y) high_y = y;
    }
    /* Grid corner: the chest is the largest part. */
    i = (m16(66, cam_scale) >> 10) + 2;
    bj.hips_x = bj.x[SB_PELVIS]; bj.hips_y = bj.y[SB_PELVIS];
    bj.left = low_x - i; bj.top = low_y - i;
    for (i = 0; i < SB_POINT_COUNT; i++) { bj.x[i] -= bj.left; bj.y[i] -= bj.top; }
    bj.wide = high_x - low_x > BOT_GW*32 - 40 || high_y - low_y > BOT_GH*32 - 32;
    memset(bot_cells, 0, sizeof bot_cells);
    bj.used = 0;
}

static bool bot_stale(void)
{
    return bj.step || bot_drawn != bot_pose || bj.yaw != (s16)bot_yaw || bj.pitch != cam_pitch ||
           bj.scale != cam_scale;
}

/* Work on his picture until the deadline (0: finish it). */
static void bot_job(u32 deadline)
{
    bool sent = FALSE;           /* one picture a frame */
    for (;;)
    {
        /* Most lines a step can take, measured. */
        u16 need = bj.step < 2 ? 50 : bj.step == 2 ? 66 : bj.step == 255 ? 4 : 23;
        if (!bj.step && !bot_stale()) return;
        if ((sent && bj.step == 255) || (deadline && prof_now() + need >= deadline)) return;
        if (bj.step < 2) { bot_points(); bj.step = 2; }
        else if (bj.step == 2) { bot_make_parts(); bj.step = 3; }
        else if (bj.step < 3 + BOT_PARTS)
        {
            /* A few at a time: asking for the time costs as much as a small part. */
            u16 n = 3 + BOT_PARTS - bj.step;
            if (n > 3) n = 3;
            bot_draw(bot_order + bj.step - 3, n);
            bj.step += n;
            if (bj.step == 3 + BOT_PARTS) bj.step = 255;
        }
        else
        {
            u16 k;
            /* Both half sets fit one VBlank; sprites change with them. */
            DMA_queueDmaFast(DMA_VRAM, BOT_POOL, (BOT_TILE + (bj.set ? BOT_BLOCKS*16 : 0)) * 32,
                             bj.used * 256, 2);
            for (k = 0; k < bj.used; k++)
            {
                static const u8 first[16] = { 0,0,1,0,2,0,1,0,3,0,1,0,2,0,1,0 },
                                last[16] = { 0,0,1,1,2,2,2,2,3,3,3,3,3,3,3,3 };
                u8 used = *(u8 *)&bot_cells[bj.cell[k]], from = first[used], to = last[used];
                bot_shown.cell[k] = bj.cell[k] | (bj.set ? 0x80 : 0);
                bot_shown.from[k] = from;
                bot_shown.wide[k] = to - from + 1;
            }
            bot_shown.n = bj.used;
            bot_shown.x = bj.left - bj.hips_x;
            bot_shown.y = bj.top - bj.hips_y;
            bj.set ^= 1;
            bj.step = 0;
            bot_pictures++;
            sent = TRUE;
            if (!deadline) return;
        }
    }
}

/* His blocks as sprites after *spr. n is the number of the last one. */
static VDPSprite *bot_sprites(VDPSprite *spr, u16 *count)
{
    u16 k, n = *count;
    for (k = 0; k < bot_shown.n; k++)
    {
        u16 cell = bot_shown.cell[k] & 0x7F;
        s16 x = bot_x + bot_shown.x + (cell / BOT_GH) * 32, y = bot_y + bot_shown.y + (cell % BOT_GH) * 32;
        u16 from = bot_shown.from[k];
        x += from * 8;
        if (x <= -32 || x >= 320 || y <= -32 || y >= 224) continue;
        spr++;
        spr->y = y + 0x80;
        spr->size_link = (SPRITE_SIZE(bot_shown.wide[k], 4) << 8) | ++n;
        spr->attribut = TILE_ATTR_FULL(PAL3, FALSE, FALSE, FALSE, BOT_TILE + k*16 + from*4 +
                                       ((bot_shown.cell[k] & 0x80) ? BOT_BLOCKS*16 : 0));
        spr->x = x + 0x80;
    }
    *count = n;
    return spr;
}

/* His colours and tiles, or the usual ones. */
static void arc_vram(void)
{
    u16 i;
    PAL_setColors(PAL3*16 + 8, arcade ? pal_green : pal_gold + 8, 7, DMA_QUEUE);
    bot_shown.n = 0;
    bj.step = 0;
    bot_drawn = NULL;
    if (!arcade) MASKED(VDP_loadTileData(sphere_tiles_all + FOOTBALL_FIRST*8, BOT_TILE, SPHERE_TILE_COUNT - FOOTBALL_FIRST, DMA));
    else for (i = 0; i < BOT_PARTS; i++) bot_order[i] = i;
    /* Joints just over a sprite size take the one below, so two bodies
     * fit on a line. */
    init_dia_tables();
    if (arcade) { ball_look[9] = ball_look[8]; ball_look[17] = ball_look[16]; }
}

/* The warrior's parts in VS: without those that the ones round them hide
 * (as bot_make_parts), and with light gold far away too, since the dark
 * golds are the second fighter's greens. */
static void arc_slots(void)
{
    const draw_def *def = draw_defs;
    u16 d;
    for (d = 0; d < DRAW_COUNT; d++, def++)
        if (def->a == SB_NECK || (def->a != def->b && (def->a == SB_R_SHOULDER || def->a == SB_L_SHOULDER))) slot_z[d] = -32768;
        else if (def->pal == PAL3 && def->a == def->b && slot_z[d] < FAR_Z) slot_spr[d].attribut -= sphere_tile_dark[0] - sphere_tile[0];
}

static s16 arc_mid_x, arc_mid_z, arc_scale;
static u16 arc_axis;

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

/* Camera: turns with the line between the two. It comes round at the start
 * of a round and goes on round after the end. */
static void arc_camera(u16 ticks)
{
    static u16 spin;
    s16 dx = arc[1].x - arc[0].x, dz = arc[1].z - arc[0].z, c = arc_cos(arc_axis), s = arc_sin(arc_axis);
    s16 ahead = (s16)((m16(dx, c) - m16(dz, s)) >> 14), side = (s16)((m16(dx, s) + m16(dz, c)) >> 14);
    s16 want;
    arc_axis = (arc_axis - (arc_turn(ahead, side, 48) >> 2)) & 1023;
    if (arc_ready) spin = arc_ready * 11;
    else if (arc_over > 25) spin += 4 * ticks;
    else spin = 0;
    cam_yaw = cam_yaw_t = (0 - arc_axis - 40 + spin) & YAW_MASK;
    if (ahead < 0) ahead = -ahead;
    want = ahead > 800 ? (s16)divu(m16(ARC_ZOOM, 800), ahead) : ARC_ZOOM;
    arc_scale += want > arc_scale ? 1 : want < arc_scale ? -1 : 0;
    cam_scale = arc_scale;
    arc_mid_x += (((arc[0].x + arc[1].x) >> 1) - arc_mid_x) >> 2;
    arc_mid_z += (((arc[0].z + arc[1].z) >> 1) - arc_mid_z) >> 2;
}

/* Everything build_sat needs, from the two keys. */
static void arc_project(void)
{
    s16 sc = (cam_scale*11 + 5)/10, c = arc_cos(cam_yaw), s = arc_sin(cam_yaw);
    u16 k;
    arc_coef(&grid, cam_yaw, sc);
    grid.x = 160 - (s16)((m16(arc_mid_x, grid.xx) + m16(arc_mid_z, grid.zx)) >> 16);
    grid.y = 186 - (s16)((m16(arc_mid_x, grid.xy) + m16(arc_mid_z, grid.zy)) >> 16);
    for (k = 0; k < 2; k++)
    {
        const arc_man *m = &arc[k];
        const sb_pose *pose = arc_pose(m);
        const s16 *hips = pose->xyz[SB_PELVIS];
        floor_grid g;
        u16 yaw = (cam_yaw + m->face) & YAW_MASK;
        s16 deep = (s16)((m16(m->z, c) - m16(m->x, s)) >> 14), hx, hy;
        arc_coef(&g, yaw, sc);
        g.x = grid.x + (s16)((m16(m->x, grid.xx) + m16(m->z, grid.zx)) >> 16);
        g.y = grid.y + (s16)((m16(m->x, grid.xy) + m16(m->z, grid.zy)) >> 16);
        hx = (s16)((m16(hips[0], g.xx) + m16(hips[2], g.zx)) >> 16);
        hy = (s16)((m16(hips[0], g.xy) + m16(hips[2], g.zy)) >> 16);
        /* Walking is on the spot, the rules move him. */
        if (m->move == A_STEP || m->move == A_BACK) { g.x -= hx; g.y -= hy; }
        hx += g.x; hy += g.y;               /* the floor under his hips */
        if (!k)
        {
            shadow_x = hx; shadow_y = hy; shadow_h = hips[1];
            arc_points(pose, &g, yaw, deep, proj_x, proj_y, proj_z);
            continue;
        }
        bot_pose = pose; bot_grid = g; bot_yaw = yaw; bot_deep = deep;
        bot_foot_x = bot_x = hx; bot_foot_y = hy; bot_h = hips[1];
        bot_y = hy + (s16)(m16(hips[1], g.yy) >> 16);
        bot_z = deep + (s16)((m16(hips[2], arc_cos(yaw)) - m16(hips[0], arc_sin(yaw))) >> 14);
    }
}
