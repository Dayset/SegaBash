/*
 * rpl_run: run a Toribash .rpl replay (or guide-encoded move) in
 * the SegaBash physics engine and report what happens.
 *
 * Host-only research tool. Floats are fine here; the physics core
 * stays fixed point. ROM is untouched.
 *
 * Parsed events: VERSION, NEWGAME (matchframes, turnframes,
 * engagedistance, gravity if present), FRAME, JOINT, GRIP (counted,
 * not simulated: no grab yet), POS (parsed for geometry comparison,
 * not applied). QAT/LINVEL/ANGVEL/CRUSH/FRACT counted, not applied.
 * Comment lines starting with # are skipped, except the tool
 * directive "# tail-frames: N" which sets how many steps to run
 * after the last FRAME (default: one turn, turnframes steps).
 *
 * Mapping: Toribash joint IDs to our 18 joints. Chest (1) and
 * lumbar (2) have no equivalent and are counted as unmapped.
 * States: 1 extend, 2 contract, 3 hold, 4 relax.
 *
 * Time assumption, stated plainly: 1 Toribash frame = 1 SegaBash
 * physics step (1/60 s), 1:1. Toribash turnframes therefore run
 * as that many steps per turn, even though SegaBash game turns
 * are 5 steps. If Toribash frames are not 1/60 s, every rate
 * comparison in docs/toribash-alignment.md scales by that factor.
 *
 * Two bodies when JOINT 1 or POS 1 appears. Player 1 is rotated
 * 180 degrees yaw and placed at the engage distance. There is
 * no fighter-vs-fighter collision and no grab, so bodies pass
 * through each other. That absence is part of the measurement.
 *
 * Solver config 4 substeps x 1 iteration, as measured in
 * docs/toribash-alignment.md. ROM v9 single body uses 6x1; this
 * tool keeps 4x1 so sample hashes stay comparable to that doc.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "physics.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MAX_PLAYERS 2
#define MAX_LINE 8192

/* Toribash joint ID -> SegaBash joint, -1 = unmapped. */
static const int tb_to_sb[20] = {
    SB_J_NECK,      /* 0 neck */
    -1,             /* 1 chest: torso rotation, missing */
    -1,             /* 2 lumbar: torso rotation, missing */
    SB_J_ABS,       /* 3 abs */
    SB_J_R_PEC,     /* 4 R pec */
    SB_J_R_SHOULDER,/* 5 R shoulder */
    SB_J_R_ELBOW,   /* 6 R elbow */
    SB_J_L_PEC,     /* 7 L pec */
    SB_J_L_SHOULDER,/* 8 L shoulder */
    SB_J_L_ELBOW,   /* 9 L elbow */
    SB_J_R_WRIST,   /* 10 R wrist */
    SB_J_L_WRIST,   /* 11 L wrist */
    SB_J_R_GLUTE,   /* 12 R glute */
    SB_J_L_GLUTE,   /* 13 L glute */
    SB_J_R_HIP,     /* 14 R hip */
    SB_J_L_HIP,     /* 15 L hip */
    SB_J_R_KNEE,    /* 16 R knee */
    SB_J_L_KNEE,    /* 17 L knee */
    SB_J_R_ANKLE,   /* 18 R ankle */
    SB_J_L_ANKLE    /* 19 L ankle */
};

static const char *tb_joint_name[20] = {
    "neck", "chest", "lumbar", "abs",
    "R pec", "R shoulder", "R elbow",
    "L pec", "L shoulder", "L elbow",
    "R wrist", "L wrist", "R glute", "L glute",
    "R hip", "L hip", "R knee", "L knee",
    "R ankle", "L ankle"
};

/* POS body-part order per RPL spec. Note Left Leg before Right
 * Leg in the spec order; the decap fragment values confirm it
 * (x 1.2 leg before x 0.8 leg, matching left butt x 1.2). */
