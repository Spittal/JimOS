/*
 * The OP-1's USB port as a minimal diagnostic device (op1_usb.h, E30).
 *
 * The ADSP-BF52x USB controller (a Mentor USB OTG core, registers 16 bits wide
 * at a 4-byte stride from 0xFFC03800). Set up and driven with the register
 * values TE-BOOT's upload mode uses (op1emu MMR trace, E30): interrupts routed
 * as it routes them, the controller enabled, EP0's packet size 64, then soft
 * connect. Endpoint 0 as TE-BOOT answers it: acknowledge the setup packet
 * (CSR0 0x41), the reply's length in EP0's TX count, the reply into the FIFO
 * 16 bits at a time, then TXPKTRDY with DATAEND (0x0A). Unlike TE-BOOT, full
 * speed only (high speed off), so no host asks for a device qualifier; but for
 * the high-speed run (jim_op1_usb_high_speed, the USB plan's step 0).
 */
#include "jim/platform/op1_usb.h"

#include <stddef.h>

#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_restart.h"

#define REG(offset) (*(volatile uint16_t *)(0xFFC03800u + (offset)))
#define USB_FADDR REG(0x000)
#define USB_POWER REG(0x004)
#define USB_INTRTX REG(0x008)
#define USB_INTRRX REG(0x00C)
#define USB_INTRTXE REG(0x010)
#define USB_INTRRXE REG(0x014)
#define USB_INTRUSB REG(0x018)
#define USB_INTRUSBE REG(0x01C)
#define USB_FRAME REG(0x020) /* E390: the last start of frame's number, 11 bits (HRM rev 1.2 p26-109); read only here */
#define USB_INDEX REG(0x024)
#define USB_GLOBINTR REG(0x02C)
#define USB_GLOBAL_CTL REG(0x030)
#define USB_CSR0 REG(0x044)    /* indexed: EP0's with USB_INDEX 0 */
#define USB_COUNT0 REG(0x050)  /* indexed */
#define USB_EP0_FIFO REG(0x080)
#define USB_EP0_TXMAXP REG(0x200)
#define USB_EP0_RXMAXP REG(0x208)
#define USB_EP0_TXCOUNT REG(0x228)
/* E277: read only here. HRM rev 1.2 p26-132/133 (Figure 26-60), its address 0xFFC03900 in the register list (pA-28):
 * bits 4-3, VBUS1-0, are "read-only bits that encode the current VBUS level" from the PHY's level detection
 * (p26-53, "VBUS and USB_ID level detection"): 00 below session end, 01 above it, 10 above session valid, 11 above
 * VBUS valid. Bit 0, SESSION, is the controller's own as the 'B' device (p26-79: set when VBUS rises above session
 * valid, cleared when it falls below); bit 7, B_DEVICE. Nothing writes this register: JimOS is never the 'A' device. */
#define USB_OTG_DEV_CTL REG(0x100)
#define GLOBAL_ENA 0x0001u
#define DEV_CTL_VBUS_SHIFT 3u

#define POWER_SOFT_CONN 0x0040u
#define POWER_HS_ENABLE 0x0020u /* HRM p26-98: negotiate high speed at the bus reset (TE-BOOT's 0x20, then 0x60: E30) */
#define POWER_HS_MODE 0x0010u   /* read-only: high speed negotiated, valid after the reset interrupt */
#define INTRUSB_RESET 0x0004u
#define INTRUSB_SOF 0x0008u /* HRM p26-107: start of frame */

/* The USB plan's step 1 (issue #54, E183): the controller's common interrupts (SOF, reset, suspend)
 * through USB_INT0, peripheral 52 (HRM Table 5-3: SIC_IMASK1 bit 20, SIC_IAR6 bits 19-16), at IVG10, its default:
 * taken before the audio's render when both are waiting, but never inside it (E183: letting the render nest crashed
 * the unit), so a start of frame can wait up to a render (about 1.3 ms); the isochronous packets keep two queued for
 * that. USB_GLOBINTR routes only the common interrupts there (p26-102); the endpoints stay polled. */
#define MMR32(address) (*(volatile uint32_t *)(address))
#define SIC_IMASK1 MMR32(0xFFC0014Cu)
#define SIC_IAR6 MMR32(0xFFC00158u)
#define EVT10 MMR32(0xFFE02028u)
#define USB_INT0_BIT 20u                   /* peripheral 52: SIC_IMASK1's bit 52 - 32 */
#define USB_INT0_IAR_SHIFT ((52u - 48u) * 4u) /* SIC_IAR6 holds peripherals 48-55, 4 bits each */
#define USB_IVG 10u
#define GLOBINTR_USB_INT0 0x0001u
#define GLOBINTR_TX_INT0 0x0004u /* E384: USB_INTRTX's to USB_INT0 too (Figure 26-38); only EP0's is enabled (USB_INTRTXE) */

#define CSR0_RXPKTRDY 0x0001u
#define CSR0_TXPKTRDY 0x0002u
#define CSR0_SENTSTALL 0x0004u
#define CSR0_DATAEND 0x0008u
#define CSR0_SETUPEND 0x0010u
#define CSR0_SENDSTALL 0x0020u
#define CSR0_SERVICED_RXPKTRDY 0x0040u
#define CSR0_SERVICED_SETUPEND 0x0080u

#define EP0_PACKET 64u
#define PACKET_WAIT (20u * JIM_OP1_CYCLES_PER_MS)

/* pid.codes (an open-source vendor id); product 0x0001 is its test id. */
#define VENDOR 0x1209u
#define PRODUCT 0x0001u

static const uint8_t device_descriptor[18] = {
    18, 1, 0x00, 0x02, /* USB 2.0 */
    0, 0, 0, EP0_PACKET,
    VENDOR & 0xFF, VENDOR >> 8, PRODUCT & 0xFF, PRODUCT >> 8,
    0x30, 0x00, /* release: E30 */
    JIM_OP1_USB_MANUFACTURER, JIM_OP1_USB_PRODUCT, JIM_OP1_USB_SERIAL, 1,
};

static const uint8_t config_descriptor[18] = {
    9, 2, 18, 0, 1, 1, JIM_OP1_USB_CONFIGURATION, 0x80, 50, /* bus powered, 100 mA */
    9, 4, 0, 0, 0, 0xFF, 0, 0, JIM_OP1_USB_INTERFACE,       /* vendor-specific, no endpoints */
};

/* M7: the same with a MIDI function (USB MIDI 1.0, its appendix B layout): interface 1 audio control, interface 2
 * MIDI streaming with an embedded and an external jack each way, bulk endpoint 1 OUT and IN. The USB plan's step 2
 * (issue #54, E184): interface 3, audio streaming (USB Audio 1.0): the OP-1's master to the computer,
 * 16-bit stereo at 44.1 kHz, isochronous IN on endpoint 6, asynchronous (the codec's crystal is the clock: each packet
 * carries what it made, 44 or 45 frames). The audio control interface's collection holds both streaming interfaces;
 * its two terminals are the OP-1 (an input terminal) and the stream to the computer. */
#define AUDIO_MAX_PACKET 192u /* 48 frames: 45 and a correction, with room */
/* Issue #124: alternate 2, eight channels (four stereo pairs a module may send): 48 frames of 16 bytes. Over half of
 * endpoint 6's 1024-byte FIFO, so single-buffered (HRM rev 1.2 p26-7, Table 26-1); at high speed the start of frame
 * comes every microframe, so a packet sent is replaced within 125 us, long before the next millisecond's. */
#define AUDIO8_MAX_PACKET 768u
#define MIDI_CONFIG_BYTES (9u + 9u + 7u + 9u + 11u + 12u + 9u + 12u + 9u + 9u + 7u + 6u + 6u + 9u + 9u + 9u + 5u + 9u + 5u + \
                           9u + 9u + 7u + 11u + 9u + 7u + 9u + 7u + 11u + 9u + 7u + 9u + 9u + 7u + 11u + 9u + 7u + 9u)
#define AC_BYTES (11u + 12u + 9u + 12u + 9u)
static const uint8_t midi_config_descriptor[MIDI_CONFIG_BYTES] = {
    9, 2, MIDI_CONFIG_BYTES & 0xFF, MIDI_CONFIG_BYTES >> 8, 5, 1, JIM_OP1_USB_CONFIGURATION, 0x80, 50,
    9, 4, 0, 0, 1, 0xFF, 0, 0, JIM_OP1_USB_INTERFACE, /* the vendor interface (the developer commands) */
    7, 5, 0x87, 2, 64, 0, 0,                          /* E188: its bulk IN endpoint 7, the screen; 512 at high speed */
    9, 4, 1, 0, 0, 1, 1, 0, 0,                        /* audio control */
    11, 0x24, 1, 0x00, 0x01, AC_BYTES, 0, 3, 2, 3, 4, /* its header: ADC 1.0, streaming interfaces 2 (MIDI), 3, 4 */
    12, 0x24, 2, 1, 0x00, 0x06, 0, 2, 0x03, 0x00, 0, 0, /* input terminal 1: external (the OP-1), 2 channels, L R */
    9, 0x24, 3, 2, 0x01, 0x01, 0, 1, 0,               /* output terminal 2: USB streaming, from terminal 1 */
    12, 0x24, 2, 3, 0x01, 0x01, 0, 2, 0x03, 0x00, 0, 0, /* input terminal 3: USB streaming (E186), 2 channels */
    9, 0x24, 3, 4, 0x00, 0x06, 0, 3, 0,               /* output terminal 4: external (the OP-1's input), from 3 */
    9, 4, 2, 0, 2, 1, 3, 0, 0,                        /* MIDI streaming, 2 endpoints */
    7, 0x24, 1, 0x00, 0x01, 65, 0,                    /* its header: MS 1.0, 65 bytes of class descriptors */
    6, 0x24, 2, 1, 1, 0,                              /* MIDI IN jack, embedded, id 1 */
    6, 0x24, 2, 2, 2, 0,                              /* MIDI IN jack, external, id 2 */
    9, 0x24, 3, 1, 3, 1, 2, 1, 0,                     /* MIDI OUT jack, embedded, id 3, from jack 2 */
    9, 0x24, 3, 2, 4, 1, 1, 1, 0,                     /* MIDI OUT jack, external, id 4, from jack 1 */
    9, 5, 0x05, 2, 64, 0, 0, 0, 0,                    /* bulk OUT endpoint 5 (host to OP-1); 512 at high speed */
    5, 0x25, 1, 1, 1,                                 /* into embedded IN jack 1 */
    9, 5, 0x85, 2, 64, 0, 0, 0, 0,                    /* bulk IN endpoint 5 (OP-1 to host); 512 at high speed */
    5, 0x25, 1, 1, 3,                                 /* from embedded OUT jack 3 */
    9, 4, 3, 0, 0, 1, 2, 0, 0,                        /* audio streaming, alternate 0: no bandwidth */
    9, 4, 3, 1, 1, 1, 2, 0, 0,                        /* alternate 1: streaming */
    7, 0x24, 1, 2, 1, 0x01, 0x00,                     /* general: to terminal 2, 1 frame of delay, PCM */
    11, 0x24, 2, 1, 2, 2, 16, 1, 0x44, 0xAC, 0x00,    /* type I: 2 channels, 2 bytes, 16 bits, 44100 Hz */
    9, 5, 0x86, 0x05, AUDIO_MAX_PACKET, 0, 1, 0, 0,   /* isochronous IN endpoint 6, asynchronous, every frame */
    7, 0x25, 1, 0x00, 0, 0, 0,                        /* its general: no controls */
    9, 4, 3, 2, 1, 1, 2, 0, 0,                        /* issue #124: alternate 2, eight channels */
    7, 0x24, 1, 2, 1, 0x01, 0x00,                     /* general: to terminal 2, 1 frame of delay, PCM */
    11, 0x24, 2, 1, 8, 2, 16, 1, 0x44, 0xAC, 0x00,    /* type I: 8 channels, 2 bytes, 16 bits, 44100 Hz */
    9, 5, 0x86, 0x05, AUDIO8_MAX_PACKET & 0xFF, AUDIO8_MAX_PACKET >> 8, 1, 0, 0, /* endpoint 6 again, 768 bytes */
    7, 0x25, 1, 0x00, 0, 0, 0,                        /* its general: no controls */
    9, 4, 4, 0, 0, 1, 2, 0, 0,                        /* E186: audio streaming from the computer, alternate 0 */
    9, 4, 4, 1, 2, 1, 2, 0, 0,                        /* alternate 1: the data and its feedback */
    7, 0x24, 1, 3, 1, 0x01, 0x00,                     /* general: from terminal 3, 1 frame of delay, PCM */
    11, 0x24, 2, 1, 2, 2, 16, 1, 0x44, 0xAC, 0x00,    /* type I: 2 channels, 2 bytes, 16 bits, 44100 Hz */
    9, 5, 0x06, 0x05, AUDIO_MAX_PACKET, 0, 1, 0, 0x83, /* isochronous OUT endpoint 6, asynchronous, fed back on 3 */
    7, 0x25, 1, 0x00, 0, 0, 0,                        /* its general: no controls */
    9, 5, 0x83, 0x11, 3, 0, 1, 2, 0,                  /* isochronous IN endpoint 3: feedback, 3 bytes (10.14) */
};
_Static_assert(sizeof midi_config_descriptor == 317u, "the MIDI and audio configuration's length");
/* The bytes that differ by speed (step 5, E185): MIDI's two bulk endpoints' wMaxPacketSize (64 at full speed, 512 at
 * high speed: USB 2.0 5.8.3) and the audio endpoint's bInterval (1 frame at full speed; 4, every 8 microframes, at
 * high speed: 9.6.6). */
