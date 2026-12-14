<script setup lang="ts">
// The unit at the top of the front page (src/splash/unit.ts): its screen shows `screen`, its keys light while held.
import { UNIT, UNIT_D, UNIT_W } from "../splash/unit";

defineProps<{ screen: string; crumb: string; held: number[] }>();
</script>

<template>
  <svg :viewBox="`-1 -1 ${UNIT_W + 2} ${UNIT_D + 3}`" role="img" aria-label="The unit, its keyboard playing, its screen showing a module">
    <g fill="none" :stroke="UNIT.line" :stroke-width="UNIT.thin" stroke-linejoin="round">
      <g v-html="UNIT.frame" />
      <g v-for="k in UNIT.keys" :key="k.midi">
        <rect v-bind="k.rect" class="transition-[fill] duration-75" :class="held.includes(k.midi) ? 'fill-white/85' : 'fill-transparent'" />
        <g v-html="k.inside" />
      </g>
    </g>
    <g :transform="UNIT.display">
      <svg width="320" height="136" viewBox="0 0 320 136" overflow="hidden" v-html="screen" data-allow-mismatch />
      <path d="M6 140.5H314" stroke="#2a292a" />
      <text x="6" y="154" font-family="JimOS 5x7" font-size="8" fill="#848284">{{ crumb }}</text>
    </g>
  </svg>
</template>