static const char *pos_part_name[21] = {
    "Head", "Breast", "Chest", "Stomach", "Thorax",
    "Right Pecs", "Right Biceps", "Right Triceps",
    "Left Pecs", "Left Biceps", "Left Triceps",
    "Right Hand", "Left Hand", "Right Butt", "Left Butt",
    "Right Thigh", "Left Thigh", "Left Leg", "Right Leg",
    "Right Foot", "Left Foot"
};

typedef struct {
    sb_body body;
    int active;
    double start[SB_POINT_COUNT][3];
    double hand_min_y, hand_max_y, foot_max_y;
    double start_yaw_deg;
} player;

static player players[MAX_PLAYERS];
static int turnframes = 10;
static int matchframes = 0;
static int engagedistance = 0;
static double gravity_z = 0.0;
static int have_gravity = 0;
static int tail_frames = -1;
static int unmapped_chest = 0, unmapped_lumbar = 0;
static int grip_events = 0, grip_hands = 0;
static int other_events = 0;
static double pos_data[MAX_PLAYERS][21][3];
static int have_pos[MAX_PLAYERS];

static double fx2d(fx v) { return v / 65536.0; }

static void snapshot_start(player *p)
{
    int i;
    for (i = 0; i < SB_POINT_COUNT; i++) {
        p->start[i][0] = fx2d(p->body.points[i].x);
        p->start[i][1] = fx2d(p->body.points[i].y);
        p->start[i][2] = fx2d(p->body.points[i].z);
    }
    p->hand_min_y = 1e9; p->hand_max_y = -1e9; p->foot_max_y = -1e9;
    p->start_yaw_deg = atan2(fx2d(p->body.frame_fwd[2]),
                             fx2d(p->body.frame_fwd[0])) * 180.0 / M_PI;
}

static void init_player(int id)
{
    player *p = &players[id];
    int i;
    sb_body_init(&p->body);
    p->body.substeps = 4;    /* alignment doc config */
    p->body.iterations = 1;
    if (id == 1) {
        /* Rotate 180 deg yaw, place at engage distance.
         * Toribash engagedistance 100 with POS centres 1.1 apart
         * suggests units of 0.01, so 100 -> 1.0. Body depth
         * offsets account for the extra 0.1. */
        double dist = engagedistance > 0 ? engagedistance / 100.0 : 1.0;
        for (i = 0; i < SB_POINT_COUNT; i++) {
            sb_point *pt = &p->body.points[i];
            pt->x = (fx)(dist * 65536.0) - pt->x;
            pt->z = -pt->z;
            pt->px = pt->x; pt->pz = pt->z;
        }
        /* Frame must match the rotated body before any HOLD
         * command captures bend-plane offsets against it.
         * Without this, hold-all player 1 hands dropped 0.25
         * units in 20 steps: plane offsets had the wrong sign.
         * Note src/main.c mirrors the blue fighter the same way
         * and calls set_all HOLD with a stale frame; flagged in
         * docs/toribash-alignment.md for Claude. */
        p->body.frame_fwd[0] = -FX_ONE;
        p->body.frame_fwd[1] = 0; p->body.frame_fwd[2] = 0;
        p->body.frame_lat[0] = 0; p->body.frame_lat[1] = 0;
        p->body.frame_lat[2] = -FX_ONE;
    }
    p->active = 1;
    snapshot_start(p);
}

static void track_extremes(player *p)
{
    double hy = fmin(fx2d(p->body.points[SB_R_HAND].y),
                     fx2d(p->body.points[SB_L_HAND].y));
    double hy2 = fmax(fx2d(p->body.points[SB_R_HAND].y),
                      fx2d(p->body.points[SB_L_HAND].y));
    double fy = fmax(fx2d(p->body.points[SB_R_FOOT].y),
                     fx2d(p->body.points[SB_L_FOOT].y));
    if (hy < p->hand_min_y) p->hand_min_y = hy;
    if (hy2 > p->hand_max_y) p->hand_max_y = hy2;
    if (fy > p->foot_max_y) p->foot_max_y = fy;
}

