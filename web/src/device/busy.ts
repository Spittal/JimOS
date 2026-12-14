// What the device page is doing on the unit, if anything: the screen's refresh waits while it is busy, and the buttons
// say so. One thing at a time (the unit's transfers are queued anyway; this is for the page to show it).
import { ref } from "vue";

export const busy = ref("");

export async function work<T>(label: string, job: () => Promise<T>): Promise<T> {
  busy.value = label;
  try {
    return await job();
  } finally {
    busy.value = "";
  }
}
