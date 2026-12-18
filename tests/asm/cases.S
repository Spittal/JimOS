/*
 * The assembly rules' cases (tools/check_asm.py --self-test, issue #118): each routine keeps the rules or breaks the
 * one it names, and only that one. Never built into anything; assembled by the self-test to prove the forms are real.
 * Their test is this file, which names each routine and its reference in its declaration.
 */

	.text

/* Keeps every rule: a push and its pop, LINK and UNLINK, an L register set and zeroed, ASTAT saved and restored, a
 * hardware loop run out, a conditional jump within.
 * @jim-asm symbol=case_good stack=24 reference=case_good_c test=tests/asm/cases.S
 * @jim-asm-expect none
 */
	.global _case_good
	.type _case_good, STT_FUNC
_case_good:
	LINK 4;
	[--SP] = (R7:6);
	[--SP] = ASTAT;
	R6 = 1 (X);
	R7 = R0;
	L0 = R7;
	R0 = ASTAT;
	BITSET (R0, 22);
	ASTAT = R0;
	P1 = 4 (X);
	LSETUP (.Lgood_loop, .Lgood_loop_end) LC0 = P1;
.Lgood_loop:
	R6 += 1;
	CC = R6 == R1;
	IF CC JUMP .Lgood_skip;
	R6 += 1;
.Lgood_skip:
.Lgood_loop_end:
	NOP;
	L0 = 0;
	ASTAT = [SP++];
	(R7:6) = [SP++];
	UNLINK;
	RTS;
	.size _case_good, .-_case_good

/* Leaves a hardware loop by a jump, and clears its count first.
 * @jim-asm symbol=case_loop_cleared stack=0 reference=case_loop_cleared_c test=tests/asm/cases.S
 * @jim-asm-expect none
 */
	.global _case_loop_cleared
	.type _case_loop_cleared, STT_FUNC
_case_loop_cleared:
	P1 = 8 (X);
	LSETUP (.Lcleared_loop, .Lcleared_loop_end) LC1 = P1;
.Lcleared_loop:
	CC = R0 == 0;
	IF CC JUMP .Lcleared_out;
.Lcleared_loop_end:
	R0 += -1;
	RTS;
.Lcleared_out:
	R1 = 0;
	LC1 = R1;
	RTS;
	.size _case_loop_cleared, .-_case_loop_cleared

/* No stack= in its declaration.
 * @jim-asm symbol=case_no_stack reference=case_no_stack_c test=tests/asm/cases.S
 * @jim-asm-expect rule=1
 */
	.global _case_no_stack
	.type _case_no_stack, STT_FUNC
_case_no_stack:
	RTS;
	.size _case_no_stack, .-_case_no_stack

/* Its test isn't there.
 * @jim-asm symbol=case_no_test stack=0 reference=case_no_test_c test=tests/asm/no_such_test.c
 * @jim-asm-expect rule=2
 */
	.global _case_no_test
	.type _case_no_test, STT_FUNC
_case_no_test:
	RTS;
	.size _case_no_test, .-_case_no_test

/* A callee-saved register changed and not put back.
 * @jim-asm symbol=case_r4 stack=0 reference=case_r4_c test=tests/asm/cases.S
 * @jim-asm-expect rule=3
 */
	.global _case_r4
	.type _case_r4, STT_FUNC
_case_r4:
	R4 = R0;
	RTS;
	.size _case_r4, .-_case_r4

/* A callee-saved register changed by a load's post-increment.
 * @jim-asm symbol=case_p3 stack=0 reference=case_p3_c test=tests/asm/cases.S
 * @jim-asm-expect rule=3
 */
	.global _case_p3
	.type _case_p3, STT_FUNC
_case_p3:
	R0 = [P3++];
	RTS;
	.size _case_p3, .-_case_p3

/* An L register left non-zero on one path of two.
 * @jim-asm symbol=case_l_one_path stack=0 reference=case_l_one_path_c test=tests/asm/cases.S
 * @jim-asm-expect rule=3
 */
	.global _case_l_one_path
	.type _case_l_one_path, STT_FUNC
_case_l_one_path:
	L1 = R0;
	CC = R0 == 0;
	IF CC JUMP .Ll_out;
	L1 = 0;
.Ll_out:
	RTS;
	.size _case_l_one_path, .-_case_l_one_path

/* ASTAT written (the rounding mode) with no saved copy put back.
 * @jim-asm symbol=case_astat stack=0 reference=case_astat_c test=tests/asm/cases.S
 * @jim-asm-expect rule=3
 */
	.global _case_astat
	.type _case_astat, STT_FUNC
_case_astat:
	R0 = ASTAT;
	BITSET (R0, 22);
	ASTAT = R0;
	RTS;
	.size _case_astat, .-_case_astat

