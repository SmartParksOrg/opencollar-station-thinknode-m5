// A station made of JavaScript, answering as the firmware's control.c does. The web app
// uses it in the demo mode of its Manage page (manage.html?demo=1), and the tests use it to lose and damage
// lines. Its frames are synthetic: no device, no real address.

import { frameLine, LineSplitter, parseLine } from "./station-protocol.js";

const EUI = "012345FFFE6789AB";
// A stored frame as a station keeps it: a made-up LoRaWAN uplink on port 29 from a made-up tracker.
const demoFrame = (seq) => {
  const bytes = [0x40, 0x0d, 0x0c, 0x0b, 0x0a, 0x00, seq & 0xff, (seq >> 8) & 0xff, 29];
  for (let i = 0; i < 21 + (seq % 3) * 21; i++) bytes.push((seq * 7 + i * 13) & 0xff);
  bytes.push(0xaa, 0xbb, 0xcc, 0xdd);
  const seconds = Math.floor(Date.now() / 1000) - (60 - (seq % 50)) * 20;
  return (
    `{"gatewayEui": "${EUI}", "rxpk": {"time": "${new Date(seconds * 1000).toISOString().replace(".000", "")}", "tmst": ${seconds}, ` +
    '"freq": 863.501000, "chan": 0, "rfch": 0, "stat": 1, "modu": "LORA", "datr": "SF7BW250", "codr": "4/5", ' +
    `"rssi": ${-78 - (seq % 9)}, "lsnr": ${9 - (seq % 4)}, "size": ${bytes.length}, "data": "${btoa(String.fromCharCode(...bytes))}"}, ` +
    `"station": {"v": 1, "seq": ${seq}, "time_source": "host", "mode": "lp0"}, ` +
    `"lp0": {"version": 6, "source_eui": "A0A1A2A3A4A5A6A7", "session": 1, "window": ${1 + Math.floor((seq - 40) / 5)}, "slot": ${(seq - 40) % 5}}}`
  );
};

export class DemoStation {
  constructor({ frames = 5, perRead = 2, lines = null, build = "lp0_station", provisioned = true, live = false, code = null, asTracker = false } = {}) {
    // A station reached over Bluetooth wants the code on its screen first; `code` is that code.
    this.code = code;
    this.wrongCodes = 0;
    // A live demo plays a tracker's visit over and over, so the page has something to show.
    this.live = live;
    this.beat = 0;
    // Who the demo station heard: made-up senders, as everything here is. `at` is when, in ms.
    this.senders = live
      ? [
          { kind: "lp0_tracker", id: "A0A1A2A3A4A5A6A7", frames: frames, at: Date.now() - 20000, rssi: -80, snr: 9 },
          { kind: "lp0_tracker", id: "A0A1A2A3A4A5A6B2", frames: 12, at: Date.now() - 1260000, rssi: -109, snr: -2 },
          { kind: "lp0_station", id: "012345FFFE67A001", frames: 3, at: Date.now() - 4500000, rssi: -121, snr: -9 },
        ]
      : [];
    this.kind = "demo";
    this.frames = new Map();
    for (let i = 0; i < frames; i++) this.frames.set(40 + i, lines ? lines[i % lines.length] : demoFrame(40 + i));
    this.firstUnacked = frames > 0 ? 40 : 0;
    this.nextSeq = frames > 0 ? 40 + frames : 0;
    this.perRead = perRead;
    this.build = build;
    // A station as it is used: it has its key and place, and is in LP0 station mode.
    // The key is made up, as everything in the demo is.
    this.provisioned = build === "lp0_station" && provisioned;
    this.key = this.provisioned ? "000102030405060708090A0B0C0D0E0F" : null;
    this.id = 0;
    this.count = this.provisioned ? 10 : 0;
    this.mode = this.provisioned ? "lp0_station" : "lp1_monitor";
    // The collar firmware's default radio settings.
    this.radio = { region: 1, bounds: 1, listen_hz: 869150000, answer_hz: 869150000, sf: 7, bw: 250, cr: 1, power: 22 };
    // The tracker of the same firmware. A device makes itself an address and session keys at its
    // first start; these are made up, as everything in the demo is.
    this.tracker = {
      devaddr: "010B1C2D", nwkskey: "000102030405060708090A0B0C0D0E0F", appskey: "F0E1D2C3B4A5968778695A4B3C2D1E0F",
      eui: "012345FFFE6789AB", status_s: 300, position_s: 60, visit_s: 60, queued: 0,
    };
    this.sound = false;
    this.beeps = 0; // for the tests: how often the buzzer was asked to sound
    this.bleSettings = { always: 0, code: 1 };
    this.gnssSettings = { always_on: 0, cold_s: 200, hot_s: 65, hot_retries: 4 };
    this.reports = [];
    this.reportId = 0;
    this.confirmed = 0;
    // `asTracker`: it starts in tracker mode, with a first report waiting.
    if (asTracker && this.provisioned) {
      this.mode = "lp0_tracker";
      this.report();
    }
    this.clockOffset = null; // seconds between the station's clock and this computer's; null: not set
    // For the tests: lose this many replies, or damage the next one.
    this.loseReplies = 0;
    this.damageNext = false;
    this.requests = [];
    this.onLine = () => {};
    this.onClosed = () => {};
  }

