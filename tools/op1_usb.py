#!/usr/bin/env python3
"""Reach a running JimOS image on the OP-1 over USB, on this computer (libusb).

usage:
  op1_usb.py                 the device's strings (manufacturer, product, serial, configuration, interface)
  op1_usb.py --reboot        ask the image to restart (hold COM on the OP-1 for TE-BOOT's menu)

Otherwise this tool only reads: GET_DESCRIPTOR. --reboot is
the restart request (SAFETY.md S5): vendor request 2, value 0x7E57, no data; the image restarts through its
watchdog. tools/jimos.py reaches the unit through Device too: its reads (vendor requests 3, 7 and 8: the log, the
screen, the crash record) and S5's developer commands (vendor_out, requests 4 to 6: an image to run from RAM,
input events). Nothing is stored on the device.
Device 1209:0001 (JimOS). Every use takes or renews the unit's claim first (tools/device_lock.py,
docs/parallel.md): refused while another agent holds it.
Needs libusb-1.0 (Homebrew: brew install libusb). Standard library otherwise.
"""
from __future__ import annotations

import ctypes
import ctypes.util
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # python -I does not put this directory on the path
import device_lock  # noqa: E402

VENDOR, PRODUCT = 0x1209, 0x0001
NAMES = ["manufacturer", "product", "serial", "configuration", "interface"]


def load() -> ctypes.CDLL:
    for path in (ctypes.util.find_library("usb-1.0"), "/opt/homebrew/lib/libusb-1.0.0.dylib",
                 "/usr/local/lib/libusb-1.0.0.dylib"):
        if path:
            try:
                return ctypes.CDLL(path)
            except OSError:
                pass
    sys.exit("libusb-1.0 not found (macOS: brew install libusb; Linux and WSL2: sudo apt install libusb-1.0-0)")


# Linux opens a USB device for root only unless a udev rule says otherwise. This one: the JimOS device (its
# manufacturer string too, as 1209:0001 is pid.codes' shared test id), for the user at the seat (uaccess) and the
# plugdev group (WSL2 has no seat; Ubuntu's first user is in plugdev).
UDEV_RULE = (f'SUBSYSTEM=="usb", ATTR{{idVendor}}=="{VENDOR:04x}", ATTR{{idProduct}}=="{PRODUCT:04x}", '
             'ATTR{manufacturer}=="JimOS", MODE="0660", GROUP="plugdev", TAG+="uaccess"')
UDEV_FILE = "/etc/udev/rules.d/70-jimos.rules"


def linux_hint() -> str:
    """Why a unit isn't opened, on Linux and WSL2: on the bus but not ours to open (the udev rule), or not on the bus
    (in WSL2: not attached by usbipd). Nothing elsewhere."""
    if not sys.platform.startswith("linux"):
        return ""
    on_bus = False
    for dev in Path("/sys/bus/usb/devices").glob("*"):
        try:
            if ((dev / "idVendor").read_text().strip(), (dev / "idProduct").read_text().strip()) == \
                    (f"{VENDOR:04x}", f"{PRODUCT:04x}"):
                on_bus = True
        except OSError:
            pass
    if on_bus:
        return (f"\nThe unit is on USB, but this user may not open it: add the udev rule, once, then replug it:\n"
                f"  echo '{UDEV_RULE}' | sudo tee {UDEV_FILE}\n"
                f"  sudo udevadm control --reload-rules && sudo udevadm trigger")
    try:
        wsl = "microsoft" in Path("/proc/version").read_text().lower()
    except OSError:
        wsl = False
    if wsl:
        return ("\nIn WSL2 the unit is reached through usbipd-win: in Windows' PowerShell, `usbipd list`, then "
                "`usbipd attach --wsl --auto-attach --busid BUSID` (docs/modules.md, Windows)")
    return ""


