// The OP-1's board, as JimOS knows it: every part, the bus it hangs on, how sure we are, which driver reaches it and
// which services a module uses it through. Drawn by components/BoardMap.astro and listed on the hardware page.
// Positions are a map, not a layout: the board's real geometry was never measured.

export type Bus = "i2c" | "audio" | "video" | "memory" | "usb";
export type Confidence = "verified" | "documented" | "inferred";

export interface Part {
  id: string;            // the anchor on the hardware page
  name: string;          // in the unit's font: capitals, digits, " -./:"
  chip: string;          // what it is
  detail: string;        // one line under the name in the drawing (an address, a size)
  bus: Bus;
  confidence: Confidence;
  about: string;         // one or two sentences for the parts list
  driver?: string;       // its file in platform/op1
  services: string[];    // capabilities in module.json that reach it
  page?: string;         // a docs id with more
  box: [number, number, number, number]; // x, y, w, h in the drawing
}

export const BUS: Record<Bus, { label: string; colour: string }> = {
  i2c: { label: "I2C", colour: "var(--green)" },
  audio: { label: "AUDIO", colour: "var(--orange)" },
  video: { label: "VIDEO", colour: "var(--blue)" },
  memory: { label: "MEMORY", colour: "var(--white)" },
  usb: { label: "USB", colour: "var(--accent)" },
};

// The processor's own blocks, drawn inside it.
export const CPU = {
  id: "cpu", name: "ADSP-BF524C", detail: "BLACKFIN 400 MHZ", box: [340, 180, 280, 220] as [number, number, number, number],
  about: "Analog Devices' Blackfin: one core at 400 MHz with no floating point, 48 KB of L1 code memory and 64 KB of L1 data, and the peripherals below built in. The C in its name means it carries an audio codec on the die.",
  driver: "clocks.c, cache.c, isolate.c", services: ["system"], page: "hardware/l1-memory", confidence: "verified" as Confidence,
};

