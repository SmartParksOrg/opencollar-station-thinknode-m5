// The station's command protocol (protocol/serial.md) for a browser: framed lines with a
// checksum, requests with their replies, and the safe hand-over of stored frames.
// No browser API is used here, so the tests run this file in Node against a station made
// of JavaScript. station-transports.js carries the lines over USB serial or Bluetooth.

const REPLY_TIMEOUT_MS = 5000;
const RETRIES = 3;

/** CRC-16/CCITT-FALSE over the bytes of a text, as the station computes it. */
export function crc16(text) {
  let crc = 0xffff;
  for (const byte of new TextEncoder().encode(text)) {
    crc ^= byte << 8;
    for (let bit = 0; bit < 8; bit++) {
      crc = crc & 0x8000 ? ((crc << 1) ^ 0x1021) & 0xffff : (crc << 1) & 0xffff;
    }
  }
  return crc;
}

/** "#<id> <text>*<CRC>\n" */
export function frameLine(id, text) {
  const body = `#${id} ${text}`;
  return `${body}*${crc16(body).toString(16).toUpperCase().padStart(4, "0")}\n`;
}

/** The id and the text of a framed line, or null for a log line or a damaged one. */
export function parseLine(line) {
  const trimmed = line.trim();
  const star = trimmed.lastIndexOf("*");
  if (!trimmed.startsWith("#") || star < 0) return null;
  const body = trimmed.slice(0, star);
  const check = trimmed.slice(star + 1);
  if (!/^[0-9A-Fa-f]{4}$/.test(check) || parseInt(check, 16) !== crc16(body)) return null;
  const space = body.indexOf(" ");
  const id = Number(body.slice(1, space));
  if (space < 2 || !Number.isInteger(id)) return null;
  return { id, text: body.slice(space + 1) };
}

/** "ok a=1 b=two" to { a: "1", b: "two" }. */
export function fields(reply) {
  const result = {};
  for (const pair of reply.split(" ").slice(1)) {
    const equals = pair.indexOf("=");
    if (equals > 0) result[pair.slice(0, equals)] = pair.slice(equals + 1);
  }
  return result;
}

/** Splits a stream of text pieces into lines; a transport feeds it what arrives. */
export class LineSplitter {
  constructor(onLine) {
    this.onLine = onLine;
    this.rest = "";
  }
  push(text) {
    this.rest += text;
    let end;
    while ((end = this.rest.indexOf("\n")) >= 0) {
      const line = this.rest.slice(0, end).replace(/\r$/, "");
      this.rest = this.rest.slice(end + 1);
      if (line.length > 0) this.onLine(line);
    }
  }
}

/**
 * One conversation with a station. `transport` has `send(text)`, and calls
 * `transport.onLine(line)` for every line the station sends.
 */
export class Station {
  constructor(transport, { timeoutMs = REPLY_TIMEOUT_MS } = {}) {
    this.transport = transport;
    this.timeoutMs = timeoutMs;
    this.nextId = 1;
    this.waiting = null;
    this.queue = Promise.resolve();
    /** Called with every line that is no reply: the station's log and live frames. */
    this.onOtherLine = () => {};
    transport.onLine = (line) => this.#received(line);
  }

