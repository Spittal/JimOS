<script setup lang="ts">
// The unit's disk, as folders and files: open a folder, download a file, put one in, delete one. The two files the
// boot loader keeps (PROTECTED) are shown but never deleted or replaced; the unit refuses them too.
import { onMounted, ref, watch } from "vue";
import { unit } from "../device/connection";
import { PROTECTED, type Entry } from "../device/jimos";
import { size } from "../registry/kinds";
import { busy, work } from "../device/busy";

const path = ref<string[]>([]);
const entries = ref<Entry[] | null>(null);
const asking = ref("");
const failed = ref("");
const progress = ref(0);
const picker = ref<HTMLInputElement | null>(null);
const replacing = ref<File | null>(null);

const NAME = /^[a-z0-9 ._-]{1,24}$/;
const here = () => path.value.join("/");
const at = (name: string) => [...path.value, name].join("/");
const kept = (e: Entry) => !path.value.length && PROTECTED.includes(e.name);

async function read() {
  const link = unit.link;
  if (!link) return;
  failed.value = "";
  try {
    entries.value = await link.list(here());
  } catch (e) {
    entries.value = [];
    failed.value = (e as Error).message;
  }
}

onMounted(() => {
  void read();
  watch(() => unit.changed, () => void read());
});

const open = (to: string[]) => {
  path.value = to;
  asking.value = "";
  entries.value = null;
  void read();
};

const fail = (e: unknown) => (failed.value = (e as Error).message ?? String(e));

const download = (e: Entry) => work(`DOWNLOADING ${e.name.toUpperCase()}`, async () => {
  progress.value = 0;
  const bytes = await unit.link!.pull(at(e.name), (d, n) => (progress.value = d / n));
  const a = document.createElement("a");
  a.href = URL.createObjectURL(new Blob([bytes as Uint8Array<ArrayBuffer>]));
  a.download = e.name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 10_000);
}).catch(fail);

const remove = (e: Entry) => {
  if (asking.value !== e.name) return void (asking.value = e.name);
  asking.value = "";
  return work(`DELETING ${e.name.toUpperCase()}`, async () => {
    await unit.link!.remove(at(e.name));
    unit.changed++;
  }).catch(fail);
};

async function put(file: File) {
  replacing.value = null;
  return work(`SENDING ${file.name.toUpperCase()}`, async () => {
    progress.value = 0;
    await unit.link!.push(at(file.name), new Uint8Array(await file.arrayBuffer()), (d, n) => (progress.value = d / n));
    unit.changed++;
  }).catch(fail);
}

function chosen(ev: Event) {
  const input = ev.target as HTMLInputElement;
  const file = input.files?.[0];
  input.value = "";
  if (!file) return;
  failed.value = "";
  if (!NAME.test(file.name) || file.name.startsWith(".")) {
    failed.value = `"${file.name}": the disk takes names of up to 24 characters: lowercase letters, digits, spaces, dots, dashes and underscores.`;
    return;
  }
  if (!path.value.length && PROTECTED.includes(file.name)) {
    failed.value = `${file.name} belongs to the boot loader: it can't be replaced from here.`;
    return;
  }
  if (entries.value?.some((e) => e.name === file.name)) {
    replacing.value = file;
    return;
  }
  void put(file);
}

const link = "cursor-pointer font-px text-px2 no-underline";
</script>

