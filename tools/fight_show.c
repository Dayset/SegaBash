/* The recorded fight of the test build (-DSB_FIGHT_SHOW). Plays the joint
 * commands in fight_show.txt, one line a turn, by the rules of duel.h and
 * writes src/fight_show.h: both bodies at every step, HUD keys and sounds.
 *   gcc -O2 -Isrc tools/fight_show.c src/boxes.c src/physics.c -lm -o fight_show
 *   ./fight_show < tools/fight_show.txt > src/fight_show.h */
#include <stdio.h>
#include <stdlib.h>
#include "duel.h"
#include "sequence.h"
#define TURNS 60
static sb_body you, bot;
static sb_box_motion ym, bm;
static sb_duel d;
static int pose[TURNS*5 + 1][2][SB_POINT_COUNT][3], key[TURNS*5 + 1][5], cue[TURNS*5];

static void keep(int n)
{
    for (int i = 0; i < SB_POINT_COUNT; i++) {
        const sb_point *p[2] = { &you.points[i], &bot.points[i] };
        for (int b = 0; b < 2; b++) {
            pose[n][b][i][0] = p[b]->x >> 8;
            pose[n][b][i][1] = p[b]->y >> 8;
            pose[n][b][i][2] = p[b]->z >> 8;
        }
    }
    key[n][0] = d.rounds[0] | d.rounds[1] << 4;
    key[n][1] = d.over | d.from << 4;
    key[n][2] = d.time;
    key[n][3] = d.force;
}

int main(void)
{
    char line[200];
    int codes = 0, i, n = 0;
    sb_boxes_init(&you, &ym);
    ym.power10 = 20;
    you.gravity_step = -178;
    bot = you; bm = ym;
    duel_start(&d, &you, &ym, &bot, &bm);
    keep(0);
    printf("/* Made by tools/fight_show.c. */\nstatic const u8 show_code[] = {");
    while (n < TURNS*5 && fgets(line, sizeof line, stdin)) {
        char *at = line, *end;
        for (;; at = end) {
            int code = strtol(at, &end, 10);
            if (end == at) break;
            seq_apply(&you, code);
            printf("%d,", code); codes++;
        }
        printf("%d,", SEQ_END); codes++;
        for (i = 0; i < 5; i++) {
            int was = d.over, hit = duel_step(&d, &you, &ym, &bot, &bm);
            cue[n] = (ym.events | (hit ? SB_BLOCK : 0) | (d.over && !was ? SB_LAND : 0)) & 3;
            if (hit) fprintf(stderr, "step %d: %s %d live %d\n", n, d.from == DUEL_YOU ? "you" : "cpu", d.force, d.live);
            if (d.over && !was) fprintf(stderr, "step %d: over, won by %d\n", n, d.over);
            keep(++n);
        }
    }
    printf("};\n#define SHOW_CODES %d\n#define SHOW_STEPS %d\nstatic const u8 show_cues[] = {", codes, n);
    for (i = 0; i < n; i += 4) printf("%d,", cue[i] | cue[i+1] << 2 | cue[i+2] << 4 | cue[i+3] << 6);
    printf("};\nstatic const s16 show_key[][4] = {");
    for (i = 0; i <= n; i++) printf("{%d,%d,%d,%d},", key[i][0], key[i][1], key[i][2], key[i][3]);
    printf("};\nstatic const sb_pose show_pose[2][SHOW_STEPS + 1] = {\n");
    for (int b = 0; b < 2; b++) {
        printf("{");
        for (i = 0; i <= n; i++) {
            printf("{{");
            for (int k = 0; k < SB_POINT_COUNT; k++) printf("{%d,%d,%d},", pose[i][b][k][0], pose[i][b][k][1], pose[i][b][k][2]);
            printf("}},\n");
        }
        printf("},\n");
    }
    printf("};\n");
    return 0;
}
