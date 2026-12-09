/* Privileges (privilege.c, ADR 0019): the core's side. The public calls are in jim/os.h (jim_os_module_grant...). */
#ifndef JIM_OS_PRIVILEGE_H
#define JIM_OS_PRIVILEGE_H

#include <stdint.h>

#define JIM_PRIVILEGE_FILE "system/privileged"
#define JIM_PRIVILEGE_MAX 64u    /* grants kept */
#define JIM_PRIVILEGE_ID_MAX 64u /* JIM_MODFILE_ID_MAX */

/* The grants file read again (at start and when the storage changed; not while a change of ours is unwritten). */
void jim_privilege_read(void);
/* 1 if a grant came or went since last asked (the modules folder then loads again those whose privileges changed). */
int jim_privilege_changed(void);
/* A grant for `id`, whatever its CRC (the simulator's host libraries, which have no file). */
int jim_privilege_granted_id(const char *id);
/* Each main-loop pass: the grants written if they changed. */
void jim_privilege_tick(void);
/* For the tests: the grants forgotten; `text` taken as the file's (grants found); the file's text for the grants now. */
void jim_privilege_reset(void);
unsigned jim_privilege_parse(const char *text, uint32_t bytes);
uint32_t jim_privilege_text(char *out, uint32_t max);

#endif
