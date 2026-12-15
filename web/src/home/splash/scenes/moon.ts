// Moon (modules/moon/moon.c's visual(), ported): a block of the moon seen from above at an angle, craters and a flag
// on it, and an astronaut for each head playing (the initial 2+3), running laps round the flag, with a faint green
// copy behind each for the echoes' echoes (feedback 0.46: one). Follows the sound passing through as the module does:
// each head hears the input its echo time later (time 372 ms, heads at two thirds and all of it), and its astronaut
// runs as its echoes sound, standing, dimmed, when they don't. The page's four parameter cards are left out; the
// picture is drawn at the module's size (its area 68 rows high) times two, the lines at the unit's widths.
import { box, f, hex } from "@/art/jim";
import { levelAt, type Scene } from "@/home/splash/scene";

const K = 2;
const H = 136 / K, X0 = -320 / K / 2, X1 = 320 / K / 2; // the picture's area, in the module's pixels
const SIDE = H - 21, MID = SIDE / 2, TRACK = MID - 5, OX = 0, OY = 15;
const MOON: [number, number, number] = [0x9a, 0x9a, 0x9a];
const WHITE = "#eeeeee", GREEN_FADED = "#13885c", STAR = "#595959";
const TIME = 0.05 * 20 ** (21800 / 32767);   // seconds
const HEADS = [1, 2];                          // 2+3: the heads at two thirds and all of the time
const RATIO = [1 / 3, 2 / 3, 1];
const THERE = Math.trunc(0.72 * 256);          // each head's gain, two playing
const ECHOES = 1;                              // feedback 0.46: (feedback_set >> 28)
const LOOP = 0.46 * 0.69;                      // the loop's gain, two heads
const LAP = 52920 / 44100;                     // a lap's seconds, plus four times the head's echo

const iso = (x: number, y: number, z: number): [number, number] => [OX + x - y, OY + (x + y) / 2 - z];
const w = (sub: number) => f(sub / 16 / K);    // a line's width at the unit's, inside the scale

// The stars (fixed, none behind the moon), the block and its craters.
const STARS: Array<[number, number]> = [[14, 40], [40, 150], [62, 70], [88, 200], [104, 24], [150, 12], [176, 110],
  [196, 30], [214, 170], [232, 60], [246, 130], [120, 90]];
const STILL = (() => {
  let out = "";
  for (const [sx, sy] of STARS) {
    const x = Math.round(X0 + (sx * (X1 - X0)) / 256), y = Math.round((sy * H) / 256);
    if (Math.abs(x - OX) / 2 + Math.abs(y - (OY + MID)) > MID + 16) out += `<rect x="${x}" y="${y}" width="1" height="1" fill="${STAR}"/>`;
  }
  const b = box(0, 0, -5, SIDE, SIDE, 5, MOON, 52, OX, OY);
  out += b.faces.map((q) => `<path d="${q.d}" fill="${q.fill}"/>`).join("") +
    `<path d="${b.lines}" fill="none" stroke="${b.stroke}" stroke-width="${w(26)}" stroke-linejoin="round"/>`;
  let d = "";
  for (const [cx, cy, r] of [[15, 22, 7], [44, 13, 5], [50, 46, 7], [21, 52, 4]]) {
    for (let k = 0; k < 12; k++) {
      const a = (2 * Math.PI * k) / 12, p = iso((cx * SIDE) / 64 + (Math.cos(a) * r * SIDE) / 64, (cy * SIDE) / 64 + (Math.sin(a) * r * SIDE) / 64, 0);
      d += (k ? "L" : "M") + `${f(p[0])} ${f(p[1])}`;
    }
    d += "Z";
  }
  return out + `<path d="${d}" fill="none" stroke="${hex(MOON)}" stroke-width="${w(18)}" stroke-opacity="${f(130 / 256)}" stroke-linejoin="round"/>`;
})();
const FLAG = (() => {
  const [x, y] = iso(MID, MID, 0);
  return `<path d="M${f(x)} ${f(y)}L${f(x)} ${f(y - 12)}L${f(x + 7)} ${f(y - 10)}L${f(x)} ${f(y - 8)}" fill="none" ` +
    `stroke="${hex(MOON)}" stroke-width="${w(18)}" stroke-linejoin="round" stroke-linecap="round"/>`;
})();