#define SCREEN_MAXP 22u
#define MIDI_OUT_MAXP 137u
#define MIDI_IN_MAXP 151u
#define AUDIO_INTERVAL 203u
#define AUDIO8_INTERVAL 246u
#define AUDIO_OUT_INTERVAL 298u
#define FEEDBACK_MAXP 312u
#define FEEDBACK_INTERVAL 314u
static uint8_t speed_config[MIDI_CONFIG_BYTES];

/* The MIDI and audio configuration for a speed (1 high), as GET_DESCRIPTOR(configuration) or, typed 7, as the
 * other-speed configuration (9.6.4). */
_Static_assert(SCREEN_MAXP == 9u + 9u + 4u, "the screen endpoint's size");
_Static_assert(MIDI_OUT_MAXP == 9u + 9u + 7u + 9u + 11u + 12u + 9u + 12u + 9u + 9u + 7u + 6u + 6u + 9u + 9u + 4u, "MIDI OUT");
_Static_assert(MIDI_IN_MAXP == MIDI_OUT_MAXP + 9u + 5u, "MIDI IN's size");
_Static_assert(AUDIO_INTERVAL == MIDI_IN_MAXP + 5u + 5u + 9u + 9u + 7u + 11u + 6u, "the audio endpoint's interval");
_Static_assert(AUDIO8_INTERVAL == AUDIO_INTERVAL + 3u + 7u + 9u + 7u + 11u + 6u, "the eight channels' interval");
_Static_assert(AUDIO_OUT_INTERVAL == AUDIO8_INTERVAL + 3u + 7u + 9u + 9u + 7u + 11u + 6u, "the OUT endpoint's interval");
_Static_assert(FEEDBACK_MAXP == MIDI_CONFIG_BYTES - 9u + 4u, "the feedback endpoint's size");
_Static_assert(FEEDBACK_INTERVAL == FEEDBACK_MAXP + 2u, "the feedback endpoint's interval");
static const uint8_t *config_for(int high, uint8_t type)
{
    for (unsigned i = 0; i < MIDI_CONFIG_BYTES; i++) {
        speed_config[i] = midi_config_descriptor[i];
    }
    speed_config[1] = type;
    speed_config[MIDI_OUT_MAXP] = speed_config[MIDI_IN_MAXP] = speed_config[SCREEN_MAXP] = high ? 0x00 : 64;
    speed_config[MIDI_OUT_MAXP + 1] = speed_config[MIDI_IN_MAXP + 1] = speed_config[SCREEN_MAXP + 1] = high ? 0x02 : 0;
    speed_config[AUDIO_INTERVAL] = speed_config[AUDIO8_INTERVAL] = speed_config[AUDIO_OUT_INTERVAL] =
        speed_config[FEEDBACK_INTERVAL] = high ? 4 : 1;
    /* the feedback is 10.14 frames a millisecond in 3 bytes at either speed: the Mac's USB Audio 1.0 driver reads it so
     * at high speed too (E186: sent as USB 2.0 5.12.4.2's 16.16 a microframe, it was ignored and the ring drained) */
    return speed_config;
}

/* MIDI's endpoint 5 (step 5, E185; endpoint 1 before it): its registers (HRM 26: non-indexed, from 0xFFC03B40, 0x40 an
 * endpoint) and its FIFO (0xFFC038A8), 1024 bytes each way (Table 26-1): a 512-byte high-speed packet double-buffered. */
#define USB_MIDI_TXMAXP REG(0x340)
#define USB_MIDI_TXCSR REG(0x344)
#define USB_MIDI_RXMAXP REG(0x348)
#define USB_MIDI_RXCSR REG(0x34C)
#define USB_MIDI_RXCOUNT REG(0x350)
#define USB_MIDI_TXCOUNT REG(0x368)
#define USB_MIDI_FIFO REG(0x0A8)
#define TXCSR_TXPKTRDY 0x0001u
#define TXCSR_UNDERRUN 0x0004u
#define TXCSR_FLUSH 0x0008u
#define TXCSR_CLEAR_TOGGLE 0x0040u
#define RXCSR_RXPKTRDY 0x0001u
#define RXCSR_FLUSH 0x0010u
#define RXCSR_CLEAR_TOGGLE 0x0080u

/* Disk mode (issue #53): the vendor interface and a mass storage interface (class 8, SCSI transparent
 * 6, bulk-only transport 0x50; the USB Mass Storage Class Bulk-Only Transport 1.0) on endpoint 2, bulk OUT and IN,
 * 64-byte packets: double-buffered in its 128-byte FIFO (ADSP-BF52x HRM Table 26-1, p. 26-7). */
#define DISK_CONFIG_BYTES (9u + 9u + 9u + 7u + 7u)
static const uint8_t disk_config_descriptor[DISK_CONFIG_BYTES] = {
    9, 2, DISK_CONFIG_BYTES, 0, 2, 1, JIM_OP1_USB_CONFIGURATION, 0x80, 50,
    9, 4, 0, 0, 0, 0xFF, 0, 0, JIM_OP1_USB_INTERFACE, /* the vendor interface (the developer commands) */
    9, 4, 1, 0, 2, 0x08, 0x06, 0x50, 0,               /* mass storage, SCSI, bulk-only */
    7, 5, 0x82, 2, 64, 0, 0,                          /* bulk IN endpoint 2 */
    7, 5, 0x02, 2, 64, 0, 0,                          /* bulk OUT endpoint 2 */
};

/* Endpoint 2's registers (HRM 26: non-indexed, from 0xFFC03A80; p. 26-137's map) and its FIFO (0xFFC03890). */
#define USB_EP2_TXMAXP REG(0x280)
#define USB_EP2_TXCSR REG(0x284)
#define USB_EP2_RXMAXP REG(0x288)
#define USB_EP2_RXCSR REG(0x28C)
#define USB_EP2_RXCOUNT REG(0x290)
#define USB_EP2_TXCOUNT REG(0x2A8)
#define USB_EP2_FIFO REG(0x090)

/* Endpoint 6's registers (HRM 26: non-indexed, from 0xFFC03B80, 0x40 an endpoint) and its FIFO (0xFFC038B0); its
 * FIFO 1024 bytes each way (Table 26-1), so two packets of AUDIO_MAX_PACKET are double-buffered (p26-14). */
#define USB_EP6_TXMAXP REG(0x380)
#define USB_EP6_TXCSR REG(0x384)
#define USB_EP6_TXCOUNT REG(0x3A8)
#define USB_EP6_FIFO REG(0x0B0)
#define USB_EP6_RXMAXP REG(0x388)
#define USB_EP6_RXCSR REG(0x38C)
#define USB_EP6_RXCOUNT REG(0x390)
#define RXCSR_ISO 0x4000u /* ISO_R, p26-12x */
/* E188: the screen stream, endpoint 7 (from 0xFFC03BC0; FIFO 0xFFC038B8, 1024 bytes: two 512-byte packets) */
#define USB_EP7_TXMAXP REG(0x3C0)
#define USB_EP7_TXCSR REG(0x3C4)
#define USB_EP7_TXCOUNT REG(0x3E8)
#define USB_EP7_FIFO REG(0x0B8)
/* E190: USB DMA channel 7 for it (HRM rev 1.2 pp. 26-143 to 26-148: USB_DMA_INTERRUPT 0xFFC03C00, USB_DMA7CONTROL
 * 0xFFC03CE4, its address and count as low and high halves), mode 1 (p26-94: a whole bulk transfer, a packet loaded
 * each time the FIFO has room, TXPKTRDY set by AUTOSET) */
#define USB_DMA_INTERRUPT REG(0x400)
#define USB_DMA7_CONTROL REG(0x4E4)
#define USB_DMA7_ADDRLOW REG(0x4E8)
#define USB_DMA7_ADDRHIGH REG(0x4EC)
#define USB_DMA7_COUNTLOW REG(0x4F0)
#define USB_DMA7_COUNTHIGH REG(0x4F4)
#define DMA7_INT 0x0080u
#define USB_DMA_ENA 0x0001u
#define USB_DMA_TX 0x0002u    /* DIRECTION 1: memory to the FIFO */
#define USB_DMA_MODE1 0x0004u
#define USB_DMA_INT_ENA 0x0008u /* USB_DMA_INTERRUPT's bit set at the end (USB_DMAINT stays masked: polled) */
#define USB_DMA_EP7 0x0070u   /* EPNUM, bits 7-4 */
#define USB_DMA_BUSERROR 0x0100u
/* Issue #125: USB DMA channel 6 for the audio to the computer, mode 0: one packet a transfer, endpoint 6 left as the
 * core's (HRM rev 1.2 p26-91, "Individual Packet: TX Endpoint"; the registers p26-143 to 26-148, channel n at 0xFFC03C04
 * + 0x20 n; USB_DMA_INTERRUPT's bits are written 1 to clear, a read clears nothing, so channels 6 and 7 share it) */
#define USB_DMA6_CONTROL REG(0x4C4)
#define USB_DMA6_ADDRLOW REG(0x4C8)
#define USB_DMA6_ADDRHIGH REG(0x4CC)
#define USB_DMA6_COUNTLOW REG(0x4D0)
#define USB_DMA6_COUNTHIGH REG(0x4D4)
#define DMA6_INT 0x0040u
#define USB_DMA_EP6 0x0060u
#define TXCSR_DMAREQMODE 0x0400u /* p26-115 to 26-118: bit 10, mode 1 */
#define TXCSR_DMAREQ_ENA 0x1000u /* bit 12 */
#define TXCSR_AUTOSET 0x8000u    /* bit 15 */
/* E186: the feedback, endpoint 3 (from 0xFFC03AC0; FIFO 0xFFC03898, 128 bytes) */
#define USB_EP3_TXMAXP REG(0x2C0)
#define USB_EP3_TXCSR REG(0x2C4)
#define USB_EP3_TXCOUNT REG(0x2E8)
#define USB_EP3_FIFO REG(0x098)
#define TXCSR_FIFO_NOT_EMPTY 0x0002u
#define TXCSR_ISO 0x4000u /* p26-119 */

