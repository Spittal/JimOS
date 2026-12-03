#!/usr/bin/env python3
"""Read a USB device's descriptors from op1emu's USB/IP server (the emulated OP-1's USB port).

usage:
  usbip_read.py [--port 3240] [--wait SECONDS] [--raw] [--pins] [--reboot]

Attaches to bus id 1-1 on 127.0.0.1 (retrying until the firmware has connected to the bus, or
--wait runs out), then reads, as a host enumerating it would: the device descriptor, the
configuration descriptor, the language list and every string the descriptors name; with --pins,
also a JimOS diagnostic's vendor request 1 (device to host: the GPIO ports, E33); with --reboot,
last, the restart request (SAFETY.md S5, E34: vendor, no data). Prints them;
exit 0 if all were read. Control transfers on endpoint 0 only; but for --reboot, nothing goes to the
emulated device but the requests' setup packets. tools/jimos.py's --target emu verbs use attach() and
Device from here (control_out carries S5's developer commands). Standard library only.

USB/IP: Linux's Documentation/usb/usbip_protocol.rst (big-endian headers; the setup packet as on
the wire).
"""
from __future__ import annotations

import socket
import struct
import sys
import time

VERSION = 0x0111
REQ_IMPORT, REP_IMPORT = 0x8003, 0x0003
CMD_SUBMIT, RET_SUBMIT = 1, 3
GET_DESCRIPTOR = 6
DEVICE, CONFIG, STRING = 1, 2, 3


def recv_exact(sock: socket.socket, n: int) -> bytes:
    data = b""
    while len(data) < n:
        chunk = sock.recv(n - len(data))
        if not chunk:
            raise ConnectionError("connection closed")
        data += chunk
    return data


def attach(port: int, wait: float) -> socket.socket:
    deadline = time.monotonic() + wait
    last = "no answer"
    while time.monotonic() < deadline:
        try:
            sock = socket.create_connection(("127.0.0.1", port), timeout=10)
        except OSError as error:
            last = str(error)
            time.sleep(0.5)
            continue
        sock.sendall(struct.pack(">HHI32s", VERSION, REQ_IMPORT, 0, b"1-1"))
        try:
            _, command, status = struct.unpack(">HHI", recv_exact(sock, 8))
        except (ConnectionError, OSError) as error:
            last = str(error)
            sock.close()
            time.sleep(0.5)
            continue
        if command == REP_IMPORT and status == 0:
            recv_exact(sock, 312)  # the device as the server describes it
            return sock
        last = f"import refused, status {status}"
        sock.close()
        time.sleep(0.5)
    sys.exit(f"could not attach to 1-1 on port {port}: {last}")


class Device:
    def __init__(self, sock: socket.socket):
        self.sock = sock
        self.seq = 0

    def get_descriptor(self, kind: int, index: int, length: int, lang: int = 0) -> bytes:
        return self.control_in(0x80, GET_DESCRIPTOR, (kind << 8) | index, lang, length)

    def restart(self) -> int:
        """The restart request: vendor, host to device, request 2, value 0x7E57, no data. Returns its status."""
        return self.control_out(2, 0x7E57, 0, b"")

    def control_out(self, request: int, value: int, index: int, data: bytes) -> int:
        """A vendor request from host to device with data (the developer commands, SAFETY.md S5). Its status."""
        self.seq += 1
        setup = struct.pack("<BBHHH", 0x40, request, value, index, len(data))
        header = struct.pack(">IIIII", CMD_SUBMIT, self.seq, 0x00010002, 0, 0)
        header += struct.pack(">IiiiI", 0, len(data), 0, 0, 0) + setup
        self.sock.sendall(header + data)
        reply = recv_exact(self.sock, 48)
        return struct.unpack(">i", reply[20:24])[0]

    def standard_out(self, request: int, value: int, index: int = 0) -> int:
        """A standard request from host to device with no data (SET_CONFIGURATION: 9): its status."""
        self.seq += 1
        setup = struct.pack("<BBHHH", 0x00, request, value, index, 0)
        header = struct.pack(">IIIII", CMD_SUBMIT, self.seq, 0x00010002, 0, 0)
        header += struct.pack(">IiiiI", 0, 0, 0, 0, 0) + setup
        self.sock.sendall(header)
        reply = recv_exact(self.sock, 48)
        return struct.unpack(">IIIIIiI", reply[:28])[5]

    def bulk_out(self, endpoint: int, data: bytes) -> int:
        """Data to a bulk OUT endpoint (M7: USB MIDI): its status."""
        self.seq += 1
        header = struct.pack(">IIIII", CMD_SUBMIT, self.seq, 0x00010002, 0, endpoint)
        header += struct.pack(">IiiiI", 0, len(data), 0, 0, 0) + bytes(8)
        self.sock.sendall(header + data)
        reply = recv_exact(self.sock, 48)
        return struct.unpack(">IIIIIiI", reply[:28])[5]

    def bulk_in(self, endpoint: int, length: int, timeout: float = 5.0) -> bytes:
        """Up to `length` bytes from a bulk IN endpoint, waiting at most `timeout` s (b"" if nothing came)."""
        self.seq += 1
        header = struct.pack(">IIIII", CMD_SUBMIT, self.seq, 0x00010002, 1, endpoint)
        header += struct.pack(">IiiiI", 0, length, 0, 0, 0) + bytes(8)
        self.sock.sendall(header)
        self.sock.settimeout(timeout)
        try:
            reply = recv_exact(self.sock, 48)
        except (socket.timeout, TimeoutError):
            return b""
        finally:
            self.sock.settimeout(None)
        actual = struct.unpack(">IIIIIiI", reply[:28])[6]
        return recv_exact(self.sock, actual) if actual else b""

    def control_in(self, request_type: int, request: int, value: int, index: int, length: int) -> bytes:
        self.seq += 1
        setup = struct.pack("<BBHHH", request_type, request, value, index, length)
        header = struct.pack(">IIIII", CMD_SUBMIT, self.seq, 0x00010002, 1, 0)
        header += struct.pack(">IiiiI", 0, length, 0, 0, 0) + setup
        self.sock.sendall(header)
        reply = recv_exact(self.sock, 48)
        command, seq, _, _, _, status, actual = struct.unpack(">IIIIIiI", reply[:28])
        if command != RET_SUBMIT or seq != self.seq:
            raise RuntimeError(f"unexpected reply {command} {seq}")
        data = recv_exact(self.sock, actual) if actual else b""
        if status != 0:
            raise RuntimeError(f"request {request_type:02X}/{request} value {value:04X}: status {status}")
        return data


