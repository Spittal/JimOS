/*
 * The OP-1's USB port as a device, "JimOS" (1209:0001): a vendor interface for the developer commands (SAFETY.md S5:
 * vendor requests on endpoint 0, the screen stream on a bulk endpoint), USB MIDI, USB audio both ways and, in disk
 * mode, mass storage. Its strings are shown by a computer without any driver (macOS: system_profiler
 * SPUSBDataType).
 *
 * The controller is set up with TE-BOOT's register values (its upload mode, traced in op1emu, E30). Endpoint 0 is
 * polled from the main loop (jim_op1_usb_service); the start of frame and the streams run by interrupt
 * (jim_op1_usb_interrupt_start). Vendor requests go to the image's handlers; the restart request is handled here;
 * anything else is stalled.
 */
#ifndef JIM_PLATFORM_OP1_USB_H
#define JIM_PLATFORM_OP1_USB_H

#include <stdint.h>

enum {
    JIM_OP1_USB_MANUFACTURER = 1,
    JIM_OP1_USB_PRODUCT = 2,
    JIM_OP1_USB_SERIAL = 3,
    JIM_OP1_USB_CONFIGURATION = 4,
    JIM_OP1_USB_INTERFACE = 5,
    JIM_OP1_USB_STRINGS = 5
};

#define JIM_OP1_USB_STRING_MAX 60 /* characters, ASCII */

/* Sets string `index` (1..JIM_OP1_USB_STRINGS) to `text`, cut at the maximum. A host reads the
 * strings when it enumerates the device: call before jim_op1_usb_start, or reconnect. */
void jim_op1_usb_set_string(int index, const char *text);

/* Enables the controller and connects to the bus (TE-BOOT's set-up). */
void jim_op1_usb_start(void);
/* The USB plan's step 0 (issue #54): ask for high speed at the bus reset (before jim_op1_usb_start).
 * At high speed only the vendor interface is offered. */
void jim_op1_usb_high_speed(int on);
/* 1 if the last bus reset negotiated high speed (HS_MODE, HRM p26-98). */
int jim_op1_usb_speed_high(void);
/* The USB plan's step 1: the controller's common interrupts (start of frame, reset, suspend) served at IVG10, above
 * the audio's render; after jim_op1_usb_start. */
void jim_op1_usb_interrupt_start(void);
/* Starts of frame counted by the interrupt (one a millisecond at full speed), and the cycle count at the last. */
uint32_t jim_op1_usb_sof_count(uint32_t *at_cycles);

/* E361: the longest time between two starts of frame served since the last take, in cycles (400 a microsecond): how
 * long the isochronous endpoints waited at worst (their two packets hold 2 ms). */
uint32_t jim_op1_usb_sof_gap_take(void);
uint32_t jim_op1_usb_tx_others(void); /* E386: other endpoints' transmit bits seen up in USB's interrupt */
/* E277: the level on the cable's power wire as the controller's PHY reads it (USB_OTG_DEV_CTL's VBUS1-0, HRM
 * p26-132): 0 below session end, 1 above it, 2 above session valid, 3 above VBUS valid (a cable with power); -1
 * before jim_op1_usb_start (the PHY still in reset). The whole register in *dev_ctl if given. A read, nothing else. */
int jim_op1_usb_vbus(uint16_t *dev_ctl);
/* Step 2, issue #124: what the computer hears, from the audio render (its interrupt), while it streams: `pairs` stereo
 * pairs (channels[2p] the left, [2p + 1] the right), Q31; the pairs it takes past them are silent. Issue #125: a chunk
 * at a time, as the core renders it (jim_hal_usb_audio). */
void jim_op1_usb_audio_put(const int32_t *const *channels, uint32_t pairs, uint32_t frames);
/* Issue #124: the stereo pairs the computer takes now: 1, or 4 with alternate 2 (eight channels). Any context. */
uint32_t jim_op1_usb_audio_pairs(void);
/* streaming, packets, shortened, lengthened, empty (silence sent), underruns (nothing ready for an IN token); issue
 * #125: frames dropped (the ring full: the oldest went), packets loaded by DMA, DMA bus errors. */