export const PARTS: Part[] = [
  { id: "display", name: "DISPLAY", chip: "Samsung panel, 320 x 160 seen", detail: "PPI VIDEO + SPI SET-UP", bus: "video",
    confidence: "verified", box: [300, 40, 360, 80], driver: "op1_display.c, panel.c", services: ["screen", "screen-set"],
    page: "hardware/display",
    about: "Streamed as 16-bit RGB video from the PPI, set up over SPI as the boot loader does. 320 x 160 pixels show; the bezel hides 3 columns and 13 rows, the safe area." },
  { id: "sdram", name: "SDRAM", chip: "64 MB", detail: "64 MB, CACHED", bus: "memory", confidence: "verified",
    box: [56, 190, 180, 64], driver: "mem.c, cache.c", services: ["system"], page: "memory",
    about: "Everything that isn't in L1: the core's main loop, modules' big memory, the screen's frame buffers. Shared with the video DMA, so heavy traffic can starve the screen (E40, E103)." },
  { id: "nand", name: "NAND", chip: "Micron MT29F4G08ABBDA, 512 MB", detail: "512 MB, YAFFS2", bus: "memory", confidence: "verified",
    box: [56, 300, 180, 64], driver: "nand_read.c, nand_write.c, yaffs_fs.c", services: ["storage", "samples"], page: "hardware/boot-chain",
    about: "The storage: the boot loader in its first blocks (never written: SAFETY.md), then JimOS's files. A computer sees it in disk mode." },
  { id: "usb", name: "USB", chip: "the processor's USB OTG controller", detail: "MIDI, DISK, LOG", bus: "usb", confidence: "verified",
    box: [740, 190, 164, 64], driver: "usb.c, bulk.c, disk_mode.c", services: ["midi", "power"],
    about: "The Mentor OTG core in the processor. Carries MIDI, disk mode, the log and the developer commands, and tells the power service when the cable carries power." },
  { id: "jacks", name: "JACKS", chip: "line in, headphone out", detail: "IN + OUT, SENSED", bus: "audio", confidence: "verified",
    box: [740, 280, 164, 52], services: ["input", "output"], page: "hardware/audio-codec",
    about: "The codec's line input and headphone output. Each jack's switch is read on expander 0x27 (E198), so the speaker goes quiet when a cable is in." },
  { id: "mic", name: "MIC", chip: "the built-in microphone", detail: "TO THE CODEC", bus: "audio", confidence: "inferred",
    box: [740, 344, 164, 52], services: ["input"], page: "hardware/audio-codec",
    about: "Into the codec's microphone input. The input service routes it, sets its gain and monitors it." },
  { id: "keys", name: "KEYS", chip: "five MCP23017 I/O expanders", detail: "0x20-0x26", bus: "i2c", confidence: "verified",
    box: [40, 480, 128, 64], driver: "keys.c, keys_decode.c", services: [], page: "hardware/keys",
    about: "All 57 keys, the four encoders and the power switch, measured pin by pin on a unit (E38). The core turns them into the events every page receives; no capability needed." },
  { id: "leds", name: "LEDS", chip: "MCP23008 I/O expander", detail: "0x27", bus: "i2c", confidence: "verified",
    box: [176, 480, 96, 64], driver: "leds.c", services: ["output", "input"],
    about: "Lights the level LEDs and reads the two jack switches." },
  { id: "power", name: "POWER", chip: "Linear LTC3576 power manager", detail: "0x09", bus: "i2c", confidence: "inferred",
    box: [280, 480, 96, 64], services: ["power"],
    about: "Charger, USB power and three regulators. JimOS writes only what the boot loader writes (SAFETY.md S4): a wrong value here could harm the unit." },
  { id: "gauge", name: "GAUGE", chip: "Linear LTC2941 coulomb counter", detail: "0x64", bus: "i2c", confidence: "inferred",
    box: [384, 480, 96, 64], driver: "gauge.c", services: ["power"],
    about: "Counts the charge in and out of the battery, read every 8 s. The percentage is still an estimate (E67)." },
  { id: "motion", name: "MOTION", chip: "ADXL345-style accelerometer", detail: "0x53", bus: "i2c", confidence: "verified",
    box: [488, 480, 96, 64], driver: "accel.c", services: ["motion"],
    about: "Three axes in milli-g, read ten times a second while a module wants them (E79)." },
  { id: "volume", name: "VOLUME", chip: "the volume knob, read as a value", detail: "0x54", bus: "i2c", confidence: "inferred",
    box: [592, 480, 96, 64], driver: "volume.c", services: ["output"],
    about: "Moves no expander pin; it is read over I2C at 0x54 (E38, E52). The output service shows where it is." },
  { id: "radio", name: "RADIO", chip: "Silicon Labs Si4704 FM receiver", detail: "0x11", bus: "i2c", confidence: "verified",
    box: [696, 480, 96, 64], driver: "radio.c", services: ["radio", "input"],
    about: "On a flex cable; commands, not registers (E208-E210). Powered only while the input's route is the radio." },
  { id: "amp", name: "AMP", chip: "class-D speaker amplifier", detail: "0x58", bus: "i2c", confidence: "inferred",
    box: [800, 480, 104, 64], services: ["output"],
    about: "Drives the speaker, set up over I2C with the boot loader's values; JimOS turns it off while a cable is in the output jack." },
];

// Inside the processor: the blocks the buses leave from. x, y relative to the drawing.
export const CPU_BLOCKS: { id: string; name: string; bus: Bus; box: [number, number, number, number]; page?: string }[] = [
  { id: "ppi", name: "PPI", bus: "video", box: [440, 254, 80, 26] },
  { id: "ebiu", name: "SDRAM", bus: "memory", box: [356, 254, 76, 26] },
  { id: "nfc", name: "NAND", bus: "memory", box: [356, 314, 76, 26] },
  { id: "usb-otg", name: "USB", bus: "usb", box: [528, 254, 76, 26] },
  { id: "codec", name: "CODEC", bus: "audio", box: [528, 314, 76, 26], page: "hardware/audio-codec" },
  { id: "twi", name: "TWI", bus: "i2c", box: [440, 314, 80, 26], page: "hardware/i2c-bus" },
  { id: "rtc", name: "RTC", bus: "memory", box: [356, 354, 76, 26] },
];

export const RTC = {
  id: "rtc", name: "RTC", chip: "the processor's real-time clock", services: ["time", "time-set"], driver: "rtc.c",
  about: "Built into the processor and kept by the battery: the date and the time of day. Setting it is its own capability (SAFETY.md S11).",
};
export const CODEC = {
  id: "codec", name: "CODEC", chip: "SSM2603-compatible, inside the BF524C", services: ["output", "input", "tracks"], driver: "codec.c, audio_op1.c",
  about: "24-bit stereo in and out at 44.1 kHz, over SPORT0 as I2S; controlled over I2C at 0x1A. Every sound JimOS makes leaves through it.",
};
