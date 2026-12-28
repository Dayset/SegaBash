/* Drawing the CPU fighter. ROM only, included by main.c.
 *
 * Two bodies of 30 sprites would break the VDP's limits of 20 sprites and
 * 320 pixels a line in most poses. So the bot is drawn in software: his 30
 * parts go back to front into 32x32 pixel blocks in RAM, in the 15 colours
 * of palette 3, and the finished blocks are sprites. He takes 1 to 4 on a
 * line. The parts exist shifted by every number of pixels in
 * bot_art.bin (tools/gen_bot_art.py), so a part is only masked in.
 *
 * A picture is a job of small steps that runs in what is left of each
 * frame, like the floor. The screen keeps the last whole picture, which
 * follows the camera meanwhile. The player's warrior is not touched by any
 * of this and moves every frame. */

__asm__(".section .rodata\n.balign 4\n.globl bot_art\nbot_art: .incbin \"src/bot_art.bin\"\n"
        ".balign 4\n.text\n");
extern const u8 bot_art[];
#define ART_BALL(hue, d, s) (((hue)*22 + (d) - 3)*8 + (s))
#define ART_BONE(hue, k, flip, s) (2*22*8 + (((hue)*42 + (k))*2 + (flip))*8 + (s))
#define ART_VISOR(v, b, s) (2*22*8 + 2*42*2*8 + ((v)*2 + (b))*8 + (s))

/* The football's tiles and the unused prop pool after them hold two sets
 * of blocks. Soccer loads the football again (duel_vram). */
#define FOOTBALL_FIRST 874       /* football_tile[0] */
#define BOT_TILE (BALL_TILE + FOOTBALL_FIRST)
#define BOT_GW 6
#define BOT_GH 5

static const u16 pal_duel[7] = {        /* palette 3, entries 8 to 14 */
    RGB3_3_3_TO_VDPCOLOR(0,0,0), RGB3_3_3_TO_VDPCOLOR(0,1,0),
    RGB3_3_3_TO_VDPCOLOR(0,2,1), RGB3_3_3_TO_VDPCOLOR(0,3,1),
    RGB3_3_3_TO_VDPCOLOR(1,5,2), RGB3_3_3_TO_VDPCOLOR(2,6,3),
    RGB3_3_3_TO_VDPCOLOR(5,7,5)
};

static sb_pose bot_pose;         /* planning */

typedef struct { u8 n, cell[BOT_BLOCKS]; s16 x, y; } bot_picture;
static bot_picture bot_shown;    /* x, y: first block from his hips */

static struct {
    u8 step;                     /* 0 idle, 1 points, 2 parts, 3.. draw, 255 send */
    u8 set;                      /* half of the tiles to write */
    u8 used;
    u16 id;
    s16 yaw, pitch, scale;       /* view of the last picture */
    s16 left, top;               /* screen corner of the block grid */
    s16 hips_x, hips_y;
    u32 *block[BOT_GW * BOT_GH];
    u8 cell[BOT_BLOCKS];
    s16 x[SB_POINT_COUNT], y[SB_POINT_COUNT], z[SB_POINT_COUNT];
} bj;
#define BOT_PARTS (DRAW_COUNT + 1)
static struct { s16 z, x, y; const s16 *art; } bot_part[BOT_PARTS];
static u8 bot_order[BOT_PARTS];
static u16 bot_pictures, bot_clipped;   /* counters for the tests */

static inline s16 bot_axis(u16 point, u16 axis)
{
    s16 a = bot_from->xyz[point][axis];
    return bot_mix ? a + ((m16(bot_to->xyz[point][axis] - a, bot_mix)) >> 8) : a;
}