  send(text) {
    const parsed = parseLine(text);
    if (parsed === null) throw new Error("the app sent a line the station cannot read");
    this.requests.push(parsed.text);
    const replies = (this.code === null ? this.answer(parsed.text) : this.locked(parsed.text)).map((reply) => frameLine(parsed.id, reply));
    if (this.loseReplies > 0) {
      this.loseReplies--;
      return;
    }
    if (this.damageNext) {
      this.damageNext = false;
      replies[replies.length - 1] = replies[replies.length - 1].replace("ok", "oK");
    }
    // Log lines share the channel, and lines arrive in pieces.
    const splitter = new LineSplitter((line) => this.onLine(line));
    const stream = "I (1234) radio: listening: lp1_monitor\n" + replies.join("");
    queueMicrotask(() => {
      for (let i = 0; i < stream.length; i += 37) splitter.push(stream.slice(i, i + 37));
    });
  }

  // What a station answers before it has the code: the third wrong code closes it for good.
  locked(text) {
    if (!text.startsWith("code ")) return ["err locked"];
    if (this.wrongCodes < 3 && text.slice(5) === this.code) {
      this.code = null;
      return ["ok"];
    }
    this.wrongCodes++;
    return ["err wrong_code"];
  }

  // The receiver as a station reports it. A live demo has a fix, with a made-up position
  // in the middle of a city; otherwise it has heard no receiver, as a bare board would.
  gnss() {
    if (!this.live) return "gnss=absent gnss_age=321 sats=0 accuracy_m=0 lat=0.0000000 lon=0.0000000 fix_age=-1";
    const asleep = this.beat % 12 >= 8;
    const age = (this.beat % 12) * 4;
    return asleep
      ? `gnss=asleep gnss_age=${age - 28} sats=9 accuracy_m=5 lat=52.0907000 lon=5.1214000 fix_age=${age - 28}`
      : `gnss=fix gnss_age=${age} sats=${8 + (this.beat % 3)} accuracy_m=${4 + (this.beat % 3)} lat=52.0907000 lon=5.1214000 fix_age=0`;
  }

  close() {
    this.onClosed();
  }