/** An astronaut running over the horizon at its feet (x, y), about 15 px tall: its stride in turns, so its feet never
 * slide; flip -1 runs the other way. */
function astronaut(x: number, y: number, flip: number, stride: number, colour: string, alpha: number) {
  const at = (u: number, v: number) => `${f(x + u * flip)} ${f(y - v)}`;
  const swing = Math.sin(2 * Math.PI * stride), lift = Math.cos(2 * Math.PI * stride);
  const reach = 3 * swing, arm = 3 * swing, upA = lift > 0 ? 2 * lift : 0, upB = lift < 0 ? -2 * lift : 0;
  const bob = Math.abs(swing) / 2, hip = 5 + bob, neck = 9 + bob, head = 12 + bob;
  let d = "";
  for (let leg = 0; leg < 2; leg++) {
    const foot = leg ? reach : -reach, up = leg ? upA : upB;
    d += `M${at(0, hip)}L${at(foot / 2 + 1, (hip + up) / 2)}L${at(foot, up)}`;
  }
  d += `M${at(0, hip)}L${at(1, neck)}M${at(1, neck - 1)}L${at(arm + 1, neck - 4)}M${at(1, neck - 1)}L${at(-arm + 1, neck - 4)}` +
    `M${at(-2, hip + 1.5)}L${at(-1, neck)}`;
  return `<path d="${d}" fill="none" stroke="${colour}" stroke-width="${w(22)}" stroke-opacity="${f(alpha / 256)}" stroke-linecap="round" stroke-linejoin="round"/>` +
    `<circle cx="${f(x + 1.5 * flip)}" cy="${f(y - head)}" r="2.5" fill="none" stroke="${colour}" stroke-width="${w(22)}" stroke-opacity="${f(alpha / 256)}"/>`;
}

export const moon: Scene = {
  id: "moon", crumb: "SYNTH / 1/1 MOON", label: "Astronauts running laps on the moon as the echoes sound",
  create() {
    const level = [0, 0, 0];
    const run = [0, 1 / 3, 2 / 3]; // turns: a third of a lap apart
    return {
      render(env) {
        let out = STILL;
        // Each head's level: the input its echo time ago, and the loop's repeats of it, followed (fast up, slow down).
        for (const k of HEADS) {
          const d = TIME * RATIO[k];
          let p = 0;
          for (let n = 0; n < 4; n++) p += LOOP ** n * levelAt(env.notes, env.t - d * (n + 1));
          p *= THERE / 256;
          level[k] += (p - level[k]) * (1 - Math.exp(-env.dt * (p > level[k] ? 60 : 6)));
          const activity = Math.min(1, level[k] * 32);
          run[k] += (env.dt / (LAP + 4 * d)) * activity;
        }
        for (let near = 0; near < 2; near++) {
          for (const k of HEADS) {
            const activity = level[k] > 1 / 32 ? 256 : level[k] * 8192;
            const lit = (THERE * (128 + activity / 2)) / 256;
            for (let j = ECHOES; j >= 0; j--) {
              const lap = run[k] - j / 18, angle = 2 * Math.PI * (lap + k / 3); // copies 20 degrees apart
              const cs = Math.cos(angle), sn = Math.sin(angle);
              if ((cs + sn > 0 ? 1 : 0) !== near) continue;
              let alpha = lit * (5 / 9) ** j;
              if (j > 0) alpha = (alpha * activity) / 256;
              if (alpha < 6) continue;
              const [x, y] = iso(MID + cs * TRACK, MID + sn * TRACK, 0);
              out += astronaut(x, y, cs + sn < 0 ? 1 : -1, lap * 4, j ? GREEN_FADED : WHITE, alpha);
            }
          }
          if (!near) out += FLAG;
        }
        return `<g transform="translate(160 0) scale(${K})">${out}</g>`;
      },
    };
  },
};
