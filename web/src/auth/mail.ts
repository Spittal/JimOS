// Email from accounts@jimos.biz (ADR 0024): Cloudflare's Email Service, plain text, one link. Locally, the message is
// written to the dev server's log instead of sent.
import { env } from "cloudflare:workers";

const FROM = { name: "JimOS", email: "accounts@jimos.biz" };

export async function send(to: string, subject: string, text: string) {
  if (import.meta.env.DEV) {
    console.log(`\n[mail] to ${to}: ${subject}\n${text}\n`);
    return;
  }
  await env.EMAIL.send({ from: FROM, to, subject, text });
}

const SIGN = "\n\nJimOS\nhttps://jimos.biz/\n";

export const verifyMail = (login: string, link: string) => ({
  subject: "Confirm your email for JimOS",
  text: `Hi ${login},\n\nConfirm this address for your JimOS account (the link works once, for a day):\n\n${link}\n\n` +
    "Until it is confirmed you can sign in, but not publish modules or sign in the CLI. If you didn't make an " +
    "account on jimos.biz, ignore this email." + SIGN,
});

export const resetMail = (login: string, link: string) => ({
  subject: "Reset your JimOS password",
  text: `Hi ${login},\n\nSomeone asked to reset the password of the JimOS account ${login}. Set a new one here ` +
    `(the link works once, for an hour):\n\n${link}\n\nIf it wasn't you, ignore this email: your password stays as it is.` + SIGN,
});
