// The install steps' drawings (the owner, 2026-12-14): the unit's line drawing (../splash/unit.ts) and the hand from
// Bricks (../splash/hand.ts), each step a short loop in SMIL so it plays without script. Every step's <svg> uses
// VIEW. Lengths are the unit drawing's millimetres; the screen's are its 320 x 160 pixels.
import { f, hex } from "../lib/jim";
import { SKIN, handPaths } from "../splash/hand";
import { keyCentre, keyRect, unitStill } from "../splash/unit";
import faceSvg from "../generated/face.svg?raw";

export const VIEW = "-4 -14 366 126";
const WHITE = "#ffffff", DIM = "#848284", INK = "0.32";
const COM: [number, number] = [16, 1], T1: [number, number] = [4, 2];

/** A loop: `dur` seconds, its parts timed by fractions of it. */
const loop = (dur: number) => ({
  /** An attribute stepping through values at the times given (fractions; the first 0). */
  steps: (attr: string, values: (string | number)[], times: number[]) =>
    `<animate attributeName="${attr}" values="${values.join(";")}" keyTimes="${times.join(";")}" calcMode="discrete" ` +
    `dur="${dur}s" repeatCount="indefinite"/>`,
  /** A translation easing between positions at the times given. */
  move: (values: [number, number][], times: number[]) =>
    `<animateTransform attributeName="transform" type="translate" values="${values.map(([x, y]) => `${f(x)} ${f(y)}`).join(";")}" ` +
    `keyTimes="${times.join(";")}" calcMode="spline" keySplines="${times.slice(1).map(() => "0.45 0 0.55 1").join(";")}" ` +
    `dur="${dur}s" repeatCount="indefinite"/>`,
});
type Loop = ReturnType<typeof loop>;

/** Text in the unit's font: `size` whole pixels a dot, (x, y) the top left. */
const text = (x: number, y: number, size: number, s: string, fill = WHITE) =>
  `<text x="${f(x)}" y="${f(y + 7 * size)}" font-family="JimOS 5x7" font-size="${8 * size}" fill="${fill}">${s}</text>`;

/** The unit's right side, at the bottom: the power switch (the USB socket just above it isn't drawn: the plug sits
 * flush in it). The switch is down for on, up for off. A step gives its switch as where it starts and when it changes,
 * `[fraction, on]` each. */
const KNOB_ON = 87, KNOB_OFF = 81;
type Switching = { on: boolean; changes: [number, boolean][] };
const knobY = (on: boolean) => (on ? KNOB_ON : KNOB_OFF);
const side = (l: Loop | null = null, sw: Switching = { on: true, changes: [] }) =>
  `<rect x="282" y="80" width="2.6" height="14" rx="1" fill="none" stroke="${WHITE}" stroke-width="${INK}"/>` +
  `<rect x="282.4" y="${knobY(sw.on)}" width="1.8" height="6" rx="0.6" fill="${WHITE}">` +
  (l && sw.changes.length ? l.steps("y", [sw.on, ...sw.changes.map(([, on]) => on)].map(knobY), [0, ...sw.changes.map(([t]) => t)]) : "") +
  `</rect>`;

/** A mini-USB plug, in: a square-shouldered housing with grip ridges, flush against the unit's side. */
const CABLE = `<g fill="none" stroke="${WHITE}" stroke-width="0.5" stroke-linejoin="round" stroke-linecap="round">` +
  `<rect x="282" y="66" width="12" height="9" rx="0.4"/>` +
  `<path d="M287.4 67.2v6.6M289.4 67.2v6.6M291.4 67.2v6.6" stroke-width="0.3"/><path d="M294 69.4h2.4v2.2h-2.4"/>` +
  `<path d="M296.4 70.5C316 70.5 326 86 364 90"/></g>`;

/** A key lit while held: its fill over the drawing, stepped by `glow`. */
const lit = ([c, r]: [number, number], glow: string) =>
  `<rect ${keyRect(c, r)} fill="${WHITE}" fill-opacity="0">${glow}</rect>`;

/** The hand, its fingertip at (x, y), brought in and pressing by the animations given. As Bricks draws it the arm runs
 * up and to the right; `flip` mirrors it top to bottom, the arm running down and to the right. */
function hand([x, y]: [number, number], bring: string, press: string, flip = false) {
  const { outline, marks, fill } = handPaths(0, 0, 4);
  const line = `fill="none" stroke="${hex(SKIN)}" vector-effect="non-scaling-stroke" stroke-linecap="round" stroke-linejoin="round"`;
  return `<g transform="translate(${f(x)} ${f(y)})"><g>${bring}<g>${press}<g transform="scale(0.55 ${flip ? -0.55 : 0.55}) translate(27 8)">` +
    `<path d="${fill}" fill="#000"/><path d="${outline}" ${line} stroke-width="1.3"/><path d="${marks}" ${line} stroke-width="0.9" stroke-opacity="0.75"/>` +
    `</g></g></g></g>`;
}

