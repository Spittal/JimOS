// The docs: the repository's own Markdown, read where it is (ADR 0022). Which files, and the id each gets, are in
// src/lib/docs-paths.mjs.
import { defineCollection } from "astro:content";
import { glob } from "astro/loaders";
import { DOC_FILES, docId } from "./lib/docs-paths.mjs";

const docs = defineCollection({
  loader: glob({
    pattern: DOC_FILES,
    base: "..",
    generateId: ({ entry }) => docId(entry) ?? entry,
  }),
});

export const collections = { docs };
