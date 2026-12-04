#include "jim/platform/op1_codec.h"

#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_twi.h"

#define MMR16(address) (*(volatile uint16_t *)(address))
#define MMR32(address) (*(volatile uint32_t *)(address))

/* SPORT0 (ADSP-BF52x hardware reference, SPORT chapter). Receive only: the codec is the master, it drives the
 * bit clock and the frame sync. */
#define SPORT0_RCR1 MMR16(0xFFC00820u)
#define SPORT0_RCR2 MMR16(0xFFC00824u)
#define SPORT0_RX MMR32(0xFFC00818u)
#define SPORT0_STAT MMR16(0xFFC00830u)

#define RSPEN 0x0001u /* receive enabled */
#define RFSR 0x0400u  /* a frame sync for every word */
#define RCKFE 0x4000u /* sample on the clock's falling edge */
/* RCR2/TCR2: the stock application's value (E44): stereo frame sync at bit 9 (op1emu models it at bit 8, wrongly),
 * 32-bit words. RCR1/TCR1 0x4400 as the stock's, then enabled. */
#define SPORT_STOCK_CR2 0x021Fu
#define ROVF 0x0004u
#define RXNE 0x0001u /* SPORT_STAT: receive FIFO not empty */

/* The set-up, in the data sheet's order (SSM2603 Rev. D p17), every write in twi_allowlist.def as (R << 1 | D8, D). */
static const uint8_t outputs_off[][2] = {
    { 0x1E, 0x00 }, /* R15 reset */
    { 0x0C, 0x10 }, /* R6 everything on but the outputs, as the stock firmware (E52). E58: with the input side off
                     * (0x017, E43-E57) the codec as master makes no clock at all */
    { 0x08, 0x12 }, /* R4 DAC to outputs, bypass off, mic muted */
    { 0x0A, 0x08 }, /* R5 DAC muted */
    { 0x0E, 0x4E }, /* R7 codec master, 32-bit, I2S: the stock application's (E44) */
    { 0x10, 0x22 }, /* R8 normal mode, 384 fs: 44.1 kHz from 16.9344 MHz, the stock application's (E44) */
};

void jim_op1_codec_measure_clock(jim_op1_codec_measure *out, uint32_t ms)
{
    out->words = out->overflows = 0;
    out->ms = ms;
    /* Expander 0x27's GP5 high, as the stock application does just before its audio set-up (E44; S4, the owner's
     * approval). TE-BOOT holds it low: likely the codec's reset, clock or audio power. Then 50 ms for it to settle. */
    /* E55: low first, then high, as the stock firmware writes it just before its codec set-up (E52: OLAT 0x00, then
     * 0x20, 2 ms apart): an edge after the regulators are on, also when an earlier image left it high. */
    if (jim_op1_twi_write(0x27, 0x0A, 0x00) != JIM_TWI_OK) {
        out->status = 2;
        return;
    }
    jim_op1_wait_cycles(20u * JIM_OP1_CYCLES_PER_MS);
    if (jim_op1_twi_write(0x27, 0x0A, 0x20) != JIM_TWI_OK) {
        out->status = 2;
        return;
    }
    jim_op1_wait_cycles(50u * JIM_OP1_CYCLES_PER_MS);
    uint16_t answer;
    if (jim_op1_twi_read_codec(&answer) != JIM_TWI_OK) { /* the probe: nothing is written unless it answers */
        out->status = 1;
        return;
    }
    for (unsigned i = 0; i < sizeof outputs_off / sizeof outputs_off[0]; i++) {
        if (jim_op1_twi_write(0x1A, outputs_off[i][0], outputs_off[i][1]) != JIM_TWI_OK) {
            out->status = 2;
            return;
        }
    }
    jim_op1_wait_cycles(200u * JIM_OP1_CYCLES_PER_MS); /* VMID: 34 ms for 4.7 uF; the OP-1's capacitor unknown */
    if (jim_op1_twi_write(0x1A, 0x12, 0x01) != JIM_TWI_OK) { /* R9 digital core active */
        out->status = 2;
        return;
    }

    /* E59: receive counted by the core, word by word (no DMA: certain, and the codec's clock is what is measured);
     * transmit by DMA on channel 1, the way audio runs (E48), zeros. On the unit with E59's codec set-up, the receive
     * FIFO overflowed about 88,200 times a second (44.1 kHz stereo) while the DMA counts stayed at zero. */
    /* E59b: receive only, counted by the core. The transmit side is left alone until the codec is fully on and the
     * audio starts (jim_op1_audio_start): started here with the DAC side powered down, it stalled for good. */
    SPORT0_RCR1 = 0;
    SPORT0_RCR2 = SPORT_STOCK_CR2;
    SPORT0_RCR1 = RCKFE | RFSR | RSPEN;
    __asm__ volatile("SSYNC;");
    out->rcr1 = SPORT0_RCR1;
    out->rcr2 = SPORT0_RCR2;
    jim_op1_wait_cycles(10u * JIM_OP1_CYCLES_PER_MS); /* settle */
    while (SPORT0_STAT & RXNE) { /* empty the receive FIFO, then start counting */
        (void)SPORT0_RX;
    }
    SPORT0_STAT = ROVF;
    uint32_t rx_words = 0;
    const uint32_t span = ms * JIM_OP1_CYCLES_PER_MS, start = jim_op1_cycles();
    while (jim_op1_cycles() - start < span) {
        while (SPORT0_STAT & RXNE) {
            (void)SPORT0_RX;
            rx_words++;
        }
        if (SPORT0_STAT & ROVF) {
            out->overflows++;
            SPORT0_STAT = ROVF;
        }
    }
    out->words = rx_words;
    out->tx_words = 0;
    out->stat = SPORT0_STAT;
    out->rx_dma = out->tx_dma = 0;
    SPORT0_RCR1 = 0; /* off; the codec stays active, outputs off */
    out->status = out->words ? 0 : 3; /* the codec's clock: words received */
}