static void step_all(int steps)
{
    int s, i;
    for (s = 0; s < steps; s++)
        for (i = 0; i < MAX_PLAYERS; i++)
            if (players[i].active) {
                sb_body_step(&players[i].body);
                track_extremes(&players[i]);
            }
}

static double joint_angle_deg(const sb_body *b, int joint)
{
    const sb_joint *j = &b->joints[joint];
    const sb_point *a = &b->points[j->a];
    const sb_point *jp = &b->points[j->j];
    const sb_point *c = &b->points[j->b];
    double ax = fx2d(a->x - jp->x), ay = fx2d(a->y - jp->y),
           az = fx2d(a->z - jp->z);
    double cx = fx2d(c->x - jp->x), cy = fx2d(c->y - jp->y),
           cz = fx2d(c->z - jp->z);
    double la = sqrt(ax*ax + ay*ay + az*az);
    double lc = sqrt(cx*cx + cy*cy + cz*cz);
    double d;
    if (la < 1e-9 || lc < 1e-9) return 0.0;
    d = (ax*cx + ay*cy + az*cz) / (la * lc);
    if (d > 1.0) d = 1.0;
    if (d < -1.0) d = -1.0;
    return acos(d) * 180.0 / M_PI;
}

static void print_frame_state(int frame)
{
    int i;
    for (i = 0; i < MAX_PLAYERS; i++) {
        player *p = &players[i];
        if (!p->active) continue;
        printf("  frame %4d p%d head y %.3f pelvis y %.3f "
               "Rhand y %.3f Lhand y %.3f handgap %.3f\n",
               frame, i,
               fx2d(p->body.points[SB_HEAD].y),
               fx2d(p->body.points[SB_PELVIS].y),
               fx2d(p->body.points[SB_R_HAND].y),
               fx2d(p->body.points[SB_L_HAND].y),
               fx2d(sb_point_distance(&p->body, SB_R_HAND, SB_L_HAND)));
    }
}

