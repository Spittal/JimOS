// The docs' Markdown, made to work on the site (a Sätteri mdast plugin, Astro 7's Markdown processor):
// - a relative link resolves against the file it is in, as on GitHub, then goes to its page on the site or, for a
//   file the site doesn't show (a source file, a folder), to GitHub;
// - an experiment's number in the text ("E276") links to its entry in docs/further-reading on GitHub, when the entry
//   exists (the notebook isn't rendered on the site), and
//   a decision's ("ADR 0019") to its issue on GitHub.
// The Markdown itself stays as it reads in the repository.
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { defineMdastPlugin } from "satteri";
import { REPO, repoLink } from "./docs-paths.mjs";

const ROOT = path.resolve(fileURLToPath(new URL("../../..", import.meta.url)));
const NOTEBOOK = path.join(ROOT, "docs/further-reading/experiments");
const RAW = REPO.replace("https://github.com/", "https://raw.githubusercontent.com/") + "/";
const entries = new Set(
  fs.readdirSync(NOTEBOOK).filter((f) => /^E\d+\.md$/.test(f)).map((f) => f.slice(0, -3)),
);
// An experiment ("E276") or a decision ("ADR 0019", which is issue #19 on GitHub).
const REF = /\b(?:E(\d{1,4})|ADR (\d{4}))\b/g;
function refUrl(m) {
  if (m[2]) return `${REPO}/issues/${Number(m[2])}`;
  const id = `E${m[1]}`;
  return entries.has(id) ? `${REPO}/blob/main/docs/further-reading/experiments/${id}.md` : null;
}

function rewrite(url, from) {
  if (!url || /^([a-z]+:|#|\/)/i.test(url)) return url;
  const [p, hash = ""] = url.split(/(?=#)/);
  const abs = path.resolve(path.dirname(from), decodeURIComponent(p));
  const rel = path.relative(ROOT, abs).split(path.sep).join("/");
  if (rel.startsWith("..")) return url;
  let isDir = false;
  try { isDir = fs.statSync(abs).isDirectory(); } catch { /* a missing file: link it anyway */ }
  return repoLink(rel, hash.toLowerCase(), isDir);
}

function inLink(node, ctx) {
  for (let p = ctx.parent(node); p && p.type !== "root"; p = ctx.parent(p)) {
    if (p.type === "link" || p.type === "linkReference") return true;
  }
  return false;
}

/** For one document: null (left out) when it isn't one of the repository's files. */
export default function docsLinks({ fileURL }) {
  if (!fileURL) return null;
  const from = fileURLToPath(fileURL);
  if (path.relative(ROOT, from).startsWith("..")) return null;
  const fix = (node, ctx) => {
    const url = rewrite(node.url, from);
    if (url !== node.url) ctx.setProperty(node, "url", url);
  };
  return defineMdastPlugin({
    name: "jimos-docs-links",
    link: fix,
    definition: fix,
    image(node, ctx) {
      const url = rewrite(node.url, from).replace(`${REPO}/blob/`, RAW);
      if (url !== node.url) ctx.setProperty(node, "url", url);
    },
    text(node, ctx) {
      if (!REF.test(node.value)) return;
      REF.lastIndex = 0;
      if (inLink(node, ctx)) return;
      const parts = [];
      let last = 0;
      for (const m of node.value.matchAll(REF)) {
        const url = refUrl(m);
        if (!url) continue;
        if (m.index > last) parts.push({ type: "text", value: node.value.slice(last, m.index) });
        parts.push({ type: "link", url, data: { hProperties: { className: ["ref"] } },
          children: [{ type: "text", value: m[0] }] });
        last = m.index + m[0].length;
      }
      if (!parts.length) return;
      if (last < node.value.length) parts.push({ type: "text", value: node.value.slice(last) });
      ctx.replaceNode(node, parts);
    },
  });
}