/* Step 2: the master, 16-bit stereo, from the render (IVG11) to the start of frame (IVG10). Neither nests in the
 * other (E183), so the two indices need no more than volatile. In SDRAM (usb.c's .bss, op1.ld): L1 data is full. */
#define AUDIO_RING 1024u                       /* frames, a power of 2: 23 ms */
#define AUDIO_LEAD 256u                        /* frames the start of frame aims to leave: two renders */
#define AUDIO_WORDS_MAX 4u                     /* issue #124: words a frame, two channels each: eight channels */
/* Issue #125: the ring's first AUDIO_TAIL frames again after its end, so a packet from anywhere in it is in one piece
 * for the DMA (a packet is at most 46 frames: 44.1, one more, the rate's correction). In the uncached page (.persist,
 * op1.ld; cache.c): the render's writes go straight to SDRAM, where the DMA reads them. In the write-back page (E171),
 * as before, a line was read in at its first write (write-back allocates on writes too: PRM rev 2.2 p6-35) and had to
 * be written back for the DMA: the render's part cost 43 per mille at eight channels against 30 without the DMA. Only
 * the DMA reads it (the core's register writes, at full speed, read it uncached: rare). Not zeroed at start: before
 * each stream (audio_select). */
#define AUDIO_TAIL 48u
static uint32_t audio_ring[(AUDIO_RING + AUDIO_TAIL) * AUDIO_WORDS_MAX] __attribute__((section(".persist.7usb"),
                                                                                       aligned(32)));
static volatile uint32_t audio_write, audio_read; /* frames, free-running */
static volatile int audio_streaming;            /* the host chose alternate 1 or 2 */
static volatile uint32_t audio_words = 1u;      /* issue #124: words a frame: 1 (alternate 1, stereo) or 4 (2: eight) */
static uint32_t audio_acc;                      /* tenths of a frame: 44.1 a millisecond */
static volatile uint32_t audio_packets, audio_short, audio_long, audio_empty, audio_underruns;
static volatile uint32_t audio_dropped;         /* issue #125: frames the render found no room for (the oldest went) */
static volatile uint32_t audio_dma_packets, audio_dma_errors; /* issue #125: packets loaded by DMA; bus errors */
static int audio_dma;                           /* issue #125: a packet loading by DMA, its TXPKTRDY still to set */
static volatile uint32_t audio_send_cycles, audio_put_cycles; /* issue #125: the stream's own cost, since last taken */
/* Issue #125: words of a frame that may hold sound somewhere in the ring (past them, all zero: not written again), and
 * while fewer are handed, the frames since then that zeroed the rest, and the most handed meanwhile: a lap of the ring
 * so zeroed, the rest stays zero. The master on eight channels writes one word a frame, not four. */
static uint32_t audio_live, audio_zeroed, audio_zeroed_most;

/* E186: the computer's sound, from the start of frame (IVG10) to the render (IVG11), as the other way. */
#define IN_LEAD 320u /* frames the feedback steers the ring to: a render's 128 and two packets' more */
static uint32_t in_ring[AUDIO_RING];
static volatile uint32_t in_write, in_read;
static volatile int in_streaming;
static volatile uint32_t in_packets, in_dropped, in_short, in_feedback;
static volatile int in_primed;  /* the render takes from the ring only once IN_LEAD is there (again after a shortfall) */
static int32_t in_integral;     /* the feedback's integral of the ring's error: frames x packets */
static volatile uint32_t in_level; /* frames waiting at the last feedback */
#define FEEDBACK_SPAN 16384 /* E186: the feedback moves at most a frame a millisecond either way */

/* E188, E190: the screen stream. The computer asks for it (JIM_OP1_USB_STREAM_REQUEST). Two buffers: while one is
 * sent, the next frame is copied into the other (hal_op1.c: jim_op1_usb_screen_take, then _send, or _drop); the start
 * of frame loads the one sending into endpoint 7's FIFO, as many packets as there is room for (two: the FIFO is double
 * buffered), and the computer reads them in bulk. A frame ends with a short packet: its length is never a multiple of
 * 512 or 64. Each start of frame also gives the copy its next step (jim_hal_op1_screen_tick). */
#define SCREEN_BYTES (JIM_OP1_USB_SCREEN_HEADER + 320u * 160u * 2u)
static uint8_t screen[2][SCREEN_BYTES] __attribute__((aligned(32))); /* .sdram_bss: cached, not in the image */
static volatile int screen_sending = -1, screen_ready = -1, screen_filling = -1; /* which buffer, -1 none */
static volatile uint32_t screen_length, screen_sent; /* of the one sending */
static volatile int screen_dma;                     /* E190: USB DMA loading the one sending's full packets */
static volatile uint32_t screen_dma_errors;
static volatile uint32_t screen_send_ticks; /* E190: starts of frame with a frame sending, since start */
static volatile int screen_on;
static void (*volatile screen_tick)(void); /* E190: hal_op1.c's copy, a step a start of frame */
static volatile uint32_t screen_frames, screen_cycles; /* frames sent; the start of frame's cycles loading them */
_Static_assert(SCREEN_BYTES % 512u != 0u && SCREEN_BYTES % 64u != 0u, "a frame ends with a short packet");

static const jim_op1_usb_disk_ops *disk_ops;
static int disk_configured;
static uint32_t reconnect_at; /* a disconnect in progress: connect again at this cycle count (0: none) */

static jim_op1_usb_midi_in midi_in;
static int midi_configured;
static uint8_t midi_out[64][4]; /* USB-MIDI event packets waiting for the host */
static uint8_t midi_head, midi_tail;
static uint32_t midi_sent, midi_received;

/* The USB plan's step 0 (E182) and step 5 (E185): high speed asked for. MIDI's bulk endpoint 5 takes 512-byte packets
 * there; disk mode reconnects at full speed. */
static uint16_t power_speed; /* POWER_HS_ENABLE or 0, kept in every USB_POWER write */
static uint16_t power_asked; /* what jim_op1_usb_high_speed asked; disk mode runs at full speed whatever it is */
static const uint8_t qualifier_descriptor[10] = {
    10, 6, 0x00, 0x02, 0, 0, 0, EP0_PACKET, 1, 0, /* USB 2.0; at the other speed: one configuration */
};

static int high_speed(void)
{
    return (USB_POWER & POWER_HS_MODE) != 0;
}

void jim_op1_usb_high_speed(int on)
{
    power_asked = power_speed = on ? POWER_HS_ENABLE : 0u;
}

int jim_op1_usb_speed_high(void)
{
    return high_speed();
}

static const uint8_t languages[4] = { 4, 3, 0x09, 0x04 }; /* English (US) */

/* String descriptors, built in place: length, type 3, then UTF-16LE. */
static uint8_t strings[JIM_OP1_USB_STRINGS][2 + 2 * JIM_OP1_USB_STRING_MAX];

static jim_op1_usb_vendor_in vendor_in;
static jim_op1_usb_vendor_out vendor_out;
static uint8_t vendor_reply[JIM_OP1_USB_VENDOR_MAX];

static int restart_asked;

/* Step 1: with the interrupt on, it alone reads USB_INTRUSB (so a reset is never cleared under the main loop, nor a
 * start of frame under it); what the main loop needs is passed on here. */
static int interrupt_on;
static volatile uint16_t common_events;
static volatile uint32_t sof_count, sof_cycles;
/* E390: the start of frame interrupts only while something is paced by it (a stream to or from the computer, the
 * screen's): 8000 a second at high speed otherwise, each an interrupt's entry and exit for a count. Whether a
 * computer is there, and the count the report prints, come from the frame number the controller keeps (USB_FRAME),
 * read once a main-loop pass. */
static int sof_on;            /* USB_INTRUSBE's SOF bit, as the main loop set it */
static uint32_t sof_idle_at;  /* cycles: when nothing last wanted it */
static uint32_t frames_seen;  /* frames (1 ms each, at either speed) by USB_FRAME's steps */
static uint16_t frame_was;
static void sof_update(void);
static volatile uint32_t sof_gap_max; /* E361: the longest time between two starts of frame served, in cycles */

/* One or two packets into endpoint 6's FIFO, as many as it has room for (p26-14: FIFO_NOT_EMPTY says whether one
 * is still queued), each the frames the codec made since the last (44.1 a millisecond), one more or fewer when the
 * ring drifts from AUDIO_LEAD (the two clocks' few parts per million); the computer follows the lengths. */
/* Issue #125: a packet's DMA stopped (a new alternate, a bus reset): its channel off, its bit cleared. */
static void audio_dma_stop(void)
{
    USB_DMA6_CONTROL = 0;
    USB_DMA_INTERRUPT = DMA6_INT;
    audio_dma = 0;
}

/* Issue #125: at high speed a packet's frames go into the FIFO by USB DMA channel 6, mode 0 (p26-91): the channel given
 * the packet's place in the ring and its length, it loads the FIFO with no work for the core (the core's 16-bit writes
 * were 352 a millisecond at eight channels). TXPKTRDY is set once it is done: seen at the next start of frame, an eighth
 * of a millisecond on, long before the computer's next poll. 1 if it was started. */
static int audio_dma_start(uint32_t at, uint32_t n, uint32_t words)
{
    const uint32_t from = (uint32_t)&audio_ring[(at & (AUDIO_RING - 1u)) * words], bytes = n * 4u * words;
    USB_DMA_INTERRUPT = DMA6_INT;
    USB_DMA6_ADDRLOW = (uint16_t)from;
    USB_DMA6_ADDRHIGH = (uint16_t)(from >> 16);
    USB_DMA6_COUNTLOW = (uint16_t)bytes;
    USB_DMA6_COUNTHIGH = 0;
    __asm__ volatile("SSYNC;"); /* the address and count in before the channel starts */
    USB_DMA6_CONTROL = USB_DMA_EP6 | USB_DMA_INT_ENA | USB_DMA_TX | USB_DMA_ENA; /* MODE 0 */
    audio_dma = 1;
    return 1;
}

static void audio_send_body(void);
static void audio_send(void)
{
    const uint32_t t0 = jim_op1_cycles();
    audio_send_body();
    audio_send_cycles = audio_send_cycles + (jim_op1_cycles() - t0);
}

static void audio_send_body(void)
{
    uint16_t csr = USB_EP6_TXCSR;
    if (csr & TXCSR_UNDERRUN) { /* an IN token found nothing ready: a zero-length packet went */
        audio_underruns = audio_underruns + 1u;
        USB_EP6_TXCSR = (uint16_t)(TXCSR_ISO | (csr & (uint16_t)~(TXCSR_UNDERRUN | TXCSR_TXPKTRDY)));
        csr = USB_EP6_TXCSR;
    }
    if (audio_dma) { /* issue #125: the packet the DMA was loading */
        if (!(USB_DMA_INTERRUPT & DMA6_INT)) {
            return; /* still loading: a few microseconds, seen done at the next start of frame */
        }
        USB_DMA_INTERRUPT = DMA6_INT; /* write 1 to clear (p26-143) */
        if (USB_DMA6_CONTROL & USB_DMA_BUSERROR) {
            audio_dma_errors = audio_dma_errors + 1u;
        }
        USB_DMA6_CONTROL = 0;
        audio_dma = 0;
        USB_EP6_TXCSR = TXCSR_ISO | TXCSR_TXPKTRDY;
        audio_packets = audio_packets + 1u;
        audio_dma_packets = audio_dma_packets + 1u;
        csr = USB_EP6_TXCSR;
    }
    unsigned room = csr & TXCSR_TXPKTRDY ? 0u : csr & TXCSR_FIFO_NOT_EMPTY ? 1u : 2u;
    if (audio_words > 1u) { /* issue #124: eight channels' packets are single-buffered: one queued at a time */
        room = csr & (TXCSR_TXPKTRDY | TXCSR_FIFO_NOT_EMPTY) ? 0u : 1u;
    }
    while (room--) {
        audio_acc += 441u;
        uint32_t n = audio_acc / 10u;
        audio_acc -= n * 10u;
        const uint32_t have = audio_write - audio_read;
        if (have > AUDIO_LEAD + 160u) { /* past a render's 128 frames above the lead: the codec runs fast */
            n++;
            audio_long = audio_long + 1u;
        } else if (have < AUDIO_LEAD - 160u && have >= n) {
            n--;
            audio_short = audio_short + 1u;
        }
        if (have < n) { /* the render hasn't caught up (just started): silence, not old frames */
            audio_empty = audio_empty + 1u;
        }
        const uint32_t words = audio_words;
        USB_EP6_TXCOUNT = (uint16_t)(n * 4u * words);
        if (have >= n && n && high_speed()) { /* issue #125: one packet by DMA; its TXPKTRDY at the next start of frame */
            audio_dma_start(audio_read, n, words);
            audio_read = audio_read + n;
            return;
        }
        uint32_t at = audio_read;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t *frame = &audio_ring[(at++ & (AUDIO_RING - 1u)) * words];
            for (uint32_t w = 0; w < words; w++) {
                const uint32_t pair = have >= n ? frame[w] : 0u;
                USB_EP6_FIFO = (uint16_t)pair;         /* left */
                USB_EP6_FIFO = (uint16_t)(pair >> 16); /* right */
            }
        }
        if (have >= n) {
            audio_read = at;
        }
        USB_EP6_TXCSR = TXCSR_ISO | TXCSR_TXPKTRDY;
        audio_packets = audio_packets + 1u;
    }
}

