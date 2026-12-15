// The carousel's scenes: every file here that exports a Scene, in ORDER (the owner, 2026-12-14: the synths and the
// drum synth first; the instruments each take a track on the tape, eight of them), then any others by name.
import type { Scene } from "@/home/splash/scene";

const ORDER = [
  "gears", "drumsynth", "fabric", "bricks", "sink", "drumsampler", "usb",
  "clock", "envelope", "metronome", "lfo", "filter", "moon", "fwfft", "chef",
];

const found = Object.values(import.meta.glob<Record<string, unknown>>(["./*.ts", "!./index.ts"], { eager: true }))
  .flatMap((m) => Object.values(m))
  .filter((v): v is Scene => !!v && typeof v === "object" && "create" in v && "crumb" in v);
const rank = (s: Scene) => (ORDER.includes(s.id) ? ORDER.indexOf(s.id) : ORDER.length);

export const SCENES: Scene[] = found.sort((a, b) => rank(a) - rank(b) || a.id.localeCompare(b.id));