  #received(line) {
    const parsed = parseLine(line);
    if (parsed === null || this.waiting === null || parsed.id !== this.waiting.id) {
      this.onOtherLine(line);
      return;
    }
    this.waiting.lines.push(parsed.text);
    this.waiting.touch();
    if (parsed.text.startsWith("ok") || parsed.text.startsWith("err")) this.waiting.done();
  }

  /** One attempt: resolves with the reply lines, or null when no complete reply came in time. */
  #attempt(text) {
    return new Promise((resolve) => {
      const id = this.nextId++;
      let timer;
      const finish = (lines) => {
        clearTimeout(timer);
        this.waiting = null;
        resolve(lines);
      };
      const waiting = { id, lines: [], done: () => finish(waiting.lines), touch: () => {} };
      // Every line of a long reply gives the station more time.
      waiting.touch = () => {
        clearTimeout(timer);
        timer = setTimeout(() => finish(null), this.timeoutMs);
      };
      this.waiting = waiting;
      waiting.touch();
      Promise.resolve(this.transport.send(frameLine(id, text))).catch(() => finish(null));
    });
  }

  /**
   * Send a command and return its reply lines; the last starts with ok or err. A request
   * whose reply is lost or damaged is sent again: every command may be repeated without harm.
   * Requests are carried out one after the other.
   */
  request(text) {
    const run = async () => {
      for (let attempt = 0; attempt < RETRIES; attempt++) {
        const lines = await this.#attempt(text);
        if (lines !== null) return lines;
      }
      throw new Error(`The station did not answer "${text.split(" ").slice(0, 2).join(" ")}".`);
    };
    const result = this.queue.then(run, run);
    this.queue = result.catch(() => {});
    return result;
  }

  /**
   * Give the four-digit code the station shows on its screen while Bluetooth is on. Until
   * then a station answers every other command over Bluetooth with "err locked". True when
   * the station now takes commands; the third wrong code makes it switch Bluetooth off.
   */
  async unlock(code) {
    const lines = await this.request(`code ${code}`);
    return lines[lines.length - 1].startsWith("ok");
  }

  /** True when the station wants its code first: it answers "err locked" to anything else. */
  async locked() {
    const lines = await this.request("info");
    return lines[lines.length - 1] === "err locked";
  }

  /** Send a command that answers with one "ok key=value ..." line; an "err" is thrown. */
  async ok(text) {
    const lines = await this.request(text);
    const last = lines[lines.length - 1];
    if (!last.startsWith("ok")) throw new Error(`The station refused: ${last.slice(4) || last}`);
    return fields(last);
  }

  /**
   * Read every stored frame the station has not been told is safe. Returns the station
   * EUI, the station lines and the sequence number of the last one, or null when there
   * are none. Nothing is confirmed here: see acknowledge().
   */
  async readFrames(onProgress = () => {}) {
    const info = await this.ok("info");
    let position = Number((await this.ok("status")).first_unacked);
    const lines = [];
    let last = null;
    for (;;) {
      const reply = await this.request(`frames read ${position}`);
      const final = reply[reply.length - 1];
      if (!final.startsWith("ok")) throw new Error(`The station refused: ${final}`);
      for (const line of reply.slice(0, -1)) {
        const first = line.indexOf(" ");
        const second = line.indexOf(" ", first + 1);
        last = Number(line.slice(first + 1, second));
        lines.push(line.slice(second + 1));
      }
      onProgress(lines.length);
      const result = fields(final);
      position = Number(result.next);
      if (result.more !== "1") break;
    }
    return last === null ? null : { eui: info.eui, lines, last };
  }

  /**
   * The newest stored frames, at most `count`, the newest first, as station lines. Nothing is
   * confirmed or changed: this is a look, not the hand-over of readFrames().
   */
  async recentFrames(count = 30) {
    const status = await this.ok("status");
    let position = Math.max(Number(status.first_unacked), Number(status.next_seq) - count);
    const lines = [];
    for (;;) {
      const reply = await this.request(`frames read ${position} ${count - lines.length}`);
      const final = reply[reply.length - 1];
      if (!final.startsWith("ok")) throw new Error(`The station refused: ${final}`);
      for (const line of reply.slice(0, -1)) lines.push(line.slice(line.indexOf(" ", line.indexOf(" ") + 1) + 1));
      const result = fields(final);
      position = Number(result.next);
      if (result.more !== "1" || lines.length >= count || reply.length === 1) break;
    }
    return lines.reverse();
  }

  /**
   * Who the station heard since it started, the last one first: `kind`, `id`, `frames`,
   * `age` in seconds, `rssi` and `snr`. Null from a firmware that keeps no such list.
   */
  async heard() {
    const reply = await this.request("heard");
    const final = reply[reply.length - 1];
    if (final === "err unknown_command") return null;
    if (!final.startsWith("ok")) throw new Error(`The station refused: ${final}`);
    return reply.slice(0, -1).map((line) => {
      const sender = fields(line);
      return { kind: sender.kind, id: sender.id, frames: Number(sender.frames), age: Number(sender.age), rssi: Number(sender.rssi), snr: Number(sender.snr) };
    });
  }

  /**
   * A tracker's last messages, the newest first: `id`, `port`, `time`, `confirmed` and the
   * `message` in hex; 20 of them, or the `count` asked for. Null from a firmware that has no tracker.
   */
  async trackerReports(count = null) {
    const reply = await this.request(count === null ? "tracker reports" : `tracker reports ${count}`);
    const final = reply[reply.length - 1];
    if (!final.startsWith("ok")) return null;
    return reply.slice(0, -1).map((line) => {
      const report = fields(line);
      return { id: Number(report.id), port: Number(report.port), time: Number(report.time), confirmed: report.confirmed === "1", message: report.message };
    });
  }

  /** Tell the station that every frame up to `last` is safely kept. It may then erase them. */
  acknowledge(last) {
    return this.ok(`frames ack ${last}`);
  }

  /** The file a set of station lines belongs in, as Protect expects it. */
  static fileFor(frames, unixSeconds) {
    return { name: `${frames.eui}_${unixSeconds}.jsonl`, text: frames.lines.map((line) => line + "\n").join("") };
  }
}
