#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "physics.h"

static uint8_t ram[2164];
static int writes = -1;

static uint8_t SRAM_readByte(uint32_t address)
{
    assert(address < sizeof ram);
    return ram[address];
}

static void SRAM_writeByte(uint32_t address, uint8_t value)
{
    assert(address < sizeof ram);
    if (!writes) return;
    if (writes > 0) --writes;
    ram[address] = value;
}

#include "sequence.h"

static int16_t fx8(fx v) { return (int16_t)(v >> 8); }
static int32_t m16(int16_t a, int16_t b) { return (int32_t)a * b; }
static uint16_t divu(uint32_t a, uint16_t b) { return (uint16_t)(a / b); }
#include "replay.h"

static void test_turn_samples(void)
{
    sb_pose poses[SEQ_STEPS + 1] = {0};
    sb_point full[SB_POINT_COUNT] = {0}, hip[SB_POINT_COUNT] = {0};
    uint16_t i;
    for (i = 0; i <= SEQ_STEPS; ++i) {
        poses[i].xyz[SB_HEAD][0] = i * i - 12;
        poses[i].xyz[SB_PELVIS][1] = 17 - 3 * i;
        poses[i].xyz[SB_PELVIS][2] = 5 * i;
    }
    for (i = 0; i < 2 * SEQ_STEPS; ++i) {
        int k = i / 2;
        int next = poses[k+1].xyz[SB_HEAD][0];
        int prev = poses[k].xyz[SB_HEAD][0];
        replay_turn_sample(poses, i, full, 0);
        replay_turn_sample(poses, i, hip, 1);
        assert(full[SB_HEAD].x == (i % 2 ? next * 256 : (prev + next) * 128));
        assert(hip[SB_HEAD].x == 0);
        assert(hip[SB_PELVIS].y == full[SB_PELVIS].y);
        assert(hip[SB_PELVIS].z == (i + 1) * 5 * 128);
    }
}

static void test_cache(void)
{
    static sb_replay movie;
    sb_body b = {0}, view = {0};
    uint16_t i, tick;
    sb_body_init(&b);
    replay_reset(&movie, &b);
    assert(sizeof movie < 16384);
    for (i = 1; i <= SEQ_CAP * SEQ_STEPS; ++i) {
        /* Linear motion must survive every compaction and partial tail. */
        b.points[SB_HEAD].x = ((int32_t)i - 2000) * 256;
        replay_append(&movie, &b);
        replay_sample(&movie, i, &view);
        assert(view.points[SB_HEAD].x == b.points[SB_HEAD].x);
        if (i == 1) {
            replay_sample(&movie, 0, &view);
            assert(fx8(view.points[SB_HEAD].x) == movie.pose[0].xyz[SB_HEAD][0]);
        }
    }
    for (tick = 128; tick <= SEQ_CAP * SEQ_STEPS; tick++) {
        replay_sample(&movie, tick, &view);
        assert(view.points[SB_HEAD].x == ((int32_t)tick - 2000) * 256);
    }
    /* Sub-step interpolation: eighth-step samples between keys
     * are distinct, monotonic, and land exact on the keys. */
    b.points[SB_HEAD].x = 0;
    replay_reset(&movie, &b);
    for (i = 1; i <= 40; ++i) {
        b.points[SB_HEAD].x = (int32_t)i * 2560;
        replay_append(&movie, &b);
    }
    {
        int32_t prev = -1;
        uint32_t q;
        for (q = 0; q <= 40u * 256; q += 32) {
            replay_sample_q8(&movie, q, &view);
            assert(view.points[SB_HEAD].x > prev);
            prev = view.points[SB_HEAD].x;
            if (!(q & 255))
                assert(view.points[SB_HEAD].x == (int32_t)(q >> 8) * 2560);
        }
        printf("replay q8 interpolation: 321 distinct eighth-step poses\n");
    }
    replay_reset(&movie, &b);
    for (i = 0; i < 125; ++i) {
        int j;
        if (i % 5 == 0)
            sb_body_set_joint_state(&b, SB_J_L_ELBOW, i % 2 ? SB_CONTRACT : SB_EXTEND);
        sb_body_step(&b);
        replay_append(&movie, &b);
        replay_sample(&movie, i + 1, &view);
        for (j = 0; j < SB_POINT_COUNT; ++j) {
            assert((view.points[j].x >> 8) == (b.points[j].x >> 8));
            assert((view.points[j].y >> 8) == (b.points[j].y >> 8));
            assert((view.points[j].z >> 8) == (b.points[j].z >> 8));
        }
    }
}

