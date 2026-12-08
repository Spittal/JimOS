/*
 * Blackfin kernels behind jim_fft and jim_ifft (jim/dsp/fft.h; E202): one stage of the radix-2 transform, every
 * twiddle's butterflies, as jim_fft_stage_half_portable and jim_fft_stage_full_portable define them.
 *
 *   void jim_fft_stage_half_bfin(jim_complex *x, uint32_t n, uint32_t stage);   the forward's
 *   void jim_fft_stage_full_bfin(jim_complex *x, uint32_t n, uint32_t stage);   the inverse's
 *
 * len = 2^stage, half = len / 2. For j < half, w = jim_fft_twiddle(j, stage) (the inverse: its conjugate), and for
 * each group's a = x[g len + j], b = x[g len + j + half]:
 *   half: t = ((b.re w.re) >> 1 - (b.im w.im) >> 1, (b.re w.im) >> 1 + (b.im w.re) >> 1)   (wrapping)
 *         a = (a.re >> 1 +s t.re, a.im >> 1 +s t.im), b = (a.re >> 1 -s t.re, a.im >> 1 -s t.im)
 *   full: t = ((b.re w.re) -s (b.im w.im), (b.re w.im) +s (b.im w.re))
 *         a = (a.re +s t.re, a.im +s t.im), b = (a.re -s t.re, a.im -s t.im)
 * where (x y) is q31_mul_q31(x, y) and +s, -s saturate. Must equal the portable stages bit for bit; tests/test_fft.c
 * compares them in the simulator, and the whole transforms against a 64-bit reference.
 *
 * The twiddle from jim_fft_cos_table (cos(2 pi i / 2048), i = 0..512) as jim_fft_twiddle reads it: the angle
 * a = j 2^(11 - stage) is under 1024 (half a turn), so w = (T[a], -T[512 - a]) for a < 512 and
 * (-T[1024 - a], -T[a - 512]) from 512. The inverse's conjugate negates w.im again.
 *
 * q31_mul_q31(x, y), as jim/dsp/fixed.h's Blackfin path: hh = x.H * y.H (IS), hl = x.H * y.L (M, IS),
 * lh = y.H * x.L (M, IS) (mixed mode is MAC1's only: odd destinations), t = (hl >>> 15) + (lh >>> 15),
 * result = hh +s (hh +s t).
 *
 * Written out by hand from one pattern (the two differ only where marked by HALF in the comments' formulas).
 * Each q31_mul_q31 is seven instructions: hh and hl in one dual-MAC instruction (MAC0 and MAC1), lh on MAC1, then
 * the shifts and sums; b.im and a.re are read in the parallel slots of the first and last product.
 *
 * Registers: R6, R7 the twiddle; R0, R1 b; R2, R3, R5 a product's parts; R4 a kept result. P0 a, P1 b (each moved
 * on to the next group as soon as it is read: the stores go through I0, I1), P2 the group stride, P3 the groups,
 * P4 half in bytes, P5 the table. M0 the angle, M2 its step, B0 the next j's a. Loops: LC1 over j, LC0 over the
 * groups; both run to zero. Pushes R4-R7, P3-P5: 28 bytes. Calling convention (GCC bfin): R0-R2 the arguments; R4-R7,
 * P3-P5 callee-saved; I, B, M, LC/LT/LB scratch; L registers zero in and out (I0 and I1 never wrap).
 *
 * @jim-asm symbol=jim_fft_stage_half_bfin stack=28 reference=jim_fft_stage_half_portable test=tests/test_fft.c
 * @jim-asm symbol=jim_fft_stage_full_bfin stack=28 reference=jim_fft_stage_full_portable test=tests/test_fft.c
 */

	.text
	.balign 8
	.global _jim_fft_stage_half_bfin
	.type _jim_fft_stage_half_bfin, STT_FUNC
_jim_fft_stage_half_bfin:
	[--SP] = (R7:4, P5:3);
	R3 = 1 (X);
	R3 <<= R2;			/* len */
	R4 = R3 >> 1;			/* half */
	R5 = R1;
	R5 >>= R2;			/* groups */
	R3 <<= 3;
	P2 = R3;			/* the group stride, bytes */
	R1 = R4 << 3;
	P4 = R1;			/* half, bytes */
	R1 = 11 (X);
	R1 = R1 - R2;
	R6 = 1 (X);
	R6 <<= R1;
	M2 = R6;			/* the angle's step */
	R6 = 0 (X);
	M0 = R6;			/* the angle */
	B0 = R0;			/* j's a */
	P3 = R5;
	P5.L = _jim_fft_cos_table;
	P5.H = _jim_fft_cos_table;
	P1 = R4;
	LSETUP (.Ljim_fft_stage_half_bfin_j, .Ljim_fft_stage_half_bfin_j_end) LC1 = P1;
