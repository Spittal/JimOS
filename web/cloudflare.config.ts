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
      // Accounts (src/auth/, ADR 0024). Email from accounts@jimos.biz: confirming an address, resetting a password.
      EMAIL: bindings.sendEmail({ allowedSenderAddresses: ["accounts@jimos.biz"] }),
      // Signing up, signing in, a reset asked for, a CLI starting a login: at most 10 a minute for each key (an
      // address, a username), counted by each Cloudflare location (src/auth/limits.ts).
      RATE_AUTH: bindings.rateLimit({ namespace: "1001", simple: { limit: 10, period: 60 } }),
      // Turnstile on sign-up, sign-in and reset requests: the widget jimos-web (its site key is public; its secret
      // isn't). Locally, Cloudflare's test keys that always pass (src/auth/human.ts).
      TURNSTILE_SITE_KEY: bindings.text("0x4AAAAAAGxQAp98kPbkeeuu"),
      TURNSTILE_SECRET: bindings.secret(),
    },
  },
});
