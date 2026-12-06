// The order of the Flash page's steps. Run with: node --test tests/web/*.test.mjs

import assert from "node:assert/strict";
import { test } from "node:test";

import { FlashFlow, NOTES } from "../../station-app/flash-flow.js";

test("nothing can be flashed before a device is connected", () => {
  const flow = new FlashFlow();
  flow.choose(); // a firmware is always selected
  assert.equal(flow.ready, false);
  assert.deepEqual(flow.steps(), { connect: "now", firmware: "later", flash: "later" });
});

test("a connected device opens the firmware choice and the flash button", () => {
  const flow = new FlashFlow();
  flow.choose();
  flow.connect();
  assert.equal(flow.ready, true);
  assert.deepEqual(flow.steps(), { connect: "done", firmware: "done", flash: "now" });
});

test("a pulled cable takes the page back to step 1", () => {
  const flow = new FlashFlow();
  flow.choose();
  flow.connect();
  flow.disconnect();
  assert.equal(flow.ready, false);
  assert.deepEqual(flow.steps(), { connect: "now", firmware: "later", flash: "later" });
});

test("without a selected firmware the device alone is not enough", () => {
  const flow = new FlashFlow();
  flow.connect();
  assert.equal(flow.ready, false);
  assert.deepEqual(flow.steps(), { connect: "done", firmware: "now", flash: "later" });
});

test("both firmwares are described", () => {
  assert.match(NOTES["manifest.json"], /never transmits/);
  assert.match(NOTES["manifest-lp0.json"], /transmits/);
});
