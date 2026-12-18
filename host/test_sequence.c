#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "physics.h"

static uint8_t ram[2080];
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

static void advance(sb_body *b)
{
    int i;
    for (i = 0; i < SEQ_STEPS; ++i) sb_body_step(b);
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
        if (i >= 2 && !(i & 1)) assert(joint_rows[i+1] == joint_rows[i]+4);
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
        pos = seq_next(&copy, &b, pos);
        advance(&b);
        assert(sb_body_hash(&b) == hash[i]);
    }
    assert(pos == copy.count);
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
    puts("Joint order, replay hashes, SRAM recovery and capacity passed");
    return 0;
}
