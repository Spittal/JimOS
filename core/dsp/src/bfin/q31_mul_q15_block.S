/*
 * Blackfin kernel behind q31_mul_q15_block (jim/dsp/fixed.h).
 *
 *   void q31_mul_q15_block_bfin(q31 *out, const q31 *in, q15 gain, uint32_t frames);
 *
 * Must equal q31_mul_q15_block_portable bit for bit; tests/test_fixed.c
 * compares them in the simulator. Precondition: gain != Q15_MIN (the C
 * dispatcher routes that case to the portable loop). out may equal in.
 *
 * q31_mul_q15 splits a into a signed high half and an unsigned low half:
 *   result = 2 * (hi * b) + ((lo * b + 0x4000) >> 15)     (mod 2^32)
 *   hi * b   R1 = R0.H * R2.L (IS)       signed x signed
 *   lo * b   R3 = R2.L * R0.L (M, IS)    mixed mode: R2.L signed, R0.L unsigned
 * Only Q31_MIN * Q15_MIN overflows, which the precondition excludes.
 *
 * Software pipelined: sample n+1 is loaded while sample n is computed, and
 * sample n is stored in parallel with sample n+1's first multiply: 6
 * instructions per sample. I0 addresses `in` as a circular buffer, so the
 * one look-ahead load past the end wraps to in[0] instead of reading
 * outside the array; L0 is restored to 0 before returning.
 *
 * Calling convention (GCC bfin): R0-R2 first three arguments, the rest at
 * [SP + 12] onwards; R4-R7 and P3-P5 are callee-saved; I, B, M and loop
 * registers are scratch; L registers are zero on entry and must be on exit.
 */
	.text
	.balign 8	/* 64-bit fetch: same alignment in every image (M1.6) */
	.global _q31_mul_q15_block_bfin
	.type _q31_mul_q15_block_bfin, STT_FUNC
_q31_mul_q15_block_bfin:
	P1 = [SP + 12];			/* frames */
	CC = P1 == 0;
	IF CC JUMP .Lnone;

	[--SP] = R4;
	[--SP] = R5;
	P0 = R0;			/* P0: out */
	I0 = R1;			/* I0: in, circular over frames words */
	B0 = R1;
	R3 = P1;
	R3 <<= 2;
	L0 = R3;
	R4 = 0x4000 (Z);		/* R4: rounding constant */
	/* R2.L: gain. R0: a. R1: hi * b. R3: lo * b. R5: result. */

	/* Prologue: sample 0, without its store. */
	R0 = [I0++];
	R1 = R0.H * R2.L (IS);
	R3 = R2.L * R0.L (M, IS);
	R3 = R3 + R4 (NS) || R0 = [I0++] || NOP;
	R3 = R3 >>> 15;
	R1 = R1 + R1 (NS);
	R5 = R1 + R3 (NS);

	/* Samples 1 .. frames-1, each storing the previous result. */
	P1 += -1;
	CC = P1 == 0;
	IF CC JUMP .Ldone;
	LSETUP (.Lbegin, .Lend) LC0 = P1;
.Lbegin:
	R1 = R0.H * R2.L (IS) || [P0++] = R5 || NOP;
	R3 = R2.L * R0.L (M, IS);
	R3 = R3 + R4 (NS) || R0 = [I0++] || NOP;
	R3 = R3 >>> 15;
	R1 = R1 + R1 (NS);
.Lend:
	R5 = R1 + R3 (NS);
.Ldone:
	[P0++] = R5;			/* the last sample */
	L0 = 0;
	R5 = [SP++];
	R4 = [SP++];
.Lnone:
	RTS;
	.size _q31_mul_q15_block_bfin, .-_q31_mul_q15_block_bfin
