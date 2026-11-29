"""Inline SVG diagrams for the OP-1 / Opus report. Content mirrors claims in the markdown report."""

B = "#698EFF"   # blue encoder
G = "#00ED95"   # green encoder
W = "#FFFFFF"   # white encoder
O = "#FF423F"   # orange encoder
DIM = "#7C7990"
PANEL = "#16161e"
LINE = "#2c2c3a"
TXT = "#e6e4ee"

FONT = "font-family=\"ui-monospace,SFMono-Regular,Menlo,Consolas,monospace\""


def _t(x, y, s, size=12, fill=TXT, anchor="start", weight="normal", extra=""):
    return (f'<text x="{x}" y="{y}" font-size="{size}" fill="{fill}" text-anchor="{anchor}" '
            f'font-weight="{weight}" {FONT} {extra}>{s}</text>')


def _box(x, y, w, h, stroke, fill=PANEL, rx=6, dash=False):
    d = ' stroke-dasharray="5,4"' if dash else ""
    return (f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}" fill="{fill}" '
            f'stroke="{stroke}" stroke-width="1.5"{d}/>')


def _arrow(x1, y1, x2, y2, color=DIM):
    return (f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{color}" stroke-width="1.5" '
            f'marker-end="url(#ah)"/>')


DEFS = (f'<defs><marker id="ah" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" '
        f'orient="auto-start-reverse"><path d="M0,0 L10,5 L0,10 z" fill="{DIM}"/></marker>'
        f'<pattern id="hatch" width="8" height="8" patternUnits="userSpaceOnUse" patternTransform="rotate(45)">'
        f'<line x1="0" y1="0" x2="0" y2="8" stroke="{O}" stroke-width="2" opacity="0.45"/></pattern></defs>')


def figure(svg, caption):
    return f'<figure class="diagram">{svg}<figcaption>{caption}</figcaption></figure>'


def bootchain():
    p = [f'<svg viewBox="0 0 920 430" role="img" aria-label="op1 container and Opus install chain">', DEFS]
    p.append(_t(20, 26, "op1_246.op1 — 13,039,128 bytes (SHA-256 c5315218…13a9)", 13, W, weight="bold"))
    # container strip
    p.append(_box(20, 40, 110, 46, O))
    p.append(_t(75, 60, "CRC-32", 12, O, "middle"))
    p.append(_t(75, 76, "4 B, LE", 11, DIM, "middle"))
    p.append(_box(134, 40, 300, 46, B))
    p.append(_t(284, 60, "LZMA \"alone\" stream", 12, B, "middle"))
    p.append(_t(284, 76, "props 0x5D (lc3 lp0 pb2), dict 8 MiB", 11, DIM, "middle"))
    p.append(_arrow(438, 63, 470, 63))
    p.append(_box(474, 40, 426, 46, G))
    p.append(_t(687, 60, "old-GNU ustar tar — 26,368,000 B, 107 files", 12, G, "middle"))
    p.append(_t(687, 76, "CRC only: no signature on the container", 11, DIM, "middle"))
    # tar members
    members = [("OP1_vdk.ldr", "2,171,624 B", W), ("te-boot.ldr", "261,604 B", O),
               ("content/*.db", "4 SQLite", G), ("display/*.svg", "61 SVG", B),
               ("audio/*.raw", "40 PCM", DIM)]
    x = 474
    for name, sub, c in members:
        p.append(_box(x, 100, 82, 50, c, rx=4))
        p.append(_t(x + 41, 120, name, 9.5, c, "middle"))
        p.append(_t(x + 41, 138, sub, 9.5, DIM, "middle"))
        x += 86
    p.append(_t(20, 120, "OP1_vdk.ldr = 800 LDR blocks (16-byte headers, sign 0xAD).", 11, TXT))
    p.append(_t(20, 137, "45 CALLBACK|INDIRECT blocks → L1, XTEA-encrypted;", 11, TXT))
    p.append(_t(20, 154, "SDRAM code is plaintext → appendable + hookable.", 11, TXT))
    # install chain
    p.append(_t(20, 200, "Opus install and boot chain", 13, W, weight="bold"))
    steps = [("Browser patcher", "your stock 246,", "SHA-checked, local", B),
             ("op1_246_opus2.op1", "13,350,511 B (b5)", "vs published sum", B),
             ("TE-BOOT", "hold COM, press 1", "never modified", O),
             ("LDR + Opus core", "block @0x01E00000", "CALL sites hooked", G),
             ("Core loader", "reads mods/*.opmod", "→ opl_init(self)", W)]
    x = 20
    for i, (a, b, c, col) in enumerate(steps):
        p.append(_box(x, 214, 160, 80, col))
        p.append(_t(x + 80, 238, a, 12, col, "middle", "bold"))
        p.append(_t(x + 80, 258, b, 10, TXT, "middle"))
        p.append(_t(x + 80, 276, c, 10, DIM, "middle"))
        if i < len(steps) - 1:
            p.append(_arrow(x + 162, 254, x + 178, 254))
        x += 180
    p.append(_box(20, 318, 880, 92, DIM, fill="#101016", dash=True))
    p.append(_t(36, 342, "Recovery: te-boot is untouched, so the path back is always \"hold COM, reflash\".", 11.5, TXT))
    p.append(_t(36, 362, "Hold Stop at power-on = no plugins. A crashed plugin is skipped next start (unless developer mode).", 11.5, TXT))
    p.append(_t(36, 382, "Leaving: Opus menu → system → cleaner (\"ready for stock\") → flash TE's op1_246.op1.", 11.5, TXT))
    p.append(_t(36, 400, "te-boot options 7 and 8 erase sounds and tape.", 11.5, O))
    p.append('</svg>')
    return figure("".join(p), "The .op1 container (verified byte-for-byte on build 246) and the Opus install chain (documented behaviour).")


