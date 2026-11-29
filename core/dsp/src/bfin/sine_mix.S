/*
 * Blackfin kernel behind jim_sine_mix_block (jim/dsp/osc_sine.h).
 *
 *   jim_phase jim_sine_mix_block_bfin(q31 *acc, jim_phase phase, uint32_t increment,
 *                                     q15 gain, unsigned shift, uint32_t frames);
 *
 * Must equal jim_sine_mix_block_portable bit for bit; tests/test_osc_sine.c
 * compares the two in the simulator on every segment and on random sweeps.
 *
 * Per sample, with a = table[i], d = table[i+1] - a, f = 16-bit fraction:
 *   sine   = a + ((d * f + 0x8000) >> 16)        jim_sine_q15_at
 *   sample = (sine * gain in Q31) >> shift       q15_mul_q31, then shift
 *   acc   += sample
 * using jim_sine_packed (a in the high half, d in the low half, one load):
 *   d * f       R5 = R4.L * R5.L (M, IS)   mixed mode: R4.L signed, R5.L unsigned
 *   round, + a  R5 = R5 + R6 (NS); R5.L = R5.H + R4.H (NS)
 *               (the sum is a sine value, so the 16-bit add never wraps)
 *
 * Software pipelined: sample n+1's table address is formed while sample n
 * finishes, and sample n's result is stored in parallel with sample n+1's
 * phase step. 11 instructions per sample; four callee-saved registers.
 *
 * Scheduled for the hardware's pipeline, which the simulator does not model:
 * the table word is first used three instructions after its load. Used one
 * instruction after it (the E7 schedule), the loop ran 18% over its
 * simulator count on the OP-1; this way 9.4%, wherever the loop sits in the
 * instruction cache (E12b, E12c; bench_sine_mix_k1 is this loop).
 *
 * Calling convention (GCC bfin): R0-R2 first three arguments, the rest at
 * [SP + 12] onwards; R4-R7 and P3-P5 are callee-saved; I, B, M and loop
 * registers are scratch; L registers are zero on entry and stay zero.
 */
	.text
	.balign 8	/* 64-bit fetch: same alignment in every image (M1.6) */
	.global _jim_sine_mix_block_bfin
	.type _jim_sine_mix_block_bfin, STT_FUNC
_jim_sine_mix_block_bfin:
	P0 = [SP + 20];			/* frames */
	CC = P0 == 0;
	IF CC JUMP .Lnone;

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
	IF CC JUMP .Ldone;
	LSETUP (.Lbegin, .Lend) LC0;
.Lbegin:
	R5 = R3 >> 7 || R4 = [P1] || NOP;
	R3 = R3 + R2 (NS) || [P0++] = R0 || NOP;
	R7 = R3 >> 23 || R0 = [I0++] || NOP;	/* next index */
	P1 = R7;
	R5 = R4.L * R5.L (M, IS);	/* the loaded word, 3 instructions after its load */
	R5 = R5 + R6 (NS);
	R5.L = R5.H + R4.H (NS);
	R5 = R5.L * R1.H;
	P1 = P2 + (P1 << 2);		/* 2 instructions before the load */
	R5 = ASHIFT R5 BY R1.L;
.Lend:
	R0 = R0 + R5 (NS);
.Ldone:
	[P0++] = R0;			/* the last sample */
	R0 = R3;			/* phase + frames * increment */
	R7 = [SP++];
	R6 = [SP++];
	R5 = [SP++];
	R4 = [SP++];
	RTS;

.Lnone:
	R0 = R1;			/* no frames: phase unchanged */
	RTS;
	.size _jim_sine_mix_block_bfin, .-_jim_sine_mix_block_bfin
