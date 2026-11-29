/*
 * The guarded panel driver (SAFETY.md, rule S8): powers up and initialises the
 * panel controller by playing platform/op1/panel_sequence.def, TE-BOOT's own
 * bus traffic for the panel variant it finds, then hands the bus to the PPI
 * for streaming (op1_display.h). Main thread, once, before the display starts.
 */
#ifndef JIM_PLATFORM_OP1_PANEL_H
#define JIM_PLATFORM_OP1_PANEL_H

#include <stdint.h>

typedef struct jim_op1_panel_result {
    uint32_t steps;       /* script steps played */
    uint32_t twi_failed;  /* I2C steps that did not complete: the script stopped at the first */
    uint16_t id[10];      /* the words the first ID reads returned, as read */
    char script;          /* the script played: 'D' (default, 400x200) or 'A' (variant A, 320x156) */
    char variant;         /* not 0: the panel answered as a variant with no script here ('A', 'B', 'C') and
                             the driver stopped */
} jim_op1_panel_result;

/*
 * Plays the DEFAULT script, continuing in another variant's where a probe
 * names it (panel_sequence.def). Returns 0, or the 1-based step (in the order
 * played) where it stopped: an I2C write that failed, or a probe that named a
 * variant it cannot continue in (result->variant), before any of that panel's
 * own set-up.
 */
uint32_t jim_op1_panel_init(jim_op1_panel_result *result);

/*
 * Before streaming each frame, as TE-BOOT does: for the default panel, register
 * select low and the data and write pins to the PPI; for variant A, the script's
 * frame command (memory write) on the bus, then the pins to the PPI.
 */
void jim_op1_panel_frame_start(void);

#endif
