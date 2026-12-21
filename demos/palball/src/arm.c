/*
 * Arm screen: the same trick on a swinging two-joint arm of 5 balls.
 *
 *   Left:   60 Hz reference, the true pose every frame.
 *   Middle: 15 Hz + 2 palettes. At each update the game knows this pose and
 *           the next one; the 4 in-between positions of every ball go out as
 *           two 2-palette tile sets (frames 0-1, 2-3). Each set is picked
 *           from a ROM table by the ball's step (dx, dy) and DMAed, so the
 *           CPU builds no tiles. (Building them in C cost about 115 lines.)
 *   Right:  15 Hz + sprite lerp. Same two poses, but each frame only the
 *           sprite positions are interpolated, with plain ball tiles.
 *
 * Up/Down sets a stand-in for the game's own work per pose (physics,
 * projection, sorting) as scanlines of busy wait. The 60 Hz arm pays it
 * every frame, the 15 Hz arms once per 4 frames. B picks which arms run,
 * and the bottom line shows the CPU left idle, averaged over 64 frames. Left/Right swing speed, A pause, C step,
 * Start back to the ball screen.
 */
#include <genesis.h>
#include "demo.h"
#include "packs.h"

#define D 12                    /* ball diameter */
#define NB 5                    /* shoulder, upper mid, elbow, fore mid, hand */
#define SEG 24                  /* upper arm and forearm length */
#define PK_TILES 9
#define T_BALL12 (TILE_USER_INDEX + 120)
#define T_PACKS (T_BALL12 + 4)  /* NB balls x 2 sets x 9 tiles */
#define SHOULDER_Y 64

static const s8 sin8[256] = {
       0,    3,    6,    9,   12,   16,   19,   22,   25,   28,   31,   34,   37,   40,   43,   46,
      49,   51,   54,   57,   60,   63,   65,   68,   71,   73,   76,   78,   81,   83,   85,   88,
      90,   92,   94,   96,   98,  100,  102,  104,  106,  107,  109,  111,  112,  113,  115,  116,
     117,  118,  120,  121,  122,  122,  123,  124,  125,  125,  126,  126,  126,  127,  127,  127,
     127,  127,  127,  127,  126,  126,  126,  125,  125,  124,  123,  122,  122,  121,  120,  118,
     117,  116,  115,  113,  112,  111,  109,  107,  106,  104,  102,  100,   98,   96,   94,   92,
      90,   88,   85,   83,   81,   78,   76,   73,   71,   68,   65,   63,   60,   57,   54,   51,
      49,   46,   43,   40,   37,   34,   31,   28,   25,   22,   19,   16,   12,    9,    6,    3,
       0,   -3,   -6,   -9,  -12,  -16,  -19,  -22,  -25,  -28,  -31,  -34,  -37,  -40,  -43,  -46,
     -49,  -51,  -54,  -57,  -60,  -63,  -65,  -68,  -71,  -73,  -76,  -78,  -81,  -83,  -85,  -88,
     -90,  -92,  -94,  -96,  -98, -100, -102, -104, -106, -107, -109, -111, -112, -113, -115, -116,
    -117, -118, -120, -121, -122, -122, -123, -124, -125, -125, -126, -126, -126, -127, -127, -127,
    -127, -127, -127, -127, -126, -126, -126, -125, -125, -124, -123, -122, -122, -121, -120, -118,
    -117, -116, -115, -113, -112, -111, -109, -107, -106, -104, -102, -100,  -98,  -96,  -94,  -92,
     -90,  -88,  -85,  -83,  -81,  -78,  -76,  -73,  -71,  -68,  -65,  -63,  -60,  -57,  -54,  -51,
     -49,  -46,  -43,  -40,  -37,  -34,  -31,  -28,  -25,  -22,  -19,  -16,  -12,   -9,   -6,   -3
};

static u8 ball12[D][D];
static u32 ball_tiles[4 * 8];
static s16 pk_x[NB][2], pk_y[NB][2];    /* sprite corner of each set */
static s16 now_x[NB], now_y[NB], nxt_x[NB], nxt_y[NB];
static u16 rate = 2;                    /* angle steps per frame, x1/4 */

