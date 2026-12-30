// The docs' sidebar, from what is in docs/: each page by its # title (up to a colon), each folder a section.
import { getCollection } from "astro:content";

export const docUrl = (id: string) => (id === "index" ? "/docs/" : `/docs/${id}/`);
const label = (name: string) => name.replace(/[_-]/g, " ").trim().toUpperCase();

const pages = (await getCollection("docs"))
  .map(({ id, body }) => ({
    id,
    label: (body?.match(/^# ([^:\n]+)/m)?.[1] ?? id).toUpperCase(),
    section: id.includes("/") ? label(id.slice(0, id.lastIndexOf("/"))) : "",
  }))
  .sort((a, b) => Number(b.id === "index") - Number(a.id === "index") || a.label.localeCompare(b.label));

export const NAV = [...new Set(pages.map((p) => p.section))].sort()
  .map((section) => ({ label: section, pages: pages.filter((p) => p.section === section) }));

/** The folders starting with _, on GitHub. */
export const HIDDEN = [...new Set(Object.keys(import.meta.glob("../../../docs/_*/*.md")).map((f) => f.split("/").at(-2)!))]
  .map((dir) => ({ label: label(dir), href: `https://github.com/Spittal/JimOS/tree/main/docs/${dir}` }));