  answer(text) {
    const words = text.split(" ");
    if (text === "info") return [`ok eui=${EUI} fw=0.1.0-dev proto=1 build=${this.build} pcb=1.0`];
    if (text === "status") {
      let state = "listening";
      if (this.mode === "lp0_tracker") {
        // Six beats: wait, wait, a station is found, the link, the messages go out, and it is done.
        state = this.live ? ["waiting", "waiting", "discovering", "linking", "sending", "finishing"][this.beat++ % 6] : "waiting";
        if (state === "finishing") this.confirm();
        // A new round starts with a new report, unless one waits already.
        if (this.live && this.beat % 6 === 1 && this.tracker.queued === 0) this.report();
        this.trackerState = state;
      }
      if (this.live && this.mode === "lp0_station") {
        // Six beats: wait, wait, a tracker is found, the link, two beats of frames coming in.
        state = ["listening", "listening", "discovered", "linking", "receiving", "receiving"][this.beat++ % 6];
        if (state === "receiving") {
          this.frames.set(this.nextSeq, demoFrame(this.nextSeq));
          this.nextSeq++;
          if (this.firstUnacked === 0 && this.frames.size === 1) this.firstUnacked = this.nextSeq - 1;
          // The tracker of the visit is heard again, a little stronger or weaker each time.
          const tracker = this.senders[0];
          if (tracker) Object.assign(tracker, { frames: tracker.frames + 1, at: Date.now(), rssi: -84 + (this.beat % 7) });
        }
      }
      return [
        `ok mode=${this.mode} state=${state} stored=${this.frames.size} first_unacked=${this.firstUnacked} next_seq=${this.nextSeq} full=0 ` +
          `time=${this.clockOffset === null ? 321 : Math.floor(Date.now() / 1000) + this.clockOffset} ` +
          `time_source=${this.clockOffset === null ? "none" : "host"} uptime=321 rx=${this.nextSeq} crc_errors=0 dropped=0 ` +
          `battery_mv=3987 usb=1 ble=0 ${this.gnss()} sound=${this.sound ? 1 : 0}`,
      ];
    }
    if (words[0] === "frames" && words[1] === "read") {
      const start = Number(words[2]);
      const limit = Math.min(this.perRead, words[3] === undefined ? this.perRead : Number(words[3]));
      const chosen = [...this.frames.keys()].filter((seq) => seq >= start).sort((a, b) => a - b).slice(0, limit);
      const next = chosen.length > 0 ? chosen[chosen.length - 1] + 1 : start;
      const more = [...this.frames.keys()].some((seq) => seq >= next) ? 1 : 0;
      return [...chosen.map((seq) => `frame ${seq} ${this.frames.get(seq)}`), `ok count=${chosen.length} next=${next} more=${more}`];
    }
    if (words[0] === "frames" && words[1] === "ack") {
      this.firstUnacked = Math.max(this.firstUnacked, Number(words[2]) + 1);
      if (this.firstUnacked >= this.nextSeq) this.frames.clear();
      return [`ok stored=${this.frames.size} first_unacked=${this.firstUnacked}`];
    }
    if (text.startsWith("time set ")) {
      if (Number(words[2]) < 1704067200) return ["err refused"];
      this.clockOffset = Number(words[2]) - Math.floor(Date.now() / 1000);
      return [`ok time=${words[2]} time_source=host`];
    }
    if (text.startsWith("radio set ")) {
      const modes = { lp1: "lp1_monitor", lp0: "lp0_discovery", station: "lp0_station", tracker: "lp0_tracker" };
      if (!(words[2] in modes)) return ["err usage radio get | radio set lp1|lp0|station|tracker"];
      if (words[2] === "station" && !this.provisioned) return ["err not_provisioned"];
      if (words[2] === "tracker" && !this.trackerProvisioned()) return ["err not_provisioned"];
      this.mode = modes[words[2]];
      return [`ok mode=${this.mode}`];
    }
    if (text === "heard") {
      const newest = [...this.senders].sort((a, b) => b.at - a.at);
      return [
        ...newest.map((s) => `heard kind=${s.kind} id=${s.id} frames=${s.frames} age=${Math.floor((Date.now() - s.at) / 1000)} rssi=${s.rssi} snr=${s.snr}`),
        `ok count=${newest.length}`,
      ];
    }
    if (text === "heard clear") {
      this.senders = [];
      return ["ok count=0"];
    }
    if (text === "lp0 get") {
      return [
        `ok key=${this.key ?? "none"} id=${this.id} count=${this.count} ` +
          Object.entries(this.radio).map(([name, value]) => `${name}=${value}`).join(" ") +
          ` cycled=1 active=${this.mode === "lp0_station" ? 1 : 0}`,
      ];
    }
    if (text.startsWith("lp0 set ")) {
      // Checked as a whole, as the station does: a combination it cannot use changes nothing.
      const wanted = { ...this.radio };
      for (const pair of words.slice(2)) {
        const [name, value] = pair.split("=");
        if (!(name in wanted) || !/^-?\d+$/.test(value ?? "")) return ["err usage lp0 set region= bounds= listen_hz= answer_hz= sf= bw= cr= power="];
        wanted[name] = Number(value);
      }
      const frequency = (hz) => hz >= 150000000 && hz <= 960000000;
      const usable =
        wanted.region >= 1 && wanted.region <= 13 && wanted.region !== 6 && frequency(wanted.listen_hz) && frequency(wanted.answer_hz) &&
        wanted.sf >= 5 && wanted.sf <= 12 && [125, 250, 500].includes(wanted.bw) && wanted.cr >= 1 && wanted.cr <= 4 &&
        wanted.power >= -9 && wanted.power <= 22;
      if (!usable) return ["err refused"];
      this.radio = wanted;
      return ["ok"];
    }
    if (text.startsWith("lp0 key ")) {
      if (!/^[0-9a-fA-F]{32}$/.test(words[2] ?? "")) return ["err usage lp0 key <32 hex digits>"];
      this.key = words[2].toUpperCase();
      this.provisioned = this.count > 0;
      return ["ok"];
    }
    if (text.startsWith("lp0 place ")) {
      if (!(Number(words[2]) < Number(words[3]))) return ["err usage lp0 place <id> <count>, the id below the count"];
      this.id = Number(words[2]);
      this.count = Number(words[3]);
      this.provisioned = this.key !== null;
      return ["ok"];
    }
    if (this.build === "lp0_station" && text === "tracker get") {
      const t = this.tracker;
      const active = this.mode === "lp0_tracker";
      return [
        `ok devaddr=${t.devaddr ?? "none"} nwkskey=${t.nwkskey ?? "none"} appskey=${t.appskey ?? "none"} eui=${t.eui} ` +
          `status_s=${t.status_s} position_s=${t.position_s} visit_s=${t.visit_s} active=${active ? 1 : 0} ` +
          `state=${active ? (this.trackerState ?? "waiting") : "off"} queued=${t.queued} stored=${this.reports.length} capacity=2550 overwritten=0 discovers=0 unanswered=0 complete=0 partial=0 lost=0 ` +
          `frames_confirmed=0 messages_confirmed=${this.confirmed} next_visit_s=${active && t.queued > 0 ? 20 : 0}`,
      ];
    }
    if (this.build === "lp0_station" && text.startsWith("tracker set ")) {
      const digits = { devaddr: 8, nwkskey: 32, appskey: 32, eui: 16 };
      const wanted = { ...this.tracker };
      for (const pair of words.slice(2)) {
        const [name, value] = pair.split("=");
        if (name in digits) {
          if (!new RegExp(`^[0-9a-fA-F]{${digits[name]}}$`).test(value ?? "")) return ["err usage tracker set"];
          wanted[name] = value.toUpperCase();
        } else if (["status_s", "position_s", "visit_s"].includes(name) && /^\d+$/.test(value ?? "")) {
          wanted[name] = Number(value);
        } else {
          return ["err usage tracker set"];
        }
      }
      if (wanted.visit_s < 30 || /^0+$/.test(wanted.eui)) return ["err refused"];
      this.tracker = wanted;
      return ["ok"];
    }
    if (this.build === "lp0_station" && text === "tracker start") {
      if (!this.trackerProvisioned()) return ["err not_provisioned"];
      this.mode = "lp0_tracker";
      return ["ok mode=lp0_tracker"];
    }
    if (this.build === "lp0_station" && text === "tracker stop") {
      this.mode = "lp1_monitor";
      return ["ok mode=lp1_monitor"];
    }
    if (this.build === "lp0_station" && text === "tracker send") {
      if (this.mode !== "lp0_tracker") return ["err not_active"];
      this.report();
      return ["ok"];
    }
    if (text === "sound on" || text === "sound off") {
      this.sound = text === "sound on";
      return [`ok sound=${this.sound ? 1 : 0}`];
    }
    if (text === "ble get") return [`ok ble=0 always=${this.bleSettings.always} code=${this.bleSettings.code}`];
    if (/^ble (always|code) (on|off)$/.test(text)) {
      this.bleSettings[words[1]] = words[2] === "on" ? 1 : 0;
      return [`ok ${words[1]}=${this.bleSettings[words[1]]}`];
    }
    if (text === "gnss get") {
      const g = this.gnssSettings;
      return [
        `ok always_on=${g.always_on} cold_s=${g.cold_s} hot_s=${g.hot_s} hot_retries=${g.hot_retries} searching=0 kind=hot ` +
          `hot_failures=0 cold_failures=0 wait_s=0 battery_low=0 last_s=${this.live ? 9 : -1} last_kind=${this.live ? "hot" : "none"}`,
      ];
    }
    if (text.startsWith("gnss set ")) {
      const wanted = { ...this.gnssSettings };
      for (const pair of words.slice(2)) {
        const [name, value] = pair.split("=");
        if (!(name in wanted) || !/^\d+$/.test(value ?? "")) return ["err usage gnss set [cold_s=] [hot_s=] [hot_retries=] [always_on=0|1]"];
        wanted[name] = Number(value);
      }
      const ok = wanted.cold_s >= 30 && wanted.cold_s <= 600 && wanted.hot_s >= 10 && wanted.hot_s <= 300 &&
        wanted.hot_s <= wanted.cold_s && wanted.hot_retries <= 10 && wanted.always_on <= 1;
      if (!ok) return ["err refused"];
      this.gnssSettings = wanted;
      return ["ok"];
    }
    if (text === "sound test") {
      this.beeps++;
      return ["ok"];
    }
    if (this.build === "lp0_station" && text === "tracker clear") {
      if (this.trackerState && !["waiting", "off"].includes(this.trackerState)) return ["err busy"];
      this.reports = [];
      this.tracker.queued = 0;
      return ["ok"];
    }
    if (this.build === "lp0_station" && (text === "tracker reports" || text.startsWith("tracker reports "))) {
      const newest = [...this.reports].reverse().slice(0, words[2] === undefined ? 20 : Math.min(120, Number(words[2])));
      return [
        ...newest.map((r) => `report id=${r.id} port=${r.port} time=${r.time} confirmed=${r.confirmed ? 1 : 0} message=${r.message}`),
        `ok count=${newest.length}`,
      ];
    }
    return ["err unknown_command"];
  }

