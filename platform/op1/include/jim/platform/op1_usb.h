/*
 * A minimal USB device on the OP-1's USB port, for diagnostics (E30): it
 * enumerates as a vendor-specific device with no endpoints but the control
 * endpoint, and says what it has to say in its string descriptors, which a
 * computer shows without any driver (macOS: system_profiler SPUSBDataType;
 * the emulator: tools/usbip_read.py).
 *
 * The controller is set up with TE-BOOT's register values (its upload mode,
 * traced in op1emu, E30), at full speed. Polled: no interrupts. Endpoint 0
 * only; standard requests, and vendor requests from device to host (reads)
 * if the image handles them; anything else is stalled.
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

/* A vendor request from device to host (bmRequestType 0xC0): fills `out` (at most `max` bytes) and
 * returns how many, or -1 to stall. Called from jim_op1_usb_poll. Nothing goes from host to device. */
#define JIM_OP1_USB_VENDOR_MAX 64
typedef int (*jim_op1_usb_vendor_in)(uint8_t request, uint16_t value, uint8_t *out, unsigned max);
void jim_op1_usb_on_vendor_in(jim_op1_usb_vendor_in handler);

/* What happened so far: setup packets served, and the address the host gave. */
uint32_t jim_op1_usb_requests(void);
uint8_t jim_op1_usb_address(void);

#endif
