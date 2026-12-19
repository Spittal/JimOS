#include "jim/platform/op1_audio.h"
#include "jim/platform/op1_usb.h"

#include "jim/dsp/fixed.h"
#include "jim/hal.h"
#include "jim/os.h"
#include "jim/platform/op1_cycles.h"

#include "audio_out.h"

void jim_crash_note_pc(uint32_t pc) __attribute__((weak)); /* E69 (crash.c) */
#ifdef JIM_TEST_ISOLATE
void jim_op1_isolate_test_audio(const int32_t *in); /* isolate_test.c (E220) */
#endif

#define MMR16(address) (*(volatile uint16_t *)(address))
#define MMR32(address) (*(volatile uint32_t *)(address))

#define SPORT0_TCR1 MMR16(0xFFC00800u)
#define SPORT0_TCR2 MMR16(0xFFC00804u)
#define SPORT0_RCR1 MMR16(0xFFC00820u)
#define SPORT0_RCR2 MMR16(0xFFC00824u)
/* E80: sound in, SPORT0 receive on DMA channel 3 (its default map, 0x3000), into a ring like the transmit one. */
#define DMA3(reg) (0xFFC00CC0u + (reg))
/* E59: SPORT0 transmit is DMA channel 4 by the chip's default map (0x4000), which the unit keeps when TE-BOOT hands
 * over to an application (its remapping, seen in op1emu, belongs to its menu's path; the stock firmware remaps for
 * itself). E48-E59 used channel 1 mapped to SPORT0 as well: two channels on one peripheral, and channel 1 starved
 * after two words. Channel 4 it is, and channel 1 back to its own default. */
#define DMA4(reg) (0xFFC00D00u + (reg))
#define DMA1_PMAP 0xFFC00C6Cu
#define START_ADDR 0x04u
#define CONFIG 0x08u
#define X_COUNT 0x10u
#define X_MODIFY 0x14u
#define Y_COUNT 0x18u
#define Y_MODIFY 0x1Cu
#define CURR_ADDR 0x24u
#define IRQ_STATUS 0x28u
#define PERIPHERAL_MAP 0x2Cu
#define DMA_DONE 0x0001u
#define DMA_ERR 0x0002u

/* M3.7 (E60): the DMA's interrupt. Channel 4 is peripheral interrupt 17 (SIC_IMASK0 bit 17, SIC_IAR2 bits 7-4),
 * routed to IVG11 as the stock firmware routes its audio DMA (E52: its channel 1, interrupt 28, at IVG11). */
#define SIC_IMASK0 MMR32(0xFFC0010Cu)
#define SIC_IAR2 MMR32(0xFFC00118u)
#define EVT11 MMR32(0xFFE0202Cu)
#define AUDIO_IRQ 17u
#define AUDIO_IVG 11u

#define HALF_WORDS (JIM_OP1_AUDIO_HALF * 2u) /* a half's stereo words */
#define WORDS (2u * HALF_WORDS)

/* In L1 data bank A (.bss; E59): in SDRAM its DMA and the core's writes brought back the picture shifts (E40). */
static uint32_t ring[WORDS] __attribute__((aligned(32)));
static uint32_t in_ring[WORDS] __attribute__((aligned(32))); /* E80: what the ADC sends, in L1 too */
static volatile uint32_t in_peak; /* the loudest input sample's magnitude, Q31, since the last read */
static volatile uint32_t in_late; /* blocks read with receive within 2 frames of crossing into the half read */
static volatile uint32_t in_phase; /* words into its half the receive DMA was, at the last block */
static int in_running;
static q31 in_left[JIM_OP1_AUDIO_HALF] __attribute__((section(".l1b"))), in_right[JIM_OP1_AUDIO_HALF]
    __attribute__((section(".l1b")));
static q31 left[JIM_OP1_AUDIO_HALF] __attribute__((section(".l1b"))), right[JIM_OP1_AUDIO_HALF]
    __attribute__((section(".l1b")));
/* Issue #124: what a module sends a computer (the core fills them while one is chosen): the first pair in L1 as the
 * render's own; the other three, only for a computer taking eight channels, in SDRAM (L1 has no room for 3 KB) */
#define USB_PAIRS 4u
static q31 usb_left[JIM_OP1_AUDIO_HALF] __attribute__((section(".l1b"))), usb_right[JIM_OP1_AUDIO_HALF]
    __attribute__((section(".l1b")));
