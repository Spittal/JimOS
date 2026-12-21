// The clock (modules/clock/clock.c, draw_page()) laid on the floor: the weekday small and dim, the date in blue and
// green, the time largest in white and orange, the seconds dim, the line under it. The visitor's own date and time,
// ticking; the parts raised off the glass, the seconds' digits lifting as they change.
import type { Scene } from "@/home/splash/scene";
import { BLACK, ENC, GREY, css, glass, mix, stage, text, textWidth } from "@/home/splash/page";

const DAYS = ["sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"];
const DATE_SCALE = 3, TIME_SCALE = 4, GLYPH_H = 7;
const CX = 160, TOP = 10;
const DATE_Y = TOP + 14, TIME_Y = DATE_Y + GLYPH_H * DATE_SCALE + 14, LINE_Y = TIME_Y + GLYPH_H * TIME_SCALE + 16;
const LINE = "turn to change the date and the time";
const RAISE = 2.5;
const [blue, green, white, orange] = ENC;

const two = (v: number) => String(v).padStart(2, "0");

export const clock: Scene = {
  id: "clock", crumb: "UTILITIES / CLOCK", label: "The clock page, showing the time now",
  create() {
    const s = stage(0, TOP - 4, 320, LINE_Y + 12, RAISE + 4);
    const still = s.open + glass(s, 0, TOP - 4, 320, LINE_Y + 12) +
      `<g transform="${s.flat(0)}">${text(CX - textWidth(1, LINE) / 2, LINE_Y, 1, LINE, GREY)}</g>`;
    /** Text standing off the glass: its walls, the text stacked under its top, dimmer. */
    const raised = (x: number, y: number, scale: number, words: string, c: number, h = RAISE) => {
      let out = "";
      for (let z = 0; z < h; z += 0.5) out += `<g transform="${s.flat(z)}">${text(x, y, scale, words, css(mix(BLACK, c, 70)))}</g>`;
      return out + `<g transform="${s.flat(h)}">${text(x, y, scale, words, c)}</g>`;
    };
    return {
      render() {
        const now = new Date();
        const weekday = DAYS[now.getDay()];
        let out = still + `<g transform="${s.flat(0)}">${text(CX - textWidth(1, weekday) / 2, TOP, 1, weekday, GREY)}</g>`;
        // The date: the year and month blue, the day green, the dashes dim.
        const date: Array<[string, number]> = [[String(now.getFullYear()), blue], ["-", GREY], [two(now.getMonth() + 1), blue], ["-", GREY], [two(now.getDate()), green]];
        let x = CX - textWidth(DATE_SCALE, date.map(([w]) => w).join("")) / 2;
        for (const [w, c] of date) {
          out += raised(x, DATE_Y, DATE_SCALE, w, c, c === GREY ? 1 : RAISE);
          x += textWidth(DATE_SCALE, w) + DATE_SCALE; // jim_text's x after it: its space too
        }
        // The time: the hour white, the minute orange, the seconds dim and lifting as they tick.
        const lift = Math.max(0, 1 - (now.getMilliseconds() / 1000) * 4);
        const time: Array<[string, number, number]> = [
          [two(now.getHours()), white, RAISE], [":", GREY, 1], [two(now.getMinutes()), orange, RAISE], [":", GREY, 1],
          [two(now.getSeconds()), GREY, 1 + lift * 3],
        ];
        x = CX - textWidth(TIME_SCALE, time.map(([w]) => w).join("")) / 2;
        for (const [w, c, h] of time) {
          out += raised(x, TIME_Y, TIME_SCALE, w, c, h);
          x += textWidth(TIME_SCALE, w) + TIME_SCALE;
        }
        return out + "</g>";
      },
    };
  },
};
