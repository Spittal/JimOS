// Where each of the repository's Markdown files lands on the site, and where every other file it links to goes. The
// docs are the repository's own Markdown (ADR 0022), read in place: nothing is copied into web/.
//
// Shared by the content collection (src/content.config.ts), the link rewriter (remark-docs.mjs) and the pages, so a
// file and the links to it always agree. Plain JavaScript, because astro.config.mjs imports it.

export const REPO = "https://github.com/Spittal/JimOS";

/** The files the site shows, relative to the repository's root. */
export const DOC_FILES = ["README.md", "SAFETY.md", "CONTRIBUTING.md", "docs/**/*.md", "!docs/research/**", "!docs/further-reading/**"];

/** A repository path ("docs/hardware/keys.md") to its id on the site ("hardware/keys"); null if the site doesn't
 *  show it. The id is the URL under /docs/, without its slashes; the repository's README is "index", at /docs/. */
export function docId(path) {
  const p = path.replace(/^\.?\//, "");
  if (p === "README.md") return "index";
  if (p === "SAFETY.md") return "safety";
  if (p === "CONTRIBUTING.md") return "contributing";
  const m = p.match(/^docs\/(.+)\.md$/);
  if (!m || m[1].startsWith("research/") || m[1].startsWith("further-reading/")) return null;
  return m[1].replace(/(^|\/)README$/, "").replace(/\/$/, "").toLowerCase();
}

/** An id to its URL. */
export const docUrl = (id) => (id === "index" ? "/docs/" : `/docs/${id}/`);

/** Any repository path to where a link to it should go: its page if the site shows it, else the file on GitHub. */
export function repoLink(path, hash = "", isDir = false) {
  const id = docId(path);
  if (id !== null) return docUrl(id) + hash;
  return `${REPO}/${isDir ? "tree" : "blob"}/main/${path.replace(/\/$/, "")}${hash}`;
}
