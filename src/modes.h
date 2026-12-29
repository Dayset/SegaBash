#ifndef SB_MODES_H
#define SB_MODES_H

/* Zero keeps the free-flying training ball in v1-v4 recordings. */
enum { MODE_LEGACY, MODE_ROPE, MODE_JUMP, MODE_STRIDE, MODE_PLANK,
       MODE_SOCCER, MODE_FREE, MODE_COUNT,
       MODE_VS = MODE_COUNT };   /* real time, never in a recording */
enum { ACTIVE, CLEARED, MISSED };

#endif
