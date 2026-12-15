// Fabric (modules/fabric/screen.c, ported): a loom weaving a cloth out of what is played, at the module's initial
// settings (the plain weave, tightness and spread 6554, width 16384). It weaves only while it sounds, faster as it is
// louder; each row as bright as it was loud when woven; the threads on their way in swing with the sound; the cloth
// folds onto a pile that sinks as it grows. Lengths in the module's JIM_SUB units (1/16 pixel), drawn in pixels.
import { ART, box, f, hex, tint, type RGB } from "@/art/jim";
import type { Scene } from "@/home/splash/scene";

const SUB = 16, PX = (v: number) => v * SUB;
const FINE = 18, LINE = 22;
const ACROSS = 64, HIGH = 24, FELL = 50, FRONT = 94, FALL = FRONT + 7, HEAD = 24, HEAD_Z = HIGH + 14;
const PILE = 16, FOLD = 3, FOLDS = 4, FOLD_ROWS = 8, WARP_POINTS = 5, ROW = 4;
const OX = PX(140), OY = PX(43);
const TIGHT = 6554, SPREAD = 6554, WIDTH = 16384;
const N = 6 + ((TIGHT * 6) >> 15);
const SAG = ((32767 - TIGHT) * PX(3)) >> 15;
const GLOW = 60 + ((TIGHT * 130) >> 15), LINE_ALPHA = 140 + ((TIGHT * 116) >> 15);
const WARP_W = LINE - (((LINE - FINE) * TIGHT) >> 15);
const PLY = PX(3) / 2 + ((PX(2) * WIDTH) >> 15), PLY_ALPHA = 64 + ((SPREAD * 192) >> 15);
/** Rows a second at full level: woven += 4 + heard/256 a sample, Q16 pixels (fabric.c), heard at most 3584. */
const ROWS_AT = (level: number) => (44100 * (4 + 14 * level)) / 65536 / ROW;

const sinT = (turns: number) => Math.sin(2 * Math.PI * turns);
const at = (x: number, y: number, z: number): [number, number] => [(OX + x - y) / SUB, (OY + (x + y) / 2 - z) / SUB];
const pt = (p: [number, number]) => `${f(p[0])} ${f(p[1])}`;
const stroke = (d: string, width: number, colour: RGB, alpha = 256, round = true) =>
  `<path d="${d}" fill="none" stroke="${hex(colour)}" stroke-width="${f(width / SUB)}"` +
  `${alpha < 256 ? ` stroke-opacity="${f(alpha / 256)}"` : ""}${round ? ` stroke-linejoin="round" stroke-linecap="round"` : ""}/>`;
const quad = (ps: Array<[number, number]>, fill: string) => `<path d="M${ps.map(pt).join("L")}Z" fill="${fill}"/>`;

/** jim_iso_draw_box in the module's units: faces, then the outline in the colour. */
function part(x: number, y: number, z: number, lx: number, ly: number, h: number, colour: RGB, glow: number, width: number, alpha: number) {
  const b = box(x / SUB, y / SUB, z / SUB, lx / SUB, ly / SUB, h / SUB, colour, glow, OX / SUB, OY / SUB);
  return b.faces.map((q) => `<path d="${q.d}" fill="${q.fill}"/>`).join("") + stroke(b.lines, width, colour, alpha);
}
const frame = (x: number, y: number, z: number, lx: number, ly: number, h: number) =>
  part(x, y, z, lx, ly, h, ART.white, GLOW, LINE, LINE_ALPHA);

/** The plain weave: the weft over warp thread i in row j. */
const weftOver = (i: number, j: number) => ((i + j) & 1) === 1;
const lifted = (r: number, i: number) => !weftOver(i, r & 31);
const across = (i: number) => ((2 * i + 1) * PX(ACROSS)) / (2 * N);

const LEGS = [[0, -4], [FRONT + 2, -4], [0, ACROSS], [FRONT + 2, ACROSS]];
// The parts that never move: the frame's far parts, and the near ones drawn later.
const FAR = LEGS.slice(0, 3).map(([x, y]) => frame(PX(x), PX(y), 0, PX(4), PX(4), PX(HIGH - 4))).join("") +
  frame(-PX(6), -PX(4), PX(HIGH - 6), PX(6), PX(ACROSS + 8), PX(7)) +
  frame(0, -PX(4), PX(HIGH - 4), PX(FRONT), PX(4), PX(4)) +
  frame(PX(HEAD - 2), -PX(4), PX(HIGH), PX(4), PX(4), PX(HEAD_Z - HIGH));