/* Leaves a hardware loop by a jump with its count still running.
 * @jim-asm symbol=case_loop_armed stack=0 reference=case_loop_armed_c test=tests/asm/cases.S
 * @jim-asm-expect rule=3
 */
	.global _case_loop_armed
	.type _case_loop_armed, STT_FUNC
_case_loop_armed:
	P1 = 8 (X);
	LSETUP (.Larmed_loop, .Larmed_loop_end) LC0 = P1;
.Larmed_loop:
	CC = R0 == 0;
	IF CC JUMP .Larmed_out;
.Larmed_loop_end:
	R0 += -1;
.Larmed_out:
	RTS;
	.size _case_loop_armed, .-_case_loop_armed

/* Starts a hardware loop by hand.
 * @jim-asm symbol=case_loop_by_hand stack=0 reference=case_loop_by_hand_c test=tests/asm/cases.S
 * @jim-asm-expect rule=3
 */
	.global _case_loop_by_hand
	.type _case_loop_by_hand, STT_FUNC
_case_loop_by_hand:
	LC0 = R0;
	RTS;
	.size _case_loop_by_hand, .-_case_loop_by_hand

/* An exception raised.
 * @jim-asm symbol=case_raise stack=0 reference=case_raise_c test=tests/asm/cases.S
 * @jim-asm-expect rule=4
 */
	.global _case_raise
	.type _case_raise, STT_FUNC
_case_raise:
	EXCPT 3;
	RTS;
	.size _case_raise, .-_case_raise

/* A system instruction.
 * @jim-asm symbol=case_ssync stack=0 reference=case_ssync_c test=tests/asm/cases.S
 * @jim-asm-expect rule=4
 */
	.global _case_ssync
	.type _case_ssync, STT_FUNC
_case_ssync:
	SSYNC;
	RTS;
	.size _case_ssync, .-_case_ssync

/* A system register written.
 * @jim-asm symbol=case_cycles stack=0 reference=case_cycles_c test=tests/asm/cases.S
 * @jim-asm-expect rule=4
 */
	.global _case_cycles
	.type _case_cycles, STT_FUNC
_case_cycles:
	CYCLES = R0;
	RTS;
	.size _case_cycles, .-_case_cycles

/* A memory-mapped register's address built as a constant.
 * @jim-asm symbol=case_mmr stack=0 reference=case_mmr_c test=tests/asm/cases.S
 * @jim-asm-expect rule=4
 */
	.global _case_mmr
	.type _case_mmr, STT_FUNC
_case_mmr:
	P0.L = 0x0124;
	P0.H = 0xFFC0;
	R0 = [P0];
	RTS;
	.size _case_mmr, .-_case_mmr

/* Leaves by a jump to another routine.
 * @jim-asm symbol=case_tail stack=0 reference=case_tail_c test=tests/asm/cases.S
 * @jim-asm-expect rule=4
 */
	.global _case_tail
	.type _case_tail, STT_FUNC
_case_tail:
	JUMP.L _case_good;
	.size _case_tail, .-_case_tail

/* A return other than RTS.
 * @jim-asm symbol=case_rti stack=0 reference=case_rti_c test=tests/asm/cases.S
 * @jim-asm-expect rule=4
 */
	.global _case_rti
	.type _case_rti, STT_FUNC
_case_rti:
	RTI;
	.size _case_rti, .-_case_rti

/* SP moved by a register.
 * @jim-asm symbol=case_sp stack=0 reference=case_sp_c test=tests/asm/cases.S
 * @jim-asm-expect rule=5
 */
	.global _case_sp
	.type _case_sp, STT_FUNC
_case_sp:
	P1 = SP;
	SP = SP + P0;
	SP = P1;
	RTS;
	.size _case_sp, .-_case_sp

/* A call through a pointer.
 * @jim-asm symbol=case_call_pointer stack=0 reference=case_call_pointer_c test=tests/asm/cases.S
 * @jim-asm-expect rule=5
 */
	.global _case_call_pointer
	.type _case_call_pointer, STT_FUNC
_case_call_pointer:
	CALL (P0);
	RTS;
	.size _case_call_pointer, .-_case_call_pointer

/* Pushes more than it declares.
 * @jim-asm symbol=case_deep stack=4 reference=case_deep_c test=tests/asm/cases.S
 * @jim-asm-expect rule=5
 */
	.global _case_deep
	.type _case_deep, STT_FUNC
_case_deep:
	[--SP] = R0;
	SP += -8;
	SP += 8;
	R0 = [SP++];
	RTS;
	.size _case_deep, .-_case_deep

/* Returns with a push not popped.
 * @jim-asm symbol=case_unpopped stack=4 reference=case_unpopped_c test=tests/asm/cases.S
 * @jim-asm-expect rule=5
 */
	.global _case_unpopped
	.type _case_unpopped, STT_FUNC
_case_unpopped:
	[--SP] = R0;
	RTS;
	.size _case_unpopped, .-_case_unpopped
