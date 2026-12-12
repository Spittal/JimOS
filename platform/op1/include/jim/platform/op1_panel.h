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
    char script;          /* the script played: 'D' (default, 400x200), 'A' (variant A, 320x156) or 'S' (the
                             Samsung panel, 320 x 160 visible, RGB video) */
    char variant;         /* not 0: the driver stopped at a probe: the panel answered as a variant with no
                             script here ('B', 'C'), or as none it can identify ('?') */
    uint16_t codec;       /* the codec's register 0, as read (TE-BOOT's board check) */
    uint8_t codec_read;   /* that read's jim_twi_status: 0 = read */
} jim_op1_panel_result;

/*
 * Plays the DEFAULT script, continuing in another variant's where a probe
 * names it (panel_sequence.def). Fails closed: past the probe where TE-BOOT's
 * paths part, only a positively identified variant goes on (today A); any
 * other answer stops it. Returns 0, or the 1-based step (in the order played)
 * where it stopped: an I2C write that failed, or a probe that did not identify
 * a variant it can continue in (result->variant), before any panel's own set-up.
 *
 * First the board check TE-BOOT makes: the codec's register 0. Nonzero: the
 * SAMSUNG script, whose video streams `frame` (op1_display.h's layout for
 * 'S') from its RGB_START step on; zero: the parallel-bus family.
 */
uint32_t jim_op1_panel_init(jim_op1_panel_result *result, const uint16_t *frame);

/* After the Samsung script ('S'): the stock firmware's port G pin functions (E23: PORTG_MUX 0x0550, PORTG_FER
 * 0x8FFC), which hand SPORT0's pins to the codec (SAFETY.md S8, E43). Returns 0, or 1 (and changes nothing) for
 * any other script: no stock reading exists for those boards. */
int jim_op1_panel_audio_pins(char script);

/* After jim_op1_panel_audio_pins on the Samsung script: PG1 an output, driven high, as the stock firmware's power code
 * does (SAFETY.md S8, E52; likely the audio section's power or clock). Returns 0, or 1 (and changes nothing) for
 * another script or when PG1 is not a GPIO. */
int jim_op1_panel_audio_power(char script);

/*
 * While the Samsung panel's video streams: clears the DMA's frame-done status,
 * as TE-BOOT's interrupt handler does after each frame (its only work there).
 * Call it often (at least once a frame, about 24 ms).
 */
void jim_op1_panel_video_service(void);

/*
 * Before streaming each frame, as TE-BOOT does: for the default panel, register
 * select low and the data and write pins to the PPI; for variant A, the script's
 * frame command (memory write) on the bus, then the pins to the PPI.
 */
void jim_op1_panel_frame_start(void);

/*
 * The Samsung path's video (E169: two frames). Stream `frame` from the video's next frame on: 0 done, 1 not now (the
 * video is at a frame's end: try again shortly), -1 not streaming. The address the video reads now: reads only.
 */
int jim_op1_panel_stream(const uint16_t *frame);
uint32_t jim_op1_panel_reading(void);
/* The video's lines left in its frame (E179: 334 at its start, 1 at its end and through the blanking): reads only. */
uint32_t jim_op1_panel_lines_left(void);

#endif
