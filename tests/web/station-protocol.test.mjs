// The web app's protocol logic against the demo station, which here also loses and damages
// lines. Run with: node --test tests/web

import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";

import { DemoStation } from "../../station-app/station-demo.js";
import { crc16, fields, frameLine, LineSplitter, parseLine, Station } from "../../station-app/station-protocol.js";

const EUI = "012345FFFE6789AB";
const FIXTURE = readFileSync(new URL("../host/fixtures/synthetic.jsonl", import.meta.url), "utf8").trim().split("\n");

const connect = (count, perRead = 2) => {
  const fake = new DemoStation({ frames: count, perRead, lines: FIXTURE, provisioned: false });
  return { fake, station: new Station(fake, { timeoutMs: 20 }) };
};

test("lines are framed as the firmware frames them", () => {
  assert.equal(crc16("123456789"), 0x29b1);
  const line = frameLine(7, "status");
  assert.deepEqual(parseLine(line), { id: 7, text: "status" });
  assert.equal(parseLine(line.replace("status", "statuS")), null);
  assert.equal(parseLine("I (12) main: a log line"), null);
  assert.equal(parseLine("#x status*0000"), null);
  assert.deepEqual(fields("ok a=1 b=two c=x=y"), { a: "1", b: "two", c: "x=y" });
});

test("a stream in pieces becomes whole lines", () => {
  const lines = [];
  const splitter = new LineSplitter((line) => lines.push(line));
  for (const piece of ["first li", "ne\r\nsec", "ond\n\nthi", "rd"]) splitter.push(piece);
  assert.deepEqual(lines, ["first line", "second"]);
});

test("a request gets its reply, past the station's log lines", async () => {
  const { station } = connect(3);
  const other = [];
  station.onOtherLine = (line) => other.push(line);
  assert.equal((await station.ok("info")).eui, EUI);
  assert.equal(other.length, 1);
  await assert.rejects(station.ok("time set 5"), /refused/);
});

test("a lost or damaged reply is asked again", async () => {
  const { fake, station } = connect(3);
  fake.loseReplies = 1;
  assert.equal((await station.ok("info")).eui, EUI);
  fake.damageNext = true;
  assert.equal((await station.ok("status")).stored, "3");
  fake.loseReplies = 99;
  await assert.rejects(station.ok("status"), /did not answer/);
});

test("requests made at once are carried out one after the other", async () => {
  const { station } = connect(3);
  const [info, status] = await Promise.all([station.ok("info"), station.ok("status")]);
  assert.equal(info.eui, EUI);
  assert.equal(status.stored, "3");
});

test("frames are read whole and confirmed only when asked", async () => {
  const { fake, station } = connect(5, 2);
  const frames = await station.readFrames();
  assert.equal(frames.lines.length, 5);
  assert.equal(frames.last, 44);
  assert.deepEqual(frames.lines, [0, 1, 2, 3, 4].map((i) => FIXTURE[i % FIXTURE.length]));
  // Reading alone changes nothing on the station.
  assert.equal(fake.frames.size, 5);
  assert.ok(!fake.requests.some((request) => request.startsWith("frames ack")));

  const file = Station.fileFor(frames, 1796208136);
  assert.equal(file.name, `${EUI}_1796208136.jsonl`);
  assert.equal(file.text.split("\n").length, 6);
  for (const line of file.text.trim().split("\n")) assert.equal(JSON.parse(line).gatewayEui, EUI);

  await station.acknowledge(frames.last);
  assert.equal(fake.frames.size, 0);
});

test("an interrupted read loses nothing and can start again", async () => {
  const { fake, station } = connect(4, 2);
  fake.loseReplies = 99;
  await assert.rejects(station.readFrames(), /did not answer/);
  fake.loseReplies = 0;
  assert.equal((await station.readFrames()).lines.length, 4);
  assert.equal(fake.frames.size, 4);
});

test("a station without new frames says so", async () => {
  const { station } = connect(0);
  assert.equal(await station.readFrames(), null);
});

test("the demo station sets the time, switches modes and takes the LP0 settings", async () => {
  const { station } = connect(0);
  assert.equal((await station.ok("status")).time_source, "none");
  await station.ok("time set 1796208136");
  assert.equal((await station.ok("status")).time_source, "host");
  assert.equal((await station.ok("radio set lp0")).mode, "lp0_discovery");
  await assert.rejects(station.ok("radio set station"), /not_provisioned/);
  assert.equal((await station.ok("lp0 get")).key, "none");
  await station.ok("lp0 key 00112233445566778899aabbccddeeff");
  await station.ok("lp0 place 1 3");
  assert.equal((await station.ok("radio set station")).mode, "lp0_station");
  // The station gives its settings back, the key included.
  const settings = await station.ok("lp0 get");
  assert.equal(settings.key, "00112233445566778899AABBCCDDEEFF");
  assert.deepEqual([settings.id, settings.count, settings.active], ["1", "3", "1"]);
});

