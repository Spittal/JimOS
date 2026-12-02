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
 * First the board check TE-BOOT makes: the codec's register 0. Nonzero: the
 * SAMSUNG script, whose video streams `frame` (op1_display.h's layout for
 * 'S') from its RGB_START step on; zero: the parallel-bus family.
 *
 * `confirmed`: 0 for images meant for any unit. 'A' only in an image built for
 * a unit whose owner confirmed it has variant A (SAFETY.md S7 item 5, S8): a
 * probe that identifies nothing then continues in A's script (by_owner = 1);
 * a probe that names another variant still stops it. 'S' for the Samsung
 * panel: a codec read that fails then plays the SAMSUNG script (by_owner = 1);
 * a codec that answers 0 stops it.
 */
uint32_t jim_op1_panel_init(jim_op1_panel_result *result, char confirmed, const uint16_t *frame);

/*
 * Slow motion, for diagnostics: `ms` more at every pause of the script (so
 * every step only comes later than TE-BOOT's), letting a person time which
 * step changes the screen. Call before jim_op1_panel_init; 0 is normal.
 */
void jim_op1_panel_slow_motion(uint32_t ms);

/* What the SPI controller received while the Samsung script sent its packets (E30): the panel's
 * data-out, if it is wired to the processor, or the line's idle level. */
typedef struct jim_op1_panel_spi {
    uint32_t packets;   /* packets sent whole */
    uint8_t rx_or;      /* every byte received, OR-ed */
    uint8_t rx_and;     /* and AND-ed (0xFF before any) */
    uint16_t stat_last; /* SPI_STAT after the last packet's last byte */
    uint8_t rx_last[3]; /* the last packet's three received bytes */
} jim_op1_panel_spi;

void jim_op1_panel_spi_seen(jim_op1_panel_spi *out);

/* The GPIO ports' levels, for diagnostics (E33). Turns on PG0's input buffer first, as TE-BOOT and
 * the stock firmware have it (PG0, likely the power switch); writes nothing else. */
typedef struct jim_op1_panel_pins_seen {
    uint16_t f, g, h;                /* PORTxIO: an input reads its pin only if its INEN bit is on */
    uint16_t f_inen, g_inen, h_inen;
    uint16_t g_dir, h_dir;
} jim_op1_panel_pins_seen;

void jim_op1_panel_pins(jim_op1_panel_pins_seen *out);

/* After the Samsung script ('S'): the stock firmware's port G pin functions (E23: PORTG_MUX 0x0550, PORTG_FER
 * 0x8FFC), which hand SPORT0's pins to the codec (SAFETY.md S8, E43). Returns 0, or 1 (and changes nothing) for
 * any other script: no stock reading exists for those boards. */
int jim_op1_panel_audio_pins(char script);

/* After jim_op1_panel_audio_pins on the Samsung script: PG1 an output, driven high, as the stock firmware's power code
 * does (SAFETY.md S8, E52; likely the audio section's power or clock). Returns 0, or 1 (and changes nothing) for
 * another script or when PG1 is not a GPIO. */
int jim_op1_panel_audio_power(char script);

/*
 * Codec signal, for diagnostics: when the Samsung script is chosen, pause
 * first 10 s if the codec read answered (nonzero), 30 s if it failed (the
 * owner's word chose the script). A codec that answers 0 stops the script, so
 * the panel never lights. The time the panel lights shows which happened.
 */
void jim_op1_panel_codec_signal(int on);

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
 * Variant A only (the script has a frame command): one frame written by the
 * CPU over the panel's bus instead of the PPI, for diagnostics: the frame
 * command, then `count` pixels in the order the PPI would send them, each as
 * its high byte, then its low byte, with RS high. Returns 0, or 1 if the
 * played script has no frame command. Leaves the bus pins as GPIO.
 */
int jim_op1_panel_frame_gpio(const uint16_t *pixels, uint32_t count);

#ifdef JIM_DIAG_INPUTS
/* The pin watch (E73; SAFETY.md S8, the owner's approval, 2026-12-01; jimos-os-pinwatch only, run from RAM, never
 * released). The first call turns on the input buffer of every pin of ports F, G and H that is a GPIO input
 * (function enable 0, direction 0), clearing nothing and changing nothing else; `watched` gets those pins. Each call
 * reads the three ports' levels into `levels`. */
void jim_op1_panel_diag_inputs(uint16_t watched[3], uint16_t levels[3]);
#endif

#endif