/* n rows of a column: keep what the mask keeps, add the new pixels. */
static inline void blit_rows(u32 *to, const s16 **from, s16 n)
{
    const s16 *src = *from;
    void *jump;
    n = (32 - n) << 3;
    __asm__ volatile(
        "lea 1f(%%pc),%2\n\tjmp 0(%2,%3.w)\n1:\n\t.rept 32\n\t"
        "move.l (%0)+,%%d0\n\tand.l (%1),%%d0\n\tor.l (%0)+,%%d0\n\tmove.l %%d0,(%1)+\n\t"
        ".endr"
        : "+a"(src), "+a"(to), "=&a"(jump) : "d"(n) : "d0", "cc", "memory");
    *from = src;
}

/* An empty block from the pool the props use in other modes. */
static u32 *bot_block(u16 at)
{
    u32 *b, *p;
    u16 k;
    if (bj.used >= BOT_BLOCKS) { bot_clipped++; return NULL; }
    b = p = line_pool + bj.used * 128;
    bj.cell[bj.used++] = at;
    bj.block[at] = b;
    for (k = 8; k; k--)
    {
        *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 0;
        *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 0;
    }
    return b;
}

static void bot_blit(const s16 *art, s16 x, s16 y)
{
    s16 cols = *art++, col = x >> 3;
    for (; cols; cols--, col++)
    {
        s16 row = y + *art++, n = *art++;
        while (n)
        {
            s16 in = 32 - (row & 31), at;
            u32 *b;
            if (in > n) in = n;
            n -= in;
            if ((u16)col >= BOT_GW*4 || (u16)row >= BOT_GH*32)
            {
                bot_clipped++;
                art += in * 4;
                row += in;
                continue;
            }
            at = (row >> 5) * BOT_GW + (col >> 2);
            b = bj.block[at];
            if (!b && !(b = bot_block(at))) art += in * 4;
            else blit_rows(b + ((col & 3) << 5) + (row & 31), &art, in);
            row += in;
        }
    }
}

static inline const s16 *bot_image(u16 k)
{
    return (const s16 *)(bot_art + ((const u32 *)bot_art)[k]);
}

static void bot_ball(u16 d, u16 dia, u16 hue, s16 x, s16 y)
{
    x -= dia >> 1;
    bot_part[d].x = x;
    bot_part[d].y = y - (dia >> 1);
    bot_part[d].art = bot_image(ART_BALL(hue, dia, x & 7));
}

