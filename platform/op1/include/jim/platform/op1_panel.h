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
    char variant;         /* not 0: the driver stopped at a probe: the panel answered as a variant with no
                             script here ('B', 'C'), or as none it can identify ('?') */
    uint8_t by_owner;     /* 1: the probe identified no variant and the driver went on in the owner-confirmed
                             variant's script (jim_op1_panel_init's `confirmed`) */
} jim_op1_panel_result;

/*
 * Plays the DEFAULT script, continuing in another variant's where a probe
 * names it (panel_sequence.def). Fails closed: past the probe where TE-BOOT's
 * paths part, only a positively identified variant goes on (today A); any
 * other answer stops it. Returns 0, or the 1-based step (in the order played)
 * where it stopped: an I2C write that failed, or a probe that did not identify
 * a variant it can continue in (result->variant), before any panel's own set-up.
 *
 * `confirmed`: 0 for images meant for any unit. 'A' only in an image built for
 * a unit whose owner confirmed it has variant A (SAFETY.md S7 item 5, S8): a
 * probe that identifies nothing then continues in A's script (by_owner = 1);
 * a probe that names another variant still stops it.
 */
uint32_t jim_op1_panel_init(jim_op1_panel_result *result, char confirmed);

/*
 * Before streaming each frame, as TE-BOOT does: for the default panel, register
 * select low and the data and write pins to the PPI; for variant A, the script's
 * frame command (memory write) on the bus, then the pins to the PPI.
 */
void jim_op1_panel_frame_start(void);

/*
 * Variant A only (the script has a frame command): one frame written by the
 * CPU over the panel's bus instead of the PPI, for diagnostics: the frame
 * command, then `count` pixels in the order the PPI would send them, each as
 * its high byte, then its low byte, with RS high. Returns 0, or 1 if the
 * played script has no frame command. Leaves the bus pins as GPIO.
 */
int jim_op1_panel_frame_gpio(const uint16_t *pixels, uint32_t count);

#endif
