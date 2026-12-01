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

static uint32_t ring[RING];
static uint32_t zeros[RING]; /* transmitted: silence, to a muted DAC with its outputs powered down */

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

    /* Both directions by DMA, the way audio will run and the way op1emu delivers SPORT data. Receive is framed by
     * the ADC's clock (RECLRC), which may stop with the ADC powered down; transmit by the DAC's (PBLRC), which runs:
     * E43's first run on the unit received nothing. Count each ring's passes (each sets DMA_DONE) for the
     * measuring time, plus the words of the pass under way. */
    SPORT0_RCR1 = 0;
    SPORT0_TCR1 = 0;
    MMR16(DMA3(CONFIG)) = 0;
    MMR16(DMA4(CONFIG)) = 0;
    MMR16(DMA3(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR16(DMA4(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR16(DMA3(PERIPHERAL_MAP)) = 0x3000u; /* SPORT0 receive, as TE-BOOT and the stock firmware map it */
    MMR16(DMA4(PERIPHERAL_MAP)) = 0x4000u; /* SPORT0 transmit */
    MMR32(DMA3(START_ADDR)) = (uint32_t)ring;
    MMR16(DMA3(X_COUNT)) = RING;
    MMR16(DMA3(X_MODIFY)) = 4;
    MMR32(DMA4(START_ADDR)) = (uint32_t)zeros;
    MMR16(DMA4(X_COUNT)) = RING;
    MMR16(DMA4(X_MODIFY)) = 4;
    MMR16(DMA3(CONFIG)) = DMA_AUTOBUFFER | DMA_DI_EN | DMA_WDSIZE_32 | DMA_WNR | DMA_EN;
    MMR16(DMA4(CONFIG)) = DMA_AUTOBUFFER | DMA_DI_EN | DMA_WDSIZE_32 | DMA_EN;
    SPORT0_RCR2 = SPORT_STOCK_CR2;
    SPORT0_TCR2 = SPORT_STOCK_CR2;
    SPORT0_RCR1 = RCKFE | RFSR | RSPEN;
    SPORT0_TCR1 = TFSR | TSPEN;
    __asm__ volatile("SSYNC;");
    out->rcr1 = SPORT0_RCR1;
    out->rcr2 = SPORT0_RCR2;
    jim_op1_wait_cycles(10u * JIM_OP1_CYCLES_PER_MS); /* settle */
    MMR16(DMA3(IRQ_STATUS)) = DMA_DONE;
    MMR16(DMA4(IRQ_STATUS)) = DMA_DONE;
    const uint32_t rx_first = RING - MMR16(DMA3(CURR_X_COUNT)), tx_first = RING - MMR16(DMA4(CURR_X_COUNT));
    uint32_t rx_passes = 0, tx_passes = 0;
    const uint32_t span = ms * JIM_OP1_CYCLES_PER_MS, start = jim_op1_cycles();
    while (jim_op1_cycles() - start < span) {
        const uint16_t rx = MMR16(DMA3(IRQ_STATUS)), tx = MMR16(DMA4(IRQ_STATUS));
        if (rx & DMA_DONE) {
            rx_passes++;
            MMR16(DMA3(IRQ_STATUS)) = DMA_DONE; /* write 1 to clear; a pass takes ~3 ms, the loop far less */
        }
        if (tx & DMA_DONE) {
            tx_passes++;
            MMR16(DMA4(IRQ_STATUS)) = DMA_DONE;
        }
        if ((rx | tx) & DMA_ERR) {
            out->overflows++;
            MMR16(DMA3(IRQ_STATUS)) = DMA_ERR;
            MMR16(DMA4(IRQ_STATUS)) = DMA_ERR;
        }
        if (SPORT0_STAT & ROVF) {
            out->overflows++;
            SPORT0_STAT = ROVF;
        }
    }
    out->words = rx_passes * RING + (RING - MMR16(DMA3(CURR_X_COUNT))) - rx_first;
    out->tx_words = tx_passes * RING + (RING - MMR16(DMA4(CURR_X_COUNT))) - tx_first;
    out->stat = SPORT0_STAT;
    SPORT0_RCR1 = 0; /* both off; the codec stays active, outputs off */
    SPORT0_TCR1 = 0;
    MMR16(DMA3(CONFIG)) = 0;
    MMR16(DMA4(CONFIG)) = 0;
    out->status = (out->words || out->tx_words) ? 0 : 3;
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
