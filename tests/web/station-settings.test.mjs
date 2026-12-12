// What the Manage page offers for a station's settings. Run with: node --test tests/web/*.test.mjs

import assert from "node:assert/strict";
import { test } from "node:test";

import { gnssCommand, GNSS_CHOICES, bandFor, BANDS, idChoices, milliwatts, signalBars, slotChoices, snap, span, stepFrequency, TRACKER_INTERVALS, trackerCommand, decodeReport, frameSummary, mapUrl, reportText, trackerLogCsv } from "../../station-app/station-settings.js";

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

// ---- the settings file ----

import { readSettingsFile, settingsFile } from "../../station-app/station-settings.js";
import { DemoStation } from "../../station-app/station-demo.js";
import { Station } from "../../station-app/station-protocol.js";

// What `lp0 get` answers, with a made-up key.
const LP0 = {
  key: "000102030405060708090A0B0C0D0E0F", id: "2", count: "10", region: "1", bounds: "1",
  listen_hz: "869150000", answer_hz: "869525000", sf: "7", bw: "250", cr: "1", power: "14", cycled: "1", active: "1",
};
const ABOUT = { eui: "012345FFFE6789AB", firmware: "0.1.0-dev", now: new Date("2026-12-06T12:00:00.500Z") };

test("an export holds the settings, and the key only when asked for", () => {
  const withKey = settingsFile(LP0, { ...ABOUT, includeKey: true });
  assert.equal(withKey.name, "opencollar-station-012345FFFE6789AB-settings.json");
  const file = JSON.parse(withKey.text);
  assert.deepEqual(
    { type: file.type, version: file.version, exported: file.exported, station: file.station },
    { type: "opencollar-station-settings", version: 1, exported: "2026-12-06T12:00:00Z", station: "012345FFFE6789AB" },
  );
  assert.deepEqual(file.lp0, {
    key: LP0.key, id: 2, slots: 10, region: 1, bounds: 1, listen_hz: 869150000, answer_hz: 869525000, sf: 7, bw: 250, cr: 1, power: 14,
  });
  const without = settingsFile(LP0, { ...ABOUT, includeKey: false });
  assert.ok(!without.text.includes(LP0.key));
  assert.ok(!("key" in JSON.parse(without.text).lp0));
});

test("a station without key and place exports neither", () => {
  const file = JSON.parse(settingsFile({ ...LP0, key: "none", id: "0", count: "0" }, { ...ABOUT, includeKey: true }).text);
  assert.deepEqual(Object.keys(file.lp0), ["region", "bounds", "listen_hz", "answer_hz", "sf", "bw", "cr", "power"]);
});

test("an import gives the commands, radio settings first", () => {
  const read = readSettingsFile(settingsFile(LP0, { ...ABOUT, includeKey: true }).text);
  assert.deepEqual(read.commands, [
    "lp0 set region=1 bounds=1 listen_hz=869150000 answer_hz=869525000 sf=7 bw=250 cr=1 power=14",
    "lp0 place 2 10",
    `lp0 key ${LP0.key}`,
  ]);
  assert.deepEqual([read.hasKey, read.hasPlace, read.station], [true, true, "012345FFFE6789AB"]);
  const without = readSettingsFile(settingsFile(LP0, { ...ABOUT, includeKey: false }).text);
  assert.equal(without.commands.length, 2);
  assert.equal(without.hasKey, false);
});

test("a file that cannot be right is refused as a whole", () => {
  const good = JSON.parse(settingsFile(LP0, { ...ABOUT, includeKey: true }).text);
  const broken = (change) => {
    const file = structuredClone(good);
    change(file);
    return JSON.stringify(file);
  };
  assert.throws(() => readSettingsFile("not json"), /not a settings file/);
  assert.throws(() => readSettingsFile('{"type": "something-else", "lp0": {}}'), /not a settings file/);
  assert.throws(() => readSettingsFile(broken((file) => (file.version = 2))), /newer kind/);
  assert.throws(() => readSettingsFile(broken((file) => (file.lp0.power = 30))), /"power"/);
  assert.throws(() => readSettingsFile(broken((file) => (file.lp0.sf = "7"))), /"sf"/);
  assert.throws(() => readSettingsFile(broken((file) => (file.lp0.id = 10))), /"id"/);
  assert.throws(() => readSettingsFile(broken((file) => delete file.lp0.slots)), /"slots"/);
  assert.throws(() => readSettingsFile(broken((file) => (file.lp0.key = "1234"))), /"key"/);
  assert.throws(() => readSettingsFile(broken((file) => (file.lp0.key = "lp0 key x\nlp0 stop"))), /"key"/);
});