/** The boot menu, as the unit shows it. */
const MENU = text(16, 22, 2, "1. UPLOAD FIRMWARE") + text(16, 50, 2, "SHIFT 2. MOTHERBOARD TEST", DIM);

/** The JimOS face on a screen or a desk, white, `w` wide with its top left at (x, y). */
const face = (x: number, y: number, w: number) =>
  faceSvg.replace(/<title>.*?<\/title>/, "").replace("<svg ", `<svg x="${f(x)}" y="${f(y)}" width="${f(w)}" height="${f((w * 36) / 33)}" color="${WHITE}" `);

/** Something shown only between fractions `from` and `to` of the loop. */
const during = (l: Loop, from: number, to: number, inner: string) =>
  `<g opacity="0">${l.steps("opacity", from ? [0, 1, 0] : [1, 0], from ? [0, from, to] : [0, to])}${inner}</g>`;

/** 1: the cable slides into the socket. */
export function plugIn() {
  const l = loop(4);
  return (unitStill() + side() + `<g>${l.move([[48, 0], [48, 0], [0, 0], [0, 0]], [0, 0.12, 0.42, 1])}${CABLE}</g>`);
}

/** 2: the unit is off; hold COM, switch it on: the boot menu comes up. The hands stay till the loop starts over. */
export function holdCom() {
  const l = loop(6);
  const sw: Switching = { on: false, changes: [[0.5, true]] };
  return (unitStill(during(l, 0.56, 1, MENU)) + side(l, sw) + CABLE +
    lit(COM, l.steps("fill-opacity", [0, 0.85], [0, 0.22])) +
    hand(keyCentre(...COM), l.move([[70, -50], [70, -50], [0, 0], [0, 0]], [0, 0.07, 0.19, 1]),
      l.move([[0, 0], [0, 0], [0.8, 0.8], [0.8, 0.8]], [0, 0.19, 0.22, 1])) +
    switchHand(l, 0.28, sw));
}

/** The second hand, from below: in at `from`, its fingertip on the switch's knob, moving it as `sw` says, then
 * staying. */
function switchHand(l: Loop, from: number, sw: Switching) {
  const dy = (on: boolean) => knobY(on) - KNOB_ON;
  const values: [number, number][] = [[0, dy(sw.on)]], times = [0];
  let was = sw.on;
  for (const [t, on] of sw.changes) {
    values.push([0, dy(was)], [0, dy(on)]);
    times.push(t - 0.03, t);
    was = on;
  }
  values.push([0, dy(was)]);
  times.push(1);
  return hand([285, KNOB_ON + 3], l.move([[30, 24], [30, 24], [0, 0], [0, 0]], [0, from, from + 0.1, 1]), l.move(values, times), true);
}

/** 3: press 1, "upload firmware". */
export function pressOne() {
  const l = loop(3.5);
  const chosen = `<rect x="12" y="18" width="232" height="22" fill="${WHITE}"/>` + text(16, 22, 2, "1. UPLOAD FIRMWARE", "#000");
  return (unitStill(MENU + during(l, 0.42, 1, chosen)) + side() + CABLE +
    lit(T1, l.steps("fill-opacity", [0, 0.85, 0], [0, 0.37, 0.52])) +
    hand(keyCentre(...T1), l.move([[30, -24], [30, -24], [0, 0], [0, 0]], [0, 0.06, 0.28, 1]),
      l.move([[0, 0], [0, 0], [0.8, 0.8], [0, 0], [0, 0]], [0, 0.33, 0.37, 0.52, 1])));
}

const INK_CRT = `fill="none" stroke="${WHITE}" stroke-width="0.6" stroke-linejoin="round"`;
const DISK = `<rect x="208" y="28" width="20" height="15" rx="1.5" ${INK_CRT}/><path d="M212 39h12" ${INK_CRT}/>`;
const DISK_LIT = `<rect x="208" y="28" width="20" height="15" rx="1.5" fill="${WHITE}"/>`;
const file = (x: number, y: number) => `<path d="M${x} ${y}h9l4 4v13h-13z M${x + 9} ${y}v4h4" ${INK_CRT}/>`;
const label = (x: number, y: number, s: string) =>
  `<text x="${x}" y="${y}" font-family="JimOS 5x7" font-size="4" fill="${WHITE}" text-anchor="middle">${s}</text>`;
