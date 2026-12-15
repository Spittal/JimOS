// The admin's tables, drawn as the module page's versions table.
export const table = "w-full border-collapse text-sm";
export const head = "font-px text-px2 text-dim [&>th]:border-b-2 [&>th]:border-line [&>th]:py-2 [&>th]:pr-4 [&>th]:text-left [&>th]:font-normal";
export const row = "align-top [&>td]:border-b [&>td]:border-line [&>td]:py-2 [&>td]:pr-4";
export const h1 = "mb-6 font-px text-px4 text-bright";
export const h2 = "mt-10 mb-4 font-px text-px3 text-bright";
export const input = "min-w-0 border-2 border-line bg-black px-3 py-1.5 text-sm text-bright placeholder:text-dim focus:border-orange focus:outline-none";
export const small = "cursor-pointer border-2 px-2 py-0.5 font-px text-px2";
export const when = (iso: string | null) => (iso ? iso.replace("T", " ").replace(/:\d\dZ$/, "") : "");