static void print_report(void)
{
    int i;
    printf("unmapped joint commands: chest %d, lumbar %d\n",
           unmapped_chest, unmapped_lumbar);
    printf("grip events %d (%d hands grabbing, not simulated), "
           "other unapplied events %d\n",
           grip_events, grip_hands, other_events);
    for (i = 0; i < MAX_PLAYERS; i++) {
        player *p = &players[i];
        sb_body *b = &p->body;
        double head_y, pelvis_y, yaw, dyaw;
        if (!p->active) continue;
        head_y = fx2d(b->points[SB_HEAD].y);
        pelvis_y = fx2d(b->points[SB_PELVIS].y);
        yaw = atan2(fx2d(b->frame_fwd[2]), fx2d(b->frame_fwd[0]))
              * 180.0 / M_PI;
        dyaw = yaw - p->start_yaw_deg;
        while (dyaw > 180.0) dyaw -= 360.0;
        while (dyaw < -180.0) dyaw += 360.0;
        printf("player %d: %s head y %.3f (start %.3f) pelvis y %.3f "
               "(start %.3f) yaw change %.1f deg hash %08x\n",
               i, (head_y > 1.0 && head_y > pelvis_y + 0.3)
                      ? "STANDING" : "DOWN",
               head_y, p->start[SB_HEAD][1],
               pelvis_y, p->start[SB_PELVIS][1],
               dyaw, sb_body_hash(b));
        printf("  R hand d(%+.3f %+.3f %+.3f) L hand d(%+.3f %+.3f %+.3f) "
               "handgap end %.3f\n",
               fx2d(b->points[SB_R_HAND].x) - p->start[SB_R_HAND][0],
               fx2d(b->points[SB_R_HAND].y) - p->start[SB_R_HAND][1],
               fx2d(b->points[SB_R_HAND].z) - p->start[SB_R_HAND][2],
               fx2d(b->points[SB_L_HAND].x) - p->start[SB_L_HAND][0],
               fx2d(b->points[SB_L_HAND].y) - p->start[SB_L_HAND][1],
               fx2d(b->points[SB_L_HAND].z) - p->start[SB_L_HAND][2],
               fx2d(sb_point_distance(b, SB_R_HAND, SB_L_HAND)));
        printf("  R foot d(%+.3f %+.3f %+.3f) L foot d(%+.3f %+.3f %+.3f)\n",
               fx2d(b->points[SB_R_FOOT].x) - p->start[SB_R_FOOT][0],
               fx2d(b->points[SB_R_FOOT].y) - p->start[SB_R_FOOT][1],
               fx2d(b->points[SB_R_FOOT].z) - p->start[SB_R_FOOT][2],
               fx2d(b->points[SB_L_FOOT].x) - p->start[SB_L_FOOT][0],
               fx2d(b->points[SB_L_FOOT].y) - p->start[SB_L_FOOT][1],
               fx2d(b->points[SB_L_FOOT].z) - p->start[SB_L_FOOT][2]);
        printf("  extremes: hand y min %.3f max %.3f, foot y max %.3f\n",
               p->hand_min_y, p->hand_max_y, p->foot_max_y);
        printf("  angles deg: R elbow %.1f L elbow %.1f R knee %.1f "
               "L knee %.1f R shoulder %.1f L shoulder %.1f "
               "R hip %.1f L hip %.1f abs %.1f neck %.1f\n",
               joint_angle_deg(b, SB_J_R_ELBOW),
               joint_angle_deg(b, SB_J_L_ELBOW),
               joint_angle_deg(b, SB_J_R_KNEE),
               joint_angle_deg(b, SB_J_L_KNEE),
               joint_angle_deg(b, SB_J_R_SHOULDER),
               joint_angle_deg(b, SB_J_L_SHOULDER),
               joint_angle_deg(b, SB_J_R_HIP),
               joint_angle_deg(b, SB_J_L_HIP),
               joint_angle_deg(b, SB_J_ABS),
               joint_angle_deg(b, SB_J_NECK));
    }
}

/* Geometry comparison: Toribash POS part centres vs our init pose.
 * POS values are rigid body part centres, not joint points, so
 * these are centre spacings. Still the best ground truth we have
 * for proportions. Axes from spec: +X left, +Y backwards away
 * from opponent, +Z up, from Tori perspective. */
static double pos_dist(int pl, int a, int b)
{
    double dx = pos_data[pl][b][0] - pos_data[pl][a][0];
    double dy = pos_data[pl][b][1] - pos_data[pl][a][1];
    double dz = pos_data[pl][b][2] - pos_data[pl][a][2];
    return sqrt(dx*dx + dy*dy + dz*dz);
}

