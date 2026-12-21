/*
 * Palette motion demo: movement that looks like 60 Hz from fewer updates.
 *
 * Several positions of a ball are packed into one set of sprite tiles,
 * each position in its own bits of the 4-bit colour index. Rewriting one
 * palette line every refresh picks which position shows, so the ball
 * steps every frame while its sprite and tiles change only at 30 or 15 Hz.
 *
 *   2 positions x 2 bits: index = A | B << 2, 3 shades each (4 colours
 *                         with the backdrop). Palette "A" maps i to i & 3,
 *                         palette "B" maps i to i >> 2.
 *   4 positions x 1 bit:  bit k set = ball in frame k, one flat colour
 *                         (2 colours with the backdrop).
 *
 * Limit: an index whose shown bits are 0 still covers what is behind the
 * sprite, so those entries are painted the backdrop colour. The trick is
 * invisible only over a flat background.
 *
 *   15 Hz, 2 palettes: two packed tile sets, frames 0-1 and 2-3, both
 *                         built at the 15 Hz update. The palette flips
 *                         every frame and the sprite entry switches to
 *                         the second set on frame 2: 4 positions per
 *                         update with 4 colours.
 *
 * Rows, top to bottom: 60 Hz reference, plain 30 Hz, 30 Hz + 2 palettes,
 * plain 15 Hz, 15 Hz + 4 palettes, 15 Hz + 2 palettes.
 * Left/Right speed, A pause, B drop shadows (shadow/highlight mode), C step,
 * Start moves on to the arm, hybrid and 7.5 Hz screens.
 */
#include <genesis.h>
#include "demo.h"

#define BALL 24                 /* ball diameter, px */
#define BUF_W 64                /* packed image: two 32x24 sprites */
#define BUF_H 24
#define SPR_TILES 12            /* one 4x3 sprite */
#define T_PLAIN TILE_USER_INDEX
#define T_PACK2 (T_PLAIN + SPR_TILES)
#define T_PACK4 (T_PACK2 + 2 * SPR_TILES)
#define T_SET_A (T_PACK4 + 2 * SPR_TILES)
#define T_SET_B (T_SET_A + 2 * SPR_TILES)
#define T_SHADOW (T_SET_B + 2 * SPR_TILES)  /* 4x1 tiles */
#define T_SLOW (T_SHADOW + 4)              /* 7.5 Hz screen pack, 2 sprites */
#define SPEED_MAX 8

const u16 col[4] = {             /* backdrop, dark, mid, light */
    RGB24_TO_VDPCOLOR(0x102040), RGB24_TO_VDPCOLOR(0x802000),
    RGB24_TO_VDPCOLOR(0xE06020), RGB24_TO_VDPCOLOR(0xFFC080)
};

static u8 ball[BALL][BALL];             /* shade 0..3 */
static u8 pix[BUF_H][BUF_W];
static u32 plain_tiles[SPR_TILES * 8];
static u32 pack2_tiles[2 * SPR_TILES * 8];
static u32 pack4_tiles[2 * SPR_TILES * 8];
static u32 seta_tiles[2 * SPR_TILES * 8], setb_tiles[2 * SPR_TILES * 8];
u16 pal2[2][16], pal4[4][16];

static s16 speed = 3, steps;
static u32 frame;
static s16 ld2[2], ld4[4], lda[2], ldb[2]; /* offsets in the loaded tiles */
static s16 x2, x4, xa, xb;              /* packed sprite positions */
static u16 up2, up4, upab;              /* tile uploads since start */
static bool shadows;                    /* B: drop shadows on/off */
static u32 shadow_tiles[4 * 8];
static u16 busy_upd, busy_mid;          /* worst scanlines of work: update */
                                        /* frames (even) and frames between */

static void make_ball(void)
{
    s16 x, y;
    for (y = 0; y < BALL; y++)
        for (x = 0; x < BALL; x++)
        {
            s16 X = 2 * x + 1 - BALL, Y = 2 * y + 1 - BALL;
            s16 hx = X + 7, hy = Y + 9;     /* highlight up and left */
            s16 h = hx * hx + hy * hy;
            ball[y][x] = X * X + Y * Y > BALL * BALL ? 0
                       : h < 100 ? 3 : h < 400 ? 2 : 1;
        }
}