.Ljim_fft_stage_half_bfin_j:
	R0 = M0;			/* the twiddle at angle a */
	R1 = 512 (X);
	CC = R0 < R1;
	IF !CC JUMP .Ljim_fft_stage_half_bfin_q1;
	R2 = R0 << 2;
	P0 = R2;
	P0 = P5 + P0;
	R6 = [P0];			/* T[a] */
	R2 = R1 - R0;
	R2 <<= 2;
	P0 = R2;
	P0 = P5 + P0;
	R7 = [P0];
	R7 = -R7;			/* -T[512 - a] */
	JUMP.S .Ljim_fft_stage_half_bfin_w;
.Ljim_fft_stage_half_bfin_q1:
	R2 = 1024 (X);
	R2 = R2 - R0;
	R2 <<= 2;
	P0 = R2;
	P0 = P5 + P0;
	R6 = [P0];
	R6 = -R6;			/* -T[1024 - a] */
	R2 = R0 - R1;
	R2 <<= 2;
	P0 = R2;
	P0 = P5 + P0;
	R7 = [P0];
	R7 = -R7;			/* -T[a - 512] */
.Ljim_fft_stage_half_bfin_w:
	P0 = B0;
	P1 = P0 + P4;
	LSETUP (.Ljim_fft_stage_half_bfin_g, .Ljim_fft_stage_half_bfin_g_end) LC0 = P3;
.Ljim_fft_stage_half_bfin_g:
	I1 = P1;
	R0 = [P1];			/* b.re */
	/* b.re w.re, b.im read beside it */
	R3 = R0.H * R6.L (M, IS), R2 = R0.H * R6.H (IS) || R1 = [P1 + 4] || NOP;
	R5 = R6.H * R0.L (M, IS);
	R3 = R3 >>> 15 || NOP || NOP;
	R5 = R5 >>> 15;
	R3 = R3 + R5 (NS);
	R3 = R2 + R3 (S);
	R2 = R2 + R3 (S);
	R4 = R2 >>> 1;
	/* b.im w.im */
	R3 = R1.H * R7.L (M, IS), R2 = R1.H * R7.H (IS) || NOP || NOP;
	R5 = R7.H * R1.L (M, IS);
	R3 = R3 >>> 15 || NOP || NOP;
	R5 = R5 >>> 15;
	R3 = R3 + R5 (NS);
	R3 = R2 + R3 (S);
	R2 = R2 + R3 (S);
	R2 = R2 >>> 1;
	R4 = R4 - R2 (NS);		/* t.re */
	/* b.re w.im */
	R3 = R0.H * R7.L (M, IS), R2 = R0.H * R7.H (IS) || NOP || NOP;
	R5 = R7.H * R0.L (M, IS);
	R3 = R3 >>> 15 || NOP || NOP;
	R5 = R5 >>> 15;
	R3 = R3 + R5 (NS);
	R3 = R2 + R3 (S);
	R2 = R2 + R3 (S);
	R0 = R2 >>> 1;
	/* b.im w.re, a.re read beside it (b.im is spent) */
	R3 = R1.H * R6.L (M, IS), R2 = R1.H * R6.H (IS) || NOP || NOP;
	R5 = R6.H * R1.L (M, IS);
	R3 = R3 >>> 15 || R1 = [P0] || NOP;
	R5 = R5 >>> 15;
	R3 = R3 + R5 (NS);
	R3 = R2 + R3 (S);
	R2 = R2 + R3 (S);
	R2 = R2 >>> 1;
	R0 = R0 + R2 (NS);		/* t.im */
	R1 = R1 >>> 1 || R2 = [P0 + 4] || NOP;	/* a.re / 2; a.im */
	R2 = R2 >>> 1;
	I0 = P0;
	P0 = P0 + P2;			/* the next group's a */
	P1 = P1 + P2;			/* and b */
	R3 = R1 + R4, R5 = R1 - R4 (S);	/* the re parts out */
	R1 = R2 + R0, R2 = R2 - R0 (S) || [I0++] = R3 || NOP;	/* the im parts out; a.re stored */
	[I0] = R1;
	[I1++] = R5;
.Ljim_fft_stage_half_bfin_g_end:
	[I1] = R2;
	R0 = M0;
	R1 = M2;
	R0 = R0 + R1;
	M0 = R0;			/* the next angle */
	R0 = B0;
	R0 += 8;
.Ljim_fft_stage_half_bfin_j_end:
	B0 = R0;			/* the next j's a */
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _jim_fft_stage_half_bfin, .-_jim_fft_stage_half_bfin


	.text
	.balign 8
	.global _jim_fft_stage_full_bfin
	.type _jim_fft_stage_full_bfin, STT_FUNC
