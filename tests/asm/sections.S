/*
 * The assembly rules' cases for a file's own shape (tools/check_asm.py --self-test, issue #118): a .data section
 * without data=yes, and a global symbol nobody declared. The routine itself keeps every rule.
 * @jim-asm-expect-file rule=6
 *
 * @jim-asm symbol=case_sections stack=0 reference=case_sections_c test=tests/asm/sections.S
 * @jim-asm-expect none
 */

	.data
	.global _case_table
_case_table:
	.long 1, 2, 3

	.text
	.global _case_sections
	.type _case_sections, STT_FUNC
_case_sections:
	RTS;
	.size _case_sections, .-_case_sections