test("the settings of one station arrive on another", async () => {
  const first = new Station(new DemoStation(), { timeoutMs: 20 });
  await first.ok("lp0 set power=14 answer_hz=869525000");
  await first.ok("lp0 place 2 10");
  const file = settingsFile(await first.ok("lp0 get"), { ...ABOUT, includeKey: true });
  // The second station has no key and no place yet.
  const second = new Station(new DemoStation({ provisioned: false }), { timeoutMs: 20 });
  for (const command of readSettingsFile(file.text).commands) await second.ok(command);
  const { cycled: _c, active: _a, ...got } = await second.ok("lp0 get");
  const { cycled: _d, active: _b, ...sent } = await first.ok("lp0 get");
  assert.deepEqual(got, sent);
});

// ---- the tracker ----

const TRACKER = {
  devaddr: "260b1c2d", eui: "012345FFFE6789AB", nwkskey: "000102030405060708090a0b0c0d0e0f",
  appskey: "F0E1D2C3B4A5968778695A4B3C2D1E0F", status_s: "300", position_s: "60", visit_s: "60",
};

test("the tracker's settings become one command, checked first", () => {
  assert.equal(
    trackerCommand(TRACKER),
    "tracker set devaddr=260B1C2D nwkskey=000102030405060708090A0B0C0D0E0F appskey=F0E1D2C3B4A5968778695A4B3C2D1E0F " +
      "eui=012345FFFE6789AB status_s=300 position_s=60 visit_s=60",
  );
  // An empty address or key leaves what the tracker has.
  assert.equal(trackerCommand({ ...TRACKER, devaddr: "", nwkskey: " ", appskey: "" }), "tracker set eui=012345FFFE6789AB status_s=300 position_s=60 visit_s=60");
  assert.throws(() => trackerCommand({ ...TRACKER, devaddr: "260B1C" }), /device address is 8 hex digits/);
  assert.throws(() => trackerCommand({ ...TRACKER, nwkskey: "xyz" }), /network session key is 32 hex digits/);
  assert.throws(() => trackerCommand({ ...TRACKER, appskey: TRACKER.appskey + "00" }), /application session key/);
  assert.throws(() => trackerCommand({ ...TRACKER, eui: "" }), /tracker EUI is 16 hex digits/);
  assert.throws(() => trackerCommand({ ...TRACKER, eui: "0000000000000000" }), /not all zeros/);
  assert.throws(() => trackerCommand({ ...TRACKER, visit_s: "10" }), /between visits is 30 to 86400/);
  assert.throws(() => trackerCommand({ ...TRACKER, status_s: "1.5" }), /status interval/);
  // Every interval the page offers is one the tracker takes.
  for (const visit of TRACKER_INTERVALS.visit) assert.match(trackerCommand({ ...TRACKER, visit_s: visit }), new RegExp(`visit_s=${visit}$`));
});

