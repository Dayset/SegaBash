/* Attract basic moves showcase, shared by ROM (src/main.c) and
 * host demo test (host/test_physics.c) so both run the identical
 * script. Single fighter, camera orbiting in ROM. Each move
 * starts from a clean reset to guard, so the loop cannot fold
 * into a pile over time. A phase sets joint states and holds
 * them for a number of 5-step turns. Move names show on the
 * title screen. Moves from Toribash guides, see
 * docs/toribash-alignment.md: noobclap, basic kick, shovel,
 * suplex opener, plus punch. No grab or collision yet, so the
 * shovel and suplex show the body motion, not the lift. */
#ifndef SB_ATTRACT_H
#define SB_ATTRACT_H

#include "physics.h"

enum {
    SB_MOVE_PUNCH = 0,
    SB_MOVE_NOOBCLAP,
    SB_MOVE_KICK,
    SB_MOVE_SHOVEL,
    SB_MOVE_SUPLEX,
    SB_MOVE_COUNT
};

static const char *const sb_move_name[SB_MOVE_COUNT] = {
    "PUNCH", "NOOBCLAP", "KICK", "SHOVEL", "SUPLEX"
};

#define SB_ATTRACT_MAX_JOINTS 12
typedef struct {
    uint8_t move;
    uint8_t turns; /* 5-step turns this phase holds */
    uint8_t joints[SB_ATTRACT_MAX_JOINTS][2]; /* joint, state; 255 end */
} sb_attract_phase;

static const sb_attract_phase sb_attract_phases[] = {
    /* Punch: the arm comes up to shoulder height, then the right
     * elbow extends while the pec pulls it across. */
    { SB_MOVE_PUNCH, 1, {
        { SB_J_R_SHOULDER, SB_CONTRACT },
        { 255, 0 } } },
    { SB_MOVE_PUNCH, 4, {
        { SB_J_R_SHOULDER, SB_HOLD },
        { SB_J_R_ELBOW, SB_EXTEND }, { SB_J_R_PEC, SB_CONTRACT },
        { 255, 0 } } },
    /* Noobclap: contract both pecs, hands meet in front. V16
     * Toribash pecs swing the arm horizontally; from guard the
     * elbows open (extend) as the pecs close, so the hands meet. */
    { SB_MOVE_NOOBCLAP, 1, {
        { SB_J_R_SHOULDER, SB_CONTRACT }, { SB_J_L_SHOULDER, SB_CONTRACT },
        { 255, 0 } } },
    { SB_MOVE_NOOBCLAP, 4, {
        { SB_J_R_SHOULDER, SB_HOLD }, { SB_J_L_SHOULDER, SB_HOLD },
        { SB_J_R_PEC, SB_CONTRACT }, { SB_J_L_PEC, SB_CONTRACT },
        { SB_J_R_ELBOW, SB_EXTEND }, { SB_J_L_ELBOW, SB_EXTEND },
        { 255, 0 } } },
    /* Basic kick: lift knee, then extend shin. */
    { SB_MOVE_KICK, 2, {
        { SB_J_R_HIP, SB_CONTRACT }, { SB_J_R_KNEE, SB_CONTRACT },
        { 255, 0 } } },
    { SB_MOVE_KICK, 2, {
        { SB_J_R_KNEE, SB_EXTEND }, { SB_J_R_ANKLE, SB_EXTEND },
        { 255, 0 } } },
    /* Shovel: lower shoulders, contract elbows/wrists, then raise
     * shoulders and extend hips. The pecs stay put: pressed together
     * the hands would stop each other on the way up. V16: the guide's abs and
     * ankle extension tip a lone fighter onto its face without an
     * opponent's hands to hold, and so does the hip extension
     * (it throws the torso back with nothing to push against),
     * so they are left out here. */
    { SB_MOVE_SHOVEL, 4, {
        { SB_J_R_SHOULDER, SB_EXTEND }, { SB_J_L_SHOULDER, SB_EXTEND },
        { SB_J_R_ELBOW, SB_CONTRACT }, { SB_J_L_ELBOW, SB_CONTRACT },
        { SB_J_R_WRIST, SB_CONTRACT }, { SB_J_L_WRIST, SB_CONTRACT },
        { 255, 0 } } },
    { SB_MOVE_SHOVEL, 4, {
        { SB_J_R_SHOULDER, SB_CONTRACT }, { SB_J_L_SHOULDER, SB_CONTRACT },
        { SB_J_R_ELBOW, SB_EXTEND }, { SB_J_L_ELBOW, SB_EXTEND },
        { 255, 0 } } },
    /* Suplex opener pose from the Aikido guide. */
    { SB_MOVE_SUPLEX, 4, {
        { SB_J_R_GLUTE, SB_EXTEND }, { SB_J_L_GLUTE, SB_EXTEND },
        { SB_J_R_KNEE, SB_RELAX }, { SB_J_L_KNEE, SB_RELAX },
        { SB_J_R_HIP, SB_RELAX }, { SB_J_L_HIP, SB_RELAX },
        { SB_J_R_ANKLE, SB_HOLD }, { SB_J_L_ANKLE, SB_HOLD },
        { SB_J_ABS, SB_CONTRACT },
        { SB_J_R_ELBOW, SB_CONTRACT }, { SB_J_L_ELBOW, SB_CONTRACT },
        { 255, 0 } } },
    { SB_MOVE_SUPLEX, 2, {
        { SB_J_R_PEC, SB_EXTEND }, { SB_J_L_PEC, SB_EXTEND },
        { SB_J_R_WRIST, SB_EXTEND }, { SB_J_L_WRIST, SB_EXTEND },
        { SB_J_NECK, SB_EXTEND },
        { SB_J_R_SHOULDER, SB_EXTEND }, { SB_J_L_SHOULDER, SB_EXTEND },
        { 255, 0 } } }
};
#define SB_ATTRACT_PHASE_COUNT \
    (sizeof(sb_attract_phases) / sizeof(sb_attract_phases[0]))

#endif