class Device:
    def __init__(self, use: str | None = None) -> None:
        # One holder uses the unit at a time (docs/parallel.md): take or renew the claim, or exit with who holds it.
        device_lock.guard(use or " ".join(a.rsplit("/", 1)[-1] for a in sys.argv[:2]))
        self.lib = lib = load()
        lib.libusb_open_device_with_vid_pid.restype = ctypes.c_void_p
        lib.libusb_open_device_with_vid_pid.argtypes = [ctypes.c_void_p, ctypes.c_uint16, ctypes.c_uint16]
        lib.libusb_get_string_descriptor_ascii.argtypes = [ctypes.c_void_p, ctypes.c_uint8, ctypes.c_char_p,
                                                           ctypes.c_int]
        lib.libusb_control_transfer.argtypes = [ctypes.c_void_p, ctypes.c_uint8, ctypes.c_uint8, ctypes.c_uint16,
                                                ctypes.c_uint16, ctypes.c_char_p, ctypes.c_uint16, ctypes.c_uint]
        lib.libusb_close.argtypes = [ctypes.c_void_p]
        self.ctx = ctypes.c_void_p()
        if lib.libusb_init(ctypes.byref(self.ctx)) != 0:
            sys.exit("libusb_init failed")
        self.handle = lib.libusb_open_device_with_vid_pid(self.ctx, VENDOR, PRODUCT)
        if not self.handle:
            sys.exit(f"no JimOS device ({VENDOR:04x}:{PRODUCT:04x}) found" + linux_hint())

    def speed(self) -> str:
        """The speed the bus negotiated with the unit: "high", "full", "low", "super" or "unknown" (reads only)."""
        lib = self.lib
        lib.libusb_get_device.restype = ctypes.c_void_p
        lib.libusb_get_device.argtypes = [ctypes.c_void_p]
        lib.libusb_get_device_speed.argtypes = [ctypes.c_void_p]
        return {1: "low", 2: "full", 3: "high", 4: "super"}.get(
            lib.libusb_get_device_speed(lib.libusb_get_device(self.handle)), "unknown")

    def string(self, index: int) -> str:
        buf = ctypes.create_string_buffer(128)
        n = self.lib.libusb_get_string_descriptor_ascii(self.handle, index, buf, len(buf))
        return buf.value.decode(errors="replace") if n >= 0 else f"<error {n}>"

    def vendor_in(self, request: int, length: int, value: int = 0, index: int = 0) -> bytes:
        buf = ctypes.create_string_buffer(length)
        n = self.lib.libusb_control_transfer(self.handle, 0xC0, request, value, index, buf, length, 1000)
        if n < 0:
            raise OSError(f"vendor request {request}: libusb error {n}")
        return buf.raw[:n]

    def vendor_out(self, request: int, value: int, index: int, data: bytes) -> None:
        """A developer command (SAFETY.md S5): vendor, host to device, at most 64 bytes of data."""
        buf = ctypes.create_string_buffer(data, len(data)) if data else None
        n = self.lib.libusb_control_transfer(self.handle, 0x40, request, value, index, buf, len(data), 2000)
        if n < 0:
            raise OSError(f"vendor request {request} (out): libusb error {n}")

    def claim(self, interface: int) -> None:
        """E188: an interface's endpoints for this process (the vendor interface, 0, for the screen stream)."""
        self.lib.libusb_claim_interface.argtypes = [ctypes.c_void_p, ctypes.c_int]
        n = self.lib.libusb_claim_interface(self.handle, interface)
        if n < 0:
            raise OSError(f"claim interface {interface}: libusb error {n}")

    def bulk_in(self, endpoint: int, length: int, timeout_ms: int = 1000) -> bytes:
        """E188: a bulk IN transfer of up to `length` bytes; ends at a short packet. b"" on a timeout."""
        self.lib.libusb_bulk_transfer.argtypes = [ctypes.c_void_p, ctypes.c_uint8, ctypes.c_char_p, ctypes.c_int,
                                                  ctypes.POINTER(ctypes.c_int), ctypes.c_uint]
        buf = ctypes.create_string_buffer(length)
        got = ctypes.c_int(0)
        n = self.lib.libusb_bulk_transfer(self.handle, endpoint, buf, length, ctypes.byref(got), timeout_ms)
        if n == -7:  # LIBUSB_ERROR_TIMEOUT
            return buf.raw[:got.value]
        if n < 0:
            raise OSError(f"bulk in 0x{endpoint:02x}: libusb error {n}")
        return buf.raw[:got.value]

    def restart(self) -> None:
        n = self.lib.libusb_control_transfer(self.handle, 0x40, 2, 0x7E57, 0, None, 0, 1000)
        if n < 0:
            raise OSError(f"restart request: libusb error {n}")

    def close(self) -> None:
        self.lib.libusb_close(self.handle)


def main(argv: list[str]) -> int:
    args = argv[1:]
    if "--reboot" in args:
        dev = Device()
        try:
            print(f"product: {dev.string(2)}")
            dev.restart()
        finally:
            dev.close()
        print("restart acknowledged; the OP-1 restarts now (COM held: TE-BOOT's menu)")
        return 0
    if args:
        print(__doc__)
        return 2
    dev = Device()
    try:
        for i, name in enumerate(NAMES, 1):
            print(f"{name}: {dev.string(i)}")
    finally:
        dev.close()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
