// The unit, as every island on a page sees it: one connection, shared (ES modules load once a page, so the header's
// DEVICE, a module's install panel and the device page read the same state). A unit the browser was allowed to use
// before is picked up on its own; the first time, the visitor chooses it in the browser's own prompt (connect()).
import { computed, onMounted, reactive, ref } from "vue";
import { FILTERS, Unit } from "@/device/jimos.ts";

export type State = "unsupported" | "none" | "connecting" | "connected" | "error";

export const unit = reactive({
  state: "none" as State,
  error: "",
  /** Bumped when what is on the unit changes (an install, a removal), so views read it again. */
  changed: 0,
  /** The open unit; null unless state is "connected". */
  link: null as Unit | null,
});

const usb = () => (typeof navigator !== "undefined" ? navigator.usb : undefined);
const ours = (d: USBDevice) => FILTERS.some((f) => d.vendorId === f.vendorId && d.productId === f.productId);

let started = false;

async function attach(device: USBDevice) {
  if (unit.link?.device === device && unit.state === "connected") return;
  unit.state = "connecting";
  unit.error = "";
  const link = new Unit(device);
  try {
    await link.open();
    await link.storage(); // it answers: a JimOS with its developer commands
    unit.link = link as Unit;
    unit.state = "connected";
  } catch (e) {
    await link.close();
    unit.link = null;
    unit.state = "error";
    unit.error = /access|denied|busy|claimed|security/i.test(String(e))
      ? "Another program has your OP-1 open (another tab, or `jimos` on this computer). Close it and try again."
      : "Your OP-1 is plugged in but didn't answer. Is it running JimOS?";
  }
}

/** Watch for the unit: once a page, from any island. */
export function start() {
  if (started) return;
  started = true;
  const api = usb();
  if (!api) {
    unit.state = "unsupported";
    return;
  }
  api.addEventListener("connect", (e) => {
    const d = (e as USBConnectionEvent).device;
    if (ours(d)) void attach(d);
  });
  api.addEventListener("disconnect", (e) => {
    if ((e as USBConnectionEvent).device === unit.link?.device) {
      unit.link = null;
      unit.state = "none";
    }
  });
  void api.getDevices().then((devices) => {
    const d = devices.find(ours);
    if (d) void attach(d);
  });
}

/** The browser's prompt, for the first time on this site. */
export async function connect() {
  const api = usb();
  if (!api) return;
  try {
    await attach(await api.requestDevice({ filters: FILTERS }));
  } catch (e) {
    if ((e as DOMException).name !== "NotFoundError") { // NotFoundError: the prompt was closed
      unit.state = "error";
      unit.error = String((e as Error).message ?? e);
    }
  }
}

/** Let go of it here (it stays allowed: the next visit picks it up again). */
export async function disconnect() {
  const link = unit.link;
  unit.link = null;
  unit.state = "none";
  await link?.close();
}

/** Forget it: the next visit asks again. */
export async function forget() {
  const link = unit.link;
  await disconnect();
  await link?.device.forget?.().catch(() => {});
}

/** The state as an island should draw it: "none" until it has mounted, so its first render is the server's (no unit
 * there) whatever another island has connected meanwhile, then the real one. */
export function useUnit() {
  const mounted = ref(false);
  onMounted(() => {
    mounted.value = true;
    start();
  });
  return computed<State>(() => (mounted.value ? unit.state : "none"));
}