static void make_ball12(void)
{
    s16 x, y;
    for (y = 0; y < D; y++)
        for (x = 0; x < D; x++)
        {
            s16 X = 2 * x + 1 - D, Y = 2 * y + 1 - D;
            s16 hx = X + 4, hy = Y + 5, h = hx * hx + hy * hy;
            ball12[y][x] = X * X + Y * Y > D * D ? 0 : h < 30 ? 3 : h < 110 ? 2 : 1;
        }
}

/* Ball centres for the pose at frame f, shoulder at (sx, SHOULDER_Y). */
static void pose(u32 f, s16 sx, s16 *x, s16 *y)
{
    u16 t = (u16)((f * rate) >> 2);
    u8 a1 = 64 + (sin8[t & 255] * 48 >> 7);                 /* swing */
    u8 a2 = a1 + 40 + (sin8[(2 * t + 64) & 255] * 32 >> 7);  /* elbow */
    s16 ex = sx + (sin8[(a1 + 64) & 255] * SEG >> 7);
    s16 ey = SHOULDER_Y + (sin8[a1] * SEG >> 7);
    s16 hx = ex + (sin8[(a2 + 64) & 255] * SEG >> 7);
    s16 hy = ey + (sin8[a2] * SEG >> 7);
    x[0] = sx; y[0] = SHOULDER_Y;
    x[1] = (sx + ex) >> 1; y[1] = (SHOULDER_Y + ey) >> 1;
    x[2] = ex; y[2] = ey;
    x[3] = (ex + hx) >> 1; y[3] = (ey + hy) >> 1;
    x[4] = hx; y[4] = hy;
}

static s16 lerp(s16 a, s16 b, u16 k) { return a + ((b - a) * (s16)k) / 4; }

static void spr(VDPSprite *s, s16 x, s16 y, u8 w, u16 tile, u16 pal, u8 link)
{
    s->y = y + 0x80;
    s->size_link = SPRITE_SIZE(w, w) << 8 | link;
    s->attribut = TILE_ATTR_FULL(pal, TRUE, FALSE, FALSE, tile);
    s->x = x + 0x80;
}

static const u16 costs[] = { 0, 20, 40, 80, 160 };
static const char *const mode_name[] = { "ALL 3 ", "60 HZ ", "PACKED", "LERP  " };
static u16 cost_i, mode;

/* Stand-in for game logic: wait this many scanlines. */
static void burn(u16 lines)
{
    u16 t0 = VDP_getAdjustedVCounter();
    while ((u16)(VDP_getAdjustedVCounter() - t0 + 262) % 262 < lines) ;
}

/* Count spins from now until VBlank, skipping any VBlank we are in. */
static u16 idle_spin(void)
{
    u16 n = 0;
    while (GET_VDP_STATUS(VDP_VBLANK_FLAG)) ;
    while (!GET_VDP_STATUS(VDP_VBLANK_FLAG)) n++;
    return n;
}

static void arm_hud(u16 idle)
{
    char buf[64];
    sprintf(buf, "SPEED %u L/R  LOGIC %3u LINES U/D   ", rate, costs[cost_i]);
    VDP_drawText(buf, 0, 26);
    sprintf(buf, "B ARMS: %s   CPU IDLE %3u%%   ", mode_name[mode], idle);
    VDP_drawText(buf, 0, 27);
}

