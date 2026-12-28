/* void bot_draw(const s16 *art, u32 **cells, u32 at, s32 y), see duel_draw.h.
a0 art, a1 pixels, a2 pointer of the next block down, a3 block column,
a4 end of the row code, d1 bytes into the block, d2 rows left, d3 rows now,
d4 at, d5 y, d6 columns left. A row is 8 bytes of code. */
	.text
	.balign 2
	.globl bot_draw
bot_draw:
	movem.l %d2-%d7/%a2-%a4,-(%sp)
	move.l 40(%sp),%a0
	move.l 44(%sp),%a3
	move.l 48(%sp),%d4
	move.l 52(%sp),%d5
	lea 8f(%pc),%a4
	move.w (%a0)+,%d6
	bra 5f
1:	move.w (%a0)+,%d1
	move.w (%a0)+,%d2
	beq 4f
	add.w %d5,%d1
	move.w %d1,%d3
	lsr.w #3,%d3
	and.w #0xFFFC,%d3
	lea (%a3,%d3.w),%a2
	and.w #31,%d1
	moveq #32,%d3
	sub.w %d1,%d3
	add.w %d1,%d1
	add.w %d1,%d1
	add.w %d4,%d1
2:	cmp.w %d2,%d3
	ble 3f
	move.w %d2,%d3
3:	sub.w %d3,%d2
	move.l (%a2)+,%d0
	beq 6f
7:	move.l %d0,%a1
	add.w %d1,%a1
	lsl.w #3,%d3
	neg.w %d3
	jsr (%a4,%d3.w)
9:	move.w %d4,%d1
	moveq #32,%d3
	tst.w %d2
	bne 2b
4:	add.w #128,%d4
	cmp.w #512,%d4
	bne 5f
	moveq #0,%d4
	lea 20(%a3),%a3
5:	dbra %d6,1b
	movem.l (%sp)+,%d2-%d7/%a2-%a4
	rts
6:	movem.l %d1/%a0,-(%sp)
	subq.l #4,%a2
	move.l %a2,-(%sp)
	jsr bot_block
	addq.l #4,%sp
	addq.l #4,%a2
	movem.l (%sp)+,%d1/%a0
	tst.l %d0
	bne 7b
	lsl.w #3,%d3
	add.w %d3,%a0
	bra 9b
	.rept 32
	move.l (%a0)+,%d0
	and.l (%a1),%d0
	or.l (%a0)+,%d0
	move.l %d0,(%a1)+
	.endr
8:	rts