const FRONT_PARTS = frame(PX(LEGS[3][0]), PX(LEGS[3][1]), 0, PX(4), PX(4), PX(HIGH - 4)) +
  frame(PX(FRONT), -PX(4), PX(HIGH - 6), PX(6), PX(ACROSS + 8), PX(7));
const CLOTH = (() => {
  const top = PX(HIGH) + PX(1), low = PX(FOLDS * FOLD);
  const a = at(PX(FELL), 0, top), b = at(PX(FALL), 0, top), d = at(PX(FALL), PX(ACROSS), top), e = at(PX(FELL), PX(ACROSS), top);
  const bl = at(PX(FALL), 0, low), dl = at(PX(FALL), PX(ACROSS), low);
  return quad([a, b, d, e], tint(ART.blue, 56)) + quad([b, d, dl, bl], tint(ART.blue, 30)) +
    stroke(`M${pt(a)}L${pt(b)}L${pt(bl)}M${pt(e)}L${pt(d)}L${pt(dl)}M${pt(b)}L${pt(d)}`, FINE, ART.blue, 200);
})();
const NEAR = frame(0, PX(ACROSS), PX(HIGH - 4), PX(FRONT), PX(4), PX(4)) +
  frame(PX(HEAD - 2), PX(ACROSS), PX(HIGH), PX(4), PX(4), PX(HEAD_Z - HIGH)) +
  frame(PX(HEAD - 6), -PX(4), PX(HEAD_Z), PX(12), PX(ACROSS + 8), PX(7));

