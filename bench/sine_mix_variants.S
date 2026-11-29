/*
 * Device experiment E12 (bench only, not the library): earlier schedules of
 * the sine mix kernel, kept to time them against the library's on the OP-1.
 * Same arguments and results as jim_sine_mix_block_bfin.
 *   k0  the E7 schedule: index moved into P1 two instructions before P1's
 *       arithmetic, which is one instruction before the load; multiply
 *       results used straight away
 *   k1  the move early (four before), the arithmetic two before the load,
 *       but the first multiply's result still used straight away
 * E12 tried k1 with that multiply moved up as well ("mix"); E12b/E12c showed
 * k1's later use of the loaded word is what counts, and the library now runs k1.
 *   kt  the library's kernel with the table address as a seventh argument
 *       (E12b: the same loop reading a table in L1 data memory instead of
 *       the cached copy in SDRAM)
 * E12c: k1 and the library's schedule ("mix"), each with its loop placed
 * at 0 and at 24 bytes past a 32-byte boundary (bench_sine_mix_k1_a0 and
 * so on; each exports its loop start as <name>_loop), to tell the load-to-use
 * distance from instruction cache line placement.
 */
	.text
	.balign 8	/* 64-bit fetch: same alignment in every image (M1.6) */
	.global _bench_sine_mix_k0
	.type _bench_sine_mix_k0, STT_FUNC
_bench_sine_mix_k0:
	P0 = [SP + 20];			/* frames */
	CC = P0 == 0;
	IF CC JUMP .Lnone_k0;

	[--SP] = R4;
	[--SP] = R5;
	[--SP] = R6;
	/* Three registers pushed: the stack arguments are now 12 bytes further. */
	R5 = [SP + 12 + 12];		/* gain */
	R6 = [SP + 12 + 16];		/* shift */
	R6 = -R6;
	R3 = R1;			/* R3: phase */
	R1 = PACK(R5.L, R6.L);		/* R1.H: gain, R1.L: -shift */
	I0 = R0;			/* I0: acc, read pointer */
	I1 = R0;			/* acc, write pointer, moved to P0 below */
	R6 = 0x8000 (Z);		/* R6: rounding constant */
	P2.L = _jim_sine_packed;	/* P2: table */
	P2.H = _jim_sine_packed;
	/* R2: increment. R4: table word, then next index. R5: fraction, then
	   product. R0: accumulator sample. P1: table address. */

	/* Prologue: sample 0, without its store. */
	R4 = R3 >> 23;
	P1 = R4;
	P1 = P2 + (P1 << 2);
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS);
	R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R4 = R3 >> 23;
	P1 = R4;
	R5 = R5.L * R1.H;
	R5 = ASHIFT R5 BY R1.L;
	P1 = P2 + (P1 << 2);
	R0 = R0 + R5 (NS);

	/* Samples 1 .. frames-1, each storing the previous result. */
	P0 += -1;
	CC = P0 == 0;
	LC0 = P0;
	P0 = I1;			/* P0: acc, write pointer */
	IF CC JUMP .Ldone_k0;
	LSETUP (.Lbegin_k0, .Lend_k0) LC0;
.Lbegin_k0:
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS) || [P0++] = R0 || NOP;
	R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R4 = R3 >> 23;
	P1 = R4;
	R5 = R5.L * R1.H;
	R5 = ASHIFT R5 BY R1.L;
	P1 = P2 + (P1 << 2);
.Lend_k0:
	R0 = R0 + R5 (NS);
.Ldone_k0:
	[P0++] = R0;			/* the last sample */
	R0 = R3;			/* phase + frames * increment */
	R6 = [SP++];
	R5 = [SP++];
	R4 = [SP++];
	RTS;

.Lnone_k0:
	R0 = R1;			/* no frames: phase unchanged */
	RTS;
	.size _bench_sine_mix_k0, .-_bench_sine_mix_k0

	.text
	.balign 8	/* 64-bit fetch: same alignment in every image (M1.6) */
	.global _bench_sine_mix_k1
	.type _bench_sine_mix_k1, STT_FUNC