const CURSOR = `<path d="M0 0v9l2.4-2.2 1.8 4 1.6-.7-1.8-3.9 3.3-.2z" fill="${WHITE}" stroke="#000" stroke-width="0.4"/>`;

/** The computer: an old CRT on a desk, `glass` on its screen (flickering, scanlined); the cursor at (cx, cy) moved
 * along `path` at `times`, the mouse and the hand on it moving with it and clicking by `clicks`; the JimOS face, as big
 * as the CRT, watching. */
function computer(l: Loop, glass: string, [cx, cy]: [number, number], path: [number, number][], times: number[], clicks: string) {
  let lines = "";
  for (let y = 8; y < 75; y += 1.6) lines += `M126 ${f(y)}h118`;
  return (`<path d="M-4 106H362" stroke="${WHITE}" stroke-width="${INK}" stroke-opacity="0.4"/>` +
    // The CRT: its case, its bezel, the glass, two knobs and a vent, on a stand.
    `<rect x="110" y="-8" width="150" height="104" rx="10" ${INK_CRT}/>` +
    `<rect x="120" y="2" width="130" height="78" rx="8" ${INK_CRT}/>` +
    `<rect x="126" y="7" width="118" height="68" rx="10" fill="#07100b"/>` +
    `<circle cx="238" cy="88" r="2.4" ${INK_CRT}/><circle cx="229" cy="88" r="2.4" ${INK_CRT}/>` +
    `<path d="M128 86h20M128 89h20M128 92h20" ${INK_CRT} stroke-opacity="0.6"/>` +
    `<path d="M152 96l-6 10h78l-6-10" ${INK_CRT}/>` +
    `<g><animate attributeName="opacity" values="1;0.9;1" dur="0.12s" repeatCount="indefinite"/>${glass}` +
    `<g>${l.move(path, times)}<g transform="translate(${cx} ${cy})">${CURSOR}</g></g>` +
    `<path d="${lines}" stroke="#000" stroke-width="0.5" stroke-opacity="0.35"/></g>` +
    // The mouse on the desk, and the hand on it.
    `<g>${l.move(path.map(([x, y]) => [x / 5, y / 8]), times)}` +
    `<path d="M282 106C282 95 302 95 302 106Z" fill="#000" stroke="${WHITE}" stroke-width="0.6"/><path d="M292 97v4" ${INK_CRT}/>` +
    hand([290, 98.5], "", clicks) + `</g>` +
    face(2, -8, 95));
}

/** 4: drag JimOS onto the unit's disk; the disk lights as it lands. */
export function dragOnto() {
  const l = loop(5);
  const times = [0, 0.15, 0.55, 1];
  const glass = file(142, 26) + label(148.5, 51, "JIMOS.OP1") + DISK + during(l, 0.55, 0.8, DISK_LIT) + label(218, 51, "OP-1") +
    `<g>${l.move([[0, 0], [0, 0], [66, 4], [66, 4]], times)}${during(l, 0.15, 0.56, `<g opacity="0.6">${file(142, 26)}</g>`)}</g>`;
  return computer(l, glass, [152, 36], [[0, 0], [0, 0], [66, 4], [66, 4]], times,
    l.move([[0, 0], [0, 0.8], [0, 0.8], [0, 0]], [0, 0.15, 0.55, 0.58]));
}

/** 5: eject the disk: up to its eject mark, a click, and it's gone. */
export function ejectDisk() {
  const l = loop(4);
  const eject = `<path d="M218 19l5 5h-10z M213 26h10" fill="${WHITE}" stroke="${WHITE}" stroke-width="0.6"/>`;
  const glass = file(142, 26) + label(148.5, 51, "JIMOS.OP1") +
    `<g>${l.steps("opacity", [1, 0], [0, 0.55])}${DISK}${label(218, 51, "OP-1")}${during(l, 0.18, 0.55, eject)}</g>`;
  return computer(l, glass, [218, 40], [[0, 0], [0, 0], [0, -15], [0, -15]], [0, 0.2, 0.4, 1],
    l.move([[0, 0], [0, 0], [0, 0.8], [0, 0]], [0, 0.45, 0.48, 0.55]));
}

/** 6: it says done; switch off and on: JimOS. */
export function restart() {
  const l = loop(5);
  const screen = during(l, 0, 0.35, text(16, 22, 2, "DONE!")) + during(l, 0.6, 1, face(116, 12, 88));
  const sw: Switching = { on: true, changes: [[0.35, false], [0.55, true]] };
  return (unitStill(screen) + side(l, sw) + CABLE + switchHand(l, 0.12, sw));
}
