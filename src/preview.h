#ifndef SB_PREVIEW_H
#define SB_PREVIEW_H
#ifdef SGDK_GCC
#include "types.h"
#else
#include <stdint.h>
#endif

/* Planning preview workflow. Single is the editing mode: the warrior
 * flips between the current pose and the selected limb preview.
 * A+B switches to the cached full-body forecast, A+B again returns
 * to editing. Approving a turn always lands back in single. */
enum { PRED_SINGLE, PRED_FULL };

static int pred_toggle_mode(int mode)
{
    return mode == PRED_FULL ? PRED_SINGLE : PRED_FULL;
}

/* Back-and-forth phase: predicted pose for 8 VBlanks, current pose
 * for 8, twice the previous 16-frame flip. */
static int pred_phase(unsigned vblanks)
{
    return (int)((vblanks >> 3) & 1u);
}

/* Everything a full forecast depends on. Joint selection is absent
 * on purpose: moving the cursor never invalidates the cache. */
typedef struct {
    uint16_t count;      /* recorded commands, edits append here */
    uint32_t step;       /* simulated steps in the live body */
    uint8_t mode, power, gravity, mass;
} pred_key;

static int pred_key_same(const pred_key *a, const pred_key *b)
{
    return a->count == b->count && a->step == b->step &&
           a->mode == b->mode && a->power == b->power &&
           a->gravity == b->gravity && a->mass == b->mass;
}

#endif
