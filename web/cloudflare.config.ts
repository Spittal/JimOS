// jimos.biz on Cloudflare (ADR 0022): one Worker (the Astro app), D1 for the registry, R2 for its files.
// The account is cf's own selection (`cf auth`), or CLOUDFLARE_ACCOUNT_ID; it isn't written here.
// Local first: `npm run dev` runs all of it in workerd with local D1 and R2 (web/.cloudflare/); nothing deploys
// until the owner says so.
import { bindings, defineConfig } from "cf/config";

export const LOCAL_DB_ID = "00000000-0000-4000-8000-00000000d1d1";

export default defineConfig({
  worker: {
    name: "jimos-web",
    compatibilityDate: "2026-12-01",
    compatibilityFlags: ["nodejs_compat"],
    entrypoint: "@astrojs/cloudflare/entrypoints/server",
    env: {
      // The id is a placeholder until the database is created on Cloudflare (at the first deploy): local D1 keys
      // its copy by it, and `npm run db:migrate:local` needs one.
      DB: bindings.d1({ name: "jimos-registry", id: LOCAL_DB_ID }),
      FILES: bindings.r2({ name: "jimos-files" }),
      // The registry's master key, as its SHA-256 (src/registry/auth.ts): locally in .dev.vars, written by
      // `npm run registry -- key`; on Cloudflare a secret. Unset, there is no master key.
      REGISTRY_ROOT_KEY_SHA256: bindings.secret(),
    },
  },
});