test("the demo station starts as a station in use: with key and place, in LP0 station mode", async () => {
  const station = new Station(new DemoStation(), { timeoutMs: 20 });
  assert.equal((await station.ok("status")).mode, "lp0_station");
  const settings = await station.ok("lp0 get");
  assert.match(settings.key, /^[0-9A-F]{32}$/);
  assert.deepEqual(
    [settings.count, settings.region, settings.listen_hz, settings.answer_hz, settings.sf, settings.bw, settings.cr, settings.power],
    ["10", "1", "869150000", "869150000", "7", "250", "1", "22"],
  );
});

test("radio settings are changed together, and a combination that cannot work changes nothing", async () => {
  const station = new Station(new DemoStation(), { timeoutMs: 20 });
  await station.ok("lp0 set sf=9 bw=125 power=14");
  let settings = await station.ok("lp0 get");
  assert.deepEqual([settings.sf, settings.bw, settings.power, settings.listen_hz], ["9", "125", "14", "869150000"]);
  await assert.rejects(station.ok("lp0 set sf=10 bw=300"), /refused/);
  await assert.rejects(station.ok("lp0 set power=30"), /refused/);
  await assert.rejects(station.ok("lp0 set colour=3"), /usage/);
  settings = await station.ok("lp0 get");
  assert.deepEqual([settings.sf, settings.bw, settings.power], ["9", "125", "14"]);
});

test("the status tells how the GNSS receiver is doing", async () => {
  // A bare board: no receiver heard, no position.
  const bare = new Station(new DemoStation(), { timeoutMs: 20 });
  let status = await bare.ok("status");
  assert.deepEqual([status.gnss, status.fix_age, status.sats], ["absent", "-1", "0"]);
  // The live demo: a fix with satellites and a precision, later asleep with an ageing fix.
  const live = new Station(new DemoStation({ live: true }), { timeoutMs: 20 });
  const seen = new Set();
  for (let i = 0; i < 12; i++) {
    status = await live.ok("status");
    seen.add(status.gnss);
    assert.ok(Number(status.sats) >= 8 && Number(status.accuracy_m) > 0);
    if (status.gnss === "asleep") assert.ok(Number(status.fix_age) > 0);
  }
  assert.deepEqual([...seen].sort(), ["asleep", "fix"]);
});

test("the station tells who it heard, the last one first", async () => {
  // A bare demo has heard no one.
  const bare = new Station(new DemoStation(), { timeoutMs: 20 });
  assert.deepEqual(await bare.heard(), []);
  const demo = new DemoStation({ live: true });
  const live = new Station(demo, { timeoutMs: 20 });
  let senders = await live.heard();
  assert.deepEqual(senders.map((sender) => sender.kind), ["lp0_tracker", "lp0_tracker", "lp0_station"]);
  assert.ok(senders[0].age < senders[1].age && senders[1].age < senders[2].age);
  assert.match(senders[0].id, /^[0-9A-F]{16}$/);
  // A visit adds frames to its tracker.
  const before = senders[0].frames;
  for (let i = 0; i < 6; i++) await live.ok("status");
  senders = await live.heard();
  assert.equal(senders[0].frames, before + 2);
  assert.equal(typeof senders[0].rssi, "number");
  // The list can be emptied.
  await live.ok("heard clear");
  assert.deepEqual(await live.heard(), []);
});

test("a firmware that keeps no list of senders gives none", async () => {
  const demo = new DemoStation();
  const answer = demo.answer.bind(demo);
  demo.answer = (text) => (text === "heard" ? ["err unknown_command"] : answer(text));
  assert.equal(await new Station(demo, { timeoutMs: 20 }).heard(), null);
});

test("over Bluetooth a station takes commands only after the code on its screen", async () => {
  const fake = new DemoStation({ code: "012345" });
  const station = new Station(fake, { timeoutMs: 20 });
  await assert.rejects(station.ok("info"), /locked/);
  assert.equal(await station.unlock("123456"), false);
  assert.equal(await station.unlock("012345"), true);
  assert.equal((await station.ok("info")).build, "lp0_station");
});

test("the third wrong code closes a station, also for the right code", async () => {
  const station = new Station(new DemoStation({ code: "012345" }), { timeoutMs: 20 });
  for (const wrong of ["1", "22", "333333"]) assert.equal(await station.unlock(wrong), false);
  assert.equal(await station.unlock("012345"), false);
  await assert.rejects(station.ok("status"), /locked/);
});
