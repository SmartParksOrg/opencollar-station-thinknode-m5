// The order of the Flash page's three steps: what is done, what is to do now, and what
// waits. No browser API is used here, so the tests run this file in Node.

/** What the one firmware of the page is, in a few words. The page adds its version. */
export const NOTE = "The latest OpenCollar firmware:";

export class FlashFlow {
  constructor() {
    this.connected = false;
  }

  /** A USB device was picked. */
  connect() {
    this.connected = true;
  }

  /** The device is gone, or another one is wanted. */
  disconnect() {
    this.connected = false;
  }

  /** Flashing may start: a device is connected. There is one firmware, so nothing is left to choose. */
  get ready() {
    return this.connected;
  }

  /** Each step as "done", "now" (the one to do) or "later" (waits for a step before it). */
  steps() {
    return this.connected ? { connect: "done", firmware: "done", flash: "now" } : { connect: "now", firmware: "later", flash: "later" };
  }
}
