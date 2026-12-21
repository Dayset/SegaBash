#ifndef SB_SEQUENCE_H
#define SB_SEQUENCE_H
#include "physics.h"
#include "modes.h"

/* Only navigation uses this order. Solver IDs and replay codes stay fixed. */
enum { UPPER_ROW = 0, LOWER_ROW = 5, EXTRA_ROW = 9 };
static const uint8_t joint_rows[SB_JOINT_COUNT] = {
    SB_J_ABS, SB_J_R_SHOULDER, SB_J_L_SHOULDER, SB_J_R_ELBOW, SB_J_L_ELBOW,
    SB_J_R_HIP, SB_J_L_HIP, SB_J_R_KNEE, SB_J_L_KNEE,
    SB_J_NECK, SB_J_R_PEC, SB_J_L_PEC, SB_J_R_WRIST, SB_J_L_WRIST,
    SB_J_R_GLUTE, SB_J_L_GLUTE, SB_J_R_ANKLE, SB_J_L_ANKLE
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
/* A run segment is SEQ_RUN, two base-73 digits of steps-1, SEQ_END.
 * Digits stay in the edit code range, so the four-code tail is
 * unambiguous when scanning backwards for Undo. Normal turns keep
 * the one-code SEQ_END form and old saves keep their meaning. */
#define SEQ_RUN (SEQ_END + 1)
#define SEQ_RUN_MAX 500
#define SEQ_MAX_STEPS (SEQ_CAP * SEQ_STEPS)
typedef struct {
    uint16_t count;
    uint8_t power10, gravity10, mass10; /* tenths, 1..50 */
    uint8_t abs10; /* abs strength tenths, 10,15,20,25,30 */
    uint8_t mode;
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

/* Total simulated steps in the first count codes. Malformed tails
 * count as zero here; seq_read rejects them before exposing a save. */
static uint16_t seq_total_steps(const sb_sequence *s, uint16_t count)
{
    uint32_t total = 0;
    uint16_t i;
    if (count > s->count) count = s->count;
    for (i = 0; i < count; ++i) {
        uint8_t code = s->code[i];
        if (code == SEQ_END) total += SEQ_STEPS;
        else if (code == SEQ_RUN && i + 3 < count &&
                 s->code[i+3] == SEQ_END) {
            total += 1 + s->code[i+1] + 73 * s->code[i+2];
            i += 3;
        }
    }
    return total > SEQ_MAX_STEPS ? SEQ_MAX_STEPS : (uint16_t)total;
}

static uint16_t seq_segments(const sb_sequence *s, uint16_t count)
{
    uint16_t i, segments = 0;
    if (count > s->count) count = s->count;
    for (i = 0; i < count; ++i) {
        if (s->code[i] == SEQ_END) ++segments;
        else if (s->code[i] == SEQ_RUN && i + 3 < count) { ++segments; i += 3; }
    }
    return segments;
}

/* Largest run the recording can still hold, 0 when full. */
static uint16_t seq_run_max(const sb_sequence *s)
{
    uint16_t left;
    if (s->count + 4 > SEQ_CAP) return 0;
    left = SEQ_MAX_STEPS - seq_total_steps(s, s->count);
    return left > SEQ_RUN_MAX ? SEQ_RUN_MAX : left;
}

/* Amount picker: ones up to 10, then tens. Down reverses the same
 * boundary, so 20 goes to 10 and then 9. Holding only makes the
 * repeats arrive faster, it never changes the step size. */
static uint16_t run_amount_adjust(uint16_t amount, int dir,
                                  uint16_t held, uint16_t max)
{
    uint16_t step;
    (void)held;
    if (dir > 0) {
        step = amount < 10 ? 1 : 10;
        amount = (uint16_t)(amount + step);
        return amount > max ? max : amount;
    }
    step = amount > 10 ? 10 : 1;
    return amount > step ? (uint16_t)(amount - step) : 0;
}

/* Frames between held-direction repeats. The first repeat delay is
 * handled by the caller, then the rate rises while held. */
static uint16_t run_repeat_wait(uint16_t held)
{
    return held < 46 ? 4 : held < 106 ? 2 : 1;
}

static char *run_put_u(char *p, uint16_t value)
{
    char digits[5];
    int n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value = (uint16_t)(value / 10);
    } while (value);
    while (n) *p++ = digits[--n];
    return p;
}

static char *run_put_s(char *p, const char *s)
{
    while (*s) *p++ = *s++;
    return p;
}

/* HUD progress for a selected run. Done is clamped to total, so the
 * final text is RUN DONE 500/500 rather than a left count of zero. */
static void run_progress_text(char *buf, uint16_t done, uint16_t total)
{
    char *p = buf;
    if (done > total) done = total;
    p = run_put_s(p, done == total ? "RUN DONE " : "RUN ");
    p = run_put_u(p, done);
    *p++ = '/';
    p = run_put_u(p, total);
    if (done != total) {
        p = run_put_s(p, " LEFT ");
        p = run_put_u(p, (uint16_t)(total - done));
    }
    *p = 0;
}

static int seq_commit(sb_sequence *s)
{
    if (s->count >= SEQ_CAP ||
        seq_total_steps(s, s->count) + SEQ_STEPS > SEQ_MAX_STEPS)
        return 0;
    s->code[s->count++] = SEQ_END;
    return 1;
}

static int seq_run_commit(sb_sequence *s, uint16_t steps)
{
    uint16_t n;
    if (!steps || steps > seq_run_max(s)) return 0;
    n = steps - 1;
    s->code[s->count++] = SEQ_RUN;
    s->code[s->count++] = (uint8_t)(n % 73);
    s->code[s->count++] = (uint8_t)(n / 73);
    s->code[s->count++] = SEQ_END;
    return 1;
}

static int seq_finish(sb_sequence *s)
{
    if (!s->count) return 0;
    return s->code[s->count - 1] == SEQ_END || seq_commit(s);
}

/* Apply one segment's edits. Returns the next code position and,
 * when steps is given, how many steps the segment simulates. */
static uint16_t seq_next_steps(const sb_sequence *s, sb_body *b,
                               uint16_t pos, uint16_t *steps)
{
    if (steps) *steps = SEQ_STEPS;
    while (pos < s->count) {
        uint8_t code = s->code[pos++];
        if (code == SEQ_END) break;
        if (code == SEQ_RUN && pos + 2 < s->count) {
            if (steps)
                *steps = (uint16_t)(1 + s->code[pos] +
                                    73 * s->code[pos+1]);
            pos += 3;   /* two digits and the closing SEQ_END */
            break;
        }
        seq_apply(b, code);
    }
    return pos;
}


/* Discard pending edits and the last completed segment, whether a
 * five-step turn or a run of any length. */
static uint16_t seq_before_turn(const sb_sequence *s, uint16_t recorded)
{
    if (recorded > s->count) recorded = s->count;
    while (recorded && s->code[recorded-1] != SEQ_END) --recorded;
    if (!recorded) return 0;
    --recorded;   /* the closing SEQ_END */
    if (recorded >= 3 && s->code[recorded-3] == SEQ_RUN)
        recorded -= 3;   /* run marker and its two digits */
    while (recorded && s->code[recorded-1] != SEQ_END) --recorded;
    return recorded;
}

/* A preset only affects the joints edited while recording. */
#define COMBO_COUNT 4
typedef struct {
    uint32_t mask;
    uint8_t state[SB_JOINT_COUNT];
} sb_combo;

static int combo_apply(const sb_combo *c, sb_sequence *s, sb_body *b)
{
    int j, n = 0;
    for (j = 0; j < SB_JOINT_COUNT; j++)
        if (c->mask & ((uint32_t)1 << j)) ++n;
    if (!n || s->count + n >= SEQ_CAP) return 0;
    for (j = 0; j < SB_JOINT_COUNT; j++)
        if (c->mask & ((uint32_t)1 << j))
            seq_edit(s, b, (uint8_t)(4*j + c->state[j]));
    return 1;
}

/* Two alternating SRAM banks. The commit byte is written last so
 * interrupted saves keep the previous final. Caller enables SRAM. */
#define SEQ_BANK 1040
#define SEQ_MAGIC 0xB7
#define SEQ_VERSION 6
/* The four bytes after the largest possible recording are still
 * inside the existing 1040-byte bank. Keep both original bank bases. */
#define SEQ_POWER (7 + SEQ_CAP)
#define SEQ_GRAVITY (8 + SEQ_CAP)
#define SEQ_MASS (9 + SEQ_CAP)
#define SEQ_MODE (10 + SEQ_CAP)
#define SEQ_ABS (11 + SEQ_CAP)
static uint8_t adjust10(int value)
{
    return value < 1 ? 1 : value > 50 ? 50 : (uint8_t)value;
}
/* ABS menu setting: x1.0 default to x3.0 in half steps. */
static int abs10_valid(int value)
{
    return value >= 10 && value <= 30 && !(value % 5);
}
static uint16_t seq_mix(uint16_t sum, uint8_t value)
{
    return (uint16_t)(((uint32_t)sum << 5 | sum >> 11) ^ value);
}

/* Combo slots follow both final banks. A value of 4 means untouched.
 * Validate into a temporary copy before exposing a saved preset. */
#define COMBO_BYTES (SB_JOINT_COUNT + 3)
static int combo_load(uint16_t index, sb_combo *out)
{
    uint16_t base = 2*SEQ_BANK + index*COMBO_BYTES, sum = index, j;
    sb_combo c = {0};
    if (index >= COMBO_COUNT || SRAM_readByte(base) != 0xC1) return 0;
    for (j = 0; j < SB_JOINT_COUNT; j++) {
        uint8_t code = SRAM_readByte(base+1+j);
        if (code > 4) return 0;
        if (code < 4) {
            c.mask |= (uint32_t)1 << j;
            c.state[j] = code;
        }
        sum = seq_mix(sum, code);
    }
    if (!c.mask || SRAM_readByte(base+1+j) != (sum >> 8) ||
        SRAM_readByte(base+2+j) != (sum & 255)) return 0;
    if (out) *out = c;
    return 1;
}

static int combo_store(uint16_t index, const sb_combo *c)
{
    uint16_t base = 2*SEQ_BANK + index*COMBO_BYTES, sum = index, j;
    if (index >= COMBO_COUNT || !c->mask) return 0;
    SRAM_writeByte(base, 0);
    for (j = 0; j < SB_JOINT_COUNT; j++) {
        uint8_t code = c->mask & ((uint32_t)1 << j) ? c->state[j] : 4;
        SRAM_writeByte(base+1+j, code);
        sum = seq_mix(sum, code);
    }
    SRAM_writeByte(base+1+j, sum >> 8);
    SRAM_writeByte(base+2+j, sum & 255);
    SRAM_writeByte(base, 0xC1);
    return combo_load(index, 0);
}

static int seq_read(uint16_t base, sb_sequence *out)
{
    uint16_t i, n, sum;
    uint8_t flags = SRAM_readByte(base+1);
    uint8_t power, gravity, mass = 10, mode = MODE_LEGACY, abs10 = 10;
    if (SRAM_readByte(base) != SEQ_MAGIC) return 0;
    if (flags >= 2 && flags <= SEQ_VERSION) {
        power = SRAM_readByte(base + SEQ_POWER);
        gravity = SRAM_readByte(base + SEQ_GRAVITY);
        if (adjust10(power) != power || adjust10(gravity) != gravity) return 0;
    } else if ((flags & 63) == 1) {
        power = flags & 64 ? 20 : 10;
        gravity = flags & 128 ? 5 : 10;
    } else return 0;
    if (flags >= 4 && flags <= SEQ_VERSION) {
        mass = SRAM_readByte(base + SEQ_MASS);
        if (adjust10(mass) != mass) return 0;
    }
    if (flags == 5 || flags == 6) {
        mode = SRAM_readByte(base + SEQ_MODE);
        if (mode >= MODE_COUNT || (flags == 5 && !mode)) return 0;
    }
    if (flags == 6) {
        abs10 = SRAM_readByte(base + SEQ_ABS);
        if (!abs10_valid(abs10)) return 0;
    }
    n = (uint16_t)(SRAM_readByte(base+3) * 256u + SRAM_readByte(base+4));
    if (!n || n > SEQ_CAP || SRAM_readByte(base+6+n) != SEQ_END) return 0;
    sum = seq_mix(n, SRAM_readByte(base+2)) ^ (flags & 0xc0);
    if (flags >= 2 && flags <= SEQ_VERSION)
        sum = seq_mix(seq_mix(sum, power), gravity);
    if (flags >= 4 && flags <= SEQ_VERSION) sum = seq_mix(sum, mass);
    if (flags == 5 || flags == 6) sum = seq_mix(sum, mode);
    if (flags == 6) sum = seq_mix(sum, abs10);
    {
        uint32_t total = 0;
        for (i = 0; i < n; ++i) {
            uint8_t code = SRAM_readByte(base+7+i);
            if (code > SEQ_RUN) return 0;
            if (code == SEQ_RUN) {
                uint16_t steps;
                /* Runs require version 3 or later. */
                if ((flags < 3 || flags > SEQ_VERSION) || i + 3 >= n ||
                    SRAM_readByte(base+7+i+1) > 72 ||
                    SRAM_readByte(base+7+i+2) > 6 ||
                    SRAM_readByte(base+7+i+3) != SEQ_END) return 0;
                steps = (uint16_t)(1 + SRAM_readByte(base+7+i+1) +
                                   73 * SRAM_readByte(base+7+i+2));
                if (steps > SEQ_RUN_MAX) return 0;
                total += steps;
            } else if (code == SEQ_END) {
                /* The closing END of a run was counted with it. */
                if (!(i >= 3 && SRAM_readByte(base+7+i-3) == SEQ_RUN))
                    total += SEQ_STEPS;
            }
            if (total > SEQ_MAX_STEPS) return 0;
            if (out) out->code[i] = code;
            sum = seq_mix(sum, code);
        }
    }
    if ((sum >> 8) != SRAM_readByte(base+5) ||
        (sum & 255) != SRAM_readByte(base+6)) return 0;
    if (out) { out->count = n; out->power10 = power; out->gravity10 = gravity; out->mass10 = mass; out->mode = mode; out->abs10 = abs10; }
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
    uint8_t mass = s->mass10 ? s->mass10 : 10;
    uint8_t abs10 = s->abs10 ? s->abs10 : 10;
    if (adjust10(mass) != mass || s->mode >= MODE_COUNT ||
        !abs10_valid(abs10)) return 0;
    if (!s->count || s->count > SEQ_CAP || s->code[s->count-1] != SEQ_END)
        return 0;
    if (adjust10(s->power10) != s->power10 || adjust10(s->gravity10) != s->gravity10) return 0;
    {
        uint16_t v;
        uint8_t version = 2;
        for (v = 0; v < s->count; ++v)
            if (s->code[v] == SEQ_RUN) version = 3;
        if (mass != 10) version = 4;
        if (s->mode) version = 5;
        if (abs10 != 10) version = SEQ_VERSION;
        SRAM_writeByte(base, 0);
        SRAM_writeByte(base+1, version);
    }
    SRAM_writeByte(base+SEQ_POWER, s->power10);
    SRAM_writeByte(base+SEQ_GRAVITY, s->gravity10);
    sum = seq_mix(seq_mix(sum, s->power10), s->gravity10);
    if (mass != 10 || s->mode || abs10 != 10) {
        SRAM_writeByte(base+SEQ_MASS, mass);
        sum = seq_mix(sum, mass);
    }
    if (s->mode || abs10 != 10) {
        SRAM_writeByte(base+SEQ_MODE, s->mode);
        sum = seq_mix(sum, s->mode);
    }
    if (abs10 != 10) {
        SRAM_writeByte(base+SEQ_ABS, abs10);
        sum = seq_mix(sum, abs10);
    }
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