_bench_sine_mix_k1:
	P0 = [SP + 20];			/* frames */
	CC = P0 == 0;
	IF CC JUMP .Lnone_k1;

	[--SP] = R4;
	[--SP] = R5;
	[--SP] = R6;
	[--SP] = R7;
	/* Four registers pushed: the stack arguments are now 16 bytes further. */
	R5 = [SP + 16 + 12];		/* gain */
	R6 = [SP + 16 + 16];		/* shift */
	R6 = -R6;
	R3 = R1;			/* R3: phase */
	R1 = PACK(R5.L, R6.L);		/* R1.H: gain, R1.L: -shift */
	I0 = R0;			/* I0: acc, read pointer */
	I1 = R0;			/* acc, write pointer, moved to P0 below */
	R6 = 0x8000 (Z);		/* R6: rounding constant */
	P2.L = _jim_sine_packed;	/* P2: table */
	P2.H = _jim_sine_packed;
	/* R2: increment. R4: table word, then next index. R5: fraction, then
	   product. R0: accumulator sample. P1: table address. */

	/* Prologue: sample 0, without its store. */
	R4 = R3 >> 23;
	P1 = R4;
	P1 = P2 + (P1 << 2);
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS);
	R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R4 = R3 >> 23;
	P1 = R4;
	R5 = R5.L * R1.H;
	R5 = ASHIFT R5 BY R1.L;
	P1 = P2 + (P1 << 2);
	R0 = R0 + R5 (NS);

	/* Samples 1 .. frames-1, each storing the previous result. */
	P0 += -1;
	CC = P0 == 0;
	LC0 = P0;
	P0 = I1;			/* P0: acc, write pointer */
	IF CC JUMP .Ldone_k1;
	LSETUP (.Lbegin_k1, .Lend_k1) LC0;
.Lbegin_k1:
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS) || [P0++] = R0 || NOP;
	R7 = R3 >> 23 || R0 = [I0++] || NOP;
	P1 = R7;
	R5 = R4.L * R5.L (M, IS);
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R5 = R5.L * R1.H;
	P1 = P2 + (P1 << 2);
	R5 = ASHIFT R5 BY R1.L;
.Lend_k1:
	R0 = R0 + R5 (NS);
.Ldone_k1:
	[P0++] = R0;			/* the last sample */
	R0 = R3;			/* phase + frames * increment */
	R7 = [SP++];
	R6 = [SP++];
	R5 = [SP++];
	R4 = [SP++];
	RTS;

.Lnone_k1:
	R0 = R1;			/* no frames: phase unchanged */
	RTS;
	.size _bench_sine_mix_k1, .-_bench_sine_mix_k1

	.balign 8
	.global _bench_sine_mix_kt
	.type _bench_sine_mix_kt, STT_FUNC
_bench_sine_mix_kt:
	P0 = [SP + 20];			/* frames */
	CC = P0 == 0;
	IF CC JUMP .Lnone_kt;

	[--SP] = R4;
	[--SP] = R5;
	[--SP] = R6;
	[--SP] = R7;
	/* Four registers pushed: the stack arguments are now 16 bytes further. */
	R5 = [SP + 16 + 12];		/* gain */
	R6 = [SP + 16 + 16];		/* shift */
	R6 = -R6;
	R3 = R1;			/* R3: phase */
	R1 = PACK(R5.L, R6.L);		/* R1.H: gain, R1.L: -shift */
	I0 = R0;			/* I0: acc, read pointer */
	I1 = R0;			/* acc, write pointer, moved to P0 below */
	R6 = 0x8000 (Z);		/* R6: rounding constant */
	P2 = [SP + 16 + 24];		/* P2: table, the seventh argument */
	/* R2: increment. R4: table word, then next index. R5: fraction, then
	   product. R0: accumulator sample. P1: table address. */

	/* Prologue: sample 0, without its store. */
	R4 = R3 >> 23;
	P1 = R4;
	P1 = P2 + (P1 << 2);
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS);
	R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R4 = R3 >> 23;
	P1 = R4;
	R5 = R5.L * R1.H;
	R5 = ASHIFT R5 BY R1.L;
	P1 = P2 + (P1 << 2);
	R0 = R0 + R5 (NS);

	/* Samples 1 .. frames-1, each storing the previous result. */
	P0 += -1;
	CC = P0 == 0;
	LC0 = P0;
	P0 = I1;			/* P0: acc, write pointer */
	IF CC JUMP .Ldone_kt;
	LSETUP (.Lbegin_kt, .Lend_kt) LC0;
.Lbegin_kt:
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS) || [P0++] = R0 || NOP;
	R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;
	R7 = R3 >> 23;			/* next index, early: */
	P1 = R7;			/* 3 instructions before P1's arithmetic */
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R5 = R5.L * R1.H;
	P1 = P2 + (P1 << 2);		/* 2 instructions before the load */
	R5 = ASHIFT R5 BY R1.L;
.Lend_kt:
	R0 = R0 + R5 (NS);
.Ldone_kt:
	[P0++] = R0;			/* the last sample */
	R0 = R3;			/* phase + frames * increment */
	R7 = [SP++];
	R6 = [SP++];
	R5 = [SP++];
	R4 = [SP++];
	RTS;

