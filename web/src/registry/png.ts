// A module's screen: a PNG of the unit's screen as the simulator draws it, 320 x 160. Checked enough that what is
// served as image/png is a PNG of that size and nothing else (the whole chunk list walked, CRCs included).
import { crc32 } from "./jmod.ts";

export const SCREEN_MAX = 512 * 1024;
const SIGNATURE = [0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a];

/** What is wrong with it, or null. */
export function screenProblem(png: Uint8Array): string | null {
  if (png.length > SCREEN_MAX) return `the screen is bigger than ${SCREEN_MAX} bytes`;
  if (png.length < 8 + 25 + 12 || SIGNATURE.some((b, i) => png[i] !== b)) return "the screen isn't a PNG";
  const view = new DataView(png.buffer, png.byteOffset, png.byteLength);
  const type = (at: number) => String.fromCharCode(...png.subarray(at, at + 4));
  let at = 8, first = true;
  while (at + 12 <= png.length) {
    const length = view.getUint32(at);
    const name = type(at + 4);
    if (!/^[A-Za-z]{4}$/.test(name) || length > png.length - at - 12) return "the screen's PNG is broken";
    if (crc32(png.subarray(at + 4, at + 8 + length)) !== view.getUint32(at + 8 + length)) return "the screen's PNG is damaged";
    if (first) {
      if (name !== "IHDR" || length !== 13) return "the screen's PNG is broken";
      const width = view.getUint32(at + 8), height = view.getUint32(at + 12);
      if (width !== 320 || height !== 160) return `the screen is ${width} x ${height}; the unit's is 320 x 160`;
      first = false;
    }
    at += 12 + length;
    if (name === "IEND") return at === png.length ? null : "the screen's PNG has bytes after its end";
  }
  return "the screen's PNG is cut short";
}