/* VDP sprite tiles run down each column first. */
static void pix_to_tiles(u32 *t, u16 sprites)
{
    u16 s, cx, cy, r, c;
    for (s = 0; s < sprites; s++)
        for (cx = 0; cx < 4; cx++)
            for (cy = 0; cy < 3; cy++)
                for (r = 0; r < 8; r++)
                {
                    const u8 *p = &pix[cy * 8 + r][s * 32 + cx * 8];
                    u32 v = 0;
                    for (c = 0; c < 8; c++) v = v << 4 | p[c];
                    *t++ = v;
                }
}

/* Draw frame k of n at x offset off[k] into its own index bits. */
static void build_pack(u32 *t, const s16 *off, u16 n)
{
    u16 k, x, y;
    memset(pix, 0, sizeof(pix));
    for (k = 0; k < n; k++)
        for (y = 0; y < BALL; y++)
            for (x = 0; x < BALL; x++)
            {
                u8 sh = ball[y][x];
                if (sh) pix[y][off[k] + x] |= n == 2 ? sh << (2 * k) : 1 << k;
            }
    pix_to_tiles(t, 2);
}

/* Ping-pong on a lattice so every step is exactly +-speed. */
static void set_speed(s16 v)
{
    speed = v;
    steps = (320 - BUF_W - 16) / v;
    frame = 0;
    ld2[0] = ld4[0] = lda[0] = ldb[0] = -1;
}

static s16 pos(u32 f)
{
    u32 n = f % (2 * steps);
    if (n > (u32)steps) n = 2 * steps - n;
    return 8 + speed * (s16)n;
}

/* At the start of each group the "game" computes the next n positions
 * and, only if their shape changed, rebuilds and uploads the tiles. */
static s16 group(u32 f, u16 n, s16 *ld, u32 *tiles, u16 vram, u16 *ups)
{
    s16 p[4], m, k;
    bool same = TRUE;
    for (k = 0; k < n; k++) p[k] = pos(f + k);
    m = p[0];
    for (k = 1; k < n; k++) if (p[k] < m) m = p[k];
    for (k = 0; k < n; k++)
    {
        p[k] -= m;
        if (p[k] != ld[k]) same = FALSE;
    }
    if (!same)
    {
        for (k = 0; k < n; k++) ld[k] = p[k];
        build_pack(tiles, ld, n);
        VDP_loadTileData(tiles, vram, 2 * SPR_TILES, DMA_QUEUE);
        (*ups)++;
    }
    return m;
}

static void put(VDPSprite *s, s16 x, s16 row, u16 tile, u16 pal, u8 link)
{
    s->y = (row * 4 + 1) * 8 + 0x80;
    s->size_link = SPRITE_SIZE(4, 3) << 8 | link;
    s->attribut = TILE_ATTR_FULL(pal, TRUE, FALSE, FALSE, tile);
    s->x = x + 0x80;
}

static void hud(void)
{
    char buf[64];
    sprintf(buf, "SPEED %u PX/FRAME   L/R  A PAUSE  C STEP", speed);
    VDP_drawText(buf, 0, 26);
    sprintf(buf, "UPLOADS %3u %3u %3u  LINES %2u UPD %2u MID",
            up2, up4, upab, busy_upd, busy_mid);
    VDP_drawText(buf, 0, 27);
}

