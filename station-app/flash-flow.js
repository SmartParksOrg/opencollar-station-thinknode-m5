// The order of the Flash page's two steps: what is done, what is to do now, and what
// waits. No browser API is used here, so the tests run this file in Node.

/** What the one firmware of the page is, in a line for the person who flashes it. */
export const NOTE = "It listens until it is set up; then it can be an LP0 station or an LP0 tracker, and transmit.";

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

  /** Flashing may start: a device is connected. */
  get ready() {
    return this.connected;
  }

  /** Each step as "done", "now" (the one to do) or "later" (waits for the step before it). */
  steps() {
    return this.connected ? { connect: "done", flash: "now" } : { connect: "now", flash: "later" };
  }
}
