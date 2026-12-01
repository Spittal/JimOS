/*
 * A minimal USB device on the OP-1's USB port, for diagnostics (E30): it
 * enumerates as a vendor-specific device with no endpoints but the control
 * endpoint, and says what it has to say in its string descriptors, which a
 * computer shows without any driver (macOS: system_profiler SPUSBDataType;
 * the emulator: tools/usbip_read.py).
 *
 * The controller is set up with TE-BOOT's register values (its upload mode,
 * traced in op1emu, E30), at full speed. Polled: no interrupts. Endpoint 0
 * only; standard requests, vendor requests from device to host (reads) if the
 * image handles them, and the restart request; anything else is stalled.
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

/* Disconnects and connects again, so the host enumerates the device afresh (new strings). */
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
 * (tools/op1_usb.py --reboot). Acknowledged; then jim_op1_usb_restart_asked() is 1 and the image
 * should, after a few more polls (the host sees the status stage), call jim_op1_restart(). */
#define JIM_OP1_USB_RESTART_REQUEST 2u
#define JIM_OP1_USB_RESTART_VALUE 0x7E57u
int jim_op1_usb_restart_asked(void);

/* jim_op1_usb_poll, and when the restart request has come, a few more polls (50 ms: the host sees
 * the status stage), then jim_op1_restart(). The loop body of an image that serves USB. */
void jim_op1_usb_service(void);

/* The USB frame number (11 bits), which the host advances every millisecond exactly (start of frame). */
uint16_t jim_op1_usb_frame(void);

/* What happened so far: setup packets served, and the address the host gave. */
uint32_t jim_op1_usb_requests(void);
uint8_t jim_op1_usb_address(void);

#endif
