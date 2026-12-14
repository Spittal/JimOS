<script setup lang="ts">
// DEVICE in the header: grey until a JimOS unit is on USB (and this browser may use it), then green with a tick.
import { useUnit } from "../device/connection";

defineProps<{ selected: boolean }>();
const state = useUnit();
</script>

<template>
  <a href="/device/" class="flex items-center gap-1.5 no-underline hover:text-bright"
    :class="[state === 'connected' ? 'text-green' : selected ? 'text-bright' : 'text-dim', selected && 'shadow-[inset_0_-4px_0_var(--color-orange)]']"
    :title="state === 'connected' ? 'Your OP-1 is connected' : 'No OP-1 connected'">
    DEVICE
    <svg v-if="state === 'connected'" class="size-3.5" viewBox="0 0 14 14" aria-label="connected">
      <path d="M2 7.5 L5.5 11 L12 3" fill="none" stroke="var(--color-green)" stroke-width="2.4" stroke-linecap="square" />
    </svg>
  </a>
</template>
