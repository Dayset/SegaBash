#ifndef SB_PREVIEW_H
#define SB_PREVIEW_H
#ifdef SGDK_GCC
#include "types.h"
#else
#include <stdint.h>
#endif

/* Planning preview workflow. Single is the editing mode: the warrior
 * cycles through four frames of the selected limb move. A+B switches
 * to the cached full-body forecast, A+B again returns to editing.
 * Approving a turn always lands back in single.
 *
 * Four frames over the 5 step turn: current pose, then the forecast
 * at steps 2, 3 and 5. Each frame holds 8 VBlanks, a 32 VBlank
 * cycle, so the move reads as motion instead of a start/end blink.
 * All four poses are cached when the forecast is computed; flipping
 * never recomputes physics. */
enum { PRED_SINGLE, PRED_FULL };
#define PRED_FRAMES 4
#define PRED_FRAME_HOLD 8

static int pred_toggle_mode(int mode)
{
    return mode == PRED_FULL ? PRED_SINGLE : PRED_FULL;
}

/* Turn step a preview frame shows: 0, 2, 3, 5. */
static int pred_frame_step(int frame)
{
    static const uint8_t step[PRED_FRAMES] = { 0, 2, 3, 5 };
    return step[frame & (PRED_FRAMES - 1)];
}

/* Frame index 0..3 for a VBlank count since the cycle epoch. The
 * epoch restarts on every edit, so a fresh move always plays
 * current, early, late, end in order. */
static int pred_frame(unsigned vblanks)
{
    return (int)((vblanks / PRED_FRAME_HOLD) & (PRED_FRAMES - 1));
}

/* Cache slot 0..2 for a forecast step, or -1 when the step is not
 * one of the shown frames. Frame 0 is the live pose, never cached. */
static int pred_frame_slot(int step)
{
    int frame;
    for (frame = 1; frame < PRED_FRAMES; frame++)
        if (pred_frame_step(frame) == step) return frame - 1;
    return -1;
}

/* Everything a full forecast depends on. Joint selection is absent
 * on purpose: moving the cursor never invalidates the cache. */
typedef struct {
    uint16_t count;      /* recorded commands, edits append here */
    uint32_t step;       /* simulated steps in the live body */
    uint8_t mode, power, gravity, mass, abs;
} pred_key;

static int pred_key_same(const pred_key *a, const pred_key *b)
{
    return a->count == b->count && a->step == b->step &&
           a->mode == b->mode && a->power == b->power &&
           a->gravity == b->gravity && a->mass == b->mass &&
           a->abs == b->abs;
}

#endif