static void ball_screen(void)
{
    u16 prev = BUTTON_START, i;
    bool paused = FALSE;

    VDP_clearPlane(BG_A, TRUE);
    VDP_drawText("60 HZ  SPRITE MOVES EVERY FRAME", 1, 0);
    VDP_drawText("30 HZ  SPRITE MOVES EVERY 2ND FRAME", 1, 4);
    VDP_drawText("30 HZ + 2 PALETTES, 4 COLOURS", 1, 8);
    VDP_drawText("15 HZ  SPRITE MOVES EVERY 4TH FRAME", 1, 12);
    VDP_drawText("15 HZ + 4 PALETTES, 2 COLOURS", 1, 16);
    VDP_drawText("15 HZ + 2 PALETTES, 4 COLOURS", 1, 20);
    set_speed(speed);
    hud();

    while (TRUE)
    {
        u16 t0 = VDP_getAdjustedVCounter();
        u16 joy = JOY_readJoypad(JOY_1), hit = joy & ~prev;
        VDPSprite *s = vdpSpriteCache;
        prev = joy;
        if (hit & BUTTON_START) return;
        if (hit & BUTTON_A) paused = !paused;
        if (hit & BUTTON_B) { shadows = !shadows; VDP_setHilightShadow(shadows); }
        if ((hit & BUTTON_RIGHT) && speed < SPEED_MAX) { set_speed(speed + 1); hud(); }
        if ((hit & BUTTON_LEFT) && speed > 1) { set_speed(speed - 1); hud(); }

        if (!paused || (hit & BUTTON_C))
        {
            u16 k2 = frame & 1, k4 = frame & 3;
            if (k2 == 0) x2 = group(frame, 2, ld2, pack2_tiles, T_PACK2, &up2);
            if (k4 == 0)
            {
                x4 = group(frame, 4, ld4, pack4_tiles, T_PACK4, &up4);
                xa = group(frame, 2, lda, seta_tiles, T_SET_A, &upab);
                xb = group(frame + 2, 2, ldb, setb_tiles, T_SET_B, &upab);
            }
            PAL_setColors(16, pal2[k2], 16, DMA_QUEUE);
            PAL_setColors(32, pal4[k4], 16, DMA_QUEUE);

            put(s++, pos(frame), 0, T_PLAIN, PAL3, 1);
            put(s++, pos(frame & ~1UL), 1, T_PLAIN, PAL3, 2);
            put(s++, x2, 2, T_PACK2, PAL1, 3);
            put(s++, x2 + 32, 2, T_PACK2 + SPR_TILES, PAL1, 4);
            put(s++, pos(frame & ~3UL), 3, T_PLAIN, PAL3, 5);
            put(s++, x4, 4, T_PACK4, PAL2, 6);
            put(s++, x4 + 32, 4, T_PACK4 + SPR_TILES, PAL2, 7);
            {   /* both sets were built at the 15 Hz update */
                s16 x = k4 < 2 ? xa : xb;
                u16 t = k4 < 2 ? T_SET_A : T_SET_B;
                put(s++, x, 5, t, PAL1, 8);
                put(s, x + 32, 5, t + SPR_TILES, PAL1, 0);
            }
            if (shadows)
            {   /* Shadow operator sprites under each ball, at its shown
                 * position, after the balls in the list so they draw below. */
                s16 sx[6];
                sx[0] = pos(frame);
                sx[1] = pos(frame & ~1UL);
                sx[2] = x2 + ld2[k2];
                sx[3] = pos(frame & ~3UL);
                sx[4] = x4 + ld4[k4];
                sx[5] = k4 < 2 ? xa + lda[k4] : xb + ldb[k4 - 2];
                for (i = 0; i < 6; i++)
                {
                    s->size_link = (s->size_link & 0xFF00) | (9 + i);
                    s++;
                    s->y = (i * 4 + 1) * 8 + 19 + 0x80;
                    s->size_link = SPRITE_SIZE(4, 1) << 8;
                    s->attribut = TILE_ATTR_FULL(PAL3, FALSE, FALSE, FALSE, T_SHADOW);
                    s->x = sx[i] + 4 + 0x80;
                }
            }
            VDP_updateSprites(shadows ? 15 : 9, DMA_QUEUE);
            frame++;
        }
        /* Work time up to here, HUD text excluded; worst of each 64 frames. */
        {
            u16 busy = (VDP_getAdjustedVCounter() - t0 + 262) % 262;
            u16 *worst = frame & 1 ? &busy_upd : &busy_mid;
            if (busy > *worst) *worst = busy;
            if ((frame & 63) == 0) { hud(); busy_upd = busy_mid = 0; }
        }
        SYS_doVBlankProcess();
    }
}

