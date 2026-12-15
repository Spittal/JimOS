// The front page's feature pictures (the owner, 2026-12-15): which scenes each section's stage takes turns with.
import type { Scene } from "@/home/splash/scene";
import { SCENES } from "@/home/splash/scenes";
import { gears } from "@/home/splash/scenes/gears";
import { stereo } from "@/home/features/scenes/stereo";
import { effects } from "@/home/features/scenes/effects";

export const SETS = {
  // Full stereo, several effects on a synth, and the screen still smooth.
  performance: [stereo, effects, { ...gears, crumb: "JIMOS / SMOOTH" }],
  // Every module the splash draws, one after another.
  modularity: SCENES,
} satisfies Record<string, Scene[]>;

export type SetName = keyof typeof SETS;