/* The same parts, sizes and order as the warrior's in build_sat. */
static void bot_make_parts(void)
{
    const draw_def *def = draw_defs;
    u16 d, head = 3;
    s16 i;
    for (d = 0; d < DRAW_COUNT; d++, def++)
    {
        s16 a = def->a, b = def->b, z = bj.z[a];
        u16 hue = def->pal == PAL2;       /* gold legs, all else green */
        if (a == b)
        {
            s16 factor = 256 + (z >> 3), dia;
            if (a == SB_NECK && z > bj.z[SB_HEAD] - 8) z = bj.z[SB_HEAD] - 8;
            if (factor < 230) factor = 230;
            if (factor > 282) factor = 282;
            dia = (m16((s16)(m16(a == SB_LUMBAR ? (3*def->dia)/2 : 2*def->dia, bj.scale) >> 6),
                       factor) + 2048) >> 12;
            if (dia < 3) dia = 3;
            if (dia > 24) dia = 24;
            if (!d) head = dia;
            bot_part[d].z = z;
            bot_ball(d, dia, hue, bj.x[a], bj.y[a]);
        }
        else
        {
            s16 dx = bj.x[b] - bj.x[a], dy = bj.y[b] - bj.y[a];
            s16 x = dx < 0 ? -dx : dx, y = dy < 0 ? -dy : dy, k, z2 = bj.z[b];
            bot_part[d].art = NULL;
            bot_part[d].z = (z < z2 ? z : z2) - 1;
            if (x >= CAPSULE_TABLE || y >= CAPSULE_TABLE || capsule_len[(x << 6) | y] < 5) continue;
            k = capsule_k[(x << 6) | y];
            x = bj.x[a] + dx/2 - 4*capsule_w[k];
            bot_part[d].x = x;
            bot_part[d].y = bj.y[a] + dy/2 - 4*capsule_h[k];
            bot_part[d].art = bot_image(ART_BONE(hue, k, (dx < 0) != (dy < 0), x & 7));
        }
    }
    /* Visor, as eyes_variant() and add_eyes(). */
    bot_part[d].art = NULL;
    bot_part[d].z = bj.z[SB_HEAD] + 3;
    if (head >= 12)
    {
        s16 u[3], l[3], c = yaw_sin(bj.yaw + 256), s = yaw_sin(bj.yaw), fx_, fz;
        for (i = 0; i < 3; i++)
        {
            u[i] = bot_axis(SB_CHEST, i) - bot_axis(SB_PELVIS, i);
            l[i] = bot_axis(SB_L_SHOULDER, i) - bot_axis(SB_R_SHOULDER, i);
        }
        fx_ = (m16(u[1], l[2]) - m16(u[2], l[1])) >> 6;
        fz = (m16(u[0], l[1]) - m16(u[1], l[0])) >> 6;
        if ((s16)((m16(fz, c) - m16(fx_, s)) >> 14) >= -20)
        {
            s16 across = (m16(fx_, c) + m16(fz, s)) >> 14;
            u16 big = head > 20, x = bj.x[SB_HEAD] - (big ? 12 : 8);
            bot_part[d].x = x;
            bot_part[d].y = bj.y[SB_HEAD] - (big ? 12 : 8);
            bot_part[d].art = bot_image(ART_VISOR(across < -70 ? 0 : across > 70 ? 2 : 1, big, x & 7));
        }
    }
    /* Far to near, over the order of the last picture. */
    for (i = 1; i < (s16)BOT_PARTS; i++)
    {
        u8 o = bot_order[i];
        s16 j = i;
        for (; j && bot_part[bot_order[j-1]].z > bot_part[o].z; j--) bot_order[j] = bot_order[j-1];
        bot_order[j] = o;
    }
}

static void bot_points(void)
{
    s16 c = yaw_sin(cam_yaw + 256), s = yaw_sin(cam_yaw);
    s16 low_x = 32767, high_x = -32768, low_y = 32767, high_y = -32768;
    u16 i;
    bj.id = bot_look_id;
    bj.yaw = cam_yaw; bj.pitch = cam_pitch; bj.scale = cam_scale;
    for (i = 0; i < SB_POINT_COUNT; i++)
    {
        s16 x = bot_axis(i, 0), y = bot_axis(i, 1), z = bot_axis(i, 2);
        screen_pt p = project(x, y, z);
        bj.x[i] = p.x; bj.y[i] = p.y;
        bj.z[i] = (m16(z, c) - m16(x, s)) >> 14;
        if (p.x < low_x) low_x = p.x;
        if (p.x > high_x) high_x = p.x;
        if (p.y < low_y) low_y = p.y;
        if (p.y > high_y) high_y = p.y;
    }
    /* Grid corner: the head is the largest part on the outline. */
    i = (m16(58, cam_scale) >> 10) + 2;
    bj.hips_x = bj.x[SB_PELVIS]; bj.hips_y = bj.y[SB_PELVIS];
    bj.left = low_x - i; bj.top = low_y - i;
    for (i = 0; i < SB_POINT_COUNT; i++) { bj.x[i] -= bj.left; bj.y[i] -= bj.top; }
    memset(bj.block, 0, sizeof bj.block);
    bj.used = 0;
}

