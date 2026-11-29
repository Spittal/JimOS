/*
 * The guarded panel driver (SAFETY.md, rule S8): powers up and initialises the
 * panel controller by playing platform/op1/panel_sequence.def, TE-BOOT's own
 * bus traffic, then hands the bus to the PPI for streaming
 * (op1_display.h). Main thread, once, before the display starts.
 */
#ifndef JIM_PLATFORM_OP1_PANEL_H
#define JIM_PLATFORM_OP1_PANEL_H

#include <stdint.h>

typedef struct jim_op1_panel_result {
    uint32_t steps;       /* script steps played */
    uint32_t twi_failed;  /* I2C steps that did not complete: the script stopped at the first */
    uint16_t id[10];      /* the words the two ID reads returned, as read */
    char variant;         /* not 0: the panel answered as another variant ('A', 'B', 'C') and the script stopped */
} jim_op1_panel_result;

/*
 * Plays the script (the 400x200 panel's). Returns 0, or the 1-based step where
 * it stopped: an I2C write that failed, or a probe the panel answered as
 * another variant (result->variant), before any of that panel's own set-up.
 */
uint32_t jim_op1_panel_init(jim_op1_panel_result *result);

/* Before streaming a frame: register select low and the data and write pins to the PPI, as TE-BOOT does. */
void jim_op1_panel_frame_pins(void);

#endif
