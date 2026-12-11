// The order of the Flash page's steps. Run with: node --test tests/web/*.test.mjs

import assert from "node:assert/strict";
import { test } from "node:test";

import { FlashFlow, NOTE } from "../../station-app/flash-flow.js";

test("nothing can be flashed before a device is connected", () => {
  const flow = new FlashFlow();
  assert.equal(flow.ready, false);
  assert.deepEqual(flow.steps(), { connect: "now", flash: "later" });
});

test("a connected device opens the flash button", () => {
  const flow = new FlashFlow();
  flow.connect();
  assert.equal(flow.ready, true);
  assert.deepEqual(flow.steps(), { connect: "done", flash: "now" });
});

test("a pulled cable takes the page back to step 1", () => {
  const flow = new FlashFlow();
  flow.connect();
  flow.disconnect();
  assert.equal(flow.ready, false);
  assert.deepEqual(flow.steps(), { connect: "now", flash: "later" });
});

test("the page says that its one firmware can transmit", () => {
  assert.match(NOTE, /station/);
  assert.match(NOTE, /tracker/);
  assert.match(NOTE, /transmit/);
});