/* E186: every packet the computer sent (two may wait: double-buffered), into the ring; and the feedback, the frames
 * a millisecond the codec takes, steered to keep IN_LEAD of them waiting: 44.1, plus 1/1000 of a frame for each frame
 * the ring is short, plus the integral of that, at most a frame either way; 10.14 in 3 bytes at either speed. */
static void audio_receive(void)
{
    while (USB_EP6_RXCSR & RXCSR_RXPKTRDY) {
        const unsigned count = USB_EP6_RXCOUNT;
        const uint32_t frames = count / 4u;
        uint32_t at = in_write;
        const int room = at - in_read + frames <= AUDIO_RING;
        for (uint32_t i = 0; i < frames; i++) {
            const uint32_t left = USB_EP6_FIFO, right = USB_EP6_FIFO;
            if (room) {
                in_ring[at++ & (AUDIO_RING - 1u)] = (left & 0xFFFFu) | right << 16;
            }
        }
        if (room) {
            in_write = at;
        } else {
            in_dropped = in_dropped + 1u;
        }
        USB_EP6_RXCSR = RXCSR_ISO; /* RXPKTRDY cleared: the FIFO may take the next */
        in_packets = in_packets + 1u;
    }
    if (!(USB_EP3_TXCSR & (TXCSR_TXPKTRDY | TXCSR_FIFO_NOT_EMPTY))) {
        const int32_t have = (int32_t)(in_write - in_read);
        int32_t error = (int32_t)IN_LEAD - have;
        error = error > 1000 ? 1000 : error < -1000 ? -1000 : error;
        if (in_primed) { /* not while filling: the integral would wind up */
            in_integral += error;
            in_integral = in_integral > FEEDBACK_SPAN << 8   ? FEEDBACK_SPAN << 8
                          : in_integral < -(FEEDBACK_SPAN << 8) ? -(FEEDBACK_SPAN << 8)
                                                                : in_integral;
        }
        int32_t adjust = error * 16 + (in_integral >> 8); /* Q14 frames a millisecond */
        adjust = adjust > FEEDBACK_SPAN ? FEEDBACK_SPAN : adjust < -FEEDBACK_SPAN ? -FEEDBACK_SPAN : adjust;
        in_level = (uint32_t)have;
        const uint32_t q14 = (uint32_t)(722534 + adjust); /* 44.1 frames a millisecond, Q14 */
        in_feedback = q14;
        USB_EP3_TXCOUNT = 3;
        USB_EP3_FIFO = (uint16_t)q14;
        USB_EP3_FIFO = (uint16_t)(q14 >> 16);
        USB_EP3_TXCSR = TXCSR_ISO | TXCSR_TXPKTRDY;
    }
}

/* Whether the render may take `frames` of the computer's sound now: streaming, primed to IN_LEAD, and enough there
 * (a shortfall counted, and the ring filled to the lead again before the next take). */
static int in_ready(uint32_t frames)
{
    const uint32_t have = in_write - in_read;
    if (in_streaming && !in_primed && have >= IN_LEAD) {
        in_primed = 1;
    }
    if (!in_streaming || !in_primed || have < frames) {
        if (in_streaming && in_primed) {
            in_short = in_short + 1u;
            in_primed = 0;
        }
        return 0;
    }
    return 1;
}

/* E342: the computer's sound added to what the unit plays (the unit as the computer's speakers, the owner:
 * "basically just like a normal monitor"), saturating; after the master went to the computer, so it never hears
 * itself. Taken every render while the computer streams, so the ring drains and the feedback reports the codec's
 * real rate (before, with the input not "usb in", nothing took from the ring: full, every packet dropped, and the
 * feedback held at its floor, 43.4 frames a millisecond, a rate the codec doesn't run at). */
static int32_t add_sat(int32_t a, int32_t b)
{
    const int32_t s = (int32_t)((uint32_t)a + (uint32_t)b);
    return ((a ^ s) & (b ^ s)) < 0 ? (a < 0 ? INT32_MIN : INT32_MAX) : s;
}

void jim_op1_usb_audio_mix(int32_t *left, int32_t *right, uint32_t frames)
{
    if (!in_ready(frames)) {
        return;
    }
    uint32_t at = in_read;
    for (uint32_t i = 0; i < frames; i++) {
        const uint32_t frame = in_ring[at++ & (AUDIO_RING - 1u)];
        left[i] = add_sat(left[i], (int32_t)(int16_t)frame * 65536);
        right[i] = add_sat(right[i], (int32_t)(int16_t)(frame >> 16) * 65536);
    }
    in_read = at;
}

int jim_op1_usb_audio_take(int32_t *left, int32_t *right, uint32_t frames)
{
    if (!in_ready(frames)) {
        for (uint32_t i = 0; i < frames; i++) {
            left[i] = right[i] = 0;
        }
        return -1;
    }
    uint32_t at = in_read;
    for (uint32_t i = 0; i < frames; i++) {
        const uint32_t frame = in_ring[at++ & (AUDIO_RING - 1u)];
        left[i] = (int32_t)(int16_t)frame * 65536;
        right[i] = (int32_t)(int16_t)(frame >> 16) * 65536;
    }
    in_read = at;
    return 0;
}

void jim_op1_usb_audio_in_stats(uint32_t out[6])
{
    out[5] = in_level;
    out[0] = in_streaming;
    out[1] = in_packets;
    out[2] = in_dropped;
    out[3] = in_short;
    out[4] = in_feedback;
}

/* The computer's stream on (alternate 1) or off; interrupts off, as the start of frame reads these. */
static void audio_in_select(int on)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    in_streaming = 0;
    USB_EP6_RXCSR = RXCSR_ISO | RXCSR_FLUSH;
    USB_EP6_RXCSR = RXCSR_ISO | RXCSR_FLUSH;
    USB_EP3_TXCSR = TXCSR_ISO | TXCSR_FLUSH;
    in_read = in_write;
    in_primed = 0;
    in_integral = 0;
    in_streaming = on && interrupt_on;
    __asm__ volatile("STI %0;" : : "d"(mask));
    sof_update(); /* E390: paced from now */
}

static void screen_load(void);

/* E188: endpoint 7's FIFO given the frame sending's next packets while it has room (two at most, each the endpoint's
 * size but a frame's last). */
static void screen_send(void)
{
    const uint32_t t0 = jim_op1_cycles();
    screen_load();
    screen_cycles = screen_cycles + (jim_op1_cycles() - t0);
}

/* A frame sent: the one ready next, if any. */
static void screen_next(void)
{
    screen_frames = screen_frames + 1u;
    screen_sending = screen_ready;
    screen_ready = -1;
    screen_sent = 0;
    screen_length = screen_sending >= 0 ? SCREEN_BYTES : 0u;
}

/* E190: at high speed the frame's full packets go by USB DMA, mode 1 (p26-94; the procedure p26-31): the endpoint set
 * for DMA requests and AUTOSET, the channel given part of the buffer and its count; it loads a packet each time the
 * FIFO has room, with no work for the core. SCREEN_DMA bytes a start of frame, no more: one DMA of the whole frame
 * (100 KB in about 1 ms at high speed) held the SDRAM so long the audio's worst block took 30 % longer (E190); two
 * packets a start of frame is 8 MB/s, twice what 42 frames a second need. Each part's end polled here, the next
 * started as it is seen
 * (USB_DMA_INTERRUPT's bit). The last, short packet (16 bytes) by the core as before, the endpoint back to the core's.
 * The buffer is in memory already: the copy's memory DMA wrote it and the header was written back (hal_op1.c). */
#define SCREEN_DMA 1024u
static void screen_dma_step(void)
{
    const uint32_t full = (screen_length / 512u) * 512u;
    if (screen_dma) {
        if (!(USB_DMA_INTERRUPT & DMA7_INT)) {
            return; /* still loading */
        }
        USB_DMA_INTERRUPT = DMA7_INT; /* write 1 to clear (p26-143) */
        if (USB_DMA7_CONTROL & USB_DMA_BUSERROR) {
            screen_dma_errors = screen_dma_errors + 1u;
        }
        USB_DMA7_CONTROL = 0;
        screen_dma = 0;
        screen_sent += screen_sent + SCREEN_DMA <= full ? SCREEN_DMA : full - screen_sent;
        if (screen_sent >= full) {
            USB_EP7_TXCSR = 0; /* DMA requests and AUTOSET off; TXPKTRDY isn't cleared by writing 0 */
            return;
        } /* the next part at once: one a start of frame */
    }
    if (screen_sent >= full) {
        return;
    }
    const uint32_t bytes = full - screen_sent < SCREEN_DMA ? full - screen_sent : SCREEN_DMA;
    const uint32_t at = (uint32_t)screen[screen_sending] + screen_sent;
    USB_EP7_TXCSR = TXCSR_AUTOSET | TXCSR_DMAREQ_ENA | TXCSR_DMAREQMODE;
    USB_DMA_INTERRUPT = DMA7_INT;
    USB_DMA7_ADDRLOW = (uint16_t)at;
    USB_DMA7_ADDRHIGH = (uint16_t)(at >> 16);
    USB_DMA7_COUNTLOW = (uint16_t)bytes;
    USB_DMA7_COUNTHIGH = (uint16_t)(bytes >> 16);
    USB_DMA7_CONTROL = USB_DMA_EP7 | USB_DMA_INT_ENA | USB_DMA_MODE1 | USB_DMA_TX | USB_DMA_ENA;
    screen_dma = 1;
}

static void screen_load(void)
{
    const uint32_t packet = high_speed() ? 512u : 64u;
    if (packet == 512u && screen_sending >= 0 && screen_sent < (screen_length / 512u) * 512u) {
        screen_dma_step();
        return;
    }
    for (int k = 0; k < 2 && screen_sending >= 0; k++) {
        if (USB_EP7_TXCSR & TXCSR_TXPKTRDY) {
            return; /* the FIFO full: both packets queued */
        }
        const uint32_t n = screen_length - screen_sent < packet ? screen_length - screen_sent : packet;
        const uint16_t *from = (const uint16_t *)(screen[screen_sending] + screen_sent);
        for (uint32_t i = 0; i < n / 2u; i++) {
            USB_EP7_FIFO = from[i];
        }
        USB_EP7_TXCSR = TXCSR_TXPKTRDY;
        screen_sent += n;
        if (screen_sent == screen_length) {
            screen_next();
            return; /* the next frame's DMA starts at the next start of frame */
        }
    }
}