.Lnone_kt:
	R0 = R1;			/* no frames: phase unchanged */
	RTS;
	.size _bench_sine_mix_kt, .-_bench_sine_mix_kt

	.balign 32
	.global _bench_sine_mix_k1_a0
	.type _bench_sine_mix_k1_a0, STT_FUNC
_bench_sine_mix_k1_a0:
	P0 = [SP + 20];			/* frames */
	CC = P0 == 0;
	IF CC JUMP .Lnone_bench_sine_mix_k1_a0;

	[--SP] = R4;
	[--SP] = R5;
	[--SP] = R6;
	[--SP] = R7;
	/* Four registers pushed: the stack arguments are now 16 bytes further. */
	R5 = [SP + 16 + 12];		/* gain */
	R6 = [SP + 16 + 16];		/* shift */
	R6 = -R6;
	R3 = R1;			/* R3: phase */
	R1 = PACK(R5.L, R6.L);		/* R1.H: gain, R1.L: -shift */
	I0 = R0;			/* I0: acc, read pointer */
	I1 = R0;			/* acc, write pointer, moved to P0 below */
	R6 = 0x8000 (Z);		/* R6: rounding constant */
	P2.L = _jim_sine_packed;	/* P2: table */
	P2.H = _jim_sine_packed;
	/* R2: increment. R4: table word, then next index. R5: fraction, then
	   product. R0: accumulator sample. P1: table address. */

	/* Prologue: sample 0, without its store. */
	R4 = R3 >> 23;
	P1 = R4;
	P1 = P2 + (P1 << 2);
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS);
	R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R4 = R3 >> 23;
	P1 = R4;
	R5 = R5.L * R1.H;
	R5 = ASHIFT R5 BY R1.L;
	P1 = P2 + (P1 << 2);
	R0 = R0 + R5 (NS);

	/* Samples 1 .. frames-1, each storing the previous result. */
	P0 += -1;
	CC = P0 == 0;
	LC0 = P0;
	P0 = I1;			/* P0: acc, write pointer */
	IF CC JUMP .Ldone_bench_sine_mix_k1_a0;
	/* E12c: the loop starts 0 bytes past a 32-byte boundary (an instruction cache line).
	   The padding is NOPs (opcode 0), run once before the loop. */
	.balign 32, 0
	.skip 28, 0
	LSETUP (.Lbegin_bench_sine_mix_k1_a0, .Lend_bench_sine_mix_k1_a0) LC0;
	.global _bench_sine_mix_k1_a0_loop
_bench_sine_mix_k1_a0_loop:
.Lbegin_bench_sine_mix_k1_a0:
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS) || [P0++] = R0 || NOP;
	R7 = R3 >> 23 || R0 = [I0++] || NOP;
	P1 = R7;
	R5 = R4.L * R5.L (M, IS);
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R5 = R5.L * R1.H;
	P1 = P2 + (P1 << 2);
	R5 = ASHIFT R5 BY R1.L;
.Lend_bench_sine_mix_k1_a0:
	R0 = R0 + R5 (NS);
.Ldone_bench_sine_mix_k1_a0:
	[P0++] = R0;			/* the last sample */
	R0 = R3;			/* phase + frames * increment */
	R7 = [SP++];
	R6 = [SP++];
	R5 = [SP++];
	R4 = [SP++];
	RTS;

.Lnone_bench_sine_mix_k1_a0:
	R0 = R1;			/* no frames: phase unchanged */
	RTS;
	.size _bench_sine_mix_k1_a0, .-_bench_sine_mix_k1_a0

	.balign 32
	.global _bench_sine_mix_k1_a24
	.type _bench_sine_mix_k1_a24, STT_FUNC
