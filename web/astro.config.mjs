import { defineConfig } from "astro/config";
import cloudflare from "@astrojs/cloudflare";
import vue from "@astrojs/vue";
import tailwindcss from "@tailwindcss/vite";
import { satteri } from "@astrojs/markdown-satteri";
import docsLinks from "./src/lib/docs-links.mjs";

// The site (ADR 0022): pages are prerendered HTML unless they say `export const prerender = false` (the API, the
// registry's own pages); Vue only where a page needs script.
export default defineConfig({
  site: "https://jimos.biz",
  // No Images binding and no KV for sessions (ADR 0022: D1 and R2 only): screens are PNGs served as they are, and
  // sessions are the registry's own, in D1.
  adapter: cloudflare({ imageService: "passthrough" }),
  session: false,
  integrations: [vue()],
  devToolbar: { enabled: false },
  // The docs are the repository's Markdown, its relative links made into the site's (src/lib/docs-links.mjs).
  markdown: { processor: satteri({ mdastPlugins: [docsLinks] }) },
  // Tailwind 4 through its Vite plugin (the owner, 2026-12-14); its theme is in src/styles/global.css.
  vite: { plugins: [tailwindcss()] },
});
