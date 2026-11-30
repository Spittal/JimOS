#!/usr/bin/env python3
"""Read a USB device's descriptors from op1emu's USB/IP server (the emulated OP-1's USB port).

usage:
  usbip_read.py [--port 3240] [--wait SECONDS] [--raw]

Attaches to bus id 1-1 on 127.0.0.1 (retrying until the firmware has connected to the bus, or
--wait runs out), then reads, as a host enumerating it would: the device descriptor, the
configuration descriptor, the language list and every string the descriptors name. Prints them;
exit 0 if all were read. Control transfers on endpoint 0 only, nothing written to the device but
the standard requests' setup packets. Standard library only.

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
            version, command, status = struct.unpack(">HHI", recv_exact(sock, 8))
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
        self.seq += 1
        setup = struct.pack("<BBHHH", 0x80, GET_DESCRIPTOR, (kind << 8) | index, lang, length)
        header = struct.pack(">IIIII", CMD_SUBMIT, self.seq, 0x00010002, 1, 0)
        header += struct.pack(">IiiiI", 0, length, 0, 0, 0) + setup
        self.sock.sendall(header)
        reply = recv_exact(self.sock, 48)
        command, seq, _, _, _, status, actual = struct.unpack(">IIIIIiI", reply[:28])
        if command != RET_SUBMIT or seq != self.seq:
            raise RuntimeError(f"unexpected reply {command} {seq}")
        data = recv_exact(self.sock, actual) if actual else b""
        if status != 0:
            raise RuntimeError(f"descriptor {kind}/{index}: status {status}")
        return data


def string(dev: Device, index: int, lang: int) -> str:
    head = dev.get_descriptor(STRING, index, 2, lang)
    if len(head) < 2:
        return "<short>"
    data = dev.get_descriptor(STRING, index, head[0], lang)
    return data[2:data[0]].decode("utf-16-le", errors="replace")


def main(argv: list[str]) -> int:
    port, wait, raw = 3240, 30.0, False
    args = argv[1:]
    while args:
        a = args.pop(0)
        if a == "--port":
            port = int(args.pop(0))
        elif a == "--wait":
            wait = float(args.pop(0))
        elif a == "--raw":
            raw = True
        else:
            print(__doc__)
            return 2
    dev = Device(attach(port, wait))
    d = dev.get_descriptor(DEVICE, 0, 18)
    if raw:
        print("device", d.hex(" "))
    (blen, _, bcd, cls, sub, proto, mps, vid, pid, rel, i_man, i_prod, i_ser, ncfg) = struct.unpack("<BBHBBBBHHHBBBB", d)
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
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
