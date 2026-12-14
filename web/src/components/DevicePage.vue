<script setup lang="ts">
// The device page's island: until a unit is connected, how to connect one (the plug-in drawing); then the unit with
// its live screen, its modules as cards by kind, and its disk (DiskBrowser.vue).
import { computed, nextTick, onBeforeUnmount, onMounted, ref, watch } from "vue";
import { connect, disconnect, unit, useUnit } from "../device/connection";
import type { Installed, Status } from "../device/jimos";
import { UNIT, UNIT_D, UNIT_W } from "../splash/unit";
import { KINDS } from "../registry/kinds";
import DiskBrowser from "./DiskBrowser.vue";
import { busy } from "../device/busy";

defineProps<{ view: string; plug: string }>();

interface Listed { id: string; name: string; version: string; screen: string | null; description: string }

const state = useUnit();
const installed = ref<Installed[] | null>(null);
const storage = ref<Status | null>(null);
const registry = ref(new Map<string, Listed>());
const screen = ref("");
const failed = ref("");
/** The install steps (the slot: Install.astro), shown when asked for, until a unit is connected. */
const installing = ref(false);
const steps = ref<HTMLElement | null>(null);
async function showInstall() {
  installing.value = true;
  await nextTick();
  steps.value?.scrollIntoView({ behavior: "smooth", block: "start" });
}

async function read() {
  const link = unit.link;
  if (!link) return;
  try {
    storage.value = await link.storage();
    installed.value = (await link.modules()).sort((a, b) => a.name.localeCompare(b.name));
  } catch (e) {
    failed.value = (e as Error).message;
  }
}

async function look() {
  const link = unit.link;
  if (!link || busy.value || document.hidden) return;
  try {
    const { width, height, rgba } = await link.screen();
    const canvas = document.createElement("canvas");
    canvas.width = width;
    canvas.height = height;
    canvas.getContext("2d")!.putImageData(new ImageData(rgba as Uint8ClampedArray<ArrayBuffer>, width, height), 0, 0);
    screen.value = canvas.toDataURL();
  } catch {
    // a screen missed is no matter: the next one comes
  }
}

let timer: ReturnType<typeof setTimeout> | undefined;
function watchScreen() {
  clearTimeout(timer);
  if (state.value !== "connected") return;
  void look().finally(() => (timer = setTimeout(watchScreen, 2500)));
}

onMounted(() => {
  void fetch("/api/v1/modules").then((r) => r.json()).then((j: { modules: Listed[] }) => {
    registry.value = new Map(j.modules.map((m) => [m.id, m]));
  }).catch(() => {});
  watch(state, (s) => {
    if (s === "connected") {
      void read().then(() => setTimeout(watchScreen, 1500)); // the modules and the disk first: a screen is 1,600 transfers
    } else {
      installed.value = null;
      storage.value = null;
      screen.value = "";
    }
  }, { immediate: true });
  watch(() => unit.changed, () => void read());
});
onBeforeUnmount(() => clearTimeout(timer));

const groups = computed(() => {
  const mods = installed.value ?? [];
  return KINDS.map((k) => ({ ...k, modules: mods.filter((m) => m.kind === k.kind) }));
});
const filled = computed(() => groups.value.filter((g) => g.modules.length));
const empty = computed(() => groups.value.filter((g) => !g.modules.length));

/** A kind's name for one of it: SYNTHS, SYNTH; UTILITIES, UTILITY. */
const one = (plural: string) => plural.replace(/IES$/, "Y").replace(/S$/, "");

const used = computed(() => {
  const s = storage.value;
  if (!s || !s.total) return null;
  const room = s.total - s.reserve;
  return { used: room - s.free, free: s.free, room, part: Math.min(1, (room - s.free) / room) };
});
const mb = (bytes: number) => (bytes >= 1 << 30 ? `${(bytes / (1 << 30)).toFixed(1)} GB` : `${(bytes / (1 << 20)).toFixed(bytes < 10 << 20 ? 1 : 0)} MB`);

const btn = "inline-flex cursor-pointer items-center gap-2.5 border-2 px-4 py-2 font-px text-px2";
const act = `${btn} border-orange bg-orange text-bg hover:border-bright hover:bg-bright`;
const quiet = `${btn} border-white text-white hover:bg-white/18`;
const h2 = "mb-4 font-px text-px3 text-bright";
const sec = "border-t-2 border-line pt-8 pb-4";
</script>