_bench_sine_mix_k1_a24:
	P0 = [SP + 20];			/* frames */
	CC = P0 == 0;
	IF CC JUMP .Lnone_bench_sine_mix_k1_a24;

	[--SP] = R4;
	[--SP] = R5;
	[--SP] = R6;
	[--SP] = R7;
	/* Four registers pushed: the stack arguments are now 16 bytes further. */
	R5 = [SP + 16 + 12];		/* gain */
	R6 = [SP + 16 + 16];		/* shift */
	R6 = -R6;
	R3 = R1;			/* R3: phase */
	R1 = PACK(R5.L, R6.L);		/* R1.H: gain, R1.L: -shift */
	I0 = R0;			/* I0: acc, read pointer */
	I1 = R0;			/* acc, write pointer, moved to P0 below */
	R6 = 0x8000 (Z);		/* R6: rounding constant */
	P2.L = _jim_sine_packed;	/* P2: table */
	P2.H = _jim_sine_packed;
	/* R2: increment. R4: table word, then next index. R5: fraction, then
	   product. R0: accumulator sample. P1: table address. */

	/* Prologue: sample 0, without its store. */
	R4 = R3 >> 23;
	P1 = R4;
	P1 = P2 + (P1 << 2);
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS);
	R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R4 = R3 >> 23;
	P1 = R4;
	R5 = R5.L * R1.H;
	R5 = ASHIFT R5 BY R1.L;
	P1 = P2 + (P1 << 2);
	R0 = R0 + R5 (NS);

	/* Samples 1 .. frames-1, each storing the previous result. */
	P0 += -1;
	CC = P0 == 0;
	LC0 = P0;
	P0 = I1;			/* P0: acc, write pointer */
	IF CC JUMP .Ldone_bench_sine_mix_k1_a24;
	/* E12c: the loop starts 24 bytes past a 32-byte boundary (an instruction cache line).
	   The padding is NOPs (opcode 0), run once before the loop. */
	.balign 32, 0
	.skip 20, 0
	LSETUP (.Lbegin_bench_sine_mix_k1_a24, .Lend_bench_sine_mix_k1_a24) LC0;
	.global _bench_sine_mix_k1_a24_loop
_bench_sine_mix_k1_a24_loop:
.Lbegin_bench_sine_mix_k1_a24:
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS) || [P0++] = R0 || NOP;
	R7 = R3 >> 23 || R0 = [I0++] || NOP;
	P1 = R7;
	R5 = R4.L * R5.L (M, IS);
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R5 = R5.L * R1.H;
	P1 = P2 + (P1 << 2);
	R5 = ASHIFT R5 BY R1.L;
.Lend_bench_sine_mix_k1_a24:
	R0 = R0 + R5 (NS);
.Ldone_bench_sine_mix_k1_a24:
	[P0++] = R0;			/* the last sample */
	R0 = R3;			/* phase + frames * increment */
	R7 = [SP++];
	R6 = [SP++];
	R5 = [SP++];
	R4 = [SP++];
	RTS;

.Lnone_bench_sine_mix_k1_a24:
	R0 = R1;			/* no frames: phase unchanged */
	RTS;
	.size _bench_sine_mix_k1_a24, .-_bench_sine_mix_k1_a24

	.balign 32
	.global _bench_sine_mix_mix_a0
	.type _bench_sine_mix_mix_a0, STT_FUNC
_bench_sine_mix_mix_a0:
	P0 = [SP + 20];			/* frames */
	CC = P0 == 0;
	IF CC JUMP .Lnone_bench_sine_mix_mix_a0;

	[--SP] = R4;
	[--SP] = R5;
	[--SP] = R6;
	[--SP] = R7;
	/* Four registers pushed: the stack arguments are now 16 bytes further. */
	R5 = [SP + 16 + 12];		/* gain */
	R6 = [SP + 16 + 16];		/* shift */
	R6 = -R6;
	R3 = R1;			/* R3: phase */
	R1 = PACK(R5.L, R6.L);		/* R1.H: gain, R1.L: -shift */
	I0 = R0;			/* I0: acc, read pointer */
	I1 = R0;			/* acc, write pointer, moved to P0 below */
	R6 = 0x8000 (Z);		/* R6: rounding constant */
	P2.L = _jim_sine_packed;	/* P2: table */
	P2.H = _jim_sine_packed;
	/* R2: increment. R4: table word, then next index. R5: fraction, then
	   product. R0: accumulator sample. P1: table address. */

	/* Prologue: sample 0, without its store. */
	R4 = R3 >> 23;
	P1 = R4;
	P1 = P2 + (P1 << 2);
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS);
	R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R4 = R3 >> 23;
	P1 = R4;
	R5 = R5.L * R1.H;
	R5 = ASHIFT R5 BY R1.L;
	P1 = P2 + (P1 << 2);
	R0 = R0 + R5 (NS);

	/* Samples 1 .. frames-1, each storing the previous result. */
	P0 += -1;
	CC = P0 == 0;
	LC0 = P0;
	P0 = I1;			/* P0: acc, write pointer */
	IF CC JUMP .Ldone_bench_sine_mix_mix_a0;
	/* E12c: the loop starts 0 bytes past a 32-byte boundary (an instruction cache line).
	   The padding is NOPs (opcode 0), run once before the loop. */
	.balign 32, 0
	.skip 28, 0
	LSETUP (.Lbegin_bench_sine_mix_mix_a0, .Lend_bench_sine_mix_mix_a0) LC0;
	.global _bench_sine_mix_mix_a0_loop
