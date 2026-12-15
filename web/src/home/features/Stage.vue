<script setup lang="ts">
// A feature's picture (the owner, 2026-12-15): a stage whose scenes take turns as the splash's slots do, each drawn as
// the module draws itself, its crumb under it. The server renders the frame at START; it moves only while on screen,
// and not at all for a visitor who asks for less motion.
import { onBeforeUnmount, onMounted, shallowRef, useTemplateRef } from "vue";
import { slot, stepTo } from "@/home/splash/slot";
import { SETS, type SetName } from "@/home/features/sets";

const props = withDefaults(defineProps<{ set: SetName; turn?: number }>(), { turn: 5 });
const START = 1.2;

const step = slot(SETS[props.set], props.turn);
const frame = shallowRef(stepTo(step, START));
const el = useTemplateRef<HTMLElement>("el");
let raf = 0, seen: IntersectionObserver | null = null;

onMounted(() => {
  if (matchMedia("(prefers-reduced-motion: reduce)").matches) return;
  let time = START, last = -1;
  const tick = (ms: number) => {
    const dt = last < 0 ? 0 : Math.min(0.1, (ms - last) / 1000);
    last = ms;
    time += dt;
    frame.value = step(time, dt);
    raf = requestAnimationFrame(tick);
  };
  seen = new IntersectionObserver(([e]) => {
    cancelAnimationFrame(raf);
    last = -1;
    if (e.isIntersecting) raf = requestAnimationFrame(tick);
  });
  seen.observe(el.value!);
});
onBeforeUnmount(() => { cancelAnimationFrame(raf); seen?.disconnect(); });
</script>

<template>
  <figure ref="el" class="flex min-w-0 flex-col gap-3">
    <div class="relative aspect-[320/136] [&>svg]:absolute [&>svg]:inset-0 [&>svg]:size-full [&>svg]:overflow-visible" data-allow-mismatch>
      <Transition enter-active-class="transition duration-450 ease-out" enter-from-class="translate-y-1.5 opacity-0"
        leave-active-class="transition duration-450 ease-in" leave-to-class="-translate-y-1.5 opacity-0">
        <svg :key="frame.key" viewBox="0 0 320 136" role="img" :aria-label="frame.scene.label" v-html="frame.svg" />
      </Transition>
    </div>
    <figcaption class="truncate border-t-2 border-line pt-2.5 font-px text-px2 text-dim">{{ frame.scene.crumb }}</figcaption>
  </figure>
</template>
