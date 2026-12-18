/*
 * The assembly rules' cases for what hides code from the checker (tools/check_asm.py --self-test, issue #118): a
 * preprocessor definition and an assembler macro. The routine itself keeps every rule.
 * @jim-asm-expect-file rule=1
 *
 * @jim-asm symbol=case_macros stack=0 reference=case_macros_c test=tests/asm/macros.S
 * @jim-asm-expect none
 */
#define CASE_ONE 1

	.macro case_nop
	NOP;
	.endm

	.text
	.global _case_macros
	.type _case_macros, STT_FUNC
_case_macros:
	R0 = CASE_ONE (X);
	RTS;
	.size _case_macros, .-_case_macros