_bench_sine_mix_mix_a0_loop:
.Lbegin_bench_sine_mix_mix_a0:
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS) || [P0++] = R0 || NOP;
	R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;
	R7 = R3 >> 23;			/* next index, early: */
	P1 = R7;			/* 3 instructions before P1's arithmetic */
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R5 = R5.L * R1.H;
	P1 = P2 + (P1 << 2);		/* 2 instructions before the load */
	R5 = ASHIFT R5 BY R1.L;
.Lend_bench_sine_mix_mix_a0:
	R0 = R0 + R5 (NS);
.Ldone_bench_sine_mix_mix_a0:
	[P0++] = R0;			/* the last sample */
	R0 = R3;			/* phase + frames * increment */
	R7 = [SP++];
	R6 = [SP++];
	R5 = [SP++];
	R4 = [SP++];
	RTS;

.Lnone_bench_sine_mix_mix_a0:
	R0 = R1;			/* no frames: phase unchanged */
	RTS;
	.size _bench_sine_mix_mix_a0, .-_bench_sine_mix_mix_a0

	.balign 32
	.global _bench_sine_mix_mix_a24
	.type _bench_sine_mix_mix_a24, STT_FUNC
_bench_sine_mix_mix_a24:
	P0 = [SP + 20];			/* frames */
	CC = P0 == 0;
	IF CC JUMP .Lnone_bench_sine_mix_mix_a24;

	[--SP] = R4;
	[--SP] = R5;
	[--SP] = R6;
	[--SP] = R7;
	/* Four registers pushed: the stack arguments are now 16 bytes further. */
	R5 = [SP + 16 + 12];		/* gain */
	R6 = [SP + 16 + 16];		/* shift */
	R6 = -R6;
	R3 = R1;			/* R3: phase */
	R1 = PACK(R5.L, R6.L);		/* R1.H: gain, R1.L: -shift */
	I0 = R0;			/* I0: acc, read pointer */
	I1 = R0;			/* acc, write pointer, moved to P0 below */
	R6 = 0x8000 (Z);		/* R6: rounding constant */
	P2.L = _jim_sine_packed;	/* P2: table */
	P2.H = _jim_sine_packed;
	/* R2: increment. R4: table word, then next index. R5: fraction, then
	   product. R0: accumulator sample. P1: table address. */

	/* Prologue: sample 0, without its store. */
	R4 = R3 >> 23;
	P1 = R4;
	P1 = P2 + (P1 << 2);
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS);
	R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R4 = R3 >> 23;
	P1 = R4;
	R5 = R5.L * R1.H;
	R5 = ASHIFT R5 BY R1.L;
	P1 = P2 + (P1 << 2);
	R0 = R0 + R5 (NS);

	/* Samples 1 .. frames-1, each storing the previous result. */
	P0 += -1;
	CC = P0 == 0;
	LC0 = P0;
	P0 = I1;			/* P0: acc, write pointer */
	IF CC JUMP .Ldone_bench_sine_mix_mix_a24;
	/* E12c: the loop starts 24 bytes past a 32-byte boundary (an instruction cache line).
	   The padding is NOPs (opcode 0), run once before the loop. */
	.balign 32, 0
	.skip 20, 0
	LSETUP (.Lbegin_bench_sine_mix_mix_a24, .Lend_bench_sine_mix_mix_a24) LC0;
	.global _bench_sine_mix_mix_a24_loop
_bench_sine_mix_mix_a24_loop:
.Lbegin_bench_sine_mix_mix_a24:
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS) || [P0++] = R0 || NOP;
	R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;
	R7 = R3 >> 23;			/* next index, early: */
	P1 = R7;			/* 3 instructions before P1's arithmetic */
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R5 = R5.L * R1.H;
	P1 = P2 + (P1 << 2);		/* 2 instructions before the load */
	R5 = ASHIFT R5 BY R1.L;
.Lend_bench_sine_mix_mix_a24:
	R0 = R0 + R5 (NS);
.Ldone_bench_sine_mix_mix_a24:
	[P0++] = R0;			/* the last sample */
	R0 = R3;			/* phase + frames * increment */
	R7 = [SP++];
	R6 = [SP++];
	R5 = [SP++];
	R4 = [SP++];
	RTS;

.Lnone_bench_sine_mix_mix_a24:
	R0 = R1;			/* no frames: phase unchanged */
	RTS;
	.size _bench_sine_mix_mix_a24, .-_bench_sine_mix_mix_a24
