#ifndef SB_BOXES_H
#define SB_BOXES_H
#include "physics.h"

/* Reduced coordinates: attachment points are shared exactly. The
 * body supplies commands and output landmarks for the sphere renderer. */
enum { BOX_PELVIS, BOX_ABDOMEN, BOX_CHEST, BOX_HEAD,
       BOX_R_UPPER, BOX_R_FORE, BOX_R_HAND,
       BOX_L_UPPER, BOX_L_FORE, BOX_L_HAND,
       BOX_R_THIGH, BOX_R_SHIN, BOX_R_FOOT,
       BOX_L_THIGH, BOX_L_SHIN, BOX_L_FOOT, BOX_COUNT };
#define BOX_DEG 64        /* joint angle units per degree */
#define BOX_CONTACTS 8
enum { SB_LAND = 1, SB_BLOCK = 2 };

/* One loaded floor corner and the push it gave in the last tick:
 * world axes, Q16 m/tick per unit of body mass, so 178 vertically
 * carries the whole body. */
typedef struct {
    int16_t push[3];
    uint8_t box, corner;
} sb_box_contact;

typedef struct {
    int16_t angle[SB_JOINT_COUNT], speed[SB_JOINT_COUNT]; /* BOX_DEG, per tick */
    int32_t turn[4];      /* root orientation, quaternion w x y z, Q30 */
    int16_t vel[3];       /* mass centre, world, Q16 m/tick */
    int16_t spin[3];      /* angular momentum about the mass centre,
                             world, per unit mass, Q18 m^2/tick */
    int16_t gap;          /* lowest corner above the floor, 1/4096 m */
    sb_box_contact contact[BOX_CONTACTS];
    fx rest_y;
    uint16_t quiet;
    uint8_t contacts, asleep, supported, power10;
    uint8_t events, lifted;
    uint32_t blocked;
    uint8_t last[SB_JOINT_COUNT];
    uint8_t jam[SB_JOINT_COUNT]; /* stopped by the body in the last tick */
} sb_box_motion;

void sb_boxes_init(sb_body *body, sb_box_motion *motion);
void sb_boxes_restore(sb_body *b, const sb_box_motion *m, fx x, fx y, fx z);
void sb_boxes_step(sb_body *body, sb_box_motion *motion);
void sb_boxes_forget(void);
extern void (*sb_boxes_guard)(void);
/* Single-limb preview: where the selected joint alone would carry
 * its limb over one normal turn, root and orientation fixed.
 * Returns 0 for hold/relax or a joint already at its limit. */
int sb_boxes_preview(const sb_body *body, const sb_box_motion *motion,
                     int joint, fx out[][3]);
/* The same preview as three Q8 poses, at motor steps 2, 3 and 5 of
 * the turn: preview frames 1..3, frame 0 is the live pose. */
int sb_boxes_preview_frames(const sb_body *body,
                            const sb_box_motion *motion, int joint,
                            int16_t out[][SB_POINT_COUNT][3]);
/* One of those frames, f 0..2, so the work can be spread over
 * refreshes. Same result as the matching sb_boxes_preview_frames row. */
int sb_boxes_preview_frame(const sb_body *body,
                           const sb_box_motion *motion, int joint, int f,
                           int16_t out[][3]);
/* One step of a full-body prediction. Start at step 0 and keep the same
 * copy and state between calls. centers must hold one more XYZ than steps. */
void sb_boxes_forecast_step(const sb_body *source, const sb_box_motion *motion,
                            sb_body *copy, sb_box_motion *state, fx centers[][3],
                            uint16_t step);
/* A blow from outside: push in world axes, Q16 m/tick per unit of body
 * mass, at a point on one box. It moves the mass centre, turns the body
 * and swings the joints the box hangs from. */
void sb_boxes_hit(sb_body *body, sb_box_motion *motion, int box,
                  const fx at[3], const int16_t push[3]);
/* Glide to a pose in the steps left: joints and root turn at an even
 * rate, the lowest corner stays on the floor. For ready-made moves. */
void sb_boxes_ease(sb_body *body, sb_box_motion *motion,
                   const int16_t angle[SB_JOINT_COUNT],
                   const int16_t turn[4], int left);
/* Sine Q14 of an angle in BOX_DEG units, within +-360 degrees. */
int16_t sb_boxes_sin(int16_t angle);
/* Lowest corner, in world coordinates. */
fx sb_boxes_bottom(const sb_body *body, const sb_box_motion *motion);
/* Mass centre, in world coordinates. */
void sb_boxes_com(const sb_body *body, const sb_box_motion *motion, fx out[3]);
#endif