export const fabric: Scene = {
  id: "fabric", crumb: "SYNTH / FABRIC", label: "A loom weaving a cloth out of what is played", records: true,
  create() {
    let woven = 0;  // rows woven, fractional
    let clock = 0;  // seconds heard: the threads' motion
    const rowLoud = new Map<number, number>(); // row: how loud it was woven, 0..255
    return {
      render(env) {
        woven += env.dt * ROWS_AT(env.level) * (env.level > 0.01 ? 1 : 0);
        clock += env.dt * (env.level > 0.01 ? 1 : 0);
        const row = Math.floor(woven);
        const through = Math.floor((woven - row) * PX(ROW)); // 0..63
        if (env.level > 0.01) rowLoud.set(row, Math.max(rowLoud.get(row) ?? 0, Math.round(env.level * 255)));
        const open = sinT(through / PX(ROW) / 2);
        const loud = Math.round(Math.min(256, env.level * 256));

        const warpPoint = (i: number, k: number, ply: number, amp: number, now: number) => {
          const along = Math.trunc((k * FELL) / (WARP_POINTS - 1));
          const bow = sinT(k / (WARP_POINTS - 1) / 2);
          const shed = along <= HEAD ? along / HEAD : (FELL - along) / (FELL - HEAD);
          const lift = (lifted(row, i) ? PX(5) : -PX(3)) * open;
          let z = PX(HIGH) + PX(1) + lift * shed - SAG * bow;
          if (amp) z += amp * sinT((k * (1 + (i % 3))) / (WARP_POINTS - 1) / 2) * Math.sin(now);
          return at(PX(along), across(i) + ply, z);
        };
        const warp = (ply: number, width: number, colour: RGB, alpha: number) => {
          let d = "";
          for (let i = 0; i < N; i++) {
            // The plain weave's harmonics: a saw's, so every thread swings alike, at most 3 px as loud as it sounds.
            const amp = (PX(3) * loud) / 256;
            const now = 2 * Math.PI * (clock * (5 + (i % 5) * 2) / 2 + i * 0.1836);
            for (let k = 0; k < WARP_POINTS; k++) d += (k ? "L" : "M") + pt(warpPoint(i, k, ply, amp, now));
            if (!ply) d += "L" + pt(at(PX(FALL), across(i), PX(HIGH) + PX(1)));
          }
          return stroke(d, width, colour, alpha);
        };

        let out = FAR + warp(PLY, FINE, ART.orange, PLY_ALPHA) + FRONT_PARTS + CLOTH + warp(0, WARP_W, ART.blue, 256);

        // The rows of cloth, each broken where the warp passes over it, as bright as it was loud.
        const length = PX(FALL - FELL) + PX(HIGH + 1 - FOLDS * FOLD), half = PX(ACROSS) / (2 * N), flat = PX(FALL - FELL);
        const clothAt = (far: number, y: number) =>
          far <= flat ? at(PX(FELL) + far, y, PX(HIGH) + PX(1)) : at(PX(FALL), y, PX(HIGH) + PX(1) - (far - flat));
        for (let j = 0; through + j * PX(ROW) < length; j++) {
          const r = row - j, far = through + j * PX(ROW), l = rowLoud.get(r) ?? 0;
          if (!l) continue;
          let d = "", on = false;
          for (let i = 0; i <= N; i++) {
            const over = i < N && !lifted(r, i);
            if (over && !on) d += "M" + pt(clothAt(far, across(i) - half));
            else if (!over && on) d += "L" + pt(clothAt(far, across(i - 1) + half));
            on = over;
          }
          out += stroke(d, LINE, ART.green, 96 + ((l * 160) >> 8));
        }

        // The cords from the head down to the warp.
        let cords = "";
        for (let i = 0; i < N; i++) {
          cords += "M" + pt(at(PX(HEAD), across(i), PX(HEAD_Z))) + "L" + pt(warpPoint(i, Math.trunc((HEAD * (WARP_POINTS - 1)) / FELL), 0, 0, 0));
        }
        out += stroke(cords, 14, ART.blue, 110);

        // The shuttle, across and back a row each way, the weft behind it.
        const went = (through * PX(ACROSS - 8)) / PX(ROW);
        const y = PX(4) + (row & 1 ? PX(ACROSS - 8) - went : went);
        out += stroke("M" + pt(at(PX(FELL), row & 1 ? PX(ACROSS) : 0, PX(HIGH) + PX(1))) + "L" + pt(at(PX(FELL - 5), y, PX(HIGH) + PX(2))), FINE, ART.green);
        out += part(PX(FELL - 7), y - PX(4), PX(HIGH) + PX(1), PX(4), PX(8), PX(2), ART.green, 170, FINE, 256);

        // The near rail, the head, and the card: a hole for each thread this row lifts, the next row's behind.
        out += NEAR;
        let holes = "";
        for (let rw = 0; rw < 2; rw++) {
          for (let i = 0; i < N; i++) {
            if (rw ? !weftOver(i, (row + 1) & 31) : lifted(row, i)) {
              const [x, yy] = at(PX(HEAD + 3 - 6 * rw), across(i), PX(HEAD_Z + 7));
              holes += `M${f(x - 0.25)} ${f(yy)}L${f(x + 0.25)} ${f(yy)}`;
            }
          }
        }
        out += stroke(holes, 30, ART.blue, 256);

        // The pile: a fold laid while FOLD_ROWS rows are woven, and the pile sinking a fold meanwhile.
        const cycle = PX(FOLD_ROWS * ROW), w = row * PX(ROW) + through;
        const fo = w % cycle, back = Math.floor(w / cycle) & 1, sunk = (PX(FOLD) * fo) / cycle;
        for (let k = 0; k <= FOLDS; k++) {
          let x = PX(FALL), z = k * PX(FOLD) - sunk, lx = PX(PILE), h = PX(FOLD);
          const fy = PX(2), ly = PX(ACROSS - 4);
          if (k === 0) { z = 0; h = PX(FOLD) - sunk; }
          else if (k === FOLDS) { lx = (PX(PILE) * fo) / cycle; x = back ? PX(FALL + PILE) - lx : PX(FALL); }
          if (h < PX(1) / 2 || lx < PX(1)) continue;
          out += part(x, fy, z, lx, ly, h, ART.blue, 84, FINE, 256);
          out += stroke("M" + pt(at(x, fy + ly, z + h / 2)) + "L" + pt(at(x + lx, fy + ly, z + h / 2)), FINE, ART.green, 200);
        }
        return out;
      },
    };
  },
};
