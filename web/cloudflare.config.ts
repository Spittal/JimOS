// jimos.biz on Cloudflare (ADR 0022): one Worker (the Astro app), D1 for the registry, R2 for its files.
// The account is cf's own selection (`cf auth`), or CLOUDFLARE_ACCOUNT_ID; it isn't written here.
// `npm run dev` runs all of it in workerd with local D1 and R2 (web/.cloudflare/); `cf deploy` puts it on jimos.biz.
import { bindings, defineConfig } from "cf/config";

/** The registry's database on Cloudflare (local D1 keys its copy by the same id). */
export const DB_ID = "260c6e47-8d4e-49f8-bec9-4e87871e35a9";

export default defineConfig({
  worker: {
    name: "jimos-web",
    compatibilityDate: "2026-12-01",
    compatibilityFlags: ["nodejs_compat"],
    entrypoint: "@astrojs/cloudflare/entrypoints/server",
    domains: ["jimos.biz"],
    env: {
      DB: bindings.d1({ name: "jimos-registry", id: DB_ID }),
      FILES: bindings.r2({ name: "jimos-files" }),
      // Sign in with GitHub (src/auth/, ADR 0023): a GitHub OAuth app's id and secret, one app for jimos.biz and one
      // for localhost:4321 (an app has one callback). Locally in .dev.vars; on Cloudflare, secrets. Unset, nobody
      // can sign in, and the rest of the site works.
      GITHUB_CLIENT_ID: bindings.secret(),
      GITHUB_CLIENT_SECRET: bindings.secret(),
    },
  },
});