static void advance(sb_body *b)
{
    int i;
    for (i = 0; i < SEQ_STEPS; ++i) sb_body_step(b);
}

static void test_run_steps(void)
{
    static sb_sequence record, copy;
    sb_body b = {0};
    uint32_t hash[3];
    uint16_t steps, pos = 0, amount = 1, held;
    int bank, i;
    /* Ones to 10, tens after that, down reverses 20, 10, 9. */
    assert(run_amount_adjust(1, 1, 0, 500) == 2);
    assert(run_amount_adjust(9, 1, 0, 500) == 10);
    assert(run_amount_adjust(10, 1, 0, 500) == 20);
    assert(run_amount_adjust(20, -1, 0, 500) == 10);
    assert(run_amount_adjust(10, -1, 0, 500) == 9);
    assert(run_amount_adjust(1, -1, 0, 500) == 0);
    assert(run_amount_adjust(490, 1, 0, 500) == 500);
    assert(run_amount_adjust(495, 1, 0, 500) == 500);
    assert(run_amount_adjust(500, 1, 200, 500) == 500);
    assert(run_amount_adjust(3, -1, 200, 500) == 2);
    /* Held repeats keep the same step size, only the rate rises. */
    assert(run_amount_adjust(9, 1, 200, 500) == 10);
    assert(run_amount_adjust(10, 1, 200, 500) == 20);
    assert(run_repeat_wait(16) == 4);
    assert(run_repeat_wait(46) == 2);
    assert(run_repeat_wait(106) == 1);
    for (held = 16; held < 400 && amount < 500; held += run_repeat_wait(held))
        amount = run_amount_adjust(amount, 1, held, 500);
    assert(amount == 500 && held < 220);
    /* Remaining counter follows chunk progress to completion. */
    {
        char text[32];
        run_progress_text(text, 0, 500);
        assert(!strcmp(text, "RUN 0/500 LEFT 500"));
        run_progress_text(text, 135, 500);
        assert(!strcmp(text, "RUN 135/500 LEFT 365"));
        run_progress_text(text, 500, 500);
        assert(!strcmp(text, "RUN DONE 500/500"));
        run_progress_text(text, 501, 500);
        assert(!strcmp(text, "RUN DONE 500/500"));
    }
    /* Segments of 7, 500 and a normal turn replay step for step. */
    memset(&record, 0, sizeof record);
    record.power10 = 20; record.gravity10 = 10;
    sb_body_init(&b);
    assert(seq_edit(&record, &b, SB_J_R_ELBOW * 4 + SB_CONTRACT));
    assert(seq_run_commit(&record, 7));
    for (i = 0; i < 7; ++i) sb_body_step(&b);
    hash[0] = sb_body_hash(&b);
    assert(seq_edit(&record, &b, SB_J_L_HIP * 4 + SB_EXTEND));
    assert(seq_run_commit(&record, 500));
    for (i = 0; i < 500; ++i) sb_body_step(&b);
    hash[1] = sb_body_hash(&b);
    assert(seq_commit(&record));
    advance(&b);
    hash[2] = sb_body_hash(&b);
    assert(seq_total_steps(&record, record.count) == 512);
    assert(seq_segments(&record, record.count) == 3);
    assert(seq_save(&record));
    bank = seq_latest();
    assert(bank >= 0 && ram[bank+1] == 3 && seq_read(bank, &copy));
    assert(copy.mass10 == 10 && copy.abs10 == 10);
    record.mass10 = 50;
    assert(seq_save(&record));
    bank = seq_latest();
    assert(bank >= 0 && ram[bank+1] == 4 && seq_read(bank, &copy));
    assert(copy.mass10 == 50);
    ram[bank+SEQ_MASS] = 49;
    assert(!seq_read(bank, 0));
    ram[bank+SEQ_MASS] = 50;
    assert(copy.mode == MODE_LEGACY);
    for (int mode = MODE_ROPE; mode < MODE_COUNT; mode++) {
        record.mode = mode;
        assert(seq_save(&record));
        bank = seq_latest();
        assert(bank >= 0 && ram[bank+1] == 5 && seq_read(bank, &copy));
        assert(copy.mode == mode && copy.mass10 == 50);
        ram[bank+SEQ_MODE] = mode == MODE_ROPE ? MODE_SOCCER : MODE_ROPE;
        assert(!seq_read(bank, 0));
        ram[bank+SEQ_MODE] = mode;
    }
    record.mode = MODE_COUNT;
    assert(!seq_save(&record));
    /* ABS strength saves as version 6, old saves read back x1.0. */
    record.mode = MODE_ROPE;
    record.abs10 = 30;
    assert(seq_save(&record));
    bank = seq_latest();
    assert(bank >= 0 && ram[bank+1] == 6 && seq_read(bank, &copy));
    assert(copy.abs10 == 30 && copy.mode == MODE_ROPE && copy.mass10 == 50);
    ram[bank+SEQ_ABS] = 25;
    assert(!seq_read(bank, 0));
    ram[bank+SEQ_ABS] = 30;
    record.abs10 = 31;
    assert(!seq_save(&record));
    record.abs10 = 10;
    sb_body_init(&b);
    for (i = 0; i < 3; ++i) {
        uint16_t k;
        pos = seq_next_steps(&copy, &b, pos, &steps);
        assert(steps == (i == 0 ? 7 : i == 1 ? 500 : SEQ_STEPS));
        for (k = 0; k < steps; ++k) sb_body_step(&b);
        assert(sb_body_hash(&b) == hash[i]);
    }
    assert(pos == copy.count);
    /* Undo removes one whole segment at a time, edits included. */
    pos = seq_before_turn(&copy, copy.count);
    assert(seq_total_steps(&copy, pos) == 507);
    pos = seq_before_turn(&copy, pos);
    assert(seq_total_steps(&copy, pos) == 7);
    assert(seq_before_turn(&copy, pos) == 0);
    /* A one-step run is granular and distinct from a turn. */
    memset(&record, 0, sizeof record);
    record.power10 = 20; record.gravity10 = 10;
    assert(seq_run_commit(&record, 1) && !seq_run_commit(&record, 0));
    assert(seq_total_steps(&record, record.count) == 1);
    /* Total steps cap at the cue and pose cache capacity. */
    memset(&record, 0, sizeof record);
    record.power10 = 20; record.gravity10 = 10;
    for (i = 0; i < 10; ++i) assert(seq_run_commit(&record, 500));
    assert(seq_run_max(&record) == 120);
    assert(!seq_run_commit(&record, 121));
    assert(seq_run_commit(&record, 120));
    assert(seq_run_max(&record) == 0 && !seq_commit(&record));
    /* Saves without runs stay version 2 for older ROMs. */
    memset(&record, 0, sizeof record);
    record.power10 = 20; record.gravity10 = 10;
    assert(seq_commit(&record) && seq_save(&record));
    bank = seq_latest();
    assert(bank >= 0 && ram[bank+1] == 2);
}