test("a device has an address and keys of its own, and is a tracker once it has the cluster key", async () => {
  const station = new Station(new DemoStation({ frames: 0, provisioned: false }), { timeoutMs: 20 });
  const made = await station.ok("tracker get");
  assert.match(made.devaddr, /^0[0-3][0-9A-F]{6}$/); // in the range for private networks
  assert.match(made.nwkskey, /^[0-9A-F]{32}$/);
  assert.match(made.appskey, /^[0-9A-F]{32}$/);
  // Only the cluster key is missing.
  await assert.rejects(station.ok("radio set tracker"), /not_provisioned/);
  await assert.rejects(station.ok("tracker send"), /not_active/);
  await station.ok("lp0 key 00112233445566778899aabbccddeeff");
  await station.ok("lp0 place 0 10");
  assert.equal((await station.ok("radio set tracker")).mode, "lp0_tracker");
  assert.equal((await station.ok("status")).mode, "lp0_tracker");
  // The user's own address and keys replace the ones the device made.
  await station.ok(trackerCommand(TRACKER));
  await station.ok("tracker send");
  const tracker = await station.ok("tracker get");
  assert.deepEqual([tracker.devaddr, tracker.active, tracker.queued, tracker.visit_s], ["260B1C2D", "1", "2", "60"]);
  await assert.rejects(station.ok("tracker set visit_s=5"), /refused/);
  assert.equal((await station.ok("tracker stop")).mode, "lp1_monitor");
  // The receive-only firmware has no tracker.
  const passive = new Station(new DemoStation({ frames: 0, build: "receive_only" }), { timeoutMs: 20 });
  await assert.rejects(passive.ok("tracker get"), /unknown_command/);
});

test("a report is read as an OpenCollar device sends it", () => {
  // The examples of the OpenCollar documentation.
  const position = decodeReport(13, "930ef9636865aba50d1f8e090e031500");
  assert.deepEqual(position, { kind: "position", fixTime: 1701340153, lat: 52.0988075, lon: 5.1251598, accuracy: 21 });
  assert.deepEqual(reportText(position), { title: "Position", detail: "52.09881, 5.12516 · ±21 m" });
  const status = decodeReport(4, "F40E0400A00095007F7F721444550000");
  assert.deepEqual(status, { kind: "status", reset: 4, errors: 0, batteryMv: 4100, temperature: 16.9, uptimeDays: 0 });
  assert.deepEqual(reportText(status), { title: "Status", detail: "4.10 V · 16.9 °C · up 0 d" });
  // South and west are negative; no accuracy is not shown.
  const south = decodeReport("13", "930E01000000FFFFFFFFFEFFFFFF0000");
  assert.deepEqual([south.lat, south.lon], [-1e-7, -2e-7]);
  assert.equal(reportText(south).detail, "-0.00000, -0.00000");
  // What is no such message is not guessed at.
  assert.equal(decodeReport(13, "F40E0400A00095007F7F721444550000"), null);
  assert.equal(decodeReport(4, "F40E"), null);
  assert.equal(reportText(null).title, "Message");
});

test("the map shows a few hundred metres around the position", () => {
  const url = new URL(mapUrl(52.0907, 5.1214));
  assert.equal(url.origin + url.pathname, "https://www.openstreetmap.org/export/embed.html");
  assert.equal(url.searchParams.get("marker"), "52.09070,5.12140");
  const [west, south, east, north] = url.searchParams.get("bbox").split(",").map(Number);
  assert.ok(west < 5.1214 && east > 5.1214 && south < 52.0907 && north > 52.0907);
  assert.ok(Math.abs(north - south - 0.008) < 1e-6 && east - west > north - south);
});

test("the demo tracker reports, and a station confirms what waited", async () => {
  const fake = new DemoStation({ frames: 0 });
  const station = new Station(fake, { timeoutMs: 20 });
  assert.deepEqual(await station.trackerReports(), []);
  await station.ok("radio set tracker");
  await station.ok("tracker send");
  let reports = await station.trackerReports();
  assert.deepEqual(reports.map((r) => [r.id, r.port, r.confirmed]), [[2, 13, false], [1, 4, false]]);
  assert.equal(decodeReport(reports[0].port, reports[0].message).kind, "position");
  assert.equal(decodeReport(reports[1].port, reports[1].message).kind, "status");
  assert.equal((await station.ok("tracker get")).queued, "2");
  fake.confirm();
  reports = await station.trackerReports();
  assert.ok(reports.every((r) => r.confirmed));
  const tracker = await station.ok("tracker get");
  assert.deepEqual([tracker.queued, tracker.messages_confirmed, tracker.next_visit_s], ["0", "2", "0"]);
  // A firmware without a tracker has no reports to give.
  assert.equal(await new Station(new DemoStation({ frames: 0, build: "receive_only" }), { timeoutMs: 20 }).trackerReports(), null);
});

