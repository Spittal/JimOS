#include "jim/platform/op1_audio.h"

#include "jim/os.h"

#define MMR16(address) (*(volatile uint16_t *)(address))
#define MMR32(address) (*(volatile uint32_t *)(address))

#define SPORT0_TCR1 MMR16(0xFFC00800u)
#define SPORT0_TCR2 MMR16(0xFFC00804u)
#define SPORT0_TCLKDIV MMR16(0xFFC00808u)
#define SPORT0_TFSDIV MMR16(0xFFC0080Cu)
/* E59: SPORT0 transmit is DMA channel 4 by the chip's default map (0x4000), which the unit keeps when TE-BOOT hands
 * over to an application (its remapping, seen in op1emu, belongs to its menu's path; the stock firmware remaps for
 * itself). E48-E59 used channel 1 mapped to SPORT0 as well: two channels on one peripheral, and channel 1 starved
 * after two words. Channel 4 it is, and channel 1 back to its own default. */
#define DMA1(reg) (0xFFC00D00u + (reg)) /* channel 4 (the name kept for the diff's sake) */
#define DMA1_PMAP_DEFAULT_ADDR 0xFFC00C6Cu
#define START_ADDR 0x04u
#define CONFIG 0x08u
#define X_COUNT 0x10u
#define X_MODIFY 0x14u
#define IRQ_STATUS 0x28u
#define PERIPHERAL_MAP 0x2Cu
#define CURR_X_COUNT 0x30u

#define WORDS (2u * JIM_OP1_AUDIO_HALF * 2u) /* two halves of stereo frames */

/* In L1 data bank A (.bss; E59): in SDRAM its DMA and the core's writes brought back the picture shifts (E40). */
static uint32_t ring[WORDS] __attribute__((aligned(32)));
static q31 left[JIM_OP1_AUDIO_HALF] __attribute__((section(".l1b"))), right[JIM_OP1_AUDIO_HALF]
    __attribute__((section(".l1b")));
static int filled;   /* the half rendered last */
static uint32_t rendered, late, peak;

void jim_op1_audio_start(int sport_master)
{
    for (uint32_t i = 0; i < WORDS; i++) {
        ring[i] = 0;
    }
    SPORT0_TCR1 = 0;
    MMR16(DMA1(CONFIG)) = 0;
    MMR16(DMA1(IRQ_STATUS)) = 0x0003u;
    MMR16(DMA1_PMAP_DEFAULT_ADDR) = 0x1000u; /* channel 1: its default peripheral, no longer SPORT0 (an earlier
                                               * image may have mapped it there; a RAM run inherits it) */
    MMR16(DMA1(PERIPHERAL_MAP)) = 0x4000u;   /* channel 4: SPORT0 transmit, its default */
    MMR32(DMA1(START_ADDR)) = (uint32_t)ring;
    MMR16(DMA1(X_COUNT)) = (uint16_t)WORDS;
    MMR16(DMA1(X_MODIFY)) = 4;
    MMR16(DMA1(CONFIG)) = 0x1009u; /* autobuffer, 32-bit, read from memory, enabled */
    SPORT0_TCR2 = 0x021Fu;          /* the stock application's: stereo frame sync (bit 9), 32-bit words */
    if (sport_master) {
        SPORT0_TCLKDIV = 13;        /* 80 MHz / (2 x 14) = 2.857 MHz */
        SPORT0_TFSDIV = 31;         /* 32 bit clocks a channel */
        SPORT0_TCR1 = 0x4603u;      /* the stock's, plus internal clock (bit 1) and frame sync (bit 9), enabled */
    } else {
        SPORT0_TCR1 = 0x4401u;      /* the stock's 0x4400 (frame sync required, clock falling edge), enabled */
    }
    __asm__ volatile("SSYNC;");
    filled = 1; /* the DMA starts on half 0, so half 1 is next to render... once half 0 is playing */
}

void jim_op1_audio_service(void)
{
    /* Which half is the DMA in? CURR_X_COUNT counts the words left in the ring. */
    const uint32_t left_words = MMR16(DMA1(CURR_X_COUNT));
    const int playing = left_words > WORDS / 2u ? 0 : 1;
    const int next = 1 - filled;
    if (next == playing) {
        return; /* the half to render is still playing */
    }
    jim_os_audio(left, right, JIM_OP1_AUDIO_HALF);
    uint32_t *out = ring + (uint32_t)next * (WORDS / 2u);
    for (uint32_t i = 0; i < JIM_OP1_AUDIO_HALF; i++) {
        out[2u * i] = (uint32_t)left[i];
        out[2u * i + 1u] = (uint32_t)right[i];
        const uint32_t m = left[i] < 0 ? (uint32_t)-(left[i] + 1) : (uint32_t)left[i];
        if (m > peak) {
            peak = m;
        }
    }
    filled = next;
    rendered++;
    /* If the DMA already left the other half too, this one came late. */
    const uint32_t now = MMR16(DMA1(CURR_X_COUNT));
    if ((now > WORDS / 2u ? 0 : 1) == next) {
        late++;
    }
}

uint32_t jim_op1_audio_rendered(void)
{
    return rendered;
}

uint32_t jim_op1_audio_late(void)
{
    return late;
}

uint32_t jim_op1_audio_peak(void)
{
    const uint32_t p = peak;
    peak = 0;
    return p;
}