int main(void)
{
    sb_sequence record = {0}, copy = {0};
    sb_body b = {0};
    uint32_t hash[32];
    uint16_t i, pos = 0;
    int bank;
    for (i = 0; i < SB_JOINT_COUNT; ++i) {
        assert(joint_row(joint_rows[i]) == i);
        if ((i < EXTRA_ROW && (i & 1)) || (i > EXTRA_ROW && !(i & 1))) assert(joint_rows[i+1] == joint_rows[i]+4);
    }
    {
        sb_combo c = {0};
        sb_body_init(&b);
        c.mask = (1UL << SB_J_L_KNEE) | (1UL << SB_J_ABS);
        c.state[SB_J_L_KNEE] = SB_CONTRACT;
        c.state[SB_J_ABS] = SB_EXTEND;
        sb_combo loaded = {0};
        assert(combo_store(3, &c) && combo_load(3, &loaded));
        assert(loaded.mask == c.mask && loaded.state[SB_J_L_KNEE] == SB_CONTRACT);
        assert(!combo_load(1, &loaded));
        assert(combo_apply(&c, &record, &b) && record.count == 2);
        assert(b.joints[SB_J_L_KNEE].state == SB_CONTRACT);
        assert(b.joints[SB_J_ABS].state == SB_EXTEND);
        assert(b.joints[SB_J_R_KNEE].state == SB_HOLD);
        assert(seq_commit(&record) && seq_commit(&record));
        assert(seq_before_turn(&record, 4) == 3 && seq_before_turn(&record, 3) == 0);
        record.count = SEQ_CAP-2;
        assert(!combo_apply(&c, &record, &b) && record.count == SEQ_CAP-2);
        record.count = 0;
        record.power10 = 47;
        record.gravity10 = 3;
        assert(adjust10(0) == 1 && adjust10(51) == 50);
    }
    assert(!seq_finish(&record) && seq_latest() == -1);
    sb_body_init(&b);
    for (i = 0; i < 32; ++i) {
        if (i % 3) {
            assert(seq_edit(&record, &b, SB_J_R_ELBOW * 4 + i % 4));
            assert(seq_edit(&record, &b, SB_J_L_HIP * 4 + SB_HOLD));
        }
        if (i == 8) assert(seq_edit(&record, &b, SEQ_MOVE));
        if (i != 31) assert(seq_commit(&record));
        advance(&b);
        hash[i] = sb_body_hash(&b);
    }
    assert(seq_finish(&record));
    i = record.count;
    assert(seq_finish(&record) && record.count == i);
    assert(seq_save(&record));
    bank = seq_latest();
    assert(bank == 0 && seq_read(bank, &copy));
    sb_body_init(&b);
    for (i = 0; i < 32; ++i) {
        pos = seq_next_steps(&copy, &b, pos, 0);
        advance(&b);
        assert(sb_body_hash(&b) == hash[i]);
    }
    assert(pos == copy.count && copy.power10 == 47 && copy.gravity10 == 3);
    assert(seq_commit(&record));
    writes = 10;
    assert(!seq_save(&record) && seq_latest() == bank);
    writes = -1;
    assert(seq_save(&record) && seq_latest() == SEQ_BANK);
    ram[SEQ_BANK+7] ^= 1;
    assert(seq_latest() == bank);
    for (i = 0; i < 260; ++i) assert(seq_save(&record));
    assert(seq_latest() == 0);
    while (record.count < SEQ_CAP-1) assert(seq_commit(&record));
    assert(!seq_edit(&record, &b, SEQ_MOVE));
    assert(seq_commit(&record) && !seq_commit(&record));
    assert(seq_finish(&record) && seq_save(&record));
    assert(seq_read(seq_latest(), &copy) && copy.count == SEQ_CAP);
    /* Version 1 stored 2x and half gravity in the two high bits. */
    ram[1] = 193;
    ram[2] = 0;
    ram[3] = 0; ram[4] = 1; ram[7] = SEQ_END;
    i = seq_mix(seq_mix(1, 0) ^ 192, SEQ_END);
    ram[5] = i >> 8; ram[6] = i & 255;
    assert(seq_read(0, &copy) && copy.power10 == 20 && copy.gravity10 == 5);
    test_turn_samples();
    test_cache();
    test_run_steps();
    puts("Pose cache, joint order, replay hashes, SRAM recovery and capacity passed");
    return 0;
}
