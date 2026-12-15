// Gears (modules/gears/screen.c, ported in gears-train.ts): the train turns as loud as it sounds, its tops brighter
// as it sounds. Walls: the outline stacked down the extrusion, lit left of the axle and shaded right of it, as the
// module's are; every wall before any top.
import { f, planeAt, tint, ART } from "@/art/jim";
import type { Scene } from "@/home/splash/scene";
import { gearsArt } from "@/home/splash/scenes/gears-train";

const SPIN_TOP = 1.5; // turns a second at full level (gears.c)
const STEP = 0.6;     // pixels between a wall's slices

export const gears: Scene = {
  id: "gears", crumb: "SYNTH / GEARS", label: "A train of gears, turning with the sound", records: true,
  create() {
    const art = gearsArt();
    const defs = art.gears.map((g) =>
      `<path id="gr-${g.i}" d="${g.outline}" vector-effect="non-scaling-stroke"/>` +
      `<clipPath id="gr-lit-${g.i}"><rect x="-1000" y="-1000" width="${f(1000 + g.top[0])}" height="3000"/></clipPath>` +
      `<clipPath id="gr-shade-${g.i}"><rect x="${f(g.top[0])}" y="-1000" width="2000" height="3000"/></clipPath>`).join("");
    let spin = 0;
    return {
      render(env) {
        spin += env.dt * env.level * SPIN_TOP;
        const rot = (g: (typeof art.gears)[number]) => f(g.angle - 360 * spin * g.rate);
        let out = `<defs>${defs}</defs>`;
        for (const g of art.gears) {
          const n = Math.ceil(g.drop / STEP);
          for (const side of ["lit", "shade"] as const) {
            const c = side === "lit" ? g.lit : g.shade;
            out += `<g clip-path="url(#gr-${side}-${g.i})" fill="${c}" stroke="${c}" stroke-width="1">`;
            for (let s = n; s >= 0; s--) {
              out += `<use href="#gr-${g.i}" transform="${planeAt(g.top[0], g.top[1] + Math.min(g.drop, s * STEP), art.k)} rotate(${rot(g)})"/>`;
            }
            out += `</g>`;
          }
        }
        for (const g of art.gears) {
          const base: [number, number, number] = g.driver ? ART.blue : ART.green;
          const glow = g.driver ? 104 + 72 * env.level : ((104 + 72 * env.level) * 1.5 * 12000) / 32768;
          const top = g.alpha < 1 ? tint(base, glow) : tint(base, glow);
          out += `<g transform="${planeAt(g.top[0], g.top[1], art.k)}"${g.alpha < 1 ? ` opacity="${f(g.alpha)}"` : ""}>` +
            `<use href="#gr-${g.i}" transform="rotate(${rot(g)})" fill="${top}" stroke="${g.colour}" stroke-width="${f(art.widths.rim)}"/>` +
            `<g fill="none" stroke="${g.colour}">` +
            `<path d="${g.hub}" stroke-width="${f(art.widths.one)}" stroke-opacity="0.9" vector-effect="non-scaling-stroke"/>` +
            `<path d="${g.spokes}" transform="rotate(${rot(g)})" stroke-width="${f(art.widths.edge)}" stroke-opacity="0.8" vector-effect="non-scaling-stroke"/>` +
            `<path d="${g.axle}" stroke-width="${f(art.widths.axle)}" vector-effect="non-scaling-stroke"/></g></g>`;
        }
        return out;
      },
    };
  },
};
