#!/usr/bin/env python3
"""Read a JimOS diagnostic image's report from the OP-1 over USB, on this computer (libusb).

usage:
  op1_usb.py                 the device's strings (manufacturer, product, serial, configuration, interface)
  op1_usb.py --pins          also the GPIO ports' levels, once (vendor request 1, E33)
  op1_usb.py --watch [S]     the pins every 0.1 s for S seconds (default 30), printing each change
  op1_usb.py --reboot        ask the image to restart (hold COM on the OP-1 for TE-BOOT's menu)

Otherwise only reads: GET_DESCRIPTOR and the image's vendor requests 1 and 3 (device to host; 3, the
log, is read by tools/jimos.py log). --reboot is
the one command a device receives from this repository (SAFETY.md S5): vendor request 2, value
0x7E57, no data; the image restarts through its watchdog. Nothing is written to the device.
Device 1209:0001 (JimOS diagnostics). Every use takes or renews the unit's claim first (tools/device_lock.py,
docs/parallel.md): refused while another agent holds it.
Needs libusb-1.0 (Homebrew: brew install libusb). Standard library otherwise.
"""
from __future__ import annotations

import ctypes
import ctypes.util
import struct
import sys
import time

VENDOR, PRODUCT = 0x1209, 0x0001
NAMES = ["manufacturer", "product", "serial", "configuration", "interface"]


def _base_name(arg: str) -> str:
    return arg.rsplit("/", 1)[-1]


def load() -> ctypes.CDLL:
    for path in (ctypes.util.find_library("usb-1.0"), "/opt/homebrew/lib/libusb-1.0.0.dylib",
                 "/usr/local/lib/libusb-1.0.0.dylib"):
        if path:
            try:
                return ctypes.CDLL(path)
            except OSError:
                pass
    sys.exit("libusb-1.0 not found (brew install libusb)")


def _device_lock():
    """tools/device_lock.py (python -I does not put this directory on the path)."""
    import importlib.util
    from pathlib import Path
    spec = importlib.util.spec_from_file_location("device_lock", Path(__file__).resolve().parent / "device_lock.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Device:
    def __init__(self, use: str | None = None) -> None:
        # One holder uses the unit at a time (docs/parallel.md): take or renew the claim, or exit with who holds it.
        _device_lock().guard(use or " ".join(_base_name(a) for a in sys.argv[:2]))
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
            sys.exit(f"no JimOS diagnostics device ({VENDOR:04x}:{PRODUCT:04x}) found")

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

    def restart(self) -> None:
        n = self.lib.libusb_control_transfer(self.handle, 0x40, 2, 0x7E57, 0, None, 0, 1000)
        if n < 0:
            raise OSError(f"restart request: libusb error {n}")

    def close(self) -> None:
        self.lib.libusb_close(self.handle)


def pins(dev: Device) -> dict[str, int]:
    data = dev.vendor_in(1, 22)
    if len(data) != 22 or data[:2] != b"JP":
        raise OSError(f"unexpected pin report {data.hex()}")
    f, g, h, fi, gi, hi, gd, hd, t = struct.unpack("<8HI", data[2:])
    return {"F": f, "G": g, "H": h, "F_INEN": fi, "G_INEN": gi, "H_INEN": hi, "G_DIR": gd, "H_DIR": hd, "cycles": t}


def show(p: dict[str, int]) -> str:
    return " ".join(f"{k} {v:04X}" for k, v in p.items() if k != "cycles") + f"  PG0 {p['G'] & 1}"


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
    want_pins = "--pins" in args
    watch = None
    if "--watch" in args:
        i = args.index("--watch")
        watch = float(args[i + 1]) if i + 1 < len(args) else 30.0
    if any(a.startswith("-") and a not in ("--pins", "--watch", "--reboot") for a in args):
        print(__doc__)
        return 2
    dev = Device()
    try:
        for i, name in enumerate(NAMES, 1):
            print(f"{name}: {dev.string(i)}")
        if want_pins or watch is not None:
            last = pins(dev)
            print(time.strftime("%H:%M:%S"), show(last))
        if watch is not None:
            end = time.monotonic() + watch
            while time.monotonic() < end:
                time.sleep(0.1)
                now = pins(dev)
                if {k: v for k, v in now.items() if k != "cycles"} != {k: v for k, v in last.items() if k != "cycles"}:
                    print(time.strftime("%H:%M:%S"), show(now), flush=True)
                last = now
    finally:
        dev.close()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