static q31 usb_more[USB_PAIRS - 1u][2][JIM_OP1_AUDIO_HALF] __attribute__((section(".sdram")));
static volatile uint32_t rendered, late, peak;
static volatile uint32_t heard; /* E85: the loudest sample of the mix before the volume (both channels, Q31: dBFS) */
/* E65: the volume knob's gain (Q15), and the gain the last render ended at: each render ramps from one to the other
 * across its half, so a turn of the knob never steps (no zipper). Silent until the knob is first read. */
static volatile int32_t gain_target;
static int32_t gain_now;
static volatile int usb_input; /* E186: the input is the computer's sound over USB, not the codec's */
static volatile int usb_out_module; /* issue #124: the computer hears what a module sends, not the master */
static volatile q31 in_trim = 1 << 27; /* M7: the input gain's digital part (jim_op1_audio_input_trim) */
static volatile uint32_t busy_max, busy_sum, busy_n; /* E61: cycles a render takes (the interrupt's own) */

/* The half the DMA is reading now. At the end of the second row its address points just past the ring, about to
 * wrap to the first (E60: read as the second half, every other render was of the half about to play). */
static uint32_t playing(void)
{
    const uint32_t at = MMR32(DMA4(CURR_ADDR));
    return at >= (uint32_t)(ring + HALF_WORDS) && at < (uint32_t)(ring + WORDS) ? 1u : 0u;
}

/* Renders one half, the one not playing. */
static void render(uint32_t half)
{
    if (usb_input) { /* E186: the computer's sound as the input, the codec's left aside; no gain (it is digital) */
        jim_op1_usb_audio_take(in_left, in_right, JIM_OP1_AUDIO_HALF);
        uint32_t top = in_peak;
        for (uint32_t i = 0; i < JIM_OP1_AUDIO_HALF; i++) {
            const uint32_t ml = in_left[i] < 0 ? (uint32_t)-(in_left[i] + 1) : (uint32_t)in_left[i];
            const uint32_t mr = in_right[i] < 0 ? (uint32_t)-(in_right[i] + 1) : (uint32_t)in_right[i];
            top = ml > top ? ml : top;
            top = mr > top ? mr : top;
        }
        in_peak = top;
        jim_os_audio_in(in_left, in_right, JIM_OP1_AUDIO_HALF);
    } else if (in_running) {
        /* E80: the input half the receive DMA isn't writing: the one it last filled. (Receive turned out to run
         * behind transmit, 3448 blocks of 3448 on the unit, so the same-numbered half is the one still being
         * written.) How far into its half receive is, is noted: on the unit 247 of 256 words, steady, so it crosses into
         * the half being read about 100 us later; the copy takes a few. Within 4 words of that is counted as late. */
        const uint32_t at = MMR32(DMA3(CURR_ADDR));
        const uint32_t writing = at >= (uint32_t)(in_ring + HALF_WORDS) && at < (uint32_t)(in_ring + WORDS) ? 1u : 0u;
        const uint32_t into = ((at - (uint32_t)in_ring) / 4u) % HALF_WORDS;
        in_phase = into;
        if (into >= HALF_WORDS - 4u) {
            in_late = in_late + 1u;
        }
        const int32_t *in = (const int32_t *)(in_ring + (1u - writing) * HALF_WORDS);
        uint32_t top = in_peak;
        const q31 trim = in_trim; /* M7: the input gain's digital part, Q27 (1.0 = 2^27), the main loop's */
        for (uint32_t i = 0; i < JIM_OP1_AUDIO_HALF; i++) {
            in_left[i] = in[2u * i];
            in_right[i] = in[2u * i + 1u];
            if (trim != (q31)(1 << 27)) { /* sample.h's form: clamp(x * g, -2^27, 2^27 - 1) << 4 */
                const q31 l = q31_mul_q31(in_left[i], trim), r = q31_mul_q31(in_right[i], trim);
                in_left[i] = (l > (1 << 27) - 1 ? (1 << 27) - 1 : l < -(1 << 27) ? -(1 << 27) : l) * 16;
                in_right[i] = (r > (1 << 27) - 1 ? (1 << 27) - 1 : r < -(1 << 27) ? -(1 << 27) : r) * 16;
            }
            const uint32_t ml = in_left[i] < 0 ? (uint32_t)-(in_left[i] + 1) : (uint32_t)in_left[i];
            const uint32_t mr = in_right[i] < 0 ? (uint32_t)-(in_right[i] + 1) : (uint32_t)in_right[i];
            top = ml > top ? ml : top;
            top = mr > top ? mr : top;
        }
        in_peak = top;
        jim_os_audio_in(in_left, in_right, JIM_OP1_AUDIO_HALF);
    }
    jim_os_audio_usb_taken(jim_op1_usb_audio_pairs()); /* issue #124: the pairs the computer takes now */
    jim_os_audio(left, right, JIM_OP1_AUDIO_HALF);
#ifdef JIM_TEST_ISOLATE
    jim_op1_isolate_test_audio(left); /* E220: isolated calls from the audio path, timed inside the render */
#endif
    if (usb_out_module) { /* issue #124: what the chosen module sent (silence where it sent nothing) */
        static const int32_t *const sent[2u * USB_PAIRS] = { usb_left,       usb_right,      usb_more[0][0],
                                                             usb_more[0][1], usb_more[1][0], usb_more[1][1],
                                                             usb_more[2][0], usb_more[2][1] };
        jim_op1_usb_audio_put(sent, USB_PAIRS, JIM_OP1_AUDIO_HALF);
    } else { /* the USB plan's step 2: the master to a computer (the first pair; any others silent) */
        const int32_t *const master[2] = { left, right };
        jim_op1_usb_audio_put(master, 1u, JIM_OP1_AUDIO_HALF);
    }
    if (!usb_input) { /* E342: the computer's sound out of the unit, like any audio interface; under the volume knob */
        jim_op1_usb_audio_mix(left, right, JIM_OP1_AUDIO_HALF);
    }
    uint32_t *out = ring + half * HALF_WORDS;
    const int32_t target = gain_target;
    /* The volume, and the digital level before the volume knob (the owner, 2026-12-01: dBFS, not what the speaker
     * plays). E388: the loop is audio_out.h's, where a benchmark and a test reach it. Both gains are 0 to 32767
     * (jim_op1_audio_set_gain; gain_now starts at 0 and only ever takes the target's value), as it needs. */
    uint32_t loudest = 0, loud = 0; /* this half's: the left's magnitude, and the larger of both sides' */
    jim_op1_audio_out(out, left, right, gain_now, target, &loudest, &loud);
    gain_now = target;
    if (loudest > peak) {
        peak = loudest;
    }
    if (loud > heard) {
        heard = loud;
    }
    rendered = rendered + 1u;
    if (playing() == half) { /* the DMA reached it before it was done: a glitch */
        late = late + 1u;
    }
}