<template>
  <div class="border-2 border-line">
    <div class="flex flex-wrap items-center gap-2 border-b-2 border-line px-4 py-3 font-px text-px2">
      <button :class="[link, path.length ? 'text-dim hover:text-bright' : 'text-bright']" @click="open([])">OP-1</button>
      <template v-for="(p, i) in path" :key="i">
        <span class="text-dim">/</span>
        <button :class="[link, i === path.length - 1 ? 'text-bright' : 'text-dim hover:text-bright']" @click="open(path.slice(0, i + 1))">{{ p.toUpperCase() }}</button>
      </template>
      <span class="flex-1" />
      <button class="inline-flex cursor-pointer items-center gap-2 border-2 border-white px-3 py-1.5 font-px text-px2 text-white hover:bg-white/18 disabled:opacity-60"
        :disabled="!!busy" @click="picker?.click()">
        <svg class="size-3.5" viewBox="0 0 14 14" aria-hidden="true"><path d="M7 11V2M3 6l4-4 4 4M2 13h10" fill="none" stroke="currentColor" stroke-width="1.4" /></svg>
        UPLOAD
      </button>
      <input ref="picker" type="file" class="hidden" @change="chosen" />
    </div>

    <div v-if="busy && progress < 1 && progress > 0" class="h-1 bg-line"><span class="block h-full bg-orange" :style="{ width: `${progress * 100}%` }" /></div>

    <div v-if="replacing" class="flex flex-wrap items-center gap-4 border-b-2 border-line bg-[#140b00] px-4 py-3 text-sm">
      <span class="flex-1">{{ replacing.name }} is already here. Replace it?</span>
      <button class="cursor-pointer font-px text-px2 text-orange hover:text-bright" @click="put(replacing!)">REPLACE</button>
      <button class="cursor-pointer font-px text-px2 text-dim hover:text-bright" @click="replacing = null">CANCEL</button>
    </div>
    <p v-if="failed" class="border-b-2 border-line px-4 py-3 text-sm text-red">{{ failed }}</p>

    <p v-if="!entries" class="px-4 py-6 font-px text-px2 text-dim">READING…</p>
    <p v-else-if="!entries.length && !failed" class="px-4 py-6 font-px text-px2 text-dim">EMPTY</p>
    <ul v-else>
      <li v-if="path.length" class="border-b border-line">
        <button class="flex w-full cursor-pointer items-center gap-3 px-4 py-2.5 text-left font-px text-px2 text-dim hover:bg-white/6 hover:text-bright" @click="open(path.slice(0, -1))">
          <svg class="size-5 shrink-0" viewBox="0 0 20 20" aria-hidden="true"><path d="M8 5L3 10l5 5M3 10h11a3 3 0 0 1 3 3v2" fill="none" stroke="currentColor" stroke-width="1.2" /></svg>
          UP
        </button>
      </li>
      <li v-for="e in entries" :key="e.name" class="group flex flex-wrap items-center gap-x-4 border-b border-line px-4 py-2.5 last:border-b-0 hover:bg-white/6">
        <button v-if="e.dir" class="flex min-w-0 flex-1 cursor-pointer items-center gap-3 text-left font-px text-px2 text-bright hover:text-orange" @click="open([...path, e.name])">
          <svg class="size-5 shrink-0" viewBox="0 0 20 20" aria-hidden="true"><path d="M2 5.5h6l1.5 2H18v9H2z" fill="none" stroke="currentColor" stroke-width="1.2" stroke-linejoin="round" /></svg>
          <span class="truncate">{{ e.name.toUpperCase() }}</span>
        </button>
        <span v-else class="flex min-w-0 flex-1 items-center gap-3 font-px text-px2">
          <svg class="size-5 shrink-0 text-dim" viewBox="0 0 20 20" aria-hidden="true">
            <path d="M5 2h7l4 4v12H5zM12 2v4h4" fill="none" stroke="currentColor" stroke-width="1.2" stroke-linejoin="round" />
            <path v-if="e.name.endsWith('.jmod')" d="M8 10l2.5 -1.3 2.5 1.3 -2.5 1.3zM8 10v2.6l2.5 1.3 2.5 -1.3V10M10.5 11.3v2.6" fill="none" stroke="var(--color-orange)" stroke-width="0.9" stroke-linejoin="round" />
            <path v-else-if="/\.(wav|aif|aiff)$/.test(e.name)" d="M7 12v-1M9 14V9M11 13v-3M13 12v-1" stroke="var(--color-green)" stroke-width="1.1" />
          </svg>
          <span class="truncate text-text">{{ e.name }}</span>
          <span v-if="kept(e)" class="shrink-0 text-dim" title="The boot loader's: it can't be deleted or replaced">
            <svg class="inline size-3.5" viewBox="0 0 14 14" aria-label="kept"><path d="M4 6V4.5a3 3 0 0 1 6 0V6M3 6h8v6H3z" fill="none" stroke="currentColor" stroke-width="1.2" /></svg>
          </span>
        </span>
        <span v-if="!e.dir" class="font-px text-px2 text-dim">{{ size(e.size) }}</span>
        <span class="flex items-center justify-end gap-4" :class="asking === e.name ? '' : 'min-w-[190px]'">
          <template v-if="asking === e.name">
            <span class="text-sm">Delete {{ e.name }}{{ e.dir ? " (only if it's empty)" : "" }}? This can't be undone.</span>
            <button class="cursor-pointer font-px text-px2 text-red hover:text-bright" :disabled="!!busy" @click="remove(e)">DELETE</button>
            <button class="cursor-pointer font-px text-px2 text-dim hover:text-bright" @click="asking = ''">KEEP</button>
          </template>
          <template v-else>
            <button v-if="!e.dir" class="cursor-pointer font-px text-px2 text-dim opacity-0 group-hover:opacity-100 hover:text-bright focus:opacity-100" :disabled="!!busy" @click="download(e)">DOWNLOAD</button>
            <button v-if="!kept(e)" class="cursor-pointer font-px text-px2 text-dim opacity-0 group-hover:opacity-100 hover:text-red focus:opacity-100" :disabled="!!busy" @click="remove(e)">DELETE</button>
          </template>
        </span>
      </li>
    </ul>
  </div>
</template>
