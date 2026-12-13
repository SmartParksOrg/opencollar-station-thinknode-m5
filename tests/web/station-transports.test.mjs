// Which serial ports the browser offers. Run with: node --test tests/web/*.test.mjs

import assert from "node:assert/strict";
import { test } from "node:test";

import { USB_SERIAL_FILTERS, requestSerialPort } from "../../station-app/station-transports.js";

test("every filter names a maker of USB serial adapters, so a built-in port is left out", () => {
  assert.ok(USB_SERIAL_FILTERS.length > 0);
  for (const filter of USB_SERIAL_FILTERS) {
    assert.deepEqual(Object.keys(filter), ["usbVendorId"]);
    assert.ok(Number.isInteger(filter.usbVendorId) && filter.usbVendorId > 0 && filter.usbVendorId <= 0xffff);
  }
});

test("the maker of the CH340K is among them", () => {
  assert.ok(USB_SERIAL_FILTERS.some((filter) => filter.usbVendorId === 0x1a86));
});

test("the browser is asked with the filters", async (t) => {
  const asked = [];
  const port = {};
  const had = Object.getOwnPropertyDescriptor(globalThis, "navigator");
  Object.defineProperty(globalThis, "navigator", {
    configurable: true,
    value: { serial: { requestPort: async (options) => (asked.push(options), port) } },
  });
  t.after(() => (had ? Object.defineProperty(globalThis, "navigator", had) : delete globalThis.navigator));
  assert.equal(await requestSerialPort(), port);
  assert.deepEqual(asked, [{ filters: USB_SERIAL_FILTERS }]);
});