def string(dev: Device, index: int, lang: int) -> str:
    head = dev.get_descriptor(STRING, index, 2, lang)
    if len(head) < 2:
        return "<short>"
    data = dev.get_descriptor(STRING, index, head[0], lang)
    return data[2:data[0]].decode("utf-16-le", errors="replace")


def main(argv: list[str]) -> int:
    port, wait, raw, want_pins, reboot = 3240, 30.0, False, False, False
    args = argv[1:]
    while args:
        a = args.pop(0)
        if a == "--port":
            port = int(args.pop(0))
        elif a == "--wait":
            wait = float(args.pop(0))
        elif a == "--raw":
            raw = True
        elif a == "--pins":
            want_pins = True
        elif a == "--reboot":
            reboot = True
        else:
            print(__doc__)
            return 2
    dev = Device(attach(port, wait))
    d = dev.get_descriptor(DEVICE, 0, 18)
    if raw:
        print("device", d.hex(" "))
    (_, _, bcd, cls, sub, proto, mps, vid, pid, rel, i_man, i_prod, i_ser, ncfg) = struct.unpack("<BBHBBBBHHHBBBB", d)
    print(f"device: USB {bcd:04X}, class {cls:02X}/{sub:02X}/{proto:02X}, EP0 {mps}, "
          f"{vid:04X}:{pid:04X} release {rel:04X}, {ncfg} configuration(s)")
    head = dev.get_descriptor(CONFIG, 0, 9)
    total = struct.unpack("<H", head[2:4])[0]
    cfg = dev.get_descriptor(CONFIG, 0, total)
    if raw:
        print("config", cfg.hex(" "))
    names = {"manufacturer": i_man, "product": i_prod, "serial": i_ser}
    pos = 0
    while pos + 2 <= len(cfg) and cfg[pos] >= 2:
        if cfg[pos + 1] == CONFIG:
            names["configuration"] = cfg[pos + 6]
        elif cfg[pos + 1] == 4:
            names[f"interface {cfg[pos + 2]}"] = cfg[pos + 8]
        pos += cfg[pos]
    langs = dev.get_descriptor(STRING, 0, 255)
    lang = struct.unpack("<H", langs[2:4])[0] if len(langs) >= 4 else 0x0409
    for name, index in names.items():
        if index:
            print(f"{name}: {string(dev, index, lang)}")
    if want_pins:
        data = dev.control_in(0xC0, 1, 0, 0, 22)
        if len(data) != 22 or data[:2] != b"JP":
            print(f"pins: unexpected reply {data.hex()}")
            return 1
        f, g, h, fi, gi, hi, gd, hd, t = struct.unpack("<8HI", data[2:])
        print(f"pins: F {f:04X} G {g:04X} H {h:04X} INEN {fi:04X} {gi:04X} {hi:04X} DIR G {gd:04X} H {hd:04X} "
              f"cycles {t}")
    if reboot:
        print(f"restart request: status {dev.restart()}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