/* All buffers free (the stream on or off, a reset, a configuration); interrupts off. */
static void screen_reset(void)
{
    USB_DMA7_CONTROL = 0; /* a DMA under way stopped; the caller flushes the FIFO */
    USB_DMA_INTERRUPT = DMA7_INT;
    screen_dma = 0;
    screen_sending = screen_ready = screen_filling = -1;
    screen_length = screen_sent = 0;
}

int jim_op1_usb_screen_wanted(void)
{
    return screen_on && screen_filling < 0 && screen_ready < 0;
}

uint8_t *jim_op1_usb_screen_take(void)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    uint8_t *buffer = 0;
    if (screen_on && screen_filling < 0 && screen_ready < 0) {
        screen_filling = screen_sending == 0 ? 1 : 0;
        buffer = screen[screen_filling];
    }
    __asm__ volatile("STI %0;" : : "d"(mask));
    return buffer;
}

/* Interrupts off, or from the start of frame (hal_op1.c's copy finishing there). */
void jim_op1_usb_screen_send(void)
{
    const int b = screen_filling;
    screen_filling = -1;
    if (b < 0 || !screen_on) {
        return;
    }
    if (screen_sending < 0) {
        screen_sending = b;
        screen_sent = 0;
        screen_length = SCREEN_BYTES;
    } else {
        screen_ready = b;
    }
}

void jim_op1_usb_screen_drop(void)
{
    screen_filling = -1;
}

void jim_op1_usb_screen_tick(void (*tick)(void))
{
    screen_tick = tick;
}

int jim_op1_usb_screen_on(void)
{
    return screen_on;
}

int jim_op1_usb_screen_filling(void)
{
    return screen_filling >= 0;
}

uint32_t jim_op1_usb_screen_send_ticks(void)
{
    return screen_send_ticks;
}

uint32_t jim_op1_usb_screen_frames(uint32_t *cycles)
{
    if (cycles) {
        *cycles = screen_cycles;
    }
    return screen_frames;
}

void jim_op1_usb_audio_put(const int32_t *const *channels, uint32_t pairs, uint32_t frames)
{
    if (!audio_streaming) {
        return;
    }
    const uint32_t t0 = jim_op1_cycles();
    const uint32_t words = audio_words;
    uint32_t at = audio_write;
    if (at - audio_read + frames > AUDIO_RING) { /* the computer stopped taking: drop the oldest */
        audio_dropped = audio_dropped + (at + frames - AUDIO_RING - audio_read); /* issue #125: counted */
        audio_read = at + frames - AUDIO_RING;
    }
    const int32_t *in[2u * AUDIO_WORDS_MAX]; /* each pair's sides; one not given is silent */
    uint32_t given = 0;
    for (uint32_t w = 0; w < words; w++) {
        in[2u * w] = w < pairs ? channels[2u * w] : 0;
        in[2u * w + 1u] = w < pairs ? channels[2u * w + 1u] : 0;
        given += in[2u * w] && in[2u * w + 1u] && given == w;
    }
    if (given >= audio_live) { /* issue #125: the words past `given` that may not be zero yet */
        audio_live = given;
        audio_zeroed = 0;
    } else if (!audio_zeroed) {
        audio_zeroed_most = given;
    }
    const uint32_t live = audio_live;
    for (uint32_t i = 0; i < frames; i++, at++) { /* a frame's words together: the ring written in order */
        const uint32_t k = at & (AUDIO_RING - 1u);
        uint32_t *to = &audio_ring[k * words];
        uint32_t *tail = k < AUDIO_TAIL ? to + AUDIO_RING * words : 0; /* issue #125: written twice, never read */
        for (uint32_t w = 0; w < live; w++) {
            const uint32_t v =
                w < given ? (uint32_t)(uint16_t)(in[2u * w][i] >> 16) | (uint32_t)(in[2u * w + 1u][i] >> 16) << 16 : 0u;
            to[w] = v;
            if (tail) {
                tail[w] = v;
            }
        }
    }
    if (given < live) { /* a lap of the ring zeroed past the most handed in it: those words stay zero */
        audio_zeroed_most = given > audio_zeroed_most ? given : audio_zeroed_most;
        audio_zeroed += frames;
        if (audio_zeroed >= AUDIO_RING) {
            audio_live = audio_zeroed_most;
            audio_zeroed = 0;
        }
    }
    audio_write = at; /* in SDRAM before a DMA starts on them: audio_dma_start's SSYNC */
    audio_put_cycles = audio_put_cycles + (jim_op1_cycles() - t0);
}

void jim_op1_usb_audio_cycles(uint32_t *send, uint32_t *put)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    *send = audio_send_cycles;
    *put = audio_put_cycles;
    audio_send_cycles = audio_put_cycles = 0;
    __asm__ volatile("STI %0;" : : "d"(mask));
}

uint32_t jim_op1_usb_audio_pairs(void)
{
    return audio_streaming ? audio_words : 1u;
}

void jim_op1_usb_audio_stats(uint32_t out[JIM_OP1_USB_AUDIO_STATS])
{
    out[0] = audio_streaming;
    out[1] = audio_packets;
    out[2] = audio_short;
    out[3] = audio_long;
    out[4] = audio_empty;
    out[5] = audio_underruns;
    out[6] = audio_dropped;
    out[7] = audio_dma_packets;
    out[8] = audio_dma_errors;
}

/* Streaming on (alternate 1: stereo; 2: eight channels, issue #124) or off (0); interrupts off, as the start of frame
 * reads these. */
static void audio_select(unsigned alternate)
{
    const int on = alternate != 0u;
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    audio_streaming = 0;
    audio_dma_stop(); /* issue #125: before the FIFO is flushed */
    USB_EP6_TXCSR = TXCSR_ISO | TXCSR_FLUSH;
    USB_EP6_TXCSR = TXCSR_ISO | TXCSR_FLUSH; /* double-buffered: twice (p26-117) */
    const uint32_t words = alternate == 2u ? AUDIO_WORDS_MAX : 1u;
    audio_words = words;
    USB_EP6_TXMAXP = (uint16_t)(alternate == 2u ? AUDIO8_MAX_PACKET : AUDIO_MAX_PACKET); /* p26-131 */
    __asm__ volatile("STI %0;" : : "d"(mask));
    /* issue #125: zeroed with interrupts on (uncached, 4,288 words at eight channels: tens of microseconds); while the
     * stream is off nothing else touches the ring (the render's put and the start of frame both wait for it) */
    for (uint32_t i = 0; i < (AUDIO_RING + AUDIO_TAIL) * words; i++) {
        audio_ring[i] = 0; /* the frames ahead of the lead, laid out for the other width: silence, not noise */
    }
    audio_live = audio_zeroed = 0; /* all zero now; the stream is off, so the render's put isn't here */
    __asm__ volatile("SSYNC; CLI %0;" : "=d"(mask));
    audio_read = audio_write - (on ? AUDIO_LEAD : 0u);
    audio_acc = 0;
    audio_streaming = on && interrupt_on;
    __asm__ volatile("STI %0;" : : "d"(mask));
    sof_update(); /* E390: paced from now */
}

/* E384: the address the host set, taken as soon as SET_ADDRESS's status stage is done (EP0's interrupt, bit 0 of
 * USB_INTRTX, routed to USB_INT0 with the common ones: HRM rev 1.2 p26-102, Figure 26-38; p26-100: USB_FADDR). The
 * host speaks to the new address a few milliseconds later; taken once a main-loop pass, a pass of 7 ms or more lost
 * the enumeration (E376: a run from RAM that never came back), and a heavy frame is longer than that. Nothing else of
 * the control endpoint moves here: a request waits for the main loop, the controller answering NAK meanwhile.
 * Neither register is indexed (USB_INDEX is the main loop's). */
static volatile uint8_t pending_address, address;
static volatile uint32_t tx_others; /* E386: times another endpoint's bit was up when the interrupt came */
static void ep0_address(void)
{
    /* E386: every bit that is up is cleared, not EP0's alone. With only EP0's cleared, the first packet sent on
     * another endpoint (a note to the computer) hung the unit: the main loop stood just after it until the
     * watchdog, as when the interrupt asks again without end. Nothing reads the other bits (the main loop only
     * cleared them), so they are cleared here whether or not they raised it; tx_others counts them. */
    const uint16_t tx = USB_INTRTX;
    if (tx) {
        USB_INTRTX = tx; /* write 1 to clear (p26-103) */
        if (tx & (uint16_t)~1u) {
            tx_others++;
        }
        if ((tx & 1u) && pending_address) {
            address = pending_address;
            pending_address = 0;
            USB_FADDR = address;
        }
        __asm__ volatile("SSYNC;");
    }
}

uint32_t jim_op1_usb_tx_others(void)
{
    return tx_others;
}

/* The handler's work, out of line: GCC 14's Blackfin back end fails (an internal error in leaf_function_p) on an
 * interrupt handler that calls nothing (2026-12-07). */
static void __attribute__((noinline)) usb_common(void)
{
    const uint16_t got = USB_INTRUSB;
    USB_INTRUSB = got; /* write 1 to clear (p26-107) */
    if ((got & INTRUSB_SOF) && sof_on) { /* E390: the bit stays up while its interrupt is off; nothing is paced then */
        sof_count = sof_count + 1u;
        const uint32_t now = jim_op1_cycles(), gap = now - sof_cycles;
        if (gap > sof_gap_max && sof_count > 1u && (int32_t)gap > 0) { /* E390: not one taken twice (below zero) */
            sof_gap_max = gap;
        }
        sof_cycles = now;
        if (audio_streaming) {
            audio_send();
        }
        if (in_streaming) {
            audio_receive();
        }
        if (screen_tick) {
            screen_tick(); /* E190: the copy's next step */
        }
        if (screen_sending >= 0) {
            screen_send_ticks = screen_send_ticks + 1u;
            screen_send();
        }
    }
    common_events = (uint16_t)(common_events | (got & (uint16_t)~INTRUSB_SOF));
    __asm__ volatile("SSYNC;"); /* the source cleared before the return */
}

static void __attribute__((interrupt_handler)) usb_interrupt(void)
{
    ep0_address();
    usb_common();
}

/* E343: the start of frame served from inside the render, between two modules' process() (jim/hal.h). The render
 * (IVG11) doesn't let the USB interrupt (IVG10) in (E183: nesting crashed), and with the owner's heavy set recording
 * to the tape a render took 2.1 ms of its 2.9 (cpu 721 per mille), past the 2 ms the isochronous endpoints hold:
 * underruns going out, shortfalls coming in, heard on the Mac as drops. Only in the render (IPEND's IVG11 bit, PRM
 * rev 2.2 p4-42; nothing else in service above the main loop's level but it), and only with a start of frame waiting
 * (USB_INTRUSB's SOF bit, p26-107: reading doesn't clear it). The handler's body as the interrupt runs it: the
 * interrupt, still latched, finds nothing new when the render ends. The main loop's FIFO reads run with interrupts
 * off, so this never lands inside one (anomaly 05000483), as the interrupt never does. */
#define IPEND (*(volatile uint32_t *)0xFFE02108u)
void jim_hal_audio_between(void); /* jim/hal.h's, which this library's include path doesn't reach */
/* E361: or at IVG14. An isolated module's call from the render leaves IVG11 and comes back at IVG14, where the render
 * goes on to its end with IPEND[4] set as at IVG11 (isolate_entry.S, _jim_op1_resume14; only a handler's call comes
 * back there, and the render is the one handler that makes calls). So after the render's first isolated call the
 * test for IVG11 alone never passed again: with every module isolated, E343 served almost nothing, and the start of
 * frame waited the whole render, as before it. */
