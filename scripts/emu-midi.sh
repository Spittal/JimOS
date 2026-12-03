#!/usr/bin/env bash
# M7 (E128): USB MIDI in op1emu, never on a unit. jimos-os booted by the boot ROM from an emulated NAND (E6's
# script), its USB reached over USB/IP (tools/usbip_read.py):
#   1  the configuration descriptor (110 bytes: the vendor interface, audio control, MIDI streaming), then
#      SET_CONFIGURATION 1; the key C4 played through the developer commands: endpoint 1 IN gives its note on and
#      note off (USB-MIDI event packets 09 90 3c 64, 08 80 3c 00);
#   2  a second boot: a note sent to endpoint 1 OUT (09 90 45 7f) must make sound, by the image's own audio report
#      (its peak 0 before, above 0 after; the keyboard untouched).
# Results in local/emu-runs/ (E6's run directories).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APP="$ROOT/build/bfin-sim/platform/op1/jimos-os.ldr"
fail() { echo "FAILED: $*"; pkill -f "op1emu e6.nand" || true; exit 1; }

boot() { # $1: extra environment
  (env $1 OP1EMU_PANEL=a OP1EMU_CODEC_READ= EMU_HOLD_MS=120000 "$ROOT/scripts/emu-e6.sh" --boot-rom "$APP" \
    > /tmp/emu-midi-boot.txt 2>&1 &)
  sleep 12 # an attach before the firmware connects to the bus can leave the server's endpoint 0 waiting
  for _ in $(seq 1 60); do
    # read whole, then searched: `| grep -q` under pipefail fails when grep closes the pipe early (SIGPIPE)
    log="$(python3 -I "$ROOT/tools/jimos.py" log --target emu --once 2>/dev/null || true)"
    [[ "$log" == *"started"* ]] && return 0
    sleep 2
  done
  fail "jimos-os didn't start"
}

boot ""
python3 -I - "$ROOT/tools" <<'EOF' || fail "1"
import importlib.util, sys, time
spec = importlib.util.spec_from_file_location("u", sys.argv[1] + "/usbip_read.py")
u = importlib.util.module_from_spec(spec); spec.loader.exec_module(u)
dev = u.Device(u.attach(3240, 30.0))
config = dev.get_descriptor(2, 0, 255)
assert len(config) == 110, f"configuration: {len(config)} bytes"
interfaces = [(config[i + 2], config[i + 5], config[i + 6]) for i in range(len(config)) if config[i] == 9 and config[i + 1] == 4]
assert interfaces == [(0, 0xFF, 0), (1, 1, 1), (2, 1, 3)], interfaces
assert dev.standard_out(9, 1) == 0, "SET_CONFIGURATION"
dev.control_out(6, 0, 0, b"c4")     # the developer commands' input: key down (E61)
time.sleep(0.5)
got = dev.bulk_in(1, 4)             # op1emu completes an IN transfer only at its full length: one event a read
dev.control_out(6, 1, 0, b"c4")     # key up
time.sleep(0.5)
got += dev.bulk_in(1, 4)
assert got == bytes.fromhex("09903c64 08803c00"), got.hex()
print("1: the descriptor (vendor, audio control, MIDI streaming); C4 played: 09903c64 08803c00 from endpoint 1")
EOF
pkill -f "op1emu e6.nand" || true
while pgrep -f "op1emu e6.nand" > /dev/null; do sleep 1; done

boot ""
python3 -I - "$ROOT/tools" <<'EOF' || fail "2"
import importlib.util, re, subprocess, sys, time
spec = importlib.util.spec_from_file_location("u", sys.argv[1] + "/usbip_read.py")
u = importlib.util.module_from_spec(spec); spec.loader.exec_module(u)
dev = u.Device(u.attach(3240, 30.0))
def peaks():  # the image's own audio report (every 10 s): the peak, as 8 hex digits; the log read on this connection
    text, pos = b"", 0  # (op1emu takes one USB/IP client at a time): vendor request 3, as `jimos log` (E37)
    while True:
        reply = dev.control_in(0xC0, 3, pos & 0xFFFF, pos >> 16, 64)
        start = int.from_bytes(reply[:4], "little")
        if len(reply) <= 4:
            break
        text += reply[4:]
        pos = start + len(reply) - 4
    return [int(p, 16) for p in re.findall(r"audio: rendered .* peak ([0-9A-F]{8})", text.decode("ascii", "replace"))]
assert dev.standard_out(9, 1) == 0, "SET_CONFIGURATION"
for _ in range(30):  # the first report (they come every 10 s)
    before = peaks()
    if before:
        break
    time.sleep(2)
assert before and before[-1] == 0, f"not silent before the note: {before}"
assert dev.bulk_out(1, bytes.fromhex("0990457f")) == 0, "note on"
for _ in range(30):
    after = peaks()
    if len(after) > len(before):
        break
    time.sleep(2)
assert len(after) > len(before) and after[-1] > 0, f"no sound from the host's note: {after}"
print(f"2: the host's note on endpoint 1 OUT sounded: the image's peak {before[-1]:08X} before, {after[-1]:08X} after")
EOF
pkill -f "op1emu e6.nand" || true
while pgrep -f "op1emu e6.nand" > /dev/null; do sleep 1; done
RUN="$(ls -td "$ROOT"/local/emu-runs/e6-* | head -1)"
echo "results: ${RUN#"$ROOT"/}"
