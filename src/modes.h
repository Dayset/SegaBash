#ifndef SB_MODES_H
#define SB_MODES_H

/* Zero keeps the free-flying training ball in v1-v4 recordings. */
enum { MODE_LEGACY, MODE_ROPE, MODE_JUMP, MODE_STRIDE, MODE_PLANK,
       MODE_SOCCER, MODE_FREE, MODE_FIGHT, MODE_COUNT };
enum { ACTIVE, CLEARED, MISSED };

#endif
