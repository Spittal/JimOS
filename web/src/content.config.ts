// The docs: the repository's docs/ folder. A folder starting with _ isn't shown (src/docs/nav.ts links it on GitHub).
import { defineCollection } from "astro:content";
import { glob } from "astro/loaders";

const docs = defineCollection({ loader: glob({ pattern: ["**/*.{md,mdx}", "!_*/**"], base: "../docs" }) });

export const collections = { docs };