static void print_geometry(void)
{
    sb_body ours;
    int pl;
    if (!have_pos[0] && !have_pos[1]) return;
    pl = have_pos[0] ? 0 : 1;
    sb_body_init(&ours);
    printf("geometry: Toribash POS player %d part centres vs "
           "SegaBash init pose points\n", pl);
    printf("  %-28s %10s %10s\n", "segment", "toribash", "segabash");
#define ROW(label, pa, pb, sa, sb) \
    printf("  %-28s %10.3f %10.3f\n", label, pos_dist(pl, pa, pb), \
           fx2d(sb_point_distance(&ours, sa, sb)))
    ROW("head to breast/neck", 0, 1, SB_HEAD, SB_NECK);
    ROW("breast/neck to chest", 1, 2, SB_NECK, SB_CHEST);
    ROW("chest to stomach/lumbar", 2, 3, SB_CHEST, SB_LUMBAR);
    ROW("stomach/lumbar to thorax/pelvis", 3, 4, SB_LUMBAR, SB_PELVIS);
    ROW("shoulder width (pecs)", 5, 8, SB_R_SHOULDER, SB_L_SHOULDER);
    ROW("R pec/shoulder to biceps/elbow", 5, 6, SB_R_SHOULDER, SB_R_ELBOW);
    ROW("R biceps/elbow to triceps/wrist", 6, 7, SB_R_ELBOW, SB_R_WRIST);
    ROW("R triceps/wrist to hand", 7, 11, SB_R_WRIST, SB_R_HAND);
    ROW("hand span", 11, 12, SB_R_HAND, SB_L_HAND);
    ROW("butt/hip width", 13, 14, SB_R_HIP, SB_L_HIP);
    ROW("R butt/hip to thigh/knee", 13, 15, SB_R_HIP, SB_R_KNEE);
    ROW("R thigh/knee to leg/ankle", 18, 15, SB_R_KNEE, SB_R_ANKLE);
    ROW("R leg/ankle to foot", 18, 19, SB_R_ANKLE, SB_R_FOOT);
    ROW("foot stance width", 19, 20, SB_R_FOOT, SB_L_FOOT);
#undef ROW
    printf("  head centre height: toribash %.3f segabash %.3f\n",
           pos_data[pl][0][2], fx2d(ours.points[SB_HEAD].y));
    printf("  foot centre height: toribash %.3f segabash %.3f\n",
           pos_data[pl][19][2], fx2d(ours.points[SB_R_FOOT].y));
    printf("  pelvis/thorax height: toribash %.3f segabash %.3f\n",
           pos_data[pl][4][2], fx2d(ours.points[SB_PELVIS].y));
    (void)pos_part_name;
    (void)tb_joint_name;
}

