/* Disk mode on the unit (disk_mode.c; jim/hal.h's jim_hal_disk_mode and jim_hal_disk_info). */
#ifndef JIM_OP1_DISK_MODE_H
#define JIM_OP1_DISK_MODE_H

#include <stdint.h>

/* Every main-loop pass: starting, serving the computer (most of the pass), or saving its changes. */
void jim_op1_disk_service(uint32_t now_ms);
/* 1 while disk mode is anything but off. */
int jim_op1_disk_active(void);

#endif
