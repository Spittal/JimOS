/*
 * The embedded codec (docs/hardware/audio-codec.md), through the guarded I2C driver: only the allowlist's
 * data-sheet writes (SAFETY.md S4's codec exception). First step (E43): bring it up as the clock master with the
 * outputs powered down and the DAC muted, and measure the frame rate SPORT0 receives, which tells the codec's
 * master clock. No sound: the outputs stay off.
 */
#ifndef JIM_PLATFORM_OP1_CODEC_H
#define JIM_PLATFORM_OP1_CODEC_H

#include <stdint.h>

typedef struct jim_op1_codec_measure {
    int status;        /* 0 measured; 1 the codec did not answer its probe; 2 a write failed; 3 no words came either way */
    uint32_t words;    /* words SPORT0 received (by DMA) in the measuring time: framed by the ADC's clock */
    uint32_t tx_words; /* words SPORT0 transmitted (zeros, by DMA) in the same time: framed by the DAC's clock */
    uint32_t ms;       /* the measuring time */
    uint32_t overflows; /* receive FIFO overflows and DMA errors seen (the count may be short then) */
    uint16_t rcr1, rcr2, stat; /* SPORT0's receive set-up and its status at the end */
    uint16_t rx_dma, tx_dma;   /* E59: the DMA channels' IRQ_STATUS at the end (receive unused since E59: 0) */
} jim_op1_codec_measure;

/*
 * Drives expander 0x27's GP5 high (as the stock application does first, E44), probes the codec (its board-check
 * read must answer), writes the outputs-off set-up (reset; DAC on with the outputs, ADC, microphone and line in
 * off; DAC muted; master, 32-bit I2S; R8 0x22: normal mode, 384 fs, so the frame rate is the master clock / 384:
 * the stock application's values), waits 200 ms for VMID, activates it, and counts the words SPORT0
 * receives by DMA (channel 3, a 256-word ring in L1) for `ms` milliseconds (blocking). Two words a frame in I2S stereo.
 */
void jim_op1_codec_measure_clock(jim_op1_codec_measure *out, uint32_t ms);

/* Headphones at -24 dB, the DAC unmuted, the outputs powered (last, as the data sheet says). 0, or 2. */
int jim_op1_codec_outputs_on(void);
/* Sound in (E80): the mic to the ADC (R4 0x014, the stock firmware's), nothing from the input to the outputs. 0 if
 * the write was acknowledged. */
int jim_op1_codec_mic_in(void);
/* The line input instead (E81: R0/R1 to 0 dB, then R4 0x010, the stock firmware's values). 0 if acknowledged. */
int jim_op1_codec_line_in(void);
/* M7: the input's analog gain, in half-dB steps, for the source in use (kept for the other): line in, the PGA (both
 * channels, -34.5 to +33 dB in 1.5 dB steps: DS BF52xC Rev.A p17); the mic, its boost (0, 20 or 40 dB: p18). The
 * nearest the codec has at or below `half_db` (line: the nearest); `applied` gets it. 0, or 2 (a write failed). */
int jim_op1_codec_input_gain(int32_t half_db, int32_t *applied);

/* The headphone volume, both channels (R2 with LRHPBOTH; E65): 0 muted, or 0x30-0x79 (-73 to 0 dB). 0, 1 (refused:
 * above 0 dB or not a level), or 2 (the write failed). */
int jim_op1_codec_headphone(uint8_t hpvol);

#endif