  /** The tracker makes a status message and a position, as `tracker send` does. Both wait for a station. */
  report() {
    const now = Math.floor(Date.now() / 1000);
    const le32 = (value) => [0, 8, 16, 24].map((shift) => ((value >>> shift) & 0xff).toString(16).padStart(2, "0")).join("");
    // Where the demo station says it is, a few metres apart each time.
    const lat = Math.round((52.0907 + (this.reportId % 5) * 0.00004) * 1e7);
    const lon = Math.round((5.1214 + (this.reportId % 3) * 0.00006) * 1e7);
    const made = [
      { port: 4, message: "F40E0000950095007F7F7F1001550000" },
      { port: 13, message: `930E${le32(now - 3)}${le32(lat)}${le32(lon)}0400`.toUpperCase() },
    ];
    for (const one of made) this.reports.push({ id: ++this.reportId, time: now, confirmed: false, ...one });
    this.reports = this.reports.slice(-120);
    this.tracker.queued += made.length;
  }

  /** A station has taken everything that waited. */
  confirm() {
    for (const report of this.reports) report.confirmed = true;
    this.confirmed += this.tracker.queued;
    this.tracker.queued = 0;
  }

  /** A tracker needs the cluster key; its address and session keys it has from its first start. */
  trackerProvisioned() {
    return this.key !== null;
  }
}