def memmap():
    rows = [
        ("0x01000000 – 0x01AA7078", "TE code + data (constants, ~1.67 MB of program code)", W, 1.0),
        ("0x01AA7078 – 0x01DFFF34", "TE BSS / heap / stacks (zero-filled ≠ free)", DIM, 1.0),
        ("0x01E00000 – 0x01F00000", "Opus core window (beta 1: 190,052-byte block) + plugins' near pool", G, 1.0),
        ("0x01F00000 – 0x01FFFFFF", "menu page cache, colour tables, core buffers (registry, beta 1)", G, 0.6),
        ("0x02000000", "153,600-byte region: display framebuffer (RGB565, 512-byte rows)", B, 1.0),
        ("0x02C00000 – 0x02FFE000", "Opus far pool (shares bandwidth with display DMA)", O, 1.0),
        ("0x02FFE000 – 0x03000000", "Opus crash record (\"OPCR\")", O, 0.6),
        ("0xFF800000 / 0xFF900000", "L1 data banks A/B — Opus \"fast\" ≈25 KB for all plugins", G, 1.0),
        ("0xFFA00000 – 0xFFA0BFB4", "L1 instruction SRAM: 49,076 B hot TE code (encrypted at rest)", W, 1.0),
    ]
    h = 40 + len(rows) * 40 + 30
    p = [f'<svg viewBox="0 0 920 {h}" role="img" aria-label="memory map">', DEFS]
    p.append(_t(20, 24, "Flat physical address space, no MMU (not to scale; addresses are build-246 specific)", 12.5, W, weight="bold"))
    y = 40
    for addr, desc, col, op in rows:
        p.append(f'<rect x="20" y="{y}" width="8" height="32" fill="{col}" opacity="{op}"/>')
        p.append(_box(34, y, 866, 32, LINE, rx=3))
        p.append(_t(46, y + 21, addr, 12, col))
        p.append(_t(300, y + 21, desc, 12, TXT))
        y += 40
    p.append(_t(20, y + 14, "Sources: LDR load addresses, crashlog.py, op1-sdk internals, op1-mod-registry (beta 1, dated).", 10.5, DIM))
    p.append('</svg>')
    return figure("".join(p), "Where things live. Opus also shrinks TE's heap 0 to end at 0x00E00000 to make room.")