#define BETWEEN_LEVELS(p) (((p) & 0x7FC0u) == 1u << 11 || ((p) & 0x7FC0u) == 1u << 14)
void jim_hal_audio_between(void)
{
    if (interrupt_on && BETWEEN_LEVELS(IPEND)) {
        if (pending_address) {
            ep0_address(); /* E384: not left waiting the whole render */
        }
        if (sof_on && (USB_INTRUSB & INTRUSB_SOF)) { /* E390: only while the start of frame paces something */
            usb_common();
        }
    }
}

void jim_op1_usb_interrupt_start(void)
{
    if (interrupt_on) {
        return;
    }
    interrupt_on = 1;
    EVT10 = (uint32_t)usb_interrupt;
    SIC_IAR6 = (SIC_IAR6 & ~(0xFu << USB_INT0_IAR_SHIFT)) | (USB_IVG - 7u) << USB_INT0_IAR_SHIFT;
    USB_GLOBINTR = GLOBINTR_USB_INT0 | GLOBINTR_TX_INT0;
    __asm__ volatile("SSYNC;"); /* E390: the start of frame's enable is sof_update()'s */
    SIC_IMASK1 = SIC_IMASK1 | 1u << USB_INT0_BIT;
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    mask |= 1u << USB_IVG;
    __asm__ volatile("SSYNC; STI %0;" : : "d"(mask));
}

/* E277: the cable's power as the PHY sees it: one read of USB_OTG_DEV_CTL, no write. Only once the controller is out
 * of reset (GLOBAL_ENA, p26-96: it "brings the USB PHY and USB PLL out of reset state"; before that the controller's
 * behaviour is undefined): -1 until then. */
int jim_op1_usb_vbus(uint16_t *dev_ctl)
{
    if (!(USB_GLOBAL_CTL & GLOBAL_ENA)) {
        return -1;
    }
    const uint16_t raw = USB_OTG_DEV_CTL;
    if (dev_ctl) {
        *dev_ctl = raw;
    }
    return (int)(raw >> DEV_CTL_VBUS_SHIFT & 3u);
}

/* E390: frames since the start, by the controller's frame number (a thousand a second with a computer there, at full
 * and at high speed; none without one), counted by the main loop's poll: the same with the interrupt off. */
uint32_t jim_op1_usb_sof_count(uint32_t *at_cycles)
{
    if (at_cycles) {
        *at_cycles = sof_cycles;
    }
    return frames_seen;
}

/* The start of frame's interrupt on while something is paced by it, off 50 ms after nothing is (a screen copy in
 * steps ends within a frame's time). Main loop; the enable register is written nowhere else once USB has started. */
static void sof_update(void)
{
    if (!interrupt_on) {
        return;
    }
    const int want = audio_streaming || in_streaming || screen_on;
    const uint32_t now = jim_op1_cycles();
    if (want) {
        sof_idle_at = now;
    }
    const int on = want || (sof_on && now - sof_idle_at < 50u * JIM_OP1_CYCLES_PER_MS);
    if (on != sof_on) {
        uint32_t mask;
        __asm__ volatile("CLI %0;" : "=d"(mask));
        USB_INTRUSBE = on ? (uint16_t)(USB_INTRUSBE | INTRUSB_SOF) : (uint16_t)(USB_INTRUSBE & (uint16_t)~INTRUSB_SOF);
        sof_on = on;
        sof_count = 0; /* the longest wait (E361) counts from the second one served */
        __asm__ volatile("SSYNC; STI %0;" : : "d"(mask));
    }
}

uint32_t jim_op1_usb_sof_gap_take(void)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    const uint32_t gap = sof_gap_max;
    sof_gap_max = 0;
    __asm__ volatile("STI %0;" : : "d"(mask));
    return gap;
}

/* USB_INTRUSB's news for the main loop: read and cleared here, or taken from the interrupt. */
static uint16_t common_take(void)
{
    if (!interrupt_on) {
        const uint16_t usb = USB_INTRUSB;
        if (usb) {
            USB_INTRUSB = usb;
        }
        return usb;
    }
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    const uint16_t usb = common_events;
    common_events = 0;
    __asm__ volatile("STI %0;" : : "d"(mask));
    return usb;
}

static uint8_t audio_alternate, audio_in_alternate;

/* Anomaly 05000483 (silicon 0.2): a core read of one endpoint's FIFO interrupted by code touching another's is
 * corrupted. The start of frame writes endpoint 6's (step 2), so the main loop reads every FIFO with interrupts off:
 * `count` bytes, 16 bits at a time, the first `max` kept. */
static void fifo_read(volatile uint16_t *fifo, uint8_t *to, unsigned count, unsigned max)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    for (unsigned i = 0; i < count; i += 2) {
        const uint16_t word = *fifo;
        if (i < max) {
            to[i] = (uint8_t)word;
        }
        if (i + 1 < max) {
            to[i + 1] = (uint8_t)(word >> 8);
        }
    }
    __asm__ volatile("STI %0;" : : "d"(mask));
}

void jim_op1_usb_set_string(int index, const char *text)
{
    if (index < 1 || index > JIM_OP1_USB_STRINGS) {
        return;
    }
    uint8_t *s = strings[index - 1];
    unsigned n = 0;
    while (text[n] && n < JIM_OP1_USB_STRING_MAX) {
        s[2 + 2 * n] = (uint8_t)text[n] < 0x80 ? (uint8_t)text[n] : '?';
        s[3 + 2 * n] = 0;
        n++;
    }
    s[0] = (uint8_t)(2 + 2 * n);
    s[1] = 3;
}

void jim_op1_usb_on_vendor_in(jim_op1_usb_vendor_in handler)
{
    vendor_in = handler;
}

void jim_op1_usb_on_vendor_out(jim_op1_usb_vendor_out handler)
{
    vendor_out = handler;
}

void jim_op1_usb_start(void)
{
    for (int i = 1; i <= JIM_OP1_USB_STRINGS; i++) {
        if (strings[i - 1][1] != 3) {
            jim_op1_usb_set_string(i, "");
        }
    }
    USB_GLOBINTR = 0x0007u;  /* as TE-BOOT: every interrupt to INT0 (none is enabled in the SIC) */
    USB_GLOBAL_CTL = 0x0001u; /* GLOBAL_ENA */
    USB_POWER = power_speed; /* full speed only, unless the high-speed run asked */
    USB_INTRUSBE = 0x0027u;  /* as TE-BOOT */
    USB_INTRTXE = 0x0001u;
    USB_INTRRXE = 0x0000u;
    USB_INTRTX = 0x00FFu;    /* clear */
    USB_INTRRX = 0x00FFu;
    USB_INDEX = 0;
    USB_EP0_RXMAXP = EP0_PACKET;
    USB_EP0_TXMAXP = EP0_PACKET;
    __asm__ volatile("SSYNC;");
    USB_POWER = (uint16_t)(POWER_SOFT_CONN | power_speed);
    __asm__ volatile("SSYNC;");
}

void jim_op1_usb_reconnect(void)
{
    midi_configured = 0;
    disk_configured = 0;
    USB_POWER = power_speed; /* the host sees the device leave; the poll connects it again in half a second */
    __asm__ volatile("SSYNC;");
    reconnect_at = jim_op1_cycles() + 500u * JIM_OP1_CYCLES_PER_MS;
    if (!reconnect_at) {
        reconnect_at = 1;
    }
}

/* Waits for the controller to send the packet in EP0's FIFO; 0 when sent, 1 if the host ended
 * the transfer first (a new setup packet or SETUPEND), or the wait ran out. */
static int wait_sent(void)
{
    const uint32_t start = jim_op1_cycles();
    for (;;) {
        const uint16_t csr = USB_CSR0;
        if (!(csr & CSR0_TXPKTRDY)) {
            return 0;
        }
        if (csr & (CSR0_SETUPEND | CSR0_RXPKTRDY) || jim_op1_cycles() - start >= PACKET_WAIT) {
            return 1;
        }
    }
}

/* The data stage of an IN request: `data`, at most `limit` bytes, in packets of 64. */
static void reply(const uint8_t *data, uint32_t length, uint32_t limit)
{
    if (length > limit) {
        length = limit;
    }
    USB_CSR0 = CSR0_SERVICED_RXPKTRDY | CSR0_RXPKTRDY; /* 0x41, as TE-BOOT */
    uint32_t sent = 0;
    for (;;) {
        const uint32_t n = length - sent < EP0_PACKET ? length - sent : EP0_PACKET;
        USB_EP0_TXCOUNT = (uint16_t)n;
        for (uint32_t i = 0; i < n; i += 2) {
            const uint16_t lo = data[sent + i];
            const uint16_t hi = i + 1 < n ? data[sent + i + 1] : 0;
            USB_EP0_FIFO = (uint16_t)(lo | (hi << 8));
        }
        sent += n;
        /* The last packet: all of it sent, and short (or exactly what the host asked for). */
        const int last = sent == length && (n < EP0_PACKET || sent == limit);
        USB_CSR0 = (uint16_t)(CSR0_TXPKTRDY | (last ? CSR0_DATAEND : 0)); /* 0x0A last, as TE-BOOT */
        if (last || wait_sent()) {
            return;
        }
    }
}

static void no_data(void)
{
    USB_CSR0 = CSR0_SERVICED_RXPKTRDY | CSR0_DATAEND;
}

static void stall(void)
{
    USB_CSR0 = CSR0_SERVICED_RXPKTRDY | CSR0_SENDSTALL;
}

/* Data that came in the same FIFO load as the setup packet: op1emu's model delivers a host-to-device control
 * transfer's data that way (gui/usbipd.cpp); the hardware sends it as a separate packet (E45). */
static uint8_t early[JIM_OP1_USB_VENDOR_MAX];
static unsigned early_length;

static void disk_reset(void);