/* At the end of each half (a row of the DMA's two): render that half while the DMA plays the other. It preempts
 * the main loop (IVG15, crt0.S), so drawing never makes audio late: only the render's own time counts. */
static void __attribute__((interrupt_handler)) audio_interrupt(void)
{
    uint32_t t0, t1;
    t0 = jim_op1_cycles();
    uint32_t preempted;
    __asm__ volatile("%0 = RETI;" : "=d"(preempted));
    if (jim_crash_note_pc) {
        jim_crash_note_pc(preempted); /* E69: where the main loop was, should it hang */
    }
    MMR16(DMA4(IRQ_STATUS)) = DMA_DONE;
    __asm__ volatile("SSYNC;");
    render(1u - playing());
    t1 = jim_op1_cycles();
    const uint32_t busy = t1 - t0;
    if (busy > busy_max) {
        busy_max = busy;
    }
    busy_sum = busy_sum + busy;
    busy_n = busy_n + 1u;
}

/* Once, at start: in SDRAM through the cache (`cold`), as L1's code bank is for what runs every block. */
__attribute__((cold)) void jim_op1_audio_start(void)
{
    for (uint32_t i = 0; i < WORDS; i++) {
        ring[i] = 0;
    }
    q31 *const usb[2u * USB_PAIRS] = { usb_left,       usb_right,      usb_more[0][0], usb_more[0][1],
                                       usb_more[1][0], usb_more[1][1], usb_more[2][0], usb_more[2][1] };
    jim_os_audio_usb(usb, USB_PAIRS); /* issue #124: before the render's interrupt runs, so from its context's view */
    SPORT0_TCR1 = 0;
    MMR16(DMA4(CONFIG)) = 0;
    MMR16(DMA4(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR16(DMA1_PMAP) = 0x1000u;            /* channel 1: its default peripheral, no longer SPORT0 (an earlier image
                                             * may have mapped it there; a RAM run inherits it) */
    MMR16(DMA4(PERIPHERAL_MAP)) = 0x4000u; /* channel 4: SPORT0 transmit, its default */
    MMR32(DMA4(START_ADDR)) = (uint32_t)ring;
    /* Two rows, one a half, contiguous; an interrupt after each row; autobuffer, 32-bit, read from memory. */
    MMR16(DMA4(X_COUNT)) = (uint16_t)HALF_WORDS;
    MMR16(DMA4(X_MODIFY)) = 4;
    MMR16(DMA4(Y_COUNT)) = 2;
    MMR16(DMA4(Y_MODIFY)) = 4;
    /* The interrupt: its vector, its routing (IVG11), unmasked in the SIC and in the core. */
    EVT11 = (uint32_t)audio_interrupt;
    SIC_IAR2 = (SIC_IAR2 & ~(0xFu << ((AUDIO_IRQ - 16u) * 4u))) | (AUDIO_IVG - 7u) << ((AUDIO_IRQ - 16u) * 4u);
    SIC_IMASK0 = SIC_IMASK0 | 1u << AUDIO_IRQ;
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    mask |= 1u << AUDIO_IVG;
    __asm__ volatile("SSYNC; STI %0;" : : "d"(mask));
    MMR16(DMA4(CONFIG)) = 0x10D9u; /* autobuffer, DI_EN, DI_SEL (each row), 2D, 32-bit, read from memory, enabled */
    /* E80: receive, as the stock application sets it (E52: RCR1 0x4401, RCR2 0x021F), its DMA first. */
    for (uint32_t i = 0; i < WORDS; i++) {
        in_ring[i] = 0;
    }
    SPORT0_RCR1 = 0;
    MMR16(DMA3(CONFIG)) = 0;
    MMR16(DMA3(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR16(DMA3(PERIPHERAL_MAP)) = 0x3000u; /* SPORT0 receive, its default */
    MMR32(DMA3(START_ADDR)) = (uint32_t)in_ring;
    MMR16(DMA3(X_COUNT)) = (uint16_t)HALF_WORDS;
    MMR16(DMA3(X_MODIFY)) = 4;
    MMR16(DMA3(Y_COUNT)) = 2;
    MMR16(DMA3(Y_MODIFY)) = 4;
    MMR16(DMA3(CONFIG)) = 0x101Bu; /* autobuffer, 2D, 32-bit, write to memory, enabled; no interrupt */
    SPORT0_RCR2 = 0x021Fu;
    SPORT0_RCR1 = 0x4401u;
    in_running = 1;
    SPORT0_TCR2 = 0x021Fu;          /* the stock application's: stereo frame sync (bit 9), 32-bit words */
    SPORT0_TCR1 = 0x4401u; /* the stock's 0x4400 (frame sync required, clock falling edge), enabled */
    __asm__ volatile("SSYNC;");
}

void jim_op1_audio_service(void)
{
    /* M3.7 (E60): the DMA's interrupt renders; nothing is left for the main loop. */
}

void jim_op1_audio_set_gain(uint16_t gain)
{
    gain_target = gain > 32767u ? 32767 : (int32_t)gain;
}

uint32_t jim_op1_audio_heard(void)
{
    const uint32_t h = heard;
    heard = 0;
    return h >> 16;
}

int jim_op1_audio_input_peak(void)
{
    if (!in_running) {
        return -1;
    }
    const uint32_t p = in_peak;
    in_peak = 0;
    return (int)(p >> 16);
}

uint32_t jim_op1_audio_input_late(void)
{
    return in_late;
}

uint32_t jim_op1_audio_input_phase(void)
{
    return in_phase;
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

void jim_op1_audio_load(uint32_t *max_permille, uint32_t *mean_permille)
{
    /* A half lasts JIM_OP1_AUDIO_HALF / 44,100 s: at 400 MHz, HALF x 400e6 / 44100 cycles (9070.3 a frame). */
    const uint32_t period = JIM_OP1_AUDIO_HALF * 9070u;
    const uint32_t n = busy_n ? busy_n : 1u;
    *max_permille = busy_max / (period / 1000u);
    *mean_permille = busy_sum / n / (period / 1000u);
    busy_max = busy_sum = busy_n = 0;
}

/* The slot graph's CPU meters (ADR 0008): the core's cycle counter, read from the audio path, so here in L1 (E95: the
 * HAL's other code is in SDRAM). */
uint32_t jim_hal_cycles(void)
{
    return jim_op1_cycles();
}

uint32_t jim_hal_cycles_hz(void)
{
    return JIM_OP1_CYCLES_PER_MS * 1000u;
}

void jim_op1_audio_input_trim(int32_t gain_q27)
{
    in_trim = gain_q27;
}

void jim_op1_audio_input_usb(int on)
{
    usb_input = on;
}

void jim_op1_audio_usb_out_module(int on)
{
    usb_out_module = on;
}