def lifecycle():
    p = ['<svg viewBox="0 0 920 470" role="img" aria-label="plugin lifecycle and thread contexts">', DEFS]
    p.append(_t(20, 24, "Load sequence (OP_Main, at every boot)", 13, W, weight="bold"))
    steps = [("Read mods/*.opmod", "file-name order;", "checked before code runs", W),
             ("Per plugin, libraries first", "copy image, relocate,", "resolve imports", B),
             ("Check places", "expected bytes present,", "not taken", B),
             ("opl_self + settings", "id, folder, slot;", "settings read before init", B),
             ("opl_init(self)", "register handlers;", "0 = start, <0 = refuse", G),
             ("Install places", "interrupts off,", "caches flushed", G),
             ("OS loads sounds", "audio starts", "", O),
             ("Running", "never unloaded;", "changes apply next start", W)]
    y = 40
    for i, (a, b, c, col) in enumerate(steps):
        p.append(_box(20, y, 300, 44, col))
        p.append(_t(32, y + 18, a, 12, col, weight="bold"))
        p.append(_t(32, y + 35, (b + " " + c).strip(), 10.5, TXT))
        if i < len(steps) - 1:
            p.append(_arrow(170, y + 45, 170, y + 52))
        y += 52
    # contexts
    p.append(_t(360, 24, "Five execution contexts for callbacks", 13, W, weight="bold"))
    ctx = [("main · OP_Main", "opl_init, main_pass, save_pass, tape_write, journals, drive", "files OK; nothing long-waiting", W),
           ("key · KeyHandler", "on_key/knob, filters, key_timer, settings, turn/key, page_*", "state + files; keep short", B),
           ("display · Gfx thread", "opus_on_draw, frames, panel, page/view, screen_draw", "drawing only; NO files", G),
           ("sequencer thread", "opus_on_block (once/block, ~689 Hz), seq tick", "short work in step with audio", W),
           ("audio IRQ · IVG11", "pre/post_fx, post_master, line_input, fx mono/stereo,", "engine render/block, LFO tick/apply", O)]
    y = 40
    for a, b, c, col in ctx:
        p.append(_box(360, y, 540, 66, col))
        p.append(_t(374, y + 20, a, 12.5, col, weight="bold"))
        p.append(_t(374, y + 39, b, 10.5, TXT))
        p.append(_t(374, y + 56, c, 10.5, DIM))
        y += 76
    p.append(_box(360, y, 540, 44, O, fill="#1d1012", dash=True))
    p.append(_t(374, y + 18, "Audio rules: never wait, allocate, touch files, draw or log in a loop.", 10.5, O))
    p.append(_t(374, y + 34, "note_on/release: key thread (IRQ pre-empts it); retrigger in IRQ.", 10.5, TXT))
    p.append('</svg>')
    return figure("".join(p), "Plugin lifecycle and the thread contexts each callback runs on (documented behaviour of the closed core).")