static void setup(const uint8_t *p)
{
    const uint8_t type = p[0], request = p[1];
    const uint16_t value = (uint16_t)(p[2] | p[3] << 8);
    const uint16_t index = (uint16_t)(p[4] | p[5] << 8);
    const uint16_t length = (uint16_t)(p[6] | p[7] << 8);
    static const uint8_t zero[2] = { 0, 0 };
    static uint8_t configuration;
    if (type == 0xC0 && vendor_in) { /* vendor, device to host: the image's handler */
        const int n = vendor_in(request, value, index, vendor_reply, sizeof vendor_reply);
        if (n < 0) {
            stall();
        } else {
            reply(vendor_reply, (uint32_t)n, length);
        }
        return;
    }
    if (type == 0x40 && request == JIM_OP1_USB_STREAM_REQUEST && length == 0 && midi_configured) {
        uint32_t mask; /* E188: the screen stream on (value 1) or off; a frame half sent is dropped */
        __asm__ volatile("CLI %0;" : "=d"(mask));
        screen_on = value == 1u && interrupt_on;
        sof_update(); /* E390 */
        screen_reset();
        USB_EP7_TXCSR = TXCSR_FLUSH;
        USB_EP7_TXCSR = TXCSR_FLUSH;
        __asm__ volatile("STI %0;" : : "d"(mask));
        no_data();
        return;
    }
    if (type == 0x40 && request == JIM_OP1_USB_RESTART_REQUEST && value == JIM_OP1_USB_RESTART_VALUE &&
        length == 0) {
        restart_asked = 1; /* acknowledged now; the image restarts after the status stage (SAFETY.md S5) */
        no_data();
        return;
    }
    if (type == 0x40 && vendor_out && length <= JIM_OP1_USB_VENDOR_MAX) { /* vendor, host to device, with data */
        if (length == 0) {
            if (vendor_out(request, value, index, vendor_reply, 0) == 0) {
                no_data();
            } else {
                stall();
            }
            return;
        }
        if (early_length) { /* op1emu: the data came with the setup packet */
            const int ok = early_length == length && vendor_out(request, value, index, early, early_length) == 0;
            early_length = 0;
            USB_CSR0 = (uint16_t)(CSR0_SERVICED_RXPKTRDY | (ok ? CSR0_DATAEND : CSR0_SENDSTALL));
            return;
        }
        USB_CSR0 = CSR0_SERVICED_RXPKTRDY; /* the setup packet taken; the data stage follows (no DATAEND yet) */
        const uint32_t start = jim_op1_cycles();
        while (!(USB_CSR0 & CSR0_RXPKTRDY)) {
            if ((USB_CSR0 & CSR0_SETUPEND) || jim_op1_cycles() - start >= PACKET_WAIT) {
                return; /* the host gave up; the next poll sees what it does next */
            }
        }
        const uint16_t count = USB_COUNT0;
        fifo_read(&USB_EP0_FIFO, vendor_reply, count < JIM_OP1_USB_VENDOR_MAX ? count : JIM_OP1_USB_VENDOR_MAX,
                  JIM_OP1_USB_VENDOR_MAX);
        const int ok = count == length && vendor_out(request, value, index, vendor_reply, count) == 0;
        USB_CSR0 = (uint16_t)(CSR0_SERVICED_RXPKTRDY | (ok ? CSR0_DATAEND : CSR0_SENDSTALL));
        return;
    }
    if (disk_ops && type == 0xA1 && request == 0xFE) { /* GET MAX LUN: one, LUN 0 */
        reply(zero, 1, length);
        return;
    }
    if (disk_ops && type == 0x21 && request == 0xFF) { /* Bulk-Only Mass Storage Reset: the next CBW */
        disk_reset();
        no_data();
        return;
    }
    if ((type & 0x60) != 0) { /* any other class or vendor request: none */
        stall();
        return;
    }
    switch (request) {
    case 6: /* GET_DESCRIPTOR */
        if (type != 0x80) {
            break;
        }
        switch (value >> 8) {
        case 1:
            reply(device_descriptor, sizeof device_descriptor, length);
            return;
        case 6: /* the device qualifier: asked only of a high-speed-capable device */
            if (power_speed) {
                reply(qualifier_descriptor, sizeof qualifier_descriptor, length);
                return;
            }
            break;
        case 7: /* the other-speed configuration (USB 2.0 9.6.4) */
            if (power_speed && midi_in && !disk_ops) {
                reply(config_for(!high_speed(), 7), MIDI_CONFIG_BYTES, length);
                return;
            }
            break;
        case 2:
            if (disk_ops) {
                reply(disk_config_descriptor, sizeof disk_config_descriptor, length);
            } else if (midi_in) {
                reply(config_for(high_speed(), 2), MIDI_CONFIG_BYTES, length);
            } else {
                reply(config_descriptor, sizeof config_descriptor, length);
            }
            return;
        case 3:
            if ((value & 0xFF) == 0) {
                reply(languages, sizeof languages, length);
                return;
            }
            if ((value & 0xFF) <= JIM_OP1_USB_STRINGS) {
                const uint8_t *s = strings[(value & 0xFF) - 1];
                reply(s, s[0], length);
                return;
            }
            break;
        }
        break;
    case 5: /* SET_ADDRESS: takes effect after the status stage */
        if (type == 0x00) {
            pending_address = (uint8_t)(value & 0x7F);
            no_data();
            return;
        }
        break;
    case 9: /* SET_CONFIGURATION */
        if (type == 0x00 && value <= 1) {
            configuration = (uint8_t)value;
            midi_configured = 0;
            disk_configured = 0;
            audio_streaming = in_streaming = 0;
            if (disk_ops && value == 1) { /* endpoint 2 both ways (HRM 26-96: EP2_TX_ENA bit 2, EP2_RX_ENA bit 9) */
                USB_GLOBAL_CTL = (uint16_t)(USB_GLOBAL_CTL | 0x0004u | 0x0200u);
                USB_EP2_RXMAXP = 64;
                USB_EP2_RXCSR = RXCSR_CLEAR_TOGGLE | RXCSR_FLUSH;
                USB_EP2_TXMAXP = 64;
                USB_EP2_TXCSR = TXCSR_CLEAR_TOGGLE | TXCSR_FLUSH;
                disk_reset();
                disk_configured = 1;
                no_data();
                return;
            }
            if (midi_in && value == 1) { /* endpoint 5, both ways: 64-byte packets, 512 at high speed */
                /* activated first: until then its CSR and FIFO writes aren't committed (HRM 26-96, USB_GLOBAL_CTL:
                 * EP5_TX_ENA bit 5, EP5_RX_ENA bit 12) */
                USB_GLOBAL_CTL = (uint16_t)(USB_GLOBAL_CTL | 0x0020u | 0x1000u);
                const uint16_t maxp = high_speed() ? 512u : 64u;
                USB_MIDI_RXMAXP = maxp;
                USB_MIDI_RXCSR = RXCSR_CLEAR_TOGGLE | RXCSR_FLUSH;
                USB_MIDI_TXMAXP = maxp;
                USB_MIDI_TXCSR = TXCSR_CLEAR_TOGGLE | TXCSR_FLUSH;
                midi_head = midi_tail = 0;
                midi_configured = 1;
                /* step 2: endpoint 6 TX, isochronous (EP6_TX_ENA bit 6, p26-96) */
                USB_GLOBAL_CTL = (uint16_t)(USB_GLOBAL_CTL | 0x0040u);
                USB_EP6_TXMAXP = AUDIO_MAX_PACKET;
                audio_alternate = 0;
                audio_select(0);
                /* E186: endpoint 6 RX (EP6_RX_ENA bit 13) and the feedback's endpoint 3 TX (EP3_TX_ENA bit 3) */
                USB_GLOBAL_CTL = (uint16_t)(USB_GLOBAL_CTL | 0x2000u | 0x0008u);
                USB_EP6_RXMAXP = AUDIO_MAX_PACKET;
                USB_EP3_TXMAXP = 4;
                audio_in_alternate = 0;
                audio_in_select(0);
                /* E188: the screen's endpoint 7 TX (EP7_TX_ENA bit 7), bulk */
                USB_GLOBAL_CTL = (uint16_t)(USB_GLOBAL_CTL | 0x0080u);
                USB_EP7_TXMAXP = high_speed() ? 512u : 64u;
                USB_EP7_TXCSR = TXCSR_CLEAR_TOGGLE | TXCSR_FLUSH;
                screen_on = 0;
                screen_reset();
            }
            no_data();
            return;
        }
        break;
    case 8: /* GET_CONFIGURATION */
        if (type == 0x80) {
            reply(&configuration, 1, length);
            return;
        }
        break;
    case 0: /* GET_STATUS */
        if (type & 0x80) {
            reply(zero, 2, length);
            return;
        }
        break;
    case 11: /* SET_INTERFACE: alternate 0, and for the audio stream (interface 3) 1 or 2 (issue #124) */
        if (type == 0x01 && midi_configured && index == 3u && value <= 2u) {
            audio_alternate = (uint8_t)value;
            audio_select(value);
            no_data();
            return;
        }
        if (type == 0x01 && midi_configured && index == 4u && value <= 1u) {
            audio_in_alternate = (uint8_t)value;
            audio_in_select(value == 1u);
            no_data();
            return;
        }
        if (type == 0x01 && value == 0) {
            no_data();
            return;
        }
        break;
    case 10: /* GET_INTERFACE */
        if (type == 0x81) {
            const uint8_t alternate = !midi_configured ? 0u : index == 3u ? audio_alternate
                                                             : index == 4u ? audio_in_alternate : 0u;
            reply(&alternate, 1, length);
            return;
        }
        break;
    case 1: /* CLEAR_FEATURE */
    case 3: /* SET_FEATURE */
        if (request == 1 && type == 0x02 && value == 0 && disk_configured && (index & 0x7Fu) == 2u) {
            /* ENDPOINT_HALT cleared on endpoint 2: its data toggle back to DATA0 (USB 2.0, 9.4.5) */
            if (index & 0x80u) {
                USB_EP2_TXCSR = TXCSR_CLEAR_TOGGLE;
            } else {
                USB_EP2_RXCSR = RXCSR_CLEAR_TOGGLE;
            }
            no_data();
            return;
        }
        if ((type & 0x80) == 0) {
            no_data();
            return;
        }
        break;
    }
    stall();
}

void jim_op1_usb_midi(jim_op1_usb_midi_in in)
{
    midi_in = in;
}

int jim_op1_usb_midi_send(const uint8_t message[3])
{
    if (!midi_configured || (uint8_t)(midi_head - midi_tail) >= 64u) {
        return -1;
    }
    uint8_t *e = midi_out[midi_head & 63u];
    /* cable 0; the code index (USB MIDI 1.0, table 4-1) is the status's kind for the channel messages (8 to E: three
     * bytes, or two for a program change and a channel pressure, the third 0), and 0xF, a single byte, for the
     * real-time ones the core sends (the clock, start, continue, stop: E313) */
    e[0] = (uint8_t)(message[0] >> 4);
    e[1] = message[0];
    e[2] = message[1];
    e[3] = message[2];
    midi_head++;
    return 0;
}

/* Issue #73: what the host sent, caught on the audio path and waiting for the main loop: a message and the frame
 * count it came at. The audio interrupt writes (midi_got_head), the main loop reads (midi_got_tail). A high-speed
 * packet holds 128 events; the core's own ring holds 64 (JIM_MIDI_QUEUE), so more than that a pass is lost there
 * anyway: one that finds no room here is counted (midi_lost). */
#define MIDI_GOT 64u
static struct {
    uint32_t frame;
    uint8_t status, data1, data2;
} midi_got[MIDI_GOT];
static volatile uint32_t midi_got_head, midi_got_tail, midi_lost;

int jim_op1_usb_midi_waiting(void)
{
    return midi_configured && (USB_MIDI_RXCSR & RXCSR_RXPKTRDY);
}

/* The audio interrupt's (audio_op1.c), at the start of a block: the packet that waits (USB-MIDI event packets, 4
 * bytes each), read once and whole. The FIFO is read with interrupts off, as every FIFO is (anomaly 05000483), and by
 * nothing else; the endpoint's registers aren't indexed (USB_INDEX is the main loop's). */
void jim_op1_usb_midi_catch(uint32_t frame)
{
    const unsigned count = USB_MIDI_RXCOUNT;
    uint32_t head = midi_got_head;
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    for (unsigned i = 0; i < count; i += 4u) {
        const uint16_t first = USB_MIDI_FIFO;
        const uint16_t second = i + 2u < count ? USB_MIDI_FIFO : 0u;
        /* USB MIDI 1.0, table 4-1: the code index says how many of the three bytes are the message's. The
         * channel messages (8 to E; a program change and a channel pressure have two bytes), the two- and
         * three-byte system common ones (2, 3: song position) and the single bytes (0xF: the clock, start,
         * continue, stop) go to the core (E313), the bytes a message doesn't have as 0; system exclusive (4 to
         * 7; 5 is also a one-byte system common message, which the core doesn't carry) is left out. */
        const unsigned cin = first & 0x0Fu, status = first >> 8;
        const unsigned bytes = cin >= 0x8u && cin <= 0xEu ? (cin == 0xCu || cin == 0xDu ? 2u : 3u)
                               : cin == 0x2u ? 2u : cin == 0x3u ? 3u : cin == 0xFu ? 1u : 0u;
        if (i + 3u >= count || !bytes || status < 0x80u) {
            continue;
        }
        if (head - midi_got_tail >= MIDI_GOT) {
            midi_lost = midi_lost + 1u;
            continue;
        }
        midi_got[head % MIDI_GOT].frame = frame;
        midi_got[head % MIDI_GOT].status = (uint8_t)status;
        midi_got[head % MIDI_GOT].data1 = bytes > 1u ? (uint8_t)second : 0u;
        midi_got[head % MIDI_GOT].data2 = bytes > 2u ? (uint8_t)(second >> 8) : 0u;
        head++;
    }
    __asm__ volatile("STI %0;" : : "d"(mask));
    USB_MIDI_RXCSR = 0; /* RXPKTRDY cleared: the FIFO may take the next packet */
    midi_got_head = head; /* after the entries: the main loop reads only what is whole */
}

