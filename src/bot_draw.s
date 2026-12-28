/* void bot_draw(const u8 *order, u32 n), see duel_draw.h.
a0 art, a1 pixels, a2 pointer of the next block down, a3 block column,
a4 end of the row code, a5 order, a6 its end, d1 bytes into the block,
d2 rows left, d3 rows now, d4 bytes of the 8 pixel column in a block, d5 y,
d6 columns left, d7 bit of the 8 pixel column. A row is 8 bytes of code. */
	.text
	.balign 2
	.globl bot_draw
bot_draw:
	movem.l %d2-%d7/%a2-%a6,-(%sp)
	move.l 48(%sp),%a5
	move.l 52(%sp),%a6
	add.l %a5,%a6
	lea 8f(%pc),%a4
10:	moveq #0,%d0
	move.b (%a5)+,%d0
	lsl.w #3,%d0
	lea bot_part,%a0
	add.w %d0,%a0
	move.l (%a0)+,%d0
	beq 11f
	move.w (%a0)+,%d1
	move.w (%a0),%d5
	move.l %d0,%a0
	and.w #0xF8,%d1
	lea 12f(%pc),%a1
	add.w %d1,%a1
	lea bot_cells,%a3
	add.w (%a1)+,%a3
	move.w (%a1)+,%d4
	move.w (%a1),%d7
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
	or.b %d7,-4(%a2)
	lsl.w #3,%d3
	neg.w %d3
	jsr (%a4,%d3.w)
9:	move.w %d4,%d1
	moveq #32,%d3
	tst.w %d2
	bne 2b
4:	add.w #128,%d4
	add.w %d7,%d7
	cmp.w #512,%d4
	bne 5f
	moveq #0,%d4
	moveq #1,%d7
	lea 20(%a3),%a3
5:	dbra %d6,1b
11:	cmp.l %a6,%a5
	bne 10b
	movem.l (%sp)+,%d2-%d7/%a2-%a6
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
/* By x / 8: offset in bot_cells (5 blocks a column), d4, d7. */
12:	.set gx,0
	.rept 6
	.word gx,0,1,0, gx,128,2,0, gx,256,4,0, gx,384,8,0
	.set gx,gx+20
	.endr
	.rept 32
	move.l (%a0)+,%d0
	and.l (%a1),%d0
	or.l (%a0)+,%d0
	move.l %d0,(%a1)+
	.endr
8:	rts