def audio():
    p = ['<svg viewBox="0 0 920 600" role="img" aria-label="audio signal path and block budget">', DEFS]
    p.append(_t(20, 24, "Signal path and plugin tap points (stage order partly inferred)", 13, W, weight="bold"))
    # synth row
    p.append(_box(20, 44, 150, 62, B))
    p.append(_t(95, 66, "engine render", 12, B, "middle", "bold"))
    p.append(_t(95, 83, "×6 voices, 128 smp", 10.5, TXT, "middle"))
    p.append(_t(95, 98, "@ 88.2 kHz, int16", 10.5, DIM, "middle"))
    p.append(_arrow(172, 75, 190, 75))
    p.append(_box(192, 44, 140, 62, DIM))
    p.append(_t(262, 66, "OS per voice", 12, W, "middle", "bold"))
    p.append(_t(262, 83, "envelope (T2),", 10.5, TXT, "middle"))
    p.append(_t(262, 98, "velocity, mix", 10.5, TXT, "middle"))
    p.append(_arrow(334, 75, 352, 75))
    p.append(_box(354, 44, 130, 62, B))
    p.append(_t(419, 66, "engine block()", 12, B, "middle", "bold"))
    p.append(_t(419, 83, "voices' sum", 10.5, TXT, "middle"))
    p.append(_t(419, 98, "64 @ 44.1 kHz", 10.5, DIM, "middle"))
    p.append(_arrow(486, 75, 504, 75))
    p.append(_box(506, 44, 110, 62, G, dash=True))
    p.append(_t(561, 66, "pre_fx tap", 12, G, "middle", "bold"))
    p.append(_t(561, 83, "synth only", 10.5, TXT, "middle"))
    p.append(_t(561, 98, "(at present)", 10.5, DIM, "middle"))
    p.append(_arrow(618, 75, 636, 75))
    p.append(_box(638, 44, 130, 62, G))
    p.append(_t(703, 66, "synth insert FX", 12, G, "middle", "bold"))
    p.append(_t(703, 83, "mono, 64 in place", 10.5, TXT, "middle"))
    p.append(_t(703, 98, "8 short params", 10.5, DIM, "middle"))
    p.append(_arrow(770, 75, 788, 75))
    p.append(_box(790, 44, 110, 62, G, dash=True))
    p.append(_t(845, 66, "post_fx(0)", 12, G, "middle", "bold"))
    p.append(_t(845, 83, "mono tap", 10.5, TXT, "middle"))
    # drum row
    p.append(_box(20, 124, 150, 50, B))
    p.append(_t(95, 145, "drum engine", 12, B, "middle", "bold"))
    p.append(_t(95, 162, "×12 voices, note_key", 10.5, TXT, "middle"))
    p.append(_arrow(172, 149, 636, 149))
    p.append(_box(638, 124, 130, 50, G))
    p.append(_t(703, 145, "drum insert FX", 12, G, "middle", "bold"))
    p.append(_t(703, 162, "mono", 10.5, TXT, "middle"))
    p.append(_arrow(770, 149, 788, 149))
    p.append(_box(790, 124, 110, 50, G, dash=True))
    p.append(_t(845, 145, "post_fx(1)", 12, G, "middle", "bold"))
    p.append(_t(845, 162, "(2 = other)", 10.5, DIM, "middle"))
    # line in
    p.append(_box(20, 192, 150, 50, W))
    p.append(_t(95, 213, "codec line in", 12, W, "middle", "bold"))
    p.append(_t(95, 230, "SPORT0 I²S", 10.5, DIM, "middle"))
    p.append(_arrow(172, 217, 190, 217))
    p.append(_box(192, 192, 292, 50, G, dash=True))
    p.append(_t(338, 213, "opus_on_line_input", 12, G, "middle", "bold"))
    p.append(_t(338, 230, "64 frames, 24-bit in 32, before L+R sum", 10, TXT, "middle"))
    # master
    p.append(f'<line x1="845" y1="176" x2="845" y2="290" stroke="{DIM}" stroke-width="1.5"/>')
    p.append(_box(330, 262, 140, 56, DIM))
    p.append(_t(400, 285, "mix (tape, etc.)", 12, W, "middle", "bold"))
    p.append(_t(400, 302, "OS-owned", 10.5, DIM, "middle"))
    p.append(_arrow(845, 290, 472, 290))
    p.append(_box(160, 262, 150, 56, O))
    p.append(_t(235, 284, "master FX", 12, O, "middle", "bold"))
    p.append(_t(235, 302, "stereo l / r × 64", 10.5, TXT, "middle"))
    p.append(_arrow(328, 290, 312, 290))
    p.append(_box(20, 262, 120, 56, O, dash=True))
    p.append(_t(80, 284, "post_master", 12, O, "middle", "bold"))
    p.append(_t(80, 302, "→ codec out", 10.5, DIM, "middle"))
    p.append(_arrow(158, 290, 142, 290))
    # budget
    p.append(_t(20, 356, "One block = 64 samples = 1.45 ms = 580,525 cycles, shared by OS + core + all plugins", 13, W, weight="bold"))
    X0, WID = 230, 640
    p.append(f'<rect x="{X0}" y="368" width="{WID}" height="10" fill="{LINE}"/>')
    for frac, lab in ((0, "0"), (0.25, "25%"), (0.5, "50%"), (0.75, "75%"), (1.0, "100%")):
        xx = X0 + WID * frac
        p.append(f'<line x1="{xx}" y1="366" x2="{xx}" y2="380" stroke="{DIM}"/>')
        p.append(_t(xx, 394, lab, 10, DIM, "middle"))
    bars = [("bitcrush 8,709", 0.015, G), ("unmeasured default 58,052", 0.10, DIM),
            ("outatime 95,365", 0.164, B), ("SIM 113,165", 0.195, B), ("plate 137,457", 0.237, G),
            ("stock engine playing", 0.275, W), ("heaviest test patch (peak)", 0.83, O)]
    y = 408
    for lab, frac, col in bars:
        p.append(_t(222, y + 10, lab, 10.5, TXT, "end"))
        p.append(f'<rect x="{X0}" y="{y}" width="{WID * frac:.1f}" height="12" rx="2" fill="{col}" opacity="0.85"/>')
        y += 19
    p.append(_t(20, y + 12, "Enforcement: ~50 late blocks in ~2 s → heaviest plugin switched off until next start; one block over budget alone → off at once.", 10.5, O))
    p.append(_t(20, y + 28, "Stock engine figure: op1-sdk (25–30% for most engines). Plugin figures: cpu.txt / oplug1 (emulator-measured).", 10, DIM))
    p.append('</svg>')
    return figure("".join(p), "Where plugin code sits in the audio path, and what typical plugins cost against the block deadline.")


