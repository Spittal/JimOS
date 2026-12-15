// The registry's log (ADR 0023, ADR 0024; migrations/0003's comment has the vocabulary, 0004 adds accounts' own): one row a change, in the same D1 batch
// as the change, so a change without its event can't happen. Never updated or deleted (triggers refuse it).
import type { Principal } from "./auth.ts";

export const ACTIONS = [
  "release.publish", "release.yank", "release.unyank",
  "module.hide", "module.show", "module.edit",
  "user.create", "user.signin", "user.signout", "user.admin.grant", "user.admin.revoke", "user.suspend", "user.restore",
  "user.email.verify", "user.email.change", "user.password.change", "user.password.reset",
  "user.totp.enable", "user.totp.disable", "user.totp.clear",
  "cli.approve", "cli.deny",
  "token.create", "token.revoke",
  "namespace.reserve", "namespace.transfer", "namespace.member.add", "namespace.member.remove",
] as const;
export type Action = (typeof ACTIONS)[number];
export type TargetType = "release" | "module" | "user" | "token" | "namespace";

/** Who did it and through what: a principal (a token or a signed-in browser), or the registry itself. */
export type Actor = Pick<Principal, "userId" | "tokenId" | "via" | "ray" | "country">;

export function event(db: D1Database, who: Actor, action: Action, target: [TargetType, string | number], detail?: unknown) {
  return db.prepare(
    `INSERT INTO events (actor_id, token_id, via, action, target_type, target_id, detail, ray, country)
     VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)`,
  ).bind(who.userId, who.tokenId, who.via, action, target[0], String(target[1]),
    detail === undefined ? null : JSON.stringify(detail), who.ray, who.country);
}

/** What a request says of where it came from: Cloudflare's ray id and the visitor's country, nothing more. */
export function origin(request: Request): { ray: string | null; country: string | null } {
  const cf = (request as unknown as { cf?: { country?: string } }).cf;
  return { ray: request.headers.get("cf-ray"), country: cf?.country ?? null };
}
