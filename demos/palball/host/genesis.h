#ifndef HOST_GENESIS_H
#define HOST_GENESIS_H
/* Host stand-in for the few SGDK calls the demo uses. It keeps VRAM,
 * CRAM and the sprite table in memory and draws each VBlank to a PPM
 * frame on stdout, so the demo's own code can be checked without a
 * Mega Drive toolchain. Not an emulator: no timing, no plane layers. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int8_t s8; typedef uint8_t u8; typedef int16_t s16; typedef uint16_t u16;
typedef int32_t s32; typedef uint32_t u32; typedef int bool;
#define TRUE 1
#define FALSE 0
#define TILE_USER_INDEX 16
#define RGB24_TO_VDPCOLOR(c) ((((c) >> 20) & 0xE) | (((c) >> 8) & 0xE0) | (((c) << 4) & 0xE00))
#define SPRITE_SIZE(w, h) ((((w) - 1) << 2) | ((h) - 1))
#define TILE_ATTR_FULL(pal, pr, fv, fh, i) (((pr) << 15) | ((pal) << 13) | ((fv) << 12) | ((fh) << 11) | (i))
enum { PAL0, PAL1, PAL2, PAL3 };
enum { CPU, DMA, DMA_QUEUE };
enum { JOY_1 };
#define BUTTON_A 0x40
#define BUTTON_START 0x80
enum { BG_A, BG_B };
static void VDP_clearPlane(int p, int w) { (void)p; (void)w; }
static void VDP_setHilightShadow(int v) { (void)v; }
static void VDP_fillTileMapRect(int p, u16 t, u16 x, u16 y, u16 w, u16 h) { (void)p; (void)t; (void)x; (void)y; (void)w; (void)h; }
static int start_arm;
#define BUTTON_C 0x20
#define BUTTON_LEFT 0x04
#define BUTTON_RIGHT 0x08
typedef struct { s16 y; u16 size_link; u16 attribut; s16 x; } VDPSprite;
static VDPSprite vdpSpriteCache[80];
static u32 vram[2048 * 8];
static u16 cram[64], bg_color;
static void VDP_loadTileData(const u32 *d, u16 i, u16 n, int tm) { (void)tm; memcpy(&vram[i * 8], d, n * 32); }
static void PAL_setColors(u16 i, const u16 *p, u16 n, int tm) { (void)tm; memcpy(&cram[i], p, n * 2); }
static void PAL_setPalette(u16 p, const u16 *c, int tm) { PAL_setColors(p * 16, c, 16, tm); }
static void VDP_setBackgroundColor(u16 i) { bg_color = i; }
static void VDP_updateSprites(u16 n, int tm) { (void)n; (void)tm; }
static void VDP_drawText(const char *s, u16 x, u16 y) { (void)s; (void)x; (void)y; }
static u16 VDP_getAdjustedVCounter(void) { static u16 v; return v++ % 262; }
static int host_status(int flag) { static int n; return (n++ & 1) ? flag : 0; }
#define GET_VDP_STATUS(f) host_status(f)
#define VDP_VBLANK_FLAG 8
#define BUTTON_B 0x10
#define BUTTON_UP 0x01
#define BUTTON_DOWN 0x02
static u16 JOY_readJoypad(int j) { static int n; (void)j; n++; return (n & 1) == 0 && n <= 2 * start_arm ? BUTTON_START : 0; }
static u8 rgb[224][320][3];
static long frames_left = 600;
static void put_px(int x, int y, u16 c)
{
    if (x < 0 || x >= 320 || y < 0 || y >= 224) return;
    rgb[y][x][0] = (c & 0xE) * 255 / 14;
    rgb[y][x][1] = ((c >> 4) & 0xE) * 255 / 14;
    rgb[y][x][2] = ((c >> 8) & 0xE) * 255 / 14;
}
static void draw_sprite(const VDPSprite *s)
{
    int w = ((s->size_link >> 10) & 3) + 1, h = ((s->size_link >> 8) & 3) + 1;
    int pal = (s->attribut >> 13) & 3, tile = s->attribut & 0x7FF, x, y;
    for (y = 0; y < h * 8; y++)
        for (x = 0; x < w * 8; x++)
        {
            u32 row = vram[(tile + (x >> 3) * h + (y >> 3)) * 8 + (y & 7)];
            int idx = (row >> (28 - 4 * (x & 7))) & 15;
            if (idx) put_px(s->x - 0x80 + x, s->y - 0x80 + y, cram[pal * 16 + idx]);
        }
}
enum { IMMEDIATELY, ON_VBLANK, ON_VBLANK_START };
static void SYS_doVBlankProcess(void)
{
    int order[80], n = 0, i, x, y;
    for (y = 0; y < 224; y++) for (x = 0; x < 320; x++) put_px(x, y, cram[bg_color]);
    i = 0;
    do { order[n++] = i; i = vdpSpriteCache[i].size_link & 0x7F; } while (i && n < 80);
    while (n--) draw_sprite(&vdpSpriteCache[order[n]]);  /* first in list on top */
    printf("P6\n320 224\n255\n");
    fwrite(rgb, 1, sizeof(rgb), stdout);
    if (--frames_left <= 0) exit(0);
}
static void SYS_doVBlankProcessEx(int when) { (void)when; SYS_doVBlankProcess(); }
#endif