int main(int argc, char **argv)
{
    FILE *f;
    char line[MAX_LINE];
    int cur_frame = 0, started = 0;
    if (argc < 2) {
        fprintf(stderr, "usage: rpl_run file.rpl\n");
        return 1;
    }
    f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 1; }
    printf("== %s\n", argv[1]);
    printf("assumption: 1 toribash frame = 1 segabash step (1/60 s), "
           "solver 4x1 alignment config, no collision, no grab\n");
    init_player(0);

    while (fgets(line, sizeof(line), f)) {
        char *semi, *p;
        if (line[0] == '#') {
            int n;
            if (sscanf(line, "# tail-frames: %d", &n) == 1)
                tail_frames = n;
            continue;
        }
        if (strncmp(line, "VERSION", 7) == 0) {
            printf("%s", line);
        } else if (strncmp(line, "NEWGAME", 7) == 0) {
            /* Tokens after ';': matchframes turnframes reaction
             * 0 0 flags engagedistance damage sumo mod ... and
             * gravity x y z at token 25..27 in spec v10/v12.
             * Older truncated lines simply lack gravity. */
            char *tok[40];
            int nt = 0;
            semi = strchr(line, ';');
            if (!semi) continue;
            p = strtok(semi + 1, " \t\r\n");
            while (p && nt < 40) {
                tok[nt++] = p;
                p = strtok(NULL, " \t\r\n");
            }
            if (nt > 0) matchframes = atoi(tok[0]);
            if (nt > 1) turnframes = atoi(tok[1]);
            if (nt > 6) engagedistance = atoi(tok[6]);
            if (nt > 27) {
                gravity_z = atof(tok[27]);
                have_gravity = 1;
            }
            printf("NEWGAME matchframes %d turnframes %d "
                   "engagedistance %d gravity_z %s%.3f "
                   "(ours: 5-step turns, gravity 9.8, not applied)\n",
                   matchframes, turnframes, engagedistance,
                   have_gravity ? "" : "absent, assumed ",
                   have_gravity ? gravity_z : -9.82);
            /* Player 1 placement depends on engagedistance, and
             * NEWGAME precedes FRAME 0, so re-init player 0 is
             * harmless and player 1 gets placed when first seen. */
        } else if (strncmp(line, "FRAME", 5) == 0) {
            int fr = atoi(line + 5);
            if (started && fr > cur_frame) {
                step_all(fr - cur_frame);
                cur_frame = fr;
                print_frame_state(cur_frame);
            } else {
                cur_frame = fr;
                started = 1;
                print_frame_state(cur_frame);
            }
        } else if (strncmp(line, "JOINT", 5) == 0) {
            int pl = atoi(line + 5);
            int id, state, consumed;
            if (pl < 0 || pl >= MAX_PLAYERS) continue;
            if (!players[pl].active) init_player(pl);
            semi = strchr(line, ';');
            if (!semi) continue;
            p = semi + 1;
            while (sscanf(p, " %d %d%n", &id, &state, &consumed) == 2) {
                p += consumed;
                if (id < 0 || id > 19) continue;
                if (tb_to_sb[id] < 0) {
                    if (id == 1) unmapped_chest++;
                    else unmapped_lumbar++;
                    continue;
                }
                switch (state) {
                case 1: sb_body_set_joint_state(&players[pl].body,
                                                tb_to_sb[id], SB_EXTEND);
                        break;
                case 2: sb_body_set_joint_state(&players[pl].body,
                                                tb_to_sb[id], SB_CONTRACT);
                        break;
                case 3: sb_body_set_joint_state(&players[pl].body,
                                                tb_to_sb[id], SB_HOLD);
                        break;
                case 4: sb_body_set_joint_state(&players[pl].body,
                                                tb_to_sb[id], SB_RELAX);
                        break;
                default: break;
                }
            }
        } else if (strncmp(line, "GRIP", 4) == 0) {
            int pl, l, r;
            semi = strchr(line, ';');
            grip_events++;
            if (semi && sscanf(semi + 1, " %d %d", &l, &r) == 2) {
                pl = atoi(line + 4);
                if (pl >= 0 && pl < MAX_PLAYERS && !players[pl].active)
                    init_player(pl);
                if (l == 1) grip_hands++;
                if (r == 1) grip_hands++;
            }
        } else if (strncmp(line, "POS", 3) == 0) {
            int pl = atoi(line + 3);
            int i, consumed;
            double x, y, z;
            if (pl < 0 || pl >= MAX_PLAYERS) continue;
            if (!players[pl].active) init_player(pl);
            semi = strchr(line, ';');
            if (!semi) continue;
            p = semi + 1;
            for (i = 0; i < 21; i++) {
                if (sscanf(p, " %lf %lf %lf%n", &x, &y, &z,
                           &consumed) != 3)
                    break;
                p += consumed;
                pos_data[pl][i][0] = x;
                pos_data[pl][i][1] = y;
                pos_data[pl][i][2] = z;
            }
            if (i == 21) have_pos[pl] = 1;
            else printf("POS player %d truncated at %d triplets, "
                        "ignored for geometry\n", pl, i);
        } else if (strncmp(line, "QAT", 3) == 0 ||
                   strncmp(line, "LINVEL", 6) == 0 ||
                   strncmp(line, "ANGVEL", 6) == 0 ||
                   strncmp(line, "CRUSH", 5) == 0 ||
                   strncmp(line, "FRACT", 5) == 0 ||
                   strncmp(line, "EMOTE", 5) == 0 ||
                   strncmp(line, "ENGAGE", 6) == 0) {
            other_events++;
        }
        /* FIGHTNAME/BOUT/AUTHOR/WORLD_SHADER: ignored. */
    }
    fclose(f);

    if (tail_frames < 0) tail_frames = turnframes;
    printf("running tail %d steps after frame %d\n",
           tail_frames, cur_frame);
    step_all(tail_frames);
    cur_frame += tail_frames;
    print_frame_state(cur_frame);
    print_report();
    print_geometry();
    return 0;
}
