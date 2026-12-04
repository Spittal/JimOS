#!/usr/bin/env bash
# The emulator gate (SAFETY.md S2, S5): may this exact package go to hardware?
#
#   scripts/emu-gate.sh [--confirmed A] <package.op1>      (made by tools/mkpkg.py build)
#
# --confirmed S: built for an owner-confirmed Samsung-panel unit: checked on the
# Samsung panel (the codec answering as a BF524C's), and on the default panel and
# variant A, where the codec answers 0: it must send nothing to the panel.
# --confirmed A: the image is built for a unit whose owner confirmed panel
# variant A (jim_op1_panel_init's `confirmed`, SAFETY.md S8). It is checked on
# A with TE-BOOT's probe answers, on A with probe answers that read as nothing
# (it must still play exactly A's traffic), and on B (it must stop). The record
# says so.
#
# 1. tools/mkpkg.py check: every S2 rule.
# 2. A NAND laid out as a unit's: the stock TE-BOOT at block 0, the stock
#    application at block 4, a YAFFS2 filesystem from block 132 that JimOS's
#    filesystem has written (ADR 0011).
# 3. The stock TE-BOOT, in op1emu, installs the package with its own installer
#    (patch 0004, E15), as its upload mode would.
# 4. tools/emu_gate.py nand: TE-BOOT's blocks 0-3 byte-identical, spare bytes
#    included; the image from block 4 byte for byte; the rest of blocks 4-131
#    erased.
# 5. ADI's boot ROM boots that NAND as a unit would with COM not held (E6), once
#    per panel (patch 0006's variants, and the Samsung panel, 0012), traced: the
#    panel traffic must equal TE-BOOT's for variant A and the Samsung panel,
#    frames included, and stop on TE-BOOT's common prefix with no frame for the
#    default panel, B and C2 (scripts/emu-panel-lib.sh).
# 6. Only if all pass: tools/emu_gate.py record writes build/gate/<package sha256>.json,
#    which tools/mkpkg.py release requires.
#
# Emulator only: every NAND image is a local file; nothing is written to a device.
# Runs in local/emu-runs/gate-<timestamp>/.
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/emu-lib.sh"
source "$ROOT/scripts/emu-panel-lib.sh"
VDK="$ROOT/local/stock/246/OP1_vdk.ldr"
REF="$ROOT/local/emu-runs/pins-teboot"
CONFIRMED=""
# How long each boot is watched (emulated ms): a run that must send nothing to the panel, this long;
# a run that must show a frame, this long after its first frame too. An image that waits before
# starting (E27) or plays its script in slow motion (E28) needs longer: JIM_GATE_RUN_MS.
RUN_MS="${JIM_GATE_RUN_MS:-6000}"
[[ "$RUN_MS" =~ ^[0-9]+$ && "$RUN_MS" -ge 6000 ]] || { echo "JIM_GATE_RUN_MS: at least 6000" >&2; exit 2; }
TAIL_MS=$(( RUN_MS > 6000 ? RUN_MS : 1000 ))
FRAME_MS=$(( RUN_MS > 60000 ? RUN_MS : 60000 ))
if [[ "${1:-}" == "--confirmed" ]]; then CONFIRMED="$2"; shift 2; fi
[[ $# -eq 1 && ( -z "$CONFIRMED" || "$CONFIRMED" == A || "$CONFIRMED" == S ) ]] || {
  echo "usage: scripts/emu-gate.sh [--confirmed A|S] <package.op1>" >&2; exit 2; }
PKG="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"

emu_need mkyaffs2
python3 -I "$ROOT/tools/mkpkg.py" check "$PKG"

RUN="$ROOT/local/emu-runs/gate-$(date +%Y%m%d-%H%M%S)"
emu_dir "$RUN/install"
mkdir "$RUN/install/fs-root"
echo placeholder > "$RUN/install/fs-root/keep.txt"
checks=()
fail() { echo "GATE FAILED: $1"; echo "run: ${RUN#"$ROOT"/}"; exit 1; }

# 2. The NAND as a unit's.
emu_nand "$RUN/install" nand.img >/dev/null
python3 -I "$ROOT/tools/emu_nand_boot.py" install "$RUN/install/nand.img" "$TEBOOT" 0 >/dev/null
python3 -I "$ROOT/tools/emu_nand_boot.py" install "$RUN/install/nand.img" "$VDK" 4 >/dev/null
# SAFETY.md S3, ADR 0011: the storage as JimOS leaves it: files written whole and streamed, rewritten, removed,
# collected (jimos-yaffs runs the unit's filesystem code over the image), so TE-BOOT installs over a drive JimOS wrote.
Y="$ROOT/build/host/platform/host/jimos-yaffs"
[[ -x "$Y" ]] || { echo "GATE: jimos-yaffs missing (cmake --build --preset host)" >&2; exit 1; }
head -c 200000 /dev/urandom > "$RUN/sample.wav"
head -c 2500000 /dev/urandom > "$RUN/long.wav"
{ "$Y" "$RUN/install/nand.img" put samples/a.wav "$RUN/sample.wav" &&
  "$Y" "$RUN/install/nand.img" put samples/a.wav "$RUN/long.wav" &&
  "$Y" "$RUN/install/nand.img" put album/recording.wav "$RUN/long.wav" &&
  "$Y" "$RUN/install/nand.img" put sounds/x.jsnd "$RUN/sample.wav" &&
  "$Y" "$RUN/install/nand.img" rm sounds/x.jsnd &&
  "$Y" "$RUN/install/nand.img" gc > /dev/null; } || { echo "GATE FAILED: JimOS's writes"; exit 1; }
rm -f "$RUN/sample.wav" "$RUN/long.wav"
cp "$RUN/install/nand.img" "$RUN/nand-before.img"

# 3. TE-BOOT's own installer.
# `wait` is wall time: on a loaded machine (parallel builds) the installer can still be running when it ends. Then
# the same install again, from the same NAND, given longer (the check itself is unchanged: it must return 1).
for install_ms in 8000 45000; do
  cp "$RUN/nand-before.img" "$RUN/install/nand.img"
  printf 'wait %s\nquit\n' "$install_ms" > "$RUN/install/script.txt"
  (cd "$RUN/install" && OP1EMU_UPLOAD_PACKAGE="$PKG" OP1EMU_UPLOAD_FORCE=0 OP1EMU_NAND_TRACE=nand.trace \
    OP1EMU_OTP_TRACE=otp.trace OP1EMU_TWI_TRACE=twi.trace "$EMU" nand.img "$TEBOOT" --headless --deterministic \
    --input-script script.txt > run.log 2>&1) || true
  grep -q 'upload hook: installer returned\|upload hook: done' "$RUN/install/run.log" && break
  echo "install: unfinished after ${install_ms} ms (a loaded machine?): again, longer"
done
grep -q 'upload hook: installer returned 1' "$RUN/install/run.log" || fail "TE-BOOT's installer did not succeed"
cp "$RUN/install/nand.img" "$RUN/nand-after.img"
echo "install: TE-BOOT's installer returned 1"
checks+=(install=ok)

# 4. What it wrote.
python3 -I "$ROOT/tools/emu_gate.py" nand "$RUN/nand-before.img" "$RUN/nand-after.img" "$PKG" || fail "NAND"
checks+=(nand=ok)

# 5. The boot ROM boots it, once per panel (for a confirmed-A image: A, A unread, B; for a confirmed-S image:
# the Samsung panel, then the default panel and A, where it must send nothing).
runs=("" a b c2 samsung)
[[ "$CONFIRMED" == A ]] && runs=(a a-unread b)
[[ "$CONFIRMED" == S ]] && runs=(samsung none-default none-a)
for run in "${runs[@]}"; do
  variant="${run%-unread}" answer="" expect=""
  [[ "$run" == *-unread ]] && answer="0 0 0 0 0"
  [[ "$run" == none-* ]] && variant="${run#none-}" expect=none
  [[ "$variant" == default ]] && variant=""
  name="${run:-default}" dir="$RUN/boot-${run:-default}"
  panel_reference "$REF${variant:+-$variant}" "$variant"
  emu_dir "$dir"
  if [[ -z "$expect" && ( "$variant" == a || "$variant" == samsung ) ]]; then
    printf 'wait-frames 1 %s\nwait 1000\nscreenshot screen.ppm\nwait %s\nquit\n' "$FRAME_MS" "$TAIL_MS" > "$dir/script.txt"
  else
    printf 'wait %s\nquit\n' "$RUN_MS" > "$dir/script.txt"
  fi
  (cd "$dir" && env $(panel_env "$variant") OP1EMU_OTP_FAKE_KEY=1 OP1EMU_PANEL_ANSWER="$answer" \
    OP1EMU_PIN_TRACE=pins.trace OP1EMU_TWI_TRACE=twi.trace \
    OP1EMU_MMR_TRACE=mmr.trace \
    "$EMU" "$RUN/nand-after.img" --nand-snapshot --headless --deterministic --input-script script.txt \
    > run.log 2>&1) || true
  echo -n "boot, panel $name: "
  if [[ "$expect" == none ]]; then
    python3 -I "$ROOT/tools/panel_script.py" none "$dir/pins.trace" "$dir/twi.trace" || fail "panel $name"
  else
    panel_verify "$variant" "$REF${variant:+-$variant}" "$dir" || fail "panel $name"
  fi
  checks+=("panel-$name=ok")
  if [[ -z "$expect" && ( "$variant" == a || "$variant" == samsung ) ]]; then
    [[ -s "$dir/screen.ppm" ]] || fail "panel $name: no complete frame"
    command -v sips >/dev/null && sips -s format png "$dir/screen.ppm" --out "$dir/screen.png" >/dev/null
    checks+=("frame-$name=ok")
  fi
done

[[ -n "$CONFIRMED" ]] && checks+=("confirmed-$CONFIRMED=ok")

# 6. The record.
python3 -I "$ROOT/tools/emu_gate.py" record "$PKG" "$RUN" "${checks[@]}"
# The NAND images (about 1 GB a run) once the record is written: the verdict is in the record, the traces and
# screens stay. 308 runs had filled the disk (2026-12-01).
rm -f "$RUN"/nand-before.img "$RUN"/nand-after.img "$RUN"/install/nand.img
echo "gate passed; run: ${RUN#"$ROOT"/}"