/* Endpoint 1: what the host sent, to the core with the frame each came at, and what waits for the host. */
static void midi_poll(void)
{
    if (!midi_configured) {
        return;
    }
    while (midi_got_tail != midi_got_head) {
        const uint32_t at = midi_got_tail % MIDI_GOT;
        midi_in(midi_got[at].status, midi_got[at].data1, midi_got[at].data2, midi_got[at].frame);
        midi_got_tail = midi_got_tail + 1u;
        midi_received++;
    }
    const uint16_t tx = USB_MIDI_TXCSR;
    if (tx & TXCSR_UNDERRUN) {
        USB_MIDI_TXCSR = tx & (uint16_t)~TXCSR_UNDERRUN;
    }
    if (!(tx & TXCSR_TXPKTRDY) && midi_head != midi_tail) { /* a packet free: up to 16 events */
        unsigned n = 0;
        uint8_t packet[64];
        while (midi_head != midi_tail && n < sizeof packet) {
            const uint8_t *e = midi_out[midi_tail & 63u];
            packet[n] = e[0], packet[n + 1] = e[1], packet[n + 2] = e[2], packet[n + 3] = e[3];
            n += 4u;
            midi_tail++;
        }
        USB_MIDI_TXCOUNT = (uint16_t)n;
        for (unsigned i = 0; i < n; i += 2) {
            USB_MIDI_FIFO = (uint16_t)(packet[i] | packet[i + 1] << 8);
        }
        USB_MIDI_TXCSR = TXCSR_TXPKTRDY;
        midi_sent += n / 4u;
    }
}

/* ---- disk mode: bulk-only transport ---- */

enum { BOT_CBW, BOT_IN, BOT_OUT, BOT_CSW };
static int bot_state, bot_kind, bot_fail, bot_done;
static uint32_t bot_tag, bot_expect, bot_moved, bot_relevant, bot_have, bot_at;
static uint8_t bot_buf[4096] __attribute__((section(".sdram"))); /* main loop only; L1 data is full */
static uint32_t disk_commands;

static void disk_reset(void)
{
    bot_state = BOT_CBW;
    bot_have = bot_at = 0;
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static unsigned ep2_read(uint8_t *to, unsigned max)
{
    const unsigned count = USB_EP2_RXCOUNT;
    fifo_read(&USB_EP2_FIFO, to, count, max);
    USB_EP2_RXCSR = 0; /* RXPKTRDY cleared: the FIFO may take the next packet */
    return count;
}

static void ep2_send(const uint8_t *from, unsigned n)
{
    USB_EP2_TXCOUNT = (uint16_t)n;
    for (unsigned i = 0; i < n; i += 2) {
        USB_EP2_FIFO = (uint16_t)(from[i] | (i + 1 < n ? from[i + 1] : 0) << 8);
    }
    USB_EP2_TXCSR = TXCSR_TXPKTRDY;
}

/* A few packets of the transport a call: a CBW, its data (from or to the disk), its CSW (BOT 1.0, 5 and 6). The data
 * the host expects and the command didn't have is sent as zeros (the residue says so), and what it sends that the
 * command can't take is dropped; no endpoint is stalled. */
static void disk_poll(void)
{
    if (!disk_configured || !disk_ops) {
        return;
    }
    const uint16_t tx = USB_EP2_TXCSR;
    if (tx & TXCSR_UNDERRUN) {
        USB_EP2_TXCSR = tx & (uint16_t)~TXCSR_UNDERRUN;
    }
    for (int k = 0; k < 16; k++) {
        if (bot_state == BOT_CBW) {
            if (!(USB_EP2_RXCSR & RXCSR_RXPKTRDY)) {
                return;
            }
            uint8_t cbw[64];
            const unsigned count = ep2_read(cbw, sizeof cbw);
            if (count != 31u || le32(cbw) != 0x43425355u) {
                continue; /* not a CBW: dropped */
            }
            bot_tag = le32(cbw + 4);
            bot_expect = le32(cbw + 8);
            const int host_in = (cbw[12] & 0x80u) != 0;
            bot_kind = disk_ops->command(disk_ops->ctx, cbw + 15, cbw[14] & 0x1Fu, bot_expect);
            disk_commands++;
            bot_moved = bot_relevant = bot_have = bot_at = 0;
            bot_fail = bot_done = 0;
            if (bot_kind != JIM_OP1_USB_DISK_NONE && (bot_kind == JIM_OP1_USB_DISK_IN) != host_in) {
                bot_fail = bot_done = 1; /* the host and the command disagree on the direction */
            }
            bot_state = bot_expect == 0 ? BOT_CSW : host_in ? BOT_IN : BOT_OUT;
            continue;
        }
        if (bot_state == BOT_IN) {
            if (USB_EP2_TXCSR & TXCSR_TXPKTRDY) {
                return; /* both of the FIFO's packets full */
            }
            if (bot_at == bot_have && !bot_done && bot_kind == JIM_OP1_USB_DISK_IN) {
                uint32_t room = bot_expect - bot_moved;
                room = room < sizeof bot_buf ? room : sizeof bot_buf;
                const int32_t r = disk_ops->in(disk_ops->ctx, bot_buf, room);
                if (r <= 0) {
                    bot_done = 1;
                    bot_fail |= r < 0;
                } else {
                    bot_have = (uint32_t)r;
                    bot_at = 0;
                    bot_relevant += (uint32_t)r;
                }
            }
            uint8_t packet[64];
            const uint32_t n = bot_expect - bot_moved < 64u ? bot_expect - bot_moved : 64u;
            for (uint32_t i = 0; i < n; i++) {
                packet[i] = bot_at < bot_have ? bot_buf[bot_at++] : 0;
            }
            ep2_send(packet, n);
            bot_moved += n;
            if (bot_moved == bot_expect) {
                bot_state = BOT_CSW;
            }
            continue;
        }
        if (bot_state == BOT_OUT) {
            if (bot_have == 512u) { /* a sector for the disk */
                const int r = disk_ops->out(disk_ops->ctx, bot_buf, 512u);
                if (r == 0) {
                    return; /* busy: the FIFO waits (the host is NAKed) */
                }
                if (r < 0) {
                    bot_done = 1;
                } else {
                    bot_relevant += 512u;
                }
                bot_have = 0;
                if (bot_moved == bot_expect) {
                    bot_state = BOT_CSW;
                }
                continue;
            }
            if (!(USB_EP2_RXCSR & RXCSR_RXPKTRDY)) {
                return;
            }
            const int take = bot_kind == JIM_OP1_USB_DISK_OUT && !bot_done;
            uint8_t drop[64];
            const unsigned count = ep2_read(take ? bot_buf + bot_have : drop, take ? 512u - bot_have : sizeof drop);
            bot_moved += count;
            if (take) {
                bot_have += count < 512u - bot_have ? count : 512u - bot_have;
            }
            if (bot_moved >= bot_expect && bot_have < 512u) {
                bot_fail |= take && bot_have != 0; /* a part of a sector at the end */
                bot_have = 0;
                bot_state = BOT_CSW;
            }
            continue;
        }
        /* BOT_CSW */
        if (USB_EP2_TXCSR & TXCSR_TXPKTRDY) {
            return;
        }
        const uint32_t residue = bot_expect > bot_relevant ? bot_expect - bot_relevant : 0u;
        const int failed = bot_fail || disk_ops->status(disk_ops->ctx);
        uint8_t csw[13] = { 0x55, 0x53, 0x42, 0x53 };
        for (int i = 0; i < 4; i++) {
            csw[4 + i] = (uint8_t)(bot_tag >> (8 * i));
            csw[8 + i] = (uint8_t)((failed ? bot_expect : residue) >> (8 * i));
        }
        csw[12] = failed ? 1u : 0u;
        ep2_send(csw, sizeof csw);
        bot_state = BOT_CBW;
        return;
    }
}

void jim_op1_usb_disk(const jim_op1_usb_disk_ops *ops)
{
    disk_ops = ops;
    disk_configured = 0;
    midi_configured = 0;
    disk_reset();
    /* step 5 (E185): disk mode at full speed (its 64-byte bulk endpoint isn't legal at high speed), back to the asked
     * speed when it ends */
    power_speed = ops ? 0u : power_asked;
    USB_POWER = power_speed; /* the host sees the device leave, then come back with the other configuration */
    __asm__ volatile("SSYNC;");
    reconnect_at = jim_op1_cycles() + 200u * JIM_OP1_CYCLES_PER_MS;
    if (!reconnect_at) {
        reconnect_at = 1;
    }
}

int jim_op1_usb_disk_ready(void)
{
    return disk_configured;
}

uint32_t jim_op1_usb_disk_count(void)
{
    return disk_commands;
}

int jim_op1_usb_midi_ready(void)
{
    return midi_configured;
}

uint32_t jim_op1_usb_midi_count(int to_host)
{
    return to_host ? midi_sent : midi_received;
}

void jim_op1_usb_poll(void)
{
    if (reconnect_at) {
        if ((int32_t)(jim_op1_cycles() - reconnect_at) < 0) {
            return;
        }
        reconnect_at = 0;
        pending_address = 0;
        address = 0;
        USB_FADDR = 0;
        USB_POWER = (uint16_t)(POWER_SOFT_CONN | power_speed);
        __asm__ volatile("SSYNC;");
    }
    const uint16_t usb = common_take();
    if (usb) {
        if (usb & INTRUSB_RESET) { /* the controller is back at address 0 */
            pending_address = 0;
            address = 0;
            midi_configured = 0;
            disk_configured = 0;
            audio_alternate = audio_in_alternate = 0;
            audio_streaming = in_streaming = 0;
            audio_dma_stop(); /* issue #125 */
            screen_on = 0;
            screen_reset();
        }
    }
    if (interrupt_on) {
        const uint16_t tx = USB_INTRTX & (uint16_t)~1u; /* E384: EP0's bit is the interrupt's (ep0_address) */
        if (tx) {
            USB_INTRTX = tx;
        }
    } else {
        const uint16_t tx = USB_INTRTX;
        if (tx) {
            USB_INTRTX = tx; /* write 1 to clear, as TE-BOOT */
            if ((tx & 1u) && pending_address) {
                /* EP0's interrupt after SET_ADDRESS was acknowledged: its status stage is done. */
                address = pending_address;
                pending_address = 0;
                USB_FADDR = address;
            }
        }
    }
    { /* E390 */
        const uint16_t frame = USB_FRAME & 0x07FFu;
        frames_seen += (uint16_t)(frame - frame_was) & 0x07FFu;
        frame_was = frame;
        sof_update();
    }
    midi_poll();
    disk_poll();
    USB_INDEX = 0;
    const uint16_t csr = USB_CSR0;
    if (csr & CSR0_SENTSTALL) {
        USB_CSR0 = 0; /* clears SENTSTALL */
    }
    if (csr & CSR0_SETUPEND) {
        USB_CSR0 = CSR0_SERVICED_SETUPEND;
    }
    if (!(csr & CSR0_RXPKTRDY)) {
        return;
    }
    uint8_t packet[8 + JIM_OP1_USB_VENDOR_MAX]; /* only the bytes read below are used */
    const uint16_t count = USB_COUNT0;
    fifo_read(&USB_EP0_FIFO, packet, count < sizeof packet ? count : sizeof packet, sizeof packet);
    if (count < 8 || count > sizeof packet) {
        stall();
        return;
    }
    early_length = count - 8u;
    for (unsigned i = 0; i < early_length; i++) {
        early[i] = packet[8 + i];
    }
    setup(packet);
    early_length = 0;
}

void jim_op1_usb_service(void)
{
    jim_op1_usb_poll();
    if (restart_asked) {
        const uint32_t start = jim_op1_cycles();
        while (jim_op1_cycles() - start < 50u * JIM_OP1_CYCLES_PER_MS) {
            jim_op1_usb_poll(); /* the status stage */
        }
        jim_op1_restart();
    }
}
