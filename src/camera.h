#ifndef SB_CAMERA_H
#define SB_CAMERA_H

#ifdef SGDK_GCC
#include "types.h"
typedef s16 sb_s16;
#else
#include <stdint.h>
typedef int16_t sb_s16;
#endif

/* Screen-space bounds for auto framing. The floor contact point is
 * always part of the frame in play, so jump height reads against
 * the shadow and floor ticks instead of the camera following the
 * fighter alone and pushing the ground off screen. */
typedef struct {
    sb_s16 min_x, max_x, min_y, max_y;
} sb_frame_bounds;

static void sb_frame_include(sb_frame_bounds *b, sb_s16 x, sb_s16 y)
{
    if (x < b->min_x) b->min_x = x;
    if (x > b->max_x) b->max_x = x;
    if (y < b->min_y) b->min_y = y;
    if (y > b->max_y) b->max_y = y;
}

static void sb_frame_include_floor(sb_frame_bounds *b,
                                   sb_s16 shadow_x, sb_s16 shadow_y,
                                   sb_s16 margin_below)
{
    sb_frame_include(b, shadow_x, shadow_y);
    if (shadow_y + margin_below > b->max_y)
        b->max_y = (sb_s16)(shadow_y + margin_below);
}

/* Pelvis height is 8.8 metres. Standing is about 240. Once clearly
 * airborne, cap zoom-in in steps so the floor stays in frame even
 * while the eased zoom is still catching up with a fast jump. */
static sb_s16 sb_camera_zoom_cap(sb_s16 pelvis_h)
{
    if (pelvis_h > 512) return 180;
    if (pelvis_h > 384) return 210;
    if (pelvis_h > 288) return 240;
    return 330;
}

/* Manual zoom scale, same 8.8 units as auto framing. Wide enough
 * to see floor and props around the warrior. Close cap matches
 * auto maximum, higher overflows the s16 projection coefficients
 * and flips the warrior vertically, seen in BlastEm at 420. */
static sb_s16 sb_camera_manual_scale(sb_s16 scale, int dir, sb_s16 step)
{
    scale = (sb_s16)(scale + (dir > 0 ? step : -step));
    if (scale < 64) return 64;
    if (scale > 300) return 300;
    return scale;
}

/* B+C resets auto framing. Bits A=1 B=2 C=4, dpad=8. Exact B+C
 * only, so A+B preview, A+B+C menu and C+dpad combos never match. */
static int sb_camera_reset_input(unsigned bits)
{
    return bits == 6;
}

/* Joint groups cycle on B+Left/Right now that B+Up/Down is zoom.
 * Rows are UPPER 0, LOWER 5, EXTRA 9 in sequence.h order. */
static sb_s16 sb_camera_group_row(sb_s16 current_row, int dir)
{
    int group = current_row < 5 ? 0 : current_row < 9 ? 1 : 2;
    group = (group + (dir > 0 ? 1 : 2)) % 3;
    return group == 0 ? 0 : group == 1 ? 5 : 9;
}

#endif