// ---- stored data ----

test("a stored frame shows what can be read without its keys", () => {
  // A made-up LoRaWAN uplink on port 29 from address 0A0B0C0D with counter 258, as a station stores it.
  const data = Buffer.from([0x40, 0x0d, 0x0c, 0x0b, 0x0a, 0x00, 0x02, 0x01, 29, 1, 2, 3, 4, 5, 0xaa, 0xbb, 0xcc, 0xdd]).toString("base64");
  const line =
    `{"gatewayEui": "012345FFFE6789AB", "rxpk": {"time": "2026-12-02T10:42:16Z", "tmst": 1796208136, "freq": 863.501, "rssi": -80, "lsnr": 9, "size": 18, "data": "${data}"}, ` +
    '"station": {"v": 1, "seq": 41, "time_source": "host", "mode": "lp0"}, "lp0": {"version": 6, "source_eui": "A0A1A2A3A4A5A6A7", "session": 3, "window": 2, "slot": 4}}';
  assert.deepEqual(frameSummary(line), {
    seq: 41, time: 1796208136, mode: "lp0", bytes: 18, rssi: -80, snr: 9, devaddr: "0A0B0C0D", counter: 258, port: 29,
    source: "A0A1A2A3A4A5A6A7", session: 3, window: 2, slot: 4,
  });
  // A frame heard passively has no LP0 part, and a station without a clock gives no time.
  const passive = frameSummary(line.replace(/, "lp0": .*$/, "}").replace('"host"', '"none"'));
  assert.deepEqual([passive.source, passive.window, passive.time, passive.devaddr], [null, null, null, "0A0B0C0D"]);
  // What is no LoRaWAN frame is not read as one; what is no station line gives nothing.
  const other = frameSummary(line.replace(data, Buffer.from([0x42, 0x69, 1, 2, 3]).toString("base64")));
  assert.deepEqual([other.devaddr, other.counter, other.port, other.bytes], [null, null, null, 5]);
  assert.equal(frameSummary("I (123) radio: listening"), null);
  assert.equal(frameSummary('{"something": "else"}'), null);
});

test("the newest stored frames are read without confirming any", async () => {
  const fake = new DemoStation({ frames: 7, perRead: 3 });
  const station = new Station(fake, { timeoutMs: 20 });
  const lines = await station.recentFrames(5);
  assert.deepEqual(lines.map((line) => frameSummary(line).seq), [46, 45, 44, 43, 42]);
  assert.equal(frameSummary(lines[0]).port, 29);
  assert.equal((await station.ok("status")).first_unacked, "40"); // nothing was confirmed
  assert.deepEqual(await new Station(new DemoStation({ frames: 0 }), { timeoutMs: 20 }).recentFrames(5), []);
});

test("a tracker's log becomes a file, the oldest report first", () => {
  const csv = trackerLogCsv([
    { id: 2, port: 13, time: 1796208140, confirmed: false, message: "930E09F60F6BABA50D1F8E090E031500" },
    { id: 1, port: 4, time: 1796208136, confirmed: true, message: "F40E0400A00095007F7F721444550000" },
  ]).split("\n");
  assert.equal(csv[0], "id,time_utc,port,type,state,fix_time_utc,latitude,longitude,accuracy_m,battery_v,temperature_c,uptime_days,message_hex");
  assert.equal(csv[1], "1,2026-12-02T10:42:16Z,4,status,confirmed,,,,,4.10,16.9,0,F40E0400A00095007F7F721444550000");
  assert.equal(csv[2], "2,2026-12-02T10:42:20Z,13,position,waiting,2026-12-02T10:42:17Z,52.0988075,5.1251598,21,,,,930E09F60F6BABA50D1F8E090E031500");
  assert.equal(csv[3], "");
});