def display():
    S = 1.5
    ox, oy = 30, 50
    p = ['<svg viewBox="0 0 920 430" role="img" aria-label="display coordinate space and layers">', DEFS]
    p.append(_t(20, 24, "Plugin canvas: 320 × 160 units, origin top-left, y down", 13, W, weight="bold"))
    p.append(f'<rect x="{ox}" y="{oy}" width="{320*S}" height="{160*S}" fill="#050507" stroke="{DIM}" stroke-width="1.5"/>')
    # visible band
    p.append(f'<rect x="{ox}" y="{oy+2*S}" width="{320*S}" height="{144*S}" fill="{B}" opacity="0.10"/>')
    p.append(f'<rect x="{ox}" y="{oy+146*S}" width="{320*S}" height="{14*S}" fill="url(#hatch)"/>')
    p.append(f'<line x1="{ox}" y1="{oy+2*S}" x2="{ox+320*S}" y2="{oy+2*S}" stroke="{G}" stroke-dasharray="4,3"/>')
    p.append(f'<line x1="{ox}" y1="{oy+146*S}" x2="{ox+320*S}" y2="{oy+146*S}" stroke="{G}" stroke-dasharray="4,3"/>')
    p.append(_t(ox + 6, oy + 2 * S + 14, "y = 2", 11, G))
    p.append(_t(ox + 6, oy + 146 * S - 6, "y = 146 — last visible row", 11, G))
    p.append(_t(ox + 160 * S, oy + 155 * S, "hidden behind the OP-1's window", 10.5, O, "middle"))
    p.append(_t(ox + 160 * S, oy + 80 * S - 8, "visible area", 13, W, "middle", "bold"))
    p.append(_t(ox + 160 * S, oy + 80 * S + 10, "fills/frames/bars clipped here since beta 5;", 10.5, TXT, "middle"))
    p.append(_t(ox + 160 * S, oy + 80 * S + 26, "text, lines and paths are yours to keep inside", 10.5, TXT, "middle"))
    # effect view corners
    p.append(_t(ox + 10, oy + 30, "blue", 11, B))
    p.append(_t(ox + 10, oy + 130 * S, "green", 11, G))
    p.append(_t(ox + 320 * S - 10, oy + 30, "white", 11, W, "end"))
    p.append(_t(ox + 320 * S - 10, oy + 130 * S, "orange", 11, O, "end"))
    p.append(_t(ox, oy - 8, "(0,0)", 10, DIM))
    p.append(_t(ox + 320 * S, oy - 8, "x = 320", 10, DIM, "end"))
    p.append(_t(ox + 320 * S + 6, oy + 160 * S, "y = 160", 10, DIM))
    # panel notes
    p.append(_t(30, 356, "Core scales units to the panel: rev 2 376×188 · rev 1 400×200 · FE 320×160 (156 columns).", 11, TXT))
    p.append(_t(30, 374, "Raw buffer: RGB565, rows 512 bytes apart, stored rotated: pixel(x,y) = [256·(rows−1−x) + y].", 11, TXT))
    p.append(_t(30, 392, "~35 ms period (28.5 fps); still screen → every 4th frame; frame over a period halves the rate.", 11, TXT))
    p.append(_t(30, 410, "Effect view corners: label/value pairs laid out in each encoder's colour.", 11, DIM))
    # layers
    lx = 560
    p.append(_t(lx, 50, "Draw layers (bottom → top)", 13, W, weight="bold"))
    layers = [("OVERLAY = 8", "above everything", O, False),
              ("POPUP = 6", "over the OS frame", W, False),
              ("OS popups", "stock", DIM, True),
              ("MARKS = 4", "over OS page, under OS popups", G, False),
              ("OS screen", "fw_render (stock SVG + AGG)", DIM, True),
              ("UNDER = 2", "on the just-cleared frame", B, False),
              ("cleared frame", "black", DIM, True)]
    y = 64
    for name, desc, col, stock in layers:
        p.append(_box(lx, y, 340, 30, col, fill="#101016" if stock else PANEL, rx=4, dash=stock))
        p.append(_t(lx + 12, y + 20, name, 12, col, weight="bold"))
        p.append(_t(lx + 328, y + 20, desc, 10.5, TXT if not stock else DIM, "end"))
        y += 36
    p.append(_t(lx, y + 10, "opus_on_draw(self, layer, fn) · display thread", 10.5, G))
    p.append('</svg>')
    return figure("".join(p), "The 320×160 unit canvas with the visible window (y 2–146) and the four Opus draw layers around the OS screen.")


ALL = {"bootchain": bootchain, "memmap": memmap, "lifecycle": lifecycle, "audio": audio, "display": display}
