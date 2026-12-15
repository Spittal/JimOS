<script setup lang="ts">
// The front page's splash (the owner, 2026-12-14): the unit, and three slots under it. The instruments take turns,
// six seconds each, and each records the next lane of the tape; the other modules take turns beside them, half a
// turn behind; after eight takes the tape is bounced to the album. Everything follows from the time, but the
// pictures: each scene keeps its own state (as the module does on the unit), so it is stepped frame by frame.
// The server renders the frame at START, so there are pictures before any script and for a visitor who asks for
// less motion. ?only=ID: that scene alone, again and again; ?at=SECONDS: held at that moment.
import { onBeforeUnmount, onMounted, shallowRef } from "vue";
import { SCENES } from "@/home/splash/scenes";
import { BEAT, PHRASE, levelAt, type Scene } from "@/home/splash/scene";
import { BINS, TAPE_VIEW, renderTape } from "@/home/splash/tape";
import { renderAlbum } from "@/home/splash/album";
import Unit from "@/art/Unit.vue";

const TURN = 6, TAKES = 8, START = 1.2;
const notesOf = (s: Scene) => s.notes ?? (s.drums ? BEAT : PHRASE);

// A take: what an instrument plays over its turn, a level for each bin of the tape.
const takes = new Map<Scene, Float32Array>();
const take = (s: Scene) => takes.get(s) ?? takes.set(s, Float32Array.from({ length: BINS },
  (_, b) => levelAt(notesOf(s), ((b + 0.5) / BINS) * TURN, s.drums))).get(s)!;
const upTo = (a: Float32Array, bin: number) => a.map((v, b) => (b <= bin ? v : 0));

/** One slot: its scenes in turn, `offset` seconds ahead. Gives the scene showing at a time, and its picture. */
function slot(scenes: Scene[], offset = 0) {
  let shown = -1, pic: ReturnType<Scene["create"]>;
  return (time: number, dt: number) => {
    const turn = Math.floor((time + offset) / TURN), t = time + offset - turn * TURN;
    const scene = scenes[turn % scenes.length], notes = notesOf(scene);
    if (turn !== shown) { shown = turn; pic = scene.create(); }
    const held = notes.filter((n) => t >= n.at && t < n.at + n.len);
    const svg = pic!.render({ t, dur: TURN, dt, notes, held, level: levelAt(notes, t, scene.drums) });
    return { key: turn, t, scene, svg, held: held.map((n) => 60 + n.pitch) }; // MIDI: C4 is 60
  };
}

function splash(only?: string | null) {
  const pick = (l: Scene[]) => (only && l.some((s) => s.id === only) ? l.filter((s) => s.id === only) : l);
  const instruments = pick(SCENES.filter((s) => s.records));
  const a = slot(instruments), b = slot(pick(SCENES.filter((s) => !s.records)), TURN / 2);
  return (time: number, dt: number) => {
    const one = a(time, dt), two = b(time, dt);
    // The tape: lane k holds the k-th instrument of this round; the one playing records as it goes. The ninth
    // turn of a round plays the takes back into the album, and they fade.
    const pass = one.key % (TAKES + 1), bouncing = pass === TAKES;
    const pos = one.t / TURN, bin = Math.min(BINS - 1, Math.floor(pos * BINS));
    const lanes = Array.from({ length: TAKES }, (_, k) => {
      const full = take(instruments[(one.key - pass + k) % instruments.length]);
      return k < pass ? full : k === pass ? upTo(full, bin) : new Float32Array(BINS);
    });
    const mix = Float32Array.from({ length: BINS }, (_, b) => Math.min(1, lanes.reduce((m, l) => m + l[b], 0) / TAKES * 1.8));
    return {
      slots: [one, two], bouncing, held: one.held,
      screen: two.t < one.t ? two : one, // the one that came on last
      tape: renderTape({ pos, recording: bouncing ? -1 : pass, spin: time * 0.6, takes: lanes,
        fade: bouncing ? Math.min(1, (TURN - one.t) / 1.5) : 1 }),
      album: renderAlbum({ recording: bouncing && one.t < TURN - 0.2, pos: bouncing ? one.t : TURN, length: bouncing ? one.t : TURN,
        full: TURN, peaks: bouncing ? upTo(mix, bin) : mix }),
    };
  };
}

/** A splash stepped from 0 to `t` at 30 frames a second, and its frame there. */
function at(t: number, only?: string | null) {
  const step = splash(only);
  for (let u = 0; u < t; u += 1 / 30) step(u, u ? 1 / 30 : 0);
  return { step, frame: step(t, 1 / 30) };
}

const frame = shallowRef(at(START).frame);
let raf = 0;
onMounted(() => {
  const q = new URLSearchParams(location.search), held = Number(q.get("at"));
  const { step, frame: first } = at(held > 0 ? held : START, q.get("only"));
  frame.value = first;
  if (held > 0 || matchMedia("(prefers-reduced-motion: reduce)").matches) return;
  let last = START, zero = -1;
  const tick = (ms: number) => {
    if (zero < 0) zero = ms / 1000 - START;
    const time = ms / 1000 - zero;
    frame.value = step(time, Math.min(0.1, time - last));
    last = time;
    raf = requestAnimationFrame(tick);
  };
  raf = requestAnimationFrame(tick);
});
onBeforeUnmount(() => cancelAnimationFrame(raf));

const screen = "relative aspect-[344/190] [&>svg]:absolute [&>svg]:inset-0 [&>svg]:size-full [&>svg]:overflow-visible";
const caption = "truncate border-t-2 border-line pt-1.5 font-px text-px1 text-dim sm:pt-2.5 sm:text-px2";
const fade = (on: boolean) => ["transition duration-450", on ? "opacity-100" : "translate-y-1.5 opacity-0"];
</script>

<template>
  <div>
    <Unit class="mx-auto my-10 block h-auto w-[min(1000px,100%)]" :screen="frame.screen.svg" :crumb="frame.screen.scene.crumb" :held="frame.held" />
    <div class="grid grid-cols-3 items-end gap-3 sm:gap-[clamp(16px,3vw,48px)]">
      <figure v-for="(s, k) in frame.slots" :key="k" class="flex min-w-0 flex-col gap-2 sm:gap-4">
        <div :class="screen" data-allow-mismatch>
          <Transition enter-active-class="transition duration-450 ease-out" enter-from-class="translate-y-1.5 opacity-0"
            leave-active-class="transition duration-450 ease-in" leave-to-class="-translate-y-1.5 opacity-0">
            <svg :key="s.key" viewBox="0 0 320 136" role="img" :aria-label="s.scene.label" v-html="s.svg" />
          </Transition>
        </div>
        <figcaption :class="caption">{{ s.scene.crumb }}</figcaption>
      </figure>
      <figure class="flex min-w-0 flex-col gap-2 sm:gap-4">
        <div :class="screen">
          <svg :class="fade(!frame.bouncing)" :viewBox="`${TAPE_VIEW.x} ${TAPE_VIEW.y} ${TAPE_VIEW.w} ${TAPE_VIEW.h}`" role="img"
            aria-label="An eight-track tape, taking a track for each instrument" v-html="frame.tape" />
          <svg :class="fade(frame.bouncing)" viewBox="0 0 320 136" role="img" aria-label="The album, the tape bounced to it" v-html="frame.album" />
        </div>
        <figcaption :class="caption">{{ frame.bouncing ? "ALBUM / RECORDER" : "MULTITRACK / TAPE" }}</figcaption>
      </figure>
    </div>
  </div>
</template>