int jim_op1_codec_outputs_on(void)
{
    /* Headphones at -24 dB first, then unmute, then the outputs last (SSM2603 Rev. D p17). */
    if (jim_op1_twi_write(0x1A, 0x05, 0x61) != JIM_TWI_OK || jim_op1_twi_write(0x1A, 0x0A, 0x00) != JIM_TWI_OK ||
        jim_op1_twi_write(0x1A, 0x0C, 0x00) != JIM_TWI_OK) { /* R6 all on, as the stock firmware (E52, E58) */
        return 2;
    }
    return 0;
}

/* M7: the input gain's codec settings: line in's PGA (R1's RINVOL, 0x17 = 0 dB), the mic's boost (R4 MICBOOST,
 * MICBOOST2), and which source is in. */
static uint8_t line_volume = 0x17u, mic_boost;
static int line_selected;

static int mic_path(void)
{
    /* R4: the mic to the ADC, unmuted, the DAC to the outputs (0x014, E80), with its boost: +20 dB MICBOOST (D0),
     * +40 dB both, MICBOOST2 being D8 (the register byte's low bit). DS BF52xC Rev.A p18. */
    const uint8_t reg = mic_boost >= 2u ? 0x09u : 0x08u, value = mic_boost ? 0x15u : 0x14u;
    return jim_op1_twi_write(0x1A, reg, value) == JIM_TWI_OK ? 0 : 2;
}

int jim_op1_codec_line_in(void)
{
    /* E81: as the stock firmware sets the line input (E52): R0 then R1 (both channels, ending at the gain's level,
     * unmuted: 0 dB unless set), then R4 0x010, the line input to the ADC. Nothing reaches the outputs. */
    line_selected = 1;
    if (jim_op1_twi_write(0x1A, 0x01, 0x00) != JIM_TWI_OK || jim_op1_twi_write(0x1A, 0x03, line_volume) != JIM_TWI_OK) {
        return 2;
    }
    return jim_op1_twi_write(0x1A, 0x08, 0x10) == JIM_TWI_OK ? 0 : 2;
}

int jim_op1_codec_mic_in(void)
{
    /* E80: R4 0x014, as the stock firmware while the mic is in use (E52): the mic to the ADC, the DAC to the
     * outputs, bypass and sidetone off; with the input gain's boost, if any. The ADC and mic are already powered. */
    line_selected = 0;
    return mic_path();
}

int jim_op1_codec_input_gain(int32_t half_db, int32_t *applied)
{
    /* line: the nearest 1.5 dB (3 half-dB) step, -34.5 to +33 dB; mic: the largest boost at or below the gain */
    int32_t steps = half_db >= 0 ? (half_db + 1) / 3 : -((-half_db + 1) / 3);
    steps = steps < -0x17 ? -0x17 : steps > 0x2D - 0x17 ? 0x2D - 0x17 : steps;
    line_volume = (uint8_t)(0x17 + steps);
    mic_boost = half_db >= 80 ? 2u : half_db >= 40 ? 1u : 0u;
    *applied = line_selected ? steps * 3 : (int32_t)mic_boost * 40;
    if (line_selected) {
        return jim_op1_twi_write(0x1A, 0x03, line_volume) == JIM_TWI_OK ? 0 : 2; /* RLINBOTH: both channels */
    }
    return mic_path();
}

int jim_op1_codec_headphone(uint8_t hpvol)
{
    /* R2 with LRHPBOTH (D8): both channels. 0 mutes; 0x30-0x79 is -73 to 0 dB; above 0x79 is refused (S4). */
    if (hpvol > 0x79u || (hpvol != 0u && hpvol < 0x30u)) {
        return 1;
    }
    return jim_op1_twi_write(0x1A, 0x05, hpvol) == JIM_TWI_OK ? 0 : 2;
}
