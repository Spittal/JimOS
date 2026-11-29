/*
 * Device experiment E12 (bench only, not the library): earlier schedules of
 * the sine mix kernel, kept to time them against the library's on the OP-1.
 * Same arguments and results as jim_sine_mix_block_bfin.
 *   k0  the E7 schedule: index moved into P1 two instructions before P1's
 *       arithmetic, which is one instruction before the load; multiply
 *       results used straight away
 *   k1  the move early (four before), the arithmetic two before the load,
 *       but the first multiply's result still used straight away
 * The library's kernel is k2: k1 with that multiply moved up as well.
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
