/* Rules of VS mode, src/arcade.h. */
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "boxes.h"
typedef uint8_t u8; typedef int8_t s8; typedef uint16_t u16; typedef int16_t s16; typedef int32_t s32;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
typedef struct { s16 xyz[SB_POINT_COUNT][3]; } sb_pose;
static s32 m16(s16 a, s16 b) { return (s32)a * b; }
static s32 yaw_sin(u16 a) { return (s32)lround(16384*sin((a & 1023)*3.14159265358979/512)); }
#define divs(a, b) ((a)/(b))
#include "arcade.h"

/* Repeats one strike as soon as he is near enough. */
static u8 one_trick(u8 buttons)
{
    s16 ahead, side;
    static u8 t;
    arc_look(&arc[0], &arc[1], &ahead, &side);
    if (ahead > 200) return ARC_FWD;
    return ++t & 1 ? buttons : 0;
}

/* Rounds out of n that the left one wins. trick 255: the CPU plays him. */
static int rounds(int n, u8 trick, int level, int *ko, long *keys)
{
    int won = 0, i;
    for (i = 0; i < n; i++) {
        u8 pad[2] = { 0, 0 };
        
        arc_seed = 0x1234 + 77*i;
        arc[0].cpu = trick == 255; arc[1].cpu = TRUE;
        arc_level = level;
        arc_new_match();
        while (!arc_over) {
            if (trick != 255) pad[0] = one_trick(trick);
            arc_tick(pad);
            assert(arc[0].hp >= 0 && arc[1].hp >= 0 && arc[0].move < A_MOVES && arc[1].move < A_MOVES);
            assert(arc[0].key <= arc_moves[arc[0].move].steps && arc[1].key <= arc_moves[arc[1].move].steps);
            assert(arc[0].x <= ARC_RING && arc[0].x >= -ARC_RING && arc[1].z <= ARC_RING && arc[1].z >= -ARC_RING);
            ++*keys;
        }
        won += arc_winner == 1;
        *ko += arc[0].hp == 0 || arc[1].hp == 0;
    }
    return won;
}

int main(void)
{
    static const struct { const char *name; u8 in; } trick[] = {
        { "stands", 0 }, { "jab", ARC_A }, { "cross", ARC_A | ARC_FWD }, { "uppercut", ARC_A | ARC_BACK },
        { "front kick", ARC_B }, { "high kick", ARC_B | ARC_FWD }, { "low kick", ARC_B | ARC_BACK }, { "CPU", 255 } };
    u8 none[2] = { 0, 0 };
    unsigned k;
    int level, i;
    for (level = 1; level <= ARC_LEVELS; level += 2) {
        printf("level %d:", level);
        for (k = 0; k < sizeof trick/sizeof *trick; k++) {
            int ko = 0, won;
            long keys = 0;
            won = rounds(200, trick[k].in, level, &ko, &keys);
            printf("  %s %d%% (%lds)", trick[k].name, won/2, keys/200/30);
            if (trick[k].in == 255) assert(won > 70 && won < 130);        /* the same for both sides */
            else if (level > 1) assert(won < 170);                        /* no move wins on its own */
        }
        printf("\n");
    }
    /* A match ends after two rounds and then waits. */
    arc[0].cpu = arc[1].cpu = FALSE;
    arc_new_match();
    arc[0].hp = 96; arc[1].hp = 40;
    for (i = 0; i < 5000 && arc_tick(none); i++) if (arc_round == 2) arc[0].hp = 50, arc[1].hp = 10;
    assert(arc_match_over() && arc[0].wins == 2 && arc[1].wins == 0);
    assert(!arc_tick(none) && arc[0].move == A_WIN);
    printf("PASS: VS rules\n");
    return 0;
}
