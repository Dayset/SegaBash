/* Rules of a fight against the CPU, src/duel.h. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "duel.h"
typedef struct { sb_body you, bot; sb_box_motion ym, bm; sb_duel d; } fight;

static void start(fight *f)
{
    memset(f, 0, sizeof *f);
    sb_boxes_init(&f->you, &f->ym);
    f->you.gravity_step = -178;
    f->ym.power10 = 20;
    f->bot = f->you; f->bm = f->ym;
    duel_start(&f->d, &f->you, &f->ym, &f->bot, &f->bm);
}
static int step(fight *f) { return duel_step(&f->d, &f->you, &f->ym, &f->bot, &f->bm); }

int main(void)
{
    static fight a, b;
    unsigned r = 1;
    int i, k, matches = 0, yours = 0, his = 0, let_go = 0, back = 0;

    /* A player who only stands loses 0-3, in 15 bounded rounds at most. */
    start(&a);
    for (i = 0; i < 15*(DUEL_TIME + DUEL_AFTER + 1) && a.d.rounds[1] < DUEL_ROUNDS; i++) step(&a);
    assert(a.d.rounds[1] == DUEL_ROUNDS && !a.d.rounds[0]);
    for (i = 0; i < 100; i++) step(&a);
    assert(a.d.rounds[1] == DUEL_ROUNDS && a.d.over == DUEL_CPU);   /* the end stays */

    for (k = 0; k < 40; k++) {
        /* The same commands give the same fight, bit for bit. */
        start(&a); start(&b);
        for (i = 0; i < 3000 && a.d.rounds[0] < DUEL_ROUNDS && a.d.rounds[1] < DUEL_ROUNDS; i++) {
            int was = a.d.live, force = a.d.dealt[0] + a.d.dealt[1], hit;
            if (i % 5 == 0) {
                int j, s;
                r = r*1103515245u + 12345; j = (r >> 16) % SB_JOINT_COUNT;
                r = r*1103515245u + 12345; s = (r >> 16) & 3;
                sb_body_set_joint_state(&a.you, j, s);
                sb_body_set_joint_state(&b.you, j, s);
            }
            hit = step(&a);
            sb_boxes_forget();
            assert(step(&b) == hit);
            sb_boxes_forget();
            assert(!memcmp(&a.d, &b.d, sizeof a.d));
            assert(a.d.time <= DUEL_TIME + DUEL_AFTER + 1);
            if (hit) {
                assert(a.d.dealt[0] + a.d.dealt[1] > force);
                if (a.d.from == DUEL_YOU) yours++; else his++;
            }
            if (!was && a.d.live) let_go++;
            if (was && !a.d.live && a.d.time > 1) back++;
        }
        assert(!memcmp(&a.you.points, &b.you.points, sizeof a.you.points));
        assert(!memcmp(&a.bot.points, &b.bot.points, sizeof a.bot.points));
        matches += a.d.rounds[0] == DUEL_ROUNDS || a.d.rounds[1] == DUEL_ROUNDS;
    }
    assert(matches == 40 && yours && his && let_go && back);

    /* He goes by where the player is, not by what the player has planned. */
    start(&a);
    for (i = 0; i < DUEL_READY; i++) step(&a);
    b = a;
    for (i = 0; i < SB_JOINT_COUNT; i++) sb_body_set_joint_state(&b.you, i, SB_RELAX);
    assert(duel_choose(&a.d, &a.you, 200, 0) == duel_choose(&b.d, &b.you, 200, 0));
    printf("PASS: 40 fights, %d blows by the player, %d by the bot, %d times hit into live physics, %d recoveries\n",
           yours, his, let_go, back);
    return 0;
}
