<script setup lang="ts">
// A module's install, on its page: with a JimOS unit connected, the buttons that put it there (the file fetched from
// the registry and its SHA-256 checked first); without one, the written steps (the slot).
import { computed, onMounted, ref, watch } from "vue";
import { connect, unit, useUnit } from "@/device/connection";
import type { Installed } from "@/device/jimos";

const p = defineProps<{ id: string; name: string; version: string; file: string; sha256: string; crc: string; privileged: boolean }>();

const state = useUnit();
const onUnit = ref<Installed | null>(null);
const checked = ref(false);
const busy = ref("");
const progress = ref(0);
const said = ref("");
const failed = ref("");
const sure = ref(false);
const confirmRemove = ref(false);

const act = "inline-flex cursor-pointer items-center gap-2.5 border-2 px-4 py-2 font-px text-px2 border-orange bg-orange text-bg hover:border-bright hover:bg-bright disabled:cursor-wait disabled:opacity-60";
const quiet = "inline-flex cursor-pointer items-center gap-2.5 border-2 px-4 py-2 font-px text-px2 border-white text-white hover:bg-white/18 disabled:cursor-wait disabled:opacity-60";

async function look() {
  const link = unit.link;
  if (!link) return;
  try {
    onUnit.value = (await link.modules()).find((m) => m.id === p.id) ?? null;
  } catch {
    onUnit.value = null;
  }
  checked.value = true;
}

onMounted(() => {
  watch(() => [state.value, unit.changed], () => (state.value === "connected" ? look() : (checked.value = false)), { immediate: true });
});

const same = computed(() => onUnit.value?.crc.toLowerCase() === p.crc.toLowerCase());

async function fetched(): Promise<Uint8Array> {
  const res = await fetch(p.file);
  if (!res.ok) throw new Error(`the registry answered ${res.status}`);
  const bytes = new Uint8Array(await res.arrayBuffer());
  const digest = [...new Uint8Array(await crypto.subtle.digest("SHA-256", bytes))].map((b) => b.toString(16).padStart(2, "0")).join("");
  if (digest !== p.sha256) throw new Error("the download doesn't match its SHA-256; nothing was sent");
  return bytes;
}

async function run(label: string, work: () => Promise<void>) {
  busy.value = label;
  progress.value = 0;
  failed.value = "";
  said.value = "";
  try {
    await work();
  } catch (e) {
    failed.value = (e as Error).message ?? String(e);
  } finally {
    busy.value = "";
    sure.value = false;
    confirmRemove.value = false;
  }
}

const install = () => {
  if (p.privileged && !sure.value) return void (sure.value = true);
  return run("INSTALLING", async () => {
    const bytes = await fetched();
    await unit.link!.install(p.id, bytes, (d, n) => (progress.value = d / n));
    said.value = `${p.name.toUpperCase()} ${p.version} IS ON YOUR OP-1. IT LOADS NOW AND AT EVERY START.`;
    unit.changed++;
  });
};

const tryOut = () => run("SENDING", async () => {
  const bytes = await fetched();
  await unit.link!.tryOut(bytes, (d, n) => (progress.value = d / n));
  said.value = `${p.name.toUpperCase()} ADDED TEMPORARILY.`;
});

const remove = () => {
  if (!confirmRemove.value) return void (confirmRemove.value = true);
  return run("REMOVING", async () => {
    await unit.link!.remove(onUnit.value!.file);
    await unit.link!.noteSource(p.id, null);
    said.value = `${p.name.toUpperCase()} REMOVED FROM YOUR OP-1.`;
    unit.changed++;
  });
};
</script>

<template>
  <div v-if="state === 'connected'" class="max-w-[760px] border-2 border-green p-4">
    <div class="mb-4 flex flex-wrap items-center gap-3">
      <span class="size-2.5 bg-green" />
      <span class="flex-1 font-px text-px2 text-green">YOUR OP-1 · CONNECTED</span>
      <span v-if="checked && onUnit && same" class="flex items-center gap-1.5 font-px text-px2 text-green">
        INSTALLED
        <svg class="size-3.5" viewBox="0 0 14 14" aria-hidden="true"><path d="M2 7.5 L5.5 11 L12 3" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="square" /></svg>
      </span>
      <span v-else-if="checked && onUnit" class="font-px text-px2 text-orange">{{ onUnit.version }} ON YOUR OP-1</span>
    </div>

    <p v-if="sure" class="mb-4 text-sm"><strong class="text-red">Privileged:</strong> nothing fences this module on
      your OP-1. Install it only if you trust its author.</p>

    <div class="flex flex-wrap gap-3">
      <template v-if="!checked">
        <span class="font-px text-px2 text-dim">LOOKING AT YOUR OP-1…</span>
      </template>
      <template v-else-if="!onUnit || !same">
        <button :class="act" :disabled="!!busy" @click="install">
          {{ sure ? "INSTALL ANYWAY" : onUnit ? "UPDATE" : "INSTALL" }} ▶
        </button>
        <button :class="quiet" :disabled="!!busy" @click="tryOut" title="Into memory only: gone when you switch off">TRY IT</button>
      </template>
      <template v-else>
        <button :class="quiet" :disabled="!!busy" @click="remove">{{ confirmRemove ? "REMOVE IT?" : "REMOVE" }}</button>
        <button v-if="confirmRemove" class="font-px text-px2 text-dim hover:text-bright" @click="confirmRemove = false">KEEP IT</button>
      </template>
    </div>

    <div v-if="busy" class="mt-4">
      <div class="mb-1 font-px text-px2 text-dim">{{ busy }} {{ Math.round(progress * 100) }}%</div>
      <div class="h-1.5 bg-line"><span class="block h-full bg-orange transition-[width]" :style="{ width: `${progress * 100}%` }" /></div>
    </div>
    <p v-if="said" class="mt-4 font-px text-px2 text-green">{{ said }}</p>
    <p v-if="failed" class="mt-4 text-sm text-red">{{ failed }}</p>
  </div>

  <div v-else>
    <p v-if="state === 'none'" class="mb-4 text-sm text-dim">
      Plug in your OP-1 running JimOS and
      <button class="cursor-pointer text-bright underline decoration-orange underline-offset-3 hover:text-orange" @click="connect">connect it</button>
      to install from here.
    </p>
    <p v-else-if="state === 'error'" class="mb-4 text-sm text-red">{{ unit.error }}</p>
    <slot />
  </div>
</template>
