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
enum { BOX_ROLL = SB_JOINT_COUNT, BOX_PITCH, BOX_DOF };
typedef struct {
    int16_t angle[BOX_DOF], speed[BOX_DOF]; /* 1/16 degree per tick */
    fx vy, rest_y;
    uint16_t quiet;
    uint8_t asleep, supported;
    uint8_t last[SB_JOINT_COUNT];
} sb_box_motion;

void sb_boxes_init(sb_body *body, sb_box_motion *motion);
void sb_boxes_step(sb_body *body, sb_box_motion *motion);
int sb_boxes_preview(const sb_body *body, const sb_box_motion *motion,
                     int joint, fx out[][3]);
/* Lowest corner, in world coordinates. */
fx sb_boxes_bottom(const sb_body *body, const sb_box_motion *motion);
#endif
