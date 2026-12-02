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
#define SPORT0_TCR1 MMR16(0xFFC00800u)
#define SPORT0_TCR2 MMR16(0xFFC00804u)
#define TSPEN 0x0001u
#define TFSR 0x0400u
#define ROVF 0x0004u
#define RXNE 0x0001u /* SPORT_STAT: receive FIFO not empty */

/* E56: TE-BOOT's start-up maps SPORT0 receive to DMA channel 2 and transmit to channel 1 (peripheral maps 0x3000 and
 * 0x4000; channels 3 and 4 then serve other peripherals), and the stock firmware keeps that. E43-E55 counted on
 * channels 3 and 4, so they read nothing whatever the codec did. The measurement now uses 2 and 1, mapped
 * explicitly. (op1emu models SPORT0 on 3 and 4 whatever the map says: in the emulator this counts nothing.) */
#define DMA3(reg) (0xFFC00C80u + (reg)) /* channel 2: SPORT0 receive */
#define PERIPHERAL_MAP 0x2Cu
#define START_ADDR 0x04u
#define CONFIG 0x08u
#define X_COUNT 0x10u
#define X_MODIFY 0x14u
#define IRQ_STATUS 0x28u
#define CURR_X_COUNT 0x30u
#define DMA_EN 0x0001u
#define DMA_WNR 0x0002u
#define DMA_WDSIZE_32 0x0008u
#define DMA_DI_EN 0x0080u
#define DMA_AUTOBUFFER 0x1000u
#define DMA_DONE 0x0001u
#define DMA_ERR 0x0002u
#define RING 256u
#define DMA4(reg) (0xFFC00C40u + (reg)) /* channel 1: SPORT0 transmit */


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

int jim_op1_codec_slave_start(void)
{
    /* E50: the codec as slave (R7 0x0E), the SPORT drives the clocks. Outputs off and muted until
     * jim_op1_codec_outputs_on. */
    static const uint8_t slave[][2] = {
        { 0x1E, 0x00 }, /* R15 reset */
        { 0x0C, 0x17 }, /* R6 chip, clocks, DAC on; outputs, ADC, mic, line in off */
        { 0x08, 0x12 }, /* R4 DAC to outputs */
        { 0x0A, 0x08 }, /* R5 DAC muted */
        { 0x0E, 0x0E }, /* R7 slave, 32-bit, I2S */
        { 0x10, 0x22 }, /* R8 normal mode, 384 fs */
    };
    uint16_t answer;
    if (jim_op1_twi_read_codec(&answer) != JIM_TWI_OK) {
        return 1;
    }
    for (unsigned i = 0; i < sizeof slave / sizeof slave[0]; i++) {
        if (jim_op1_twi_write(0x1A, slave[i][0], slave[i][1]) != JIM_TWI_OK) {
            return 2;
        }
    }
    jim_op1_wait_cycles(200u * JIM_OP1_CYCLES_PER_MS); /* VMID */
    return jim_op1_twi_write(0x1A, 0x12, 0x01) == JIM_TWI_OK ? 0 : 2; /* R9 active */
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

int jim_op1_codec_line_in(void)
{
    /* E81: as the stock firmware sets the line input (E52): R0 then R1 (both channels, ending at 0 dB, unmuted), then
     * R4 0x010, the line input to the ADC. Nothing reaches the outputs (bypass and sidetone off). */
    if (jim_op1_twi_write(0x1A, 0x01, 0x00) != JIM_TWI_OK || jim_op1_twi_write(0x1A, 0x03, 0x17) != JIM_TWI_OK) {
        return 2;
    }
    return jim_op1_twi_write(0x1A, 0x08, 0x10) == JIM_TWI_OK ? 0 : 2;
}

int jim_op1_codec_mic_in(void)
{
    /* E80: R4 0x014, as the stock firmware while the mic is in use (E52): the mic to the ADC, the DAC to the
     * outputs, bypass and sidetone off. The ADC and mic are already powered (R6 0x000). */
    return jim_op1_twi_write(0x1A, 0x08, 0x14) == JIM_TWI_OK ? 0 : 2;
}

int jim_op1_codec_headphone(uint8_t hpvol)
{
    /* R2 with LRHPBOTH (D8): both channels. 0 mutes; 0x30-0x79 is -73 to 0 dB; above 0x79 is refused (S4). */
    if (hpvol > 0x79u || (hpvol != 0u && hpvol < 0x30u)) {
        return 1;
    }
    return jim_op1_twi_write(0x1A, 0x05, hpvol) == JIM_TWI_OK ? 0 : 2;
}
