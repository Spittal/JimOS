# Shared by scripts/emu-panel-check.sh and scripts/emu-gate.sh (sourced, not run).
# Emulator only: NAND images are local files.
#
#   panel_reference <dir> <variant>   TE-BOOT booted to its menu with the pin and TWI traces
#                                     (op1emu patches 0001, 0005, 0006), once per variant
#   panel_verify <variant> <ref dir> <run dir>
#                                     tools/panel_script.py: compare for the variant the driver
#                                     identifies and plays (a), prefix for the others (default,
#                                     b, c2): it stops at the probe and sends no frame (E19);
#                                     for a, also the timer, PPI and DMA values (patch 0010)
# Needs ROOT, EMU and TEBOOT set by the caller.

panel_reference() {
  local dir="$1" variant="$2"
  [[ -s "$dir/pins.trace" && -s "$dir/twi.trace" && -s "$dir/mmr.trace" ]] && return
  echo "reference: TE-BOOT, panel ${variant:-default}, traced"
  rm -rf "$dir"
  mkdir -p "$dir/gui"
  ln -s "$ROOT/.cache/op1emu/gui/ui.json" "$dir/gui/ui.json"
  printf 'wait-frames 1 300000\nwait 8000\nscreenshot menu.ppm\nquit\n' > "$dir/script.txt"
  (cd "$dir" && OP1EMU_PANEL="$variant" OP1EMU_PIN_TRACE=pins.trace OP1EMU_TWI_TRACE=twi.trace \
    OP1EMU_MMR_TRACE=mmr.trace "$EMU" erased.nand \
    "$TEBOOT" --te-boot --nand-snapshot --headless --deterministic --input-script script.txt > run.log 2>&1) || true
}

panel_verify() {
  local variant="$1" ref="$2" run="$3" check=prefix
  [[ "$variant" == a ]] && check=compare
  python3 -I "$ROOT/tools/panel_script.py" "$check" "$ref/pins.trace" "$ref/twi.trace" \
    "$run/pins.trace" "$run/twi.trace" || return 1
  # A panel it streams to: the timers, PPI and DMA as TE-BOOT sets them (op1emu does not model their effect).
  if [[ "$check" == compare ]]; then
    python3 -I "$ROOT/tools/panel_script.py" display "$ref/mmr.trace" "$run/mmr.trace"
  fi
}