/*
 * 7.5 Hz screen: the game makes a new pose only every 8th frame.
 *
 *   60 Hz reference, true path every frame.
 *   7.5 Hz plain: the sprite jumps once per pose.
 *   7.5 Hz + 2 palettes, sprite every 2nd frame: one 2-palette pack per
 *   pose holds the ball and the ball one frame step ahead. The sprite moves
 *   two steps every 2nd frame and the palette shows the step between, so
 *   8 positions come from one pack. The packs for every step of -8..8 px
 *   are built once in RAM; a pose only queues one when the step changes.
 *   7.5 Hz, sprite every frame: positions interpolated per frame with
 *   plain tiles. The palette has nothing left to add for a rigid ball.
 *
 * Up/Down logic cost per pose, B which rows run, Left/Right speed,
 * A pause, C step, Start back to the ball screen.
 */
static u32 slow_packs[17][2 * SPR_TILES * 8];   /* frame step -8..8 */
static const u16 slow_cost[] = { 0, 20, 40, 80, 160 };

static void slow_burn(u16 lines)
{
    u16 t0 = VDP_getAdjustedVCounter();
    while ((u16)(VDP_getAdjustedVCounter() - t0 + 262) % 262 < lines) ;
}

static u16 slow_idle(void)
{
    u16 n = 0;
    while (GET_VDP_STATUS(VDP_VBLANK_FLAG)) ;
    while (!GET_VDP_STATUS(VDP_VBLANK_FLAG)) n++;
    return n;
}

static void slow_hud(u16 ci, u16 mode, u16 idle, u16 dma)
{
    static const char *const name[] = { "ALL     ", "60 HZ   ", "7.5 HZ  " };
    char buf[64];
    sprintf(buf, "SPEED %u L/R  LOGIC %3u LINES U/D   ", speed, slow_cost[ci]);
    VDP_drawText(buf, 0, 26);
    sprintf(buf, "B %s IDLE %3u%%  DMA %4u B/F  ", name[mode], idle, dma);
    VDP_drawText(buf, 0, 27);
}

static void slow_screen(void)
{
    u16 prev = BUTTON_START, i, cal, ci = 0, mode = 0, k;
    u32 f = 0, idle_sum = 0, dma_sum = 0;
    s16 p0 = 0, p8 = 0, D = 0, d = 0, loaded = 99;
    bool paused = FALSE;

    for (i = 0; i < 17; i++)
    {
        s16 h = (s16)i - 8, off[2];
        off[0] = h < 0 ? -h : 0;
        off[1] = h < 0 ? 0 : h;
        build_pack(slow_packs[i], off, 2);
    }
    VDP_clearPlane(BG_A, TRUE);
    VDP_drawText("60 HZ  TRUE PATH", 1, 0);
    VDP_drawText("7.5 HZ  SPRITE JUMPS PER POSE", 1, 4);
    VDP_drawText("7.5 HZ + 2 PAL, SPRITE EVERY 2ND FRAME", 1, 8);
    VDP_drawText("7.5 HZ, SPRITE EVERY FRAME", 1, 12);
    set_speed(speed);
    SYS_doVBlankProcess();
    cal = 1;
    for (k = 0; k < 4; k++) { u16 c = slow_idle(); if (c > cal) cal = c; SYS_doVBlankProcessEx(IMMEDIATELY); }
    p8 = pos(0);
    slow_hud(ci, mode, 100, 0);

    while (TRUE)
    {
        u16 joy = JOY_readJoypad(JOY_1), hit = joy & ~prev;
        bool ref = mode != 2, slow = mode != 1;
        prev = joy;
        if (hit & BUTTON_START) { VDP_clearPlane(BG_A, TRUE); return; }
        if (hit & BUTTON_A) paused = !paused;
        if (hit & BUTTON_B) mode = mode == 2 ? 0 : mode + 1;
        if ((hit & BUTTON_UP) && ci < 4) ci++;
        if ((hit & BUTTON_DOWN) && ci > 0) ci--;
        if ((hit & BUTTON_RIGHT) && speed < SPEED_MAX) set_speed(speed + 1);
        if ((hit & BUTTON_LEFT) && speed > 1) set_speed(speed - 1);
        if (hit & (BUTTON_B | BUTTON_UP | BUTTON_DOWN | BUTTON_LEFT | BUTTON_RIGHT))
        {
            f = 0;
            p8 = pos(0);
            slow_hud(ci, mode, 100, 0);
        }

        if (!paused || (hit & BUTTON_C))
        {
            VDPSprite *s = vdpSpriteCache;
            s16 xa;
            k = f & 7;
            if (slow && k == 0)             /* 7.5 Hz pose */
            {
                p0 = p8;
                p8 = pos(f + 8);
                slow_burn(slow_cost[ci]);
                D = p8 - p0;
                d = (D >= 0 ? D + 4 : D - 4) / 8;       /* one frame step, rounded */
                if (d > 8) d = 8;
                if (d < -8) d = -8;
                if (d != loaded)
                {
                    loaded = d;
                    VDP_loadTileData(slow_packs[d + 8], T_SLOW, 2 * SPR_TILES, DMA_QUEUE);
                    dma_sum += 2 * SPR_TILES * 32;
                }
            }
            if (ref) slow_burn(slow_cost[ci]);
            PAL_setColors(16, pal2[f & 1], 16, DMA_QUEUE);
            xa = p0 + (s16)((k & ~1) * D) / 8 - (d < 0 ? -d : 0);
            put(s++, pos(f), 0, T_PLAIN, PAL3, 1);
            put(s++, p0, 1, T_PLAIN, PAL3, 2);
            put(s++, xa, 2, T_SLOW, PAL1, 3);
            put(s++, xa + 32, 2, T_SLOW + SPR_TILES, PAL1, 4);
            put(s, p0 + (s16)(k * D) / 8, 3, T_PLAIN, PAL3, 0);
            VDP_updateSprites(5, DMA_QUEUE);
            dma_sum += 32 + 5 * 8;
            f++;
        }
        idle_sum += slow_idle();
        if ((f & 63) == 0 && !paused)
        {
            slow_hud(ci, mode, (u16)(idle_sum * 100 / ((u32)cal * 64)), (u16)(dma_sum / 64));
            idle_sum = dma_sum = 0;
        }
        SYS_doVBlankProcessEx(IMMEDIATELY);     /* slow_idle ended at VBlank */
    }
}

