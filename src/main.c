#include "genesis.h"
#include "sphere_tiles.h"

// Hello ROM: proves the toolchain end to end and draws the first
// sphere sprites (one tile set, red and blue palettes).

#define BALL_TILE TILE_USER_INDEX
#define NUM_BALLS 10

static const u16 pal_red[16] = {
    0x0000,
    RGB3_3_3_TO_VDPCOLOR(2, 0, 0), RGB3_3_3_TO_VDPCOLOR(3, 0, 0),
    RGB3_3_3_TO_VDPCOLOR(4, 0, 0), RGB3_3_3_TO_VDPCOLOR(5, 1, 1),
    RGB3_3_3_TO_VDPCOLOR(6, 2, 2), RGB3_3_3_TO_VDPCOLOR(7, 3, 3),
    RGB3_3_3_TO_VDPCOLOR(7, 7, 7),
    0, 0, 0, 0, 0, 0, 0, 0
};

static const u16 pal_blue[16] = {
    0x0000,
    RGB3_3_3_TO_VDPCOLOR(0, 0, 2), RGB3_3_3_TO_VDPCOLOR(0, 0, 3),
    RGB3_3_3_TO_VDPCOLOR(0, 1, 4), RGB3_3_3_TO_VDPCOLOR(1, 2, 5),
    RGB3_3_3_TO_VDPCOLOR(2, 3, 6), RGB3_3_3_TO_VDPCOLOR(3, 4, 7),
    RGB3_3_3_TO_VDPCOLOR(7, 7, 7),
    0, 0, 0, 0, 0, 0, 0, 0
};

int main(bool hardReset)
{
    (void)hardReset;

    PAL_setPalette(PAL1, pal_red, DMA);
    PAL_setPalette(PAL2, pal_blue, DMA);
    VDP_loadTileData(sphere_tiles, BALL_TILE, 16, DMA);

    VDP_drawText("SEGABASH", 16, 4);
    VDP_drawText("toolchain hello ROM", 10, 6);
    VDP_drawText("spheres: 1 tile set, 2 palettes", 4, 24);

    u16 frame = 0;
    while (TRUE)
    {
        for (u16 i = 0; i < NUM_BALLS; i++)
        {
            // two rows of five balls, bobbing out of phase
            s16 x = 32 + (i % 5) * 56;
            s16 baseY = (i < 5) ? 72 : 128;
            s16 y = baseY + (s16)(sinFix16(((frame + i * 16) << 2) & 1023) >> 3);
            u16 pal = (i < 5) ? PAL1 : PAL2;
            VDP_setSpriteFull(i, x, y, SPRITE_SIZE(4, 4),
                              TILE_ATTR_FULL(pal, TRUE, FALSE, FALSE, BALL_TILE),
                              (i + 1 < NUM_BALLS) ? i + 1 : 0);
        }
        VDP_updateSprites(NUM_BALLS, DMA);

        frame++;
        SYS_doVBlankProcess();
    }
    return 0;
}