test("the demo tracker gives its whole log and erases it; the demo station sounds on request", async () => {
  const fake = new DemoStation({ frames: 0, asTracker: true });
  const station = new Station(fake, { timeoutMs: 20 });
  for (let i = 0; i < 12; i++) await station.ok("tracker send");
  assert.equal((await station.trackerReports()).length, 20);
  assert.equal((await station.trackerReports(120)).length, 26);
  await station.ok("tracker clear");
  assert.deepEqual(await station.trackerReports(120), []);
  assert.equal((await station.ok("tracker get")).queued, "0");
  assert.equal((await station.ok("status")).sound, "0");
  assert.equal((await station.ok("sound on")).sound, "1");
  assert.equal((await station.ok("status")).sound, "1");
  await station.ok("sound test");
  assert.equal(fake.beeps, 1);
});

test("the GNSS search times become one command, checked as the station checks them", async () => {
  assert.equal(gnssCommand({ cold_s: "200", hot_s: "65", hot_retries: "4", always_on: false }), "gnss set cold_s=200 hot_s=65 hot_retries=4 always_on=0");
  assert.equal(gnssCommand({ cold_s: 120, hot_s: 120, hot_retries: 0, always_on: true }), "gnss set cold_s=120 hot_s=120 hot_retries=0 always_on=1");
  assert.throws(() => gnssCommand({ cold_s: 60, hot_s: 65, hot_retries: 4, always_on: false }), /does not get more time/);
  assert.throws(() => gnssCommand({ cold_s: 20, hot_s: 10, hot_retries: 4, always_on: false }), /cold fix is 30 to 600/);
  assert.throws(() => gnssCommand({ cold_s: 200, hot_s: 5, hot_retries: 4, always_on: false }), /hot fix is 10 to 300/);
  assert.throws(() => gnssCommand({ cold_s: 200, hot_s: 65, hot_retries: 11, always_on: false }), /hot tries is 0 to 10/);
  assert.throws(() => gnssCommand({ cold_s: "", hot_s: 65, hot_retries: 4, always_on: false }), /cold fix/);
  // A station takes every choice the page offers, with the shortest cold time as long as the hot one allows.
  const station = new Station(new DemoStation({ frames: 0 }), { timeoutMs: 20 });
  const defaults = await station.ok("gnss get");
  assert.deepEqual([defaults.cold_s, defaults.hot_s, defaults.hot_retries, defaults.always_on], ["200", "65", "4", "0"]);
  for (const cold_s of GNSS_CHOICES.cold_s) {
    for (const hot_s of GNSS_CHOICES.hot_s.filter((hot) => hot <= cold_s)) {
      for (const hot_retries of GNSS_CHOICES.hot_retries) await station.ok(gnssCommand({ cold_s, hot_s, hot_retries, always_on: false }));
    }
  }
  await station.ok(gnssCommand({ cold_s: 300, hot_s: 90, hot_retries: 2, always_on: true }));
  const kept = await station.ok("gnss get");
  assert.deepEqual([kept.cold_s, kept.hot_s, kept.hot_retries, kept.always_on], ["300", "90", "2", "1"]);
  await assert.rejects(station.ok("gnss set cold_s=60 hot_s=90"), /refused/);
});

test("the Bluetooth settings: always on, and without a code", async () => {
  const station = new Station(new DemoStation({ frames: 0 }), { timeoutMs: 20 });
  // Neither is set at first.
  const defaults = await station.ok("ble get");
  assert.deepEqual([defaults.always, defaults.code], ["0", "1"]);
  assert.equal((await station.ok("ble always on")).always, "1");
  assert.equal((await station.ok("ble code off")).code, "0");
  const kept = await station.ok("ble get");
  assert.deepEqual([kept.always, kept.code], ["1", "0"]);
  // A station that wants its code says so; one that does not answers at once.
  assert.equal(await new Station(new DemoStation({ code: "1234" }), { timeoutMs: 20 }).locked(), true);
  assert.equal(await station.locked(), false);
});