/* Work on his picture until the deadline (0: finish it). */
static void bot_job(u32 deadline)
{
    if (!FIGHT) return;
    if (!bj.step)
    {
        if (bj.id == bot_look_id && bj.yaw == (s16)cam_yaw && bj.pitch == cam_pitch &&
            bj.scale == cam_scale) return;
        bj.step = 1;
    }
    for (;;)
    {
        /* Most lines a step can take, measured. */
        u16 need = bj.step == 1 ? 26 : bj.step == 2 ? 36 : bj.step == 255 ? 1 : 9;
        if (deadline && prof_now() + need >= deadline) return;
        if (bj.step == 1) { bot_points(); bj.step = 2; }
        else if (bj.step == 2) { bot_make_parts(); bj.step = 3; }
        else if (bj.step < 3 + BOT_PARTS)
        {
            u16 o = bot_order[bj.step - 3];
            if (bot_part[o].art) bot_blit(bot_part[o].art, bot_part[o].x, bot_part[o].y);
            if (++bj.step == 3 + BOT_PARTS) bj.step = 255;
        }
        else
        {
            u16 k;
            /* Both half sets fit one VBlank; sprites change with them. */
            DMA_queueDmaFast(DMA_VRAM, line_pool, (BOT_TILE + (bj.set ? BOT_BLOCKS*16 : 0)) * 32,
                             bj.used * 256, 2);
            for (k = 0; k < bj.used; k++) bot_shown.cell[k] = bj.cell[k] | (bj.set ? 0x80 : 0);
            bot_shown.n = bj.used;
            bot_shown.x = bj.left - bj.hips_x;
            bot_shown.y = bj.top - bj.hips_y;
            bj.set ^= 1;
            bj.step = 0;
            bot_pictures++;
            return;
        }
    }
}

/* His hips on screen, every frame. */
static void bot_place(void)
{
    s16 x = bot_axis(SB_PELVIS, 0), y = bot_axis(SB_PELVIS, 1), z = bot_axis(SB_PELVIS, 2);
    screen_pt p = project(x, y, z), f = project(x, 0, z);
    bot_x = p.x; bot_y = p.y;
    bot_foot_x = f.x; bot_foot_y = f.y;
    bot_h = y;
    bot_z = (m16(z, yaw_sin(cam_yaw + 256)) - m16(x, yaw_sin(cam_yaw))) >> 14;
}

/* His blocks as sprites after *spr. n is the number of the last one. */
static VDPSprite *bot_sprites(VDPSprite *spr, u16 *count)
{
    u16 k, n = *count;
    for (k = 0; k < bot_shown.n; k++)
    {
        u16 cell = bot_shown.cell[k] & 0x7F;
        s16 x = bot_x + bot_shown.x + (cell % BOT_GW) * 32, y = bot_y + bot_shown.y + (cell / BOT_GW) * 32;
        if (x <= -32 || x >= 320 || y <= -32 || y >= 224) continue;
        spr++;
        spr->y = y + 0x80;
        spr->size_link = (SPRITE_SIZE(4, 4) << 8) | ++n;
        spr->attribut = TILE_ATTR_FULL(PAL3, FALSE, FALSE, FALSE, BOT_TILE + k*16 +
                                       ((bot_shown.cell[k] & 0x80) ? BOT_BLOCKS*16 : 0));
        spr->x = x + 0x80;
    }
    *count = n;
    return spr;
}

/* Colours and tiles of a fight, or the usual ones. */
static void duel_vram(void)
{
    static bool gone;
    PAL_setColors(PAL3*16 + 8, FIGHT ? pal_duel : pal_gold + 8, 7, DMA_QUEUE);
    if (FIGHT)
    {
        gone = TRUE;
        bot_shown.n = 0;
        bj.step = 0; bj.id = bot_look_id - 1;
        if (!bot_order[1]) for (u16 i = 0; i < BOT_PARTS; i++) bot_order[i] = i;
    }
    else if (gone)
    {
        gone = FALSE;
        MASKED(VDP_loadTileData(sphere_tiles_all + FOOTBALL_FIRST*8, BOT_TILE, SPHERE_TILE_COUNT - FOOTBALL_FIRST, DMA));
    }
}