#define JIM_OP1_USB_AUDIO_STATS 9
/* Issue #125: the cycles the stream to the computer took since the last call: its start-of-frame work (packets into
 * the FIFO) and the render's (frames into the ring). Main loop. */
void jim_op1_usb_audio_cycles(uint32_t *send, uint32_t *put);
void jim_op1_usb_audio_stats(uint32_t out[JIM_OP1_USB_AUDIO_STATS]);
/* E188, E190: the screen stream's two buffers (JIM_OP1_USB_SCREEN_HEADER + 320 x 160 x 2 bytes each). _wanted: 1 if
 * the computer streams the screen and a buffer is free (one may be sending). _take: that buffer, now being filled (0
 * if none). Then _send (it goes after the one sending; from the start of frame, or with interrupts off) or _drop (it
 * is free again). _filling: 1 while a taken buffer is neither sent nor dropped (a reset or the stream's end frees it). */
int jim_op1_usb_screen_on(void); /* the computer streams the screen */
int jim_op1_usb_screen_wanted(void);
uint8_t *jim_op1_usb_screen_take(void);
void jim_op1_usb_screen_send(void);
void jim_op1_usb_screen_drop(void);
int jim_op1_usb_screen_filling(void);
/* E190: called each start of frame (IVG10) once set: hal_op1.c's copy of a frame into the buffer taken, a step at a
 * time. A hook, as the diagnostic images link usb.c without hal_op1.c. */
void jim_op1_usb_screen_tick(void (*tick)(void));
/* frames sent, and (cycles) the start of frame's cycles spent loading them, since start */
uint32_t jim_op1_usb_screen_frames(uint32_t *cycles);
uint32_t jim_op1_usb_screen_send_ticks(void); /* E190: starts of frame with a frame sending, since start */
/* E186: the computer's sound (the OP-1 as its output), for the audio render: `frames` of it in Q31, 0; or silence and
 * -1 (not streaming, or not enough yet). */
int jim_op1_usb_audio_take(int32_t *left, int32_t *right, uint32_t frames);
/* E342: the computer's sound added (saturating) to `frames` the unit is about to play, when it streams and enough is
 * there; nothing otherwise. For the render while the input isn't the computer's sound. */
void jim_op1_usb_audio_mix(int32_t *left, int32_t *right, uint32_t frames);
/* streaming, packets, dropped (the ring full), short (the render found too few), the last feedback (Q14 frames/ms),
 * the frames waiting then. */
void jim_op1_usb_audio_in_stats(uint32_t out[6]);

/* Disconnects and connects again half a second later (in jim_op1_usb_poll, without waiting), so the host enumerates
 * the device afresh. */
void jim_op1_usb_reconnect(void);

/* Serves the host: call often (every few milliseconds at least). */
void jim_op1_usb_poll(void);

/* A vendor request from device to host (bmRequestType 0xC0) with the setup packet's value and index:
 * fills `out` (at most `max` bytes) and returns how many, or -1 to stall. Called from jim_op1_usb_poll.
 * Nothing goes from host to device. Requests in use: 1 the GPIO pins (diagnostic images, E33), 3 the log
 * (jimos-os, E37). */
#define JIM_OP1_USB_VENDOR_MAX 64
typedef int (*jim_op1_usb_vendor_in)(uint8_t request, uint16_t value, uint16_t index, uint8_t *out,
                                     unsigned max);
void jim_op1_usb_on_vendor_in(jim_op1_usb_vendor_in handler);

/* A vendor request from host to device (bmRequestType 0x40) with at most JIM_OP1_USB_VENDOR_MAX bytes of data
 * (the developer commands, SAFETY.md S5: run from RAM, E45): the data received, returns 0 to accept or -1 to
 * stall. Called from jim_op1_usb_poll. The restart request is handled before it. */
typedef int (*jim_op1_usb_vendor_out)(uint8_t request, uint16_t value, uint16_t index, const uint8_t *data,
                                      unsigned length);
void jim_op1_usb_on_vendor_out(jim_op1_usb_vendor_out handler);