int main(bool hard)
{
    u16 pal0[16] = { 0 }, pal3[16] = { 0 };
    u16 i, k;
    (void)hard;

    for (i = 0; i < 16; i++)
    {
        pal2[0][i] = col[i & 3];
        pal2[1][i] = col[i >> 2];
        for (k = 0; k < 4; k++) pal4[k][i] = (i >> k) & 1 ? col[2] : col[0];
    }
    for (i = 0; i < 4; i++) pal3[i] = col[i];
    pal3[15] = RGB24_TO_VDPCOLOR(0x080810);  /* shadow operator in S/H mode */
    /* 24x6 ellipse of colour 15 in a 32x8 sprite: the drop shadow. */
    for (i = 0; i < 4 * 8; i++)
    {
        u16 c, x0 = (i >> 3) * 8, y = i & 7;
        u32 v = 0;
        for (c = 0; c < 8; c++)
        {
            s16 X = 2 * (x0 + c) + 1 - 24, Y = 2 * y + 1 - 6;
            v = v << 4 | (y < 6 && X * X * 9 + Y * Y * 144 <= 144 * 36 ? 15 : 0);
        }
        shadow_tiles[i] = v;
    }
    VDP_loadTileData(shadow_tiles, T_SHADOW, 4, DMA);
    /* High-priority empty tiles on plane B keep the screen unshadowed in
     * S/H mode; only the shadow sprites darken. */
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, TRUE, FALSE, FALSE, 0), 0, 0, 64, 32);
    pal0[0] = col[0];
    pal0[15] = RGB24_TO_VDPCOLOR(0xFFFFFF);
    PAL_setPalette(PAL0, pal0, DMA);
    PAL_setPalette(PAL1, pal2[0], DMA);
    PAL_setPalette(PAL2, pal4[0], DMA);
    PAL_setPalette(PAL3, pal3, DMA);
    VDP_setBackgroundColor(0);

    make_ball();
    memset(pix, 0, sizeof(pix));
    for (i = 0; i < BALL; i++) memcpy(pix[i], ball[i], BALL);
    pix_to_tiles(plain_tiles, 1);
    VDP_loadTileData(plain_tiles, T_PLAIN, SPR_TILES, DMA);

    while (TRUE)
    {
        ball_screen();
        arm_screen();
        hybrid_screen();
        slow_screen();
    }
    return 0;
}