<template>
  <!-- Not connected: how to. -->
  <div v-if="state !== 'connected'" class="grid items-center gap-10 min-[861px]:grid-cols-[1fr_1.3fr]">
    <div>
      <h1 class="mb-4 font-px text-px4 text-bright">YOUR OP-1</h1>
      <template v-if="state === 'unsupported'">
        <p class="mb-4 max-w-measure">This browser can't reach USB devices. Open this page in Chrome or Edge on a computer,
          and your OP-1 shows up here.</p>
        <button :class="quiet" @click="showInstall">INSTALL JIMOS</button>
      </template>
      <template v-else>
        <p class="mb-6 max-w-measure">Plug your OP-1 into this computer, switched on and running JimOS. Its modules and its
          disk show up here: install, update and remove modules, and move files on and off it.</p>
        <div class="flex flex-wrap gap-3">
          <button :class="act" :disabled="state === 'connecting'" @click="connect">
            {{ state === "connecting" ? "CONNECTING…" : "CONNECT ▶" }}
          </button>
          <button :class="quiet" @click="showInstall">INSTALL JIMOS</button>
        </div>
        <p v-if="state === 'error'" class="mt-4 max-w-measure text-sm text-red">{{ unit.error }}</p>
        <p class="mt-6 max-w-measure text-sm text-dim">The browser asks once which device to use. After that, your OP-1
          connects on its own whenever it's plugged in.</p>
      </template>
    </div>
    <svg :viewBox="view" class="w-full" role="img" aria-label="A USB cable plugged into the unit's side" v-html="plug" />
  </div>

  <!-- Connected. -->
  <div v-else>
    <div class="mb-8 flex flex-wrap items-center gap-3 border-2 border-green px-4 py-3">
      <svg class="size-4 text-green" viewBox="0 0 14 14" aria-hidden="true"><path d="M2 7.5 L5.5 11 L12 3" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="square" /></svg>
      <span class="flex-1 font-px text-px2 text-green">CONNECTED</span>
      <span v-if="busy" class="font-px text-px2 text-orange">{{ busy }}…</span>
      <button class="cursor-pointer font-px text-px2 text-dim hover:text-bright" @click="disconnect">DISCONNECT</button>
    </div>

    <div class="mb-10 grid items-center gap-8 min-[861px]:grid-cols-[1.4fr_1fr]">
      <svg :viewBox="`-1 -1 ${UNIT_W + 2} ${UNIT_D + 3}`" class="w-full" role="img" aria-label="Your OP-1, its screen as it is now">
        <g fill="none" :stroke="UNIT.line" :stroke-width="UNIT.thin" stroke-linejoin="round">
          <g v-html="UNIT.frame" />
          <g v-for="k in UNIT.keys" :key="k.midi"><rect v-bind="k.rect" /><g v-html="k.inside" /></g>
        </g>
        <g :transform="UNIT.display">
          <image v-if="screen" :href="screen" width="320" height="160" style="image-rendering: pixelated" />
          <text v-else x="160" y="84" text-anchor="middle" font-family="JimOS 5x7" font-size="8" fill="#848284">LOOKING…</text>
        </g>
      </svg>
      <div class="grid grid-cols-2 gap-3">
        <div class="border-t-4 border-orange bg-[color-mix(in_srgb,var(--color-orange)_8%,black)] px-3.5 pt-3 pb-3.5">
          <div class="font-px text-px2 text-dim">MODULES</div>
          <div class="font-px text-px4/[1.4] text-orange">{{ installed?.length ?? "…" }}</div>
        </div>
        <div class="border-t-4 border-green bg-[color-mix(in_srgb,var(--color-green)_8%,black)] px-3.5 pt-3 pb-3.5">
          <div class="font-px text-px2 text-dim">FREE</div>
          <div class="font-px text-px4/[1.4] text-green">{{ used ? mb(used.free) : "…" }}</div>
        </div>
        <div v-if="used" class="col-span-2 border-t-4 border-blue bg-[color-mix(in_srgb,var(--color-blue)_8%,black)] px-3.5 pt-3 pb-3.5">
          <div class="flex justify-between font-px text-px2 text-dim"><span>DISK</span><span>{{ mb(used.used) }} OF {{ mb(used.room) }}</span></div>
          <div class="mt-2 h-1.5 bg-line"><span class="block h-full bg-blue" :style="{ width: `${used.part * 100}%` }" /></div>
        </div>
      </div>
    </div>

    <p v-if="failed" class="mb-6 text-sm text-red">{{ failed }}</p>

    <section :class="sec">
      <h2 :class="h2">MODULES</h2>
      <p v-if="!installed" class="font-px text-px2 text-dim">READING YOUR OP-1…</p>
      <!-- A card a kind: its name, then each module of it and its version, a click opening what can be done with it;
           a kind with none is a card that adds one. -->
      <div v-if="installed" class="mb-8 grid grid-cols-1 gap-4 font-px text-px2 min-[641px]:grid-cols-2 min-[961px]:grid-cols-3">
        <div v-for="g in filled" :key="g.kind" class="min-h-[120px] border-2 border-line py-2">
          <div class="px-3 py-1.5 text-bright">{{ one(g.plural) }}</div>
          <component :is="registry.has(m.id) ? 'a' : 'div'" v-for="m in g.modules" :key="m.file"
            :href="registry.has(m.id) ? `/modules/${m.id}/` : undefined"
            class="flex items-center gap-3 px-3 py-1.5 text-dim no-underline" :class="registry.has(m.id) && 'hover:bg-white/6 hover:text-bright'">
            <span class="min-w-0 flex-1 truncate">{{ m.name.toUpperCase() }}</span>
            <span>{{ m.version }}</span>
          </component>
        </div>
        <a v-for="g in empty" :key="g.kind" :href="`/modules/?kind=${g.kind}`"
          class="flex min-h-[120px] items-center justify-center border-2 border-line p-3 text-dim no-underline hover:border-dim hover:text-bright">
          ADD {{ g.plural }}
        </a>
      </div>
    </section>

    <section :class="sec">
      <h2 :class="h2">DISK</h2>
      <DiskBrowser />
    </section>
  </div>

  <div v-show="installing && state !== 'connected'" ref="steps" class="scroll-mt-6 [&>section]:mt-16"><slot /></div>
</template>
