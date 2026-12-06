// The order of the Flash page's three steps: what is done, what is to do now, and what
// waits. No browser API is used here, so the tests run this file in Node.

/** What each firmware is, in one line, by its manifest. */
export const NOTES = {
  "manifest.json": "Receive only: listens to trackers and never transmits.",
  "manifest-lp0.json": "LP0 station, test firmware: takes offloads and transmits.",
};

export class FlashFlow {
  constructor() {
    this.connected = false;
    this.chosen = false;
  }

  /** A USB device was picked. */
  connect() {
    this.connected = true;
  }

  /** The device is gone, or another one is wanted. */
  disconnect() {
    this.connected = false;
  }

  /** A firmware is selected. One always is, so this only matters once. */
  choose() {
    this.chosen = true;
  }

  /** Flashing may start: a device is connected and a firmware is selected. */
  get ready() {
    return this.connected && this.chosen;
  }

  /** Each step as "done", "now" (the one to do) or "later" (waits for an earlier step). */
  steps() {
    if (!this.connected) return { connect: "now", firmware: "later", flash: "later" };
    return { connect: "done", firmware: this.chosen ? "done" : "now", flash: this.ready ? "now" : "later" };
  }
}
