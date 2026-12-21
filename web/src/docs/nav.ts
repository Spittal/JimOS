import { REPO } from "@/docs/paths.mjs";

// The docs' sidebar: the sections, in order, and the pages in each by their id (src/docs/paths.mjs). A page left
// out still has its URL and its links; it just isn't listed. Labels are in the unit's font, which has capitals,
// digits and a few signs only (" !'#%&()+,-./:<=>?_"), so they are written here rather than taken from each title.

export interface NavPage { id: string; label: string }
export interface NavSection { label: string; pages: NavPage[] }

export const NAV: NavSection[] = [
  {
    label: "START",
    pages: [
      { id: "index", label: "JIMOS" },
      { id: "first-flash", label: "THE FIRST FLASH" },
      { id: "safety", label: "SAFETY" },
      { id: "contributing", label: "CONTRIBUTING" },
    ],
  },
  {
    label: "MODULES",
    pages: [
      { id: "modules", label: "WRITING A MODULE" },
      { id: "drawing", label: "DRAWING A SCREEN" },
      { id: "ui-guidelines", label: "UI GUIDELINES" },
      { id: "ui-gallery", label: "WIDGET GALLERY" },
    ],
  },
  {
    label: "THE CORE",
    pages: [
      { id: "architecture", label: "ARCHITECTURE" },
      { id: "memory", label: "MEMORY" },
      { id: "parallel", label: "WORKING IN PARALLEL" },
      { id: "safety-in-full", label: "SAFETY IN FULL" },
    ],
  },
  {
    label: "THE HARDWARE",
    pages: [
      { id: "hardware", label: "THE BOARD" },
      { id: "hardware/boot-chain", label: "BOOT CHAIN" },
      { id: "hardware/display", label: "DISPLAY" },
      { id: "hardware/audio-codec", label: "AUDIO CODEC" },
      { id: "hardware/keys", label: "KEYS AND ENCODERS" },
      { id: "hardware/i2c-bus", label: "I2C BUS" },
      { id: "hardware/l1-memory", label: "L1 MEMORY" },
      { id: "hardware/references", label: "REFERENCE MANUALS" },
    ],
  },
];

/** Further reading: docs/further-reading on GitHub, not rendered here. Written by AI agents and kept for reference, so
 *  the sidebar gives it one quiet link and nothing more (the owner, 2026-12-14). */
export const FURTHER_READING = `${REPO}/tree/main/docs/further-reading`;
