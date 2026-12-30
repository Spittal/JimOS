import { defineConfig } from "astro/config";
import cloudflare from "@astrojs/cloudflare";
import vue from "@astrojs/vue";
import tailwindcss from "@tailwindcss/vite";
import mdx from "@astrojs/mdx";

// The site (ADR 0022): pages are prerendered HTML unless they say `export const prerender = false` (the API, the
// registry's own pages); Vue only where a page needs script.
export default defineConfig({
  site: "https://jimos.biz",
  // No Images binding and no KV for sessions (ADR 0022: D1 and R2 only): screens are PNGs served as they are, and
  // sessions are the registry's own, in D1.
  adapter: cloudflare({ imageService: "passthrough" }),
  session: false,
  integrations: [vue(), mdx()],
  devToolbar: { enabled: false },
  // Tailwind 4 through its Vite plugin (the owner, 2026-12-14); its theme is in src/ui/global.css.
  // fs.allow: the docs' images are outside web/, which the dev server refuses otherwise.
  vite: { plugins: [tailwindcss()], server: { fs: { allow: [".", "../tests/ui/golden"] } } },
});