_jim_fft_stage_full_bfin:
	[--SP] = (R7:4, P5:3);
	R3 = 1 (X);
	R3 <<= R2;			/* len */
	R4 = R3 >> 1;			/* half */
	R5 = R1;
	R5 >>= R2;			/* groups */
	R3 <<= 3;
	P2 = R3;			/* the group stride, bytes */
	R1 = R4 << 3;
	P4 = R1;			/* half, bytes */
	R1 = 11 (X);
	R1 = R1 - R2;
	R6 = 1 (X);
	R6 <<= R1;
	M2 = R6;			/* the angle's step */
	R6 = 0 (X);
	M0 = R6;			/* the angle */
	B0 = R0;			/* j's a */
	P3 = R5;
	P5.L = _jim_fft_cos_table;
	P5.H = _jim_fft_cos_table;
	P1 = R4;
	LSETUP (.Ljim_fft_stage_full_bfin_j, .Ljim_fft_stage_full_bfin_j_end) LC1 = P1;
.Ljim_fft_stage_full_bfin_j:
	R0 = M0;			/* the twiddle at angle a */
	R1 = 512 (X);
	CC = R0 < R1;
	IF !CC JUMP .Ljim_fft_stage_full_bfin_q1;
	R2 = R0 << 2;
	P0 = R2;
	P0 = P5 + P0;
	R6 = [P0];			/* T[a] */
	R2 = R1 - R0;
	R2 <<= 2;
	P0 = R2;
	P0 = P5 + P0;
	R7 = [P0];
	R7 = -R7;			/* -T[512 - a] */
	JUMP.S .Ljim_fft_stage_full_bfin_w;
.Ljim_fft_stage_full_bfin_q1:
	R2 = 1024 (X);
	R2 = R2 - R0;
	R2 <<= 2;
	P0 = R2;
	P0 = P5 + P0;
	R6 = [P0];
	R6 = -R6;			/* -T[1024 - a] */
	R2 = R0 - R1;
	R2 <<= 2;
	P0 = R2;
	P0 = P5 + P0;
	R7 = [P0];
	R7 = -R7;			/* -T[a - 512] */
.Ljim_fft_stage_full_bfin_w:
	R7 = -R7;			/* the inverse: the conjugate */
	P0 = B0;
	P1 = P0 + P4;
	LSETUP (.Ljim_fft_stage_full_bfin_g, .Ljim_fft_stage_full_bfin_g_end) LC0 = P3;
.Ljim_fft_stage_full_bfin_g:
	I1 = P1;
	R0 = [P1];			/* b.re */
	/* b.re w.re, b.im read beside it */
	R3 = R0.H * R6.L (M, IS), R2 = R0.H * R6.H (IS) || R1 = [P1 + 4] || NOP;
	R5 = R6.H * R0.L (M, IS);
	R3 = R3 >>> 15 || NOP || NOP;
	R5 = R5 >>> 15;
	R3 = R3 + R5 (NS);
	R3 = R2 + R3 (S);
	R2 = R2 + R3 (S);
	R4 = R2;
	/* b.im w.im */
	R3 = R1.H * R7.L (M, IS), R2 = R1.H * R7.H (IS) || NOP || NOP;
	R5 = R7.H * R1.L (M, IS);
	R3 = R3 >>> 15 || NOP || NOP;
	R5 = R5 >>> 15;
	R3 = R3 + R5 (NS);
	R3 = R2 + R3 (S);
	R2 = R2 + R3 (S);
	R4 = R4 - R2 (S);		/* t.re */
	/* b.re w.im */
	R3 = R0.H * R7.L (M, IS), R2 = R0.H * R7.H (IS) || NOP || NOP;
	R5 = R7.H * R0.L (M, IS);
	R3 = R3 >>> 15 || NOP || NOP;
	R5 = R5 >>> 15;
	R3 = R3 + R5 (NS);
	R3 = R2 + R3 (S);
	R2 = R2 + R3 (S);
	R0 = R2;
	/* b.im w.re, a.re read beside it (b.im is spent) */
	R3 = R1.H * R6.L (M, IS), R2 = R1.H * R6.H (IS) || NOP || NOP;
	R5 = R6.H * R1.L (M, IS);
	R3 = R3 >>> 15 || R1 = [P0] || NOP;
	R5 = R5 >>> 15;
	R3 = R3 + R5 (NS);
	R3 = R2 + R3 (S);
	R2 = R2 + R3 (S);
	R0 = R0 + R2 (S);		/* t.im */
	R2 = [P0 + 4];			/* a.im */
	I0 = P0;
	P0 = P0 + P2;			/* the next group's a */
	P1 = P1 + P2;			/* and b */
	R3 = R1 + R4, R5 = R1 - R4 (S);	/* the re parts out */
	R1 = R2 + R0, R2 = R2 - R0 (S) || [I0++] = R3 || NOP;	/* the im parts out; a.re stored */
	[I0] = R1;
	[I1++] = R5;
.Ljim_fft_stage_full_bfin_g_end:
	[I1] = R2;
	R0 = M0;
	R1 = M2;
	R0 = R0 + R1;
	M0 = R0;			/* the next angle */
	R0 = B0;
	R0 += 8;
.Ljim_fft_stage_full_bfin_j_end:
	B0 = R0;			/* the next j's a */
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _jim_fft_stage_full_bfin, .-_jim_fft_stage_full_bfin

