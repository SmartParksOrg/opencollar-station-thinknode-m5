// What the Manage page offers for a station's settings. Run with: node --test tests/web/*.test.mjs

import assert from "node:assert/strict";
import { test } from "node:test";

import { bandFor, BANDS, idChoices, milliwatts, signalBars, slotChoices, snap, span, stepFrequency } from "../../station-app/station-settings.js";

test("every region the page offers has a band", () => {
  for (const region of [1, 2, 3, 4, 5, 7, 8, 9, 10, 11, 12, 13]) {
    const [low, high] = BANDS[region];
    assert.ok(low < high, `region ${region}`);
  }
  assert.deepEqual(bandFor(1), { min: 863, max: 870 });
  assert.deepEqual(bandFor("3"), { min: 902, max: 928 });
});

test("a station set outside its region's band is still shown as it is", () => {
  assert.deepEqual(bandFor(1, 869.15), { min: 863, max: 870 });
  assert.deepEqual(bandFor(1, 915.2), { min: 863, max: 916 });
  assert.deepEqual(bandFor(3, 869.15), { min: 869, max: 928 });
});

test("the slider moves over a grid of 25 kHz inside the band", () => {
  const band = bandFor(1);
  assert.equal(snap(869.1512, band), 869.15);
  assert.equal(snap(869.163, band), 869.175);
  assert.equal(snap(862.2, band), 863);
  assert.equal(snap(871, band), 870);
});

test("plus and minus go one step, and stop at the band's ends", () => {
  const band = bandFor(1);
  assert.equal(stepFrequency(869.15, 1, band), 869.175);
  assert.equal(stepFrequency(869.15, -1, band), 869.125);
  assert.equal(stepFrequency(870, 1, band), 870);
  assert.equal(stepFrequency(863, -1, band), 863);
  // From a frequency between two grid points, a step goes to the next grid point.
  assert.equal(stepFrequency(869.16, 1, band), 869.175);
  assert.equal(stepFrequency(869.16, -1, band), 869.15);
  // Many steps do not drift off the grid.
  let mhz = 863;
  for (let i = 0; i < 280; i++) mhz = stepFrequency(mhz, 1, band);
  assert.equal(mhz, 870);
});

test("a power is also given in milliwatts", () => {
  assert.equal(milliwatts(22), "158 mW");
  assert.equal(milliwatts(14), "25 mW");
  assert.equal(milliwatts(0), "1.0 mW");
  assert.equal(milliwatts(-9), "0.13 mW");
});

test("reply slots and ids come as choices", () => {
  assert.deepEqual(slotChoices(10).slice(0, 3), [1, 2, 3]);
  assert.equal(slotChoices(10).length, 16);
  assert.equal(slotChoices(40).at(-1), 40); // a station with more slots keeps its number
  assert.deepEqual(idChoices(3), [0, 1, 2]);
  assert.deepEqual(idChoices(0), []);
});

test("signal and time in a few characters", () => {
  assert.deepEqual([-70, -90, -100, -110, -125].map(signalBars), [4, 4, 3, 2, 1]);
  assert.deepEqual([0, 12, 89, 90, 1260, 5400, 86400].map(span), ["0 s", "12 s", "89 s", "2 min", "21 min", "2 h", "24 h"]);
});