void arm_screen(void)
{
    u16 prev = BUTTON_START, x, y, b, cal;
    u32 f = 0, idle_sum = 0;
    bool paused = FALSE;

    make_ball12();
    for (x = 0; x < 2; x++)                 /* plain 16x16 ball, 2x2 tiles */
        for (y = 0; y < 2; y++)
            for (b = 0; b < 8; b++)
            {
                u32 v = 0;
                u16 c, py = y * 8 + b;
                for (c = 0; c < 8; c++)
                {
                    s16 px = x * 8 + c - 2, qy = py - 2;
                    v = v << 4 | (px >= 0 && px < D && qy >= 0 && qy < D ? ball12[qy][px] : 0);
                }
                ball_tiles[(x * 2 + y) * 8 + b] = v;
            }
    VDP_loadTileData(ball_tiles, T_BALL12, 4, DMA);

    VDP_clearPlane(BG_A, TRUE);
    VDP_drawText("60 HZ", 4, 1);
    VDP_drawText("15 HZ+2 PAL", 15, 1);
    VDP_drawText("15 HZ+LERP", 27, 1);
    VDP_drawText("TRUE POSE", 2, 22);
    VDP_drawText("PACKED TILES", 13, 22);
    VDP_drawText("SPRITES MOVED", 27, 22);
    SYS_doVBlankProcess();
    cal = idle_spin();                      /* a frame with no work */
    arm_hud(100);
    pose(0, 160, nxt_x, nxt_y);

    while (TRUE)
    {
        u16 joy = JOY_readJoypad(JOY_1), hit = joy & ~prev;
        bool ref = mode != 2 && mode != 3, pk = mode == 0 || mode == 2;
        bool lp = mode == 0 || mode == 3;
        prev = joy;
        if (hit & BUTTON_START) { VDP_clearPlane(BG_A, TRUE); return; }
        if (hit & BUTTON_A) paused = !paused;
        if (hit & BUTTON_B) mode = (mode + 1) & 3;
        if ((hit & BUTTON_UP) && cost_i < 4) cost_i++;
        if ((hit & BUTTON_DOWN) && cost_i > 0) cost_i--;
        if ((hit & BUTTON_RIGHT) && rate < 8) rate++;
        if ((hit & BUTTON_LEFT) && rate > 1) rate--;
        if (hit & (BUTTON_B | BUTTON_UP | BUTTON_DOWN | BUTTON_LEFT | BUTTON_RIGHT))
        {
            f &= ~3UL;
            pose(f, 160, nxt_x, nxt_y);
            arm_hud(100);
        }

        if (!paused || (hit & BUTTON_C))
        {
            VDPSprite *s = vdpSpriteCache;
            s16 rx[NB], ry[NB];
            u16 k = f & 3, n = 0;

            if (k == 0 && (pk || lp))       /* 15 Hz update: one new pose */
            {
                memcpy(now_x, nxt_x, sizeof(now_x));
                memcpy(now_y, nxt_y, sizeof(now_y));
                pose(f + 4, 160, nxt_x, nxt_y);
                burn(costs[cost_i]);
                if (pk)
                    for (b = 0; b < NB; b++)
                        for (x = 0; x < 2; x++)
                        {
                            s16 ax = lerp(now_x[b], nxt_x[b], 2 * x);
                            s16 ay = lerp(now_y[b], nxt_y[b], 2 * x);
                            s16 dx = lerp(now_x[b], nxt_x[b], 2 * x + 1) - ax;
                            s16 dy = lerp(now_y[b], nxt_y[b], 2 * x + 1) - ay;
                            if (dx > PACK_R) dx = PACK_R;
                            if (dx < -PACK_R) dx = -PACK_R;
                            if (dy > PACK_R) dy = PACK_R;
                            if (dy < -PACK_R) dy = -PACK_R;
                            pk_x[b][x] = ax - D / 2 - (dx < 0 ? -dx : 0);
                            pk_y[b][x] = ay - D / 2 - (dy < 0 ? -dy : 0);
                            VDP_loadTileData(packs[dy + PACK_R][dx + PACK_R],
                                T_PACKS + (b * 2 + x) * PK_TILES, PK_TILES, DMA_QUEUE);
                        }
            }
            if (pk) PAL_setColors(16, pal2[k & 1], 16, DMA_QUEUE);

            /* Hand last in the pose, first in the sprite list: on top. */
            if (ref)
            {
                pose(f, 64, rx, ry);
                burn(costs[cost_i]);
                for (b = NB; b--; ) { spr(s++, rx[b] - 8, ry[b] - 8, 2, T_BALL12, PAL3, ++n); }
            }
            if (pk)
                for (b = NB; b--; )
                {
                    x = k >> 1;
                    spr(s++, pk_x[b][x], pk_y[b][x], 3,
                        T_PACKS + (b * 2 + x) * PK_TILES, PAL1, ++n);
                }
            if (lp)
                for (b = NB; b--; )
                    spr(s++, lerp(now_x[b], nxt_x[b], k) + 96 - 8,
                        lerp(now_y[b], nxt_y[b], k) - 8, 2, T_BALL12, PAL3, ++n);
            s[-1].size_link &= 0xFF00;      /* end of list */
            VDP_updateSprites(n, DMA_QUEUE);
            f++;
        }
        idle_sum += idle_spin();
        if ((f & 63) == 0 && !paused)
        {
            arm_hud((u16)(idle_sum * 100 / ((u32)cal * 64)));
            idle_sum = 0;
        }
        SYS_doVBlankProcess();
    }
}
