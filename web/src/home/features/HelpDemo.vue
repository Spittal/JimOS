<script setup lang="ts">
// The user experience's picture (the owner, 2026-12-15): help, as it is on the unit. A page, then the help key held
// and its help over it at once, the orange encoder scrolling a help that doesn't fit, the key let go; then the next
// page. The screens are the simulator's (./help/, `./jimos screenshot NAME.png --do "press synth;
// wait 6s; down help; wait 300"`, the -more one after "turn enc4 4"). Moves only while on screen; a visitor who asks
// for less motion sees the synth's help, still.
import { computed, onBeforeUnmount, onMounted, ref, useTemplateRef } from "vue";

type Step = { img: string; secs: number; help?: boolean; turn?: number };
const STEPS: Step[] = [
  { img: "synth", secs: 1.4 },
  { img: "synth-help", secs: 1.6, help: true },
  { img: "synth-help-more", secs: 1.8, help: true, turn: 1 },
  { img: "synth", secs: 0.8 },
  { img: "drum", secs: 1.4 },
  { img: "drum-help", secs: 2.4, help: true },
  { img: "tape", secs: 1.4 },
  { img: "tape-help", secs: 2.4, help: true },
  { img: "mixer", secs: 1.4 },
  { img: "mixer-help", secs: 2.4, help: true },
];
const IMAGES = [...new Set(STEPS.map((s) => s.img))];
const SRC = Object.fromEntries(Object.entries(import.meta.glob<string>("./help/*.png", { eager: true, query: "?url", import: "default" }))
  .map(([path, url]) => [path.slice(7, -4), url]));
const ALT: Record<string, string> = {
  synth: "The synth page", drum: "The drum page", tape: "The tape page", mixer: "The mixer page",
  "synth-help": "The synth's help: what each encoder and key does", "synth-help-more": "The synth's help, scrolled to its notes",
  "drum-help": "The drum's help", "tape-help": "The tape's help", "mixer-help": "The mixer's help",
};

const at = ref(1);
const step = computed(() => STEPS[at.value]);
const turned = ref(0); // the orange encoder's detents so far: it only ever turns on
const el = useTemplateRef<HTMLElement>("el");
let timer = 0, seen: IntersectionObserver | null = null;

const next = () => {
  at.value = (at.value + 1) % STEPS.length;
  turned.value += step.value.turn ?? 0;
  timer = window.setTimeout(next, step.value.secs * 1000);
};
onMounted(() => {
  if (matchMedia("(prefers-reduced-motion: reduce)").matches) return;
  seen = new IntersectionObserver(([e]) => {
    clearTimeout(timer);
    if (e.isIntersecting) timer = window.setTimeout(next, step.value.secs * 1000);
  });
  seen.observe(el.value!);
});
onBeforeUnmount(() => { clearTimeout(timer); seen?.disconnect(); });

// Help comes and goes at once, as on the unit; one page gives way to another with a fade.
const shown = (img: string) => (img === step.value.img ? "opacity-100" : "opacity-0");
const fades = (img: string) => (img.endsWith("help") || img.endsWith("more") ? "" : "transition-opacity duration-300");
</script>

<template>
  <figure ref="el" class="flex min-w-0 flex-col gap-3">
    <div class="relative aspect-[2/1] border-2 border-line bg-black">
      <img v-for="img in IMAGES" :key="img" :src="SRC[img]" width="320" height="160" :alt="ALT[img]"
        :aria-hidden="img !== step.img" class="pixelated absolute inset-0 size-full" :class="[shown(img), fades(img)]" />
    </div>
    <figcaption class="flex items-center justify-between gap-3 border-t-2 border-line pt-2.5 font-px text-px2 text-dim">
      <span class="truncate">HOLD HELP, ON ANY PAGE</span>
      <span class="flex shrink-0 items-center gap-3" aria-hidden="true">
        <span class="px-2.5 transition-colors duration-75"
          :class="step.help ? 'bg-accent text-black' : 'bg-line text-dim'">HELP</span>
        <svg viewBox="-10 -10 20 20" class="size-7">
          <circle r="9" class="fill-orange" />
          <path d="M0 -7.5V-2" stroke="white" stroke-width="2" stroke-linecap="round"
            class="transition-transform duration-700" :style="{ transform: `rotate(${turned * 90}deg)` }" />
        </svg>
      </span>
    </figcaption>
  </figure>
</template>