/* The restart request (SAFETY.md S5, E34): vendor, host to device, no data, request 2, value 0x7E57
 * (tools/op1_usb.py --reboot). Acknowledged; jim_op1_usb_service then polls a little longer (the host sees the
 * status stage) and restarts the unit through its watchdog (jim_op1_restart). */
#define JIM_OP1_USB_RESTART_REQUEST 2u
/* E188: the screen stream, vendor OUT with no data: value 1 on, 0 off (bulk IN endpoint 7). Each frame: a 16-byte
 * header ("JSCR", the frame's number, its time in microseconds since boot by the log's millisecond clock, width and
 * height, 16 bits each), then the pixels as the screen request sends them (RGB565 little-endian, column by column:
 * x 0 to width-1, each column top to bottom). */
#define JIM_OP1_USB_STREAM_REQUEST 14u
#define JIM_OP1_USB_SCREEN_HEADER 16u
#define JIM_OP1_USB_RESTART_VALUE 0x7E57u

/* M7: USB MIDI (USB Device Class Definition for MIDI Devices 1.0): a MIDI function beside the vendor interface,
 * interfaces 1 (audio control) and 2 (MIDI streaming), one jack each way on bulk endpoint 1 (64-byte packets). Call
 * before jim_op1_usb_start to have it; `in` gets each message from the host (status and two data bytes; note on/off,
 * control change, pitch bend: the 3-byte kinds) and the `frame` it was caught with, from jim_op1_usb_poll. */
typedef void (*jim_op1_usb_midi_in)(uint8_t status, uint8_t data1, uint8_t data2, uint32_t frame);
void jim_op1_usb_midi(jim_op1_usb_midi_in in);
/* Issue #73: the host's packet taken when it arrives, not when the main loop comes round (a pass is a frame drawn, 15
 * to 20 ms or more; a clock at 125 BPM comes every 20). The audio interrupt asks at each block whether one waits and,
 * if so, catches it with the core's frame count then: `in` gets that count from the next poll. Nothing else reads the
 * endpoint, so with no audio interrupt running (disk mode) the host's messages wait. */
int jim_op1_usb_midi_waiting(void);
void jim_op1_usb_midi_catch(uint32_t frame);
/* A 3-byte message for the host (cable 0): 0 queued, -1 not configured or the queue full (the host isn't reading). */
int jim_op1_usb_midi_send(const uint8_t message[3]);
/* 1 once the host has configured the MIDI function; messages sent to the host and received from it, so far. */
int jim_op1_usb_midi_ready(void);
uint32_t jim_op1_usb_midi_count(int to_host);

/* Disk mode (issue #53): a mass storage interface (SCSI over bulk-only transport, endpoint 2) beside
 * the vendor interface, in place of MIDI. `ops` answers the commands (disk_scsi.h's calls, in this order); null: back
 * to the usual configuration. Either way the device disconnects and, 200 ms later in jim_op1_usb_poll, connects again,
 * so the host reads the new configuration. */
enum { JIM_OP1_USB_DISK_NONE, JIM_OP1_USB_DISK_IN, JIM_OP1_USB_DISK_OUT };
typedef struct {
    int (*command)(void *ctx, const uint8_t *cdb, uint32_t cdb_len, uint32_t host_bytes); /* JIM_OP1_USB_DISK_* */
    int32_t (*in)(void *ctx, uint8_t *out, uint32_t max);       /* bytes, 0 no more, -1 failed */
    int (*out)(void *ctx, const uint8_t *in, uint32_t n);       /* 512 bytes: 1 taken, 0 busy, -1 failed */
    int (*status)(void *ctx);                                   /* 0 good, 1 check condition */
    void *ctx;
} jim_op1_usb_disk_ops;
void jim_op1_usb_disk(const jim_op1_usb_disk_ops *ops);
/* 1 once the host has configured the mass storage interface; the commands it has sent. */
int jim_op1_usb_disk_ready(void);
uint32_t jim_op1_usb_disk_count(void);
/* jim_op1_usb_poll, and when the restart request has come, a few more polls (50 ms: the host sees
 * the status stage), then jim_op1_restart(). The loop body of an image that serves USB. */
void jim_op1_usb_service(void);

#endif
