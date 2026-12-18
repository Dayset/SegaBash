#ifndef SB_SEQUENCE_H
#define SB_SEQUENCE_H
#include "physics.h"

/* Only navigation uses this order. Solver IDs and replay codes stay fixed. */
static const uint8_t joint_rows[SB_JOINT_COUNT] = {
    SB_J_NECK, SB_J_ABS, SB_J_R_PEC, SB_J_L_PEC,
    SB_J_R_SHOULDER, SB_J_L_SHOULDER, SB_J_R_ELBOW, SB_J_L_ELBOW,
    SB_J_R_WRIST, SB_J_L_WRIST, SB_J_R_GLUTE, SB_J_L_GLUTE,
    SB_J_R_HIP, SB_J_L_HIP, SB_J_R_KNEE, SB_J_L_KNEE,
    SB_J_R_ANKLE, SB_J_L_ANKLE
};

static uint16_t joint_row(uint16_t joint)
{
    uint16_t i;
    for (i = 0; i < SB_JOINT_COUNT; ++i)
        if (joint_rows[i] == joint) return i;
    return 0;
}

/* Record edits in order. Repeated HOLD captures the current pose, so
 * just storing each turn's final states would lose information. */
#define SEQ_CAP 1024
#define SEQ_STEPS 5
#define SEQ_MOVE (4 * SB_JOINT_COUNT)
#define SEQ_END (SEQ_MOVE + 1)
typedef struct {
    uint16_t count;
    uint8_t code[SEQ_CAP];
} sb_sequence;

static void seq_apply(sb_body *b, uint8_t code)
{
    if (code == SEQ_MOVE) sb_body_translate(b, FX_MILLI(500), 0, 0);
    else sb_body_set_joint_state(b, code >> 2, code & 3);
}

static int seq_edit(sb_sequence *s, sb_body *b, uint8_t code)
{
    if (s->count >= SEQ_CAP - 1 || code > SEQ_MOVE) return 0;
    s->code[s->count++] = code;
    seq_apply(b, code);
    return 1;
}

static int seq_commit(sb_sequence *s)
{
    if (s->count >= SEQ_CAP) return 0;
    s->code[s->count++] = SEQ_END;
    return 1;
}

static int seq_finish(sb_sequence *s)
{
    if (!s->count) return 0;
    return s->code[s->count - 1] == SEQ_END || seq_commit(s);
}

static uint16_t seq_next(const sb_sequence *s, sb_body *b, uint16_t pos)
{
    while (pos < s->count) {
        uint8_t code = s->code[pos++];
        if (code == SEQ_END) break;
        seq_apply(b, code);
    }
    return pos;
}

/* Two alternating SRAM banks. The commit byte is written last so
 * interrupted saves keep the previous final. Caller enables SRAM. */
#define SEQ_BANK 1040
#define SEQ_MAGIC 0xB7
#define SEQ_VERSION 1
static uint16_t seq_mix(uint16_t sum, uint8_t value)
{
    return (uint16_t)(((uint32_t)sum << 5 | sum >> 11) ^ value);
}

static int seq_read(uint16_t base, sb_sequence *out)
{
    uint16_t i, n, sum;
    if (SRAM_readByte(base) != SEQ_MAGIC ||
        SRAM_readByte(base+1) != SEQ_VERSION) return 0;
    n = (uint16_t)(SRAM_readByte(base+3) * 256u + SRAM_readByte(base+4));
    if (!n || n > SEQ_CAP || SRAM_readByte(base+6+n) != SEQ_END) return 0;
    sum = seq_mix(n, SRAM_readByte(base+2));
    for (i = 0; i < n; ++i) {
        uint8_t code = SRAM_readByte(base+7+i);
        if (code > SEQ_END) return 0;
        if (out) out->code[i] = code;
        sum = seq_mix(sum, code);
    }
    if ((sum >> 8) != SRAM_readByte(base+5) ||
        (sum & 255) != SRAM_readByte(base+6)) return 0;
    if (out) out->count = n;
    return 1;
}

static int seq_latest(void)
{
    uint8_t diff;
    if (!seq_read(0, 0)) return seq_read(SEQ_BANK, 0) ? SEQ_BANK : -1;
    if (!seq_read(SEQ_BANK, 0)) return 0;
    diff = (uint8_t)(SRAM_readByte(SEQ_BANK+2) - SRAM_readByte(2));
    return diff && diff < 128 ? SEQ_BANK : 0;
}

static int seq_save(const sb_sequence *s)
{
    int old = seq_latest();
    uint16_t base = old == 0 ? SEQ_BANK : 0;
    uint8_t gen = old < 0 ? 0 : (uint8_t)(SRAM_readByte(old+2) + 1);
    uint16_t i, sum = seq_mix(s->count, gen);
    if (!s->count || s->count > SEQ_CAP || s->code[s->count-1] != SEQ_END)
        return 0;
    SRAM_writeByte(base, 0);
    SRAM_writeByte(base+1, SEQ_VERSION);
    SRAM_writeByte(base+2, gen);
    SRAM_writeByte(base+3, s->count >> 8);
    SRAM_writeByte(base+4, s->count & 255);
    for (i = 0; i < s->count; ++i) {
        SRAM_writeByte(base+7+i, s->code[i]);
        sum = seq_mix(sum, s->code[i]);
    }
    SRAM_writeByte(base+5, sum >> 8);
    SRAM_writeByte(base+6, sum & 255);
    SRAM_writeByte(base, SEQ_MAGIC);
    return seq_read(base, 0) && SRAM_readByte(base+2) == gen;
}
#endif
