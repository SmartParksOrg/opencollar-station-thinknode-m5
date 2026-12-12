// What the Manage page offers for an LP0 station's settings: the band of each region, the
// grid a frequency is tuned on, and a power in words. No browser API is used here, so the
// tests run this file in Node.

/** The band of each region in MHz, by the firmware's region number (lp0_channel_plan.c). */
export const BANDS = {
  1: [863, 870], // EU868
  2: [915, 928], // AS923-1
  3: [902, 928], // US915
  4: [915, 928], // AU915
  5: [470, 510], // CN470
  7: [920, 923], // AS923-2
  8: [915, 921], // AS923-3
  9: [865, 867], // IN865
  10: [920.9, 923.3], // KR920
  11: [864, 870], // RU864
  12: [470, 510], // CN470 RP 1.0
  13: [917, 920], // AS923-4
};

/** A frequency is tuned in steps of 25 kHz: every LoRaWAN channel lies on that grid. */
export const FREQUENCY_STEP_MHZ = 0.025;
/** The transmit power the SX1262 can be set to, in dBm. */
export const POWER_DBM = { min: -9, max: 22 };
/** The most reply slots the page offers; a station that has more keeps its own number. */
export const SLOTS_OFFERED = 16;

const thousandths = (mhz) => Math.round(mhz * 1000) / 1000;

/**
 * The range a frequency is tuned in: the region's band, made wider when the station is set
 * to a frequency outside it, so that what the station has is always shown as it is.
 */
export function bandFor(region, mhz = null) {
  const [low, high] = BANDS[region] ?? [150, 960];
  if (mhz === null || !Number.isFinite(mhz)) return { min: low, max: high };
  return { min: Math.min(low, Math.floor(mhz)), max: Math.max(high, Math.ceil(mhz)) };
}

/** The frequency on the grid that is nearest, inside the band. */
export function snap(mhz, band) {
  const onGrid = thousandths(Math.round(mhz / FREQUENCY_STEP_MHZ) * FREQUENCY_STEP_MHZ);
  return Math.min(band.max, Math.max(band.min, onGrid));
}

/** One step up (`direction` 1) or down (-1): the next frequency on the grid, inside the band. */
export function stepFrequency(mhz, direction, band) {
  const steps = mhz / FREQUENCY_STEP_MHZ;
  // From a frequency between two grid points, a step goes to the nearest one in its direction.
  const whole = Math.abs(steps - Math.round(steps)) < 1e-6;
  const next = whole ? Math.round(steps) + direction : direction > 0 ? Math.ceil(steps) : Math.floor(steps);
  return Math.min(band.max, Math.max(band.min, thousandths(next * FREQUENCY_STEP_MHZ)));
}

/** A power in dBm as milliwatts, for people who do not think in decibels. */
export function milliwatts(dbm) {
  const mw = 10 ** (dbm / 10);
  return `${mw >= 10 ? Math.round(mw) : mw >= 1 ? mw.toFixed(1) : mw.toFixed(2)} mW`;
}

/** The numbers of reply slots to choose from; the station's own number is always among them. */
export function slotChoices(current = 0) {
  const choices = Array.from({ length: SLOTS_OFFERED }, (_, i) => i + 1);
  if (current > SLOTS_OFFERED) choices.push(current);
  return choices;
}

/** The ids a station can have with this many reply slots: one per slot, counted from 0. */
export function idChoices(slots) {
  return Array.from({ length: Math.max(0, slots) }, (_, i) => i);
}

/** How well a frame came in, as one to four bars. */
export function signalBars(rssiDbm) {
  return rssiDbm >= -90 ? 4 : rssiDbm >= -105 ? 3 : rssiDbm >= -118 ? 2 : 1;
}

/** A time span in a few characters: "12 s", "5 min", "3 h". */
export function span(seconds) {
  if (seconds < 90) return `${Math.max(0, Math.round(seconds))} s`;
  if (seconds < 5400) return `${Math.round(seconds / 60)} min`;
  return `${Math.round(seconds / 3600)} h`;
}

// ---- the settings file: a station's LP0 settings, to keep or to give to another station ----

export const SETTINGS_FILE_TYPE = "opencollar-station-settings";
const RADIO_NAMES = ["region", "bounds", "listen_hz", "answer_hz", "sf", "bw", "cr", "power"];

/**
 * The settings file for what `lp0 get` answered. The key goes in only when asked for, and
 * the place only when the station has one.
 */
export function settingsFile(lp0, { includeKey, eui, firmware, now = new Date() }) {
  const settings = {};
  if (includeKey && lp0.key !== "none") settings.key = lp0.key;
  if (Number(lp0.count) > 0) Object.assign(settings, { id: Number(lp0.id), slots: Number(lp0.count) });
  for (const name of RADIO_NAMES) settings[name] = Number(lp0[name]);
  const file = { type: SETTINGS_FILE_TYPE, version: 1, exported: now.toISOString().replace(/\.\d+Z$/, "Z"), station: eui, firmware, lp0: settings };
  return { name: `opencollar-station-${eui}-settings.json`, text: JSON.stringify(file, null, 2) + "\n" };
}

/**
 * Read a settings file. Returns the commands that give a station these settings, and
 * whether the file carries a key and a place. Throws with the reason when the text is no
 * settings file or a value in it cannot be right; nothing is sent then.
 */
export function readSettingsFile(text) {
  let file;
  try {
    file = JSON.parse(text);
  } catch {
    throw new Error("This is not a settings file.");
  }
  if (file?.type !== SETTINGS_FILE_TYPE || typeof file.lp0 !== "object" || file.lp0 === null) throw new Error("This is not a settings file.");
  if (file.version !== 1) throw new Error("This settings file is of a newer kind than this app knows.");
  const settings = file.lp0;
  const whole = (name, min, max) => {
    const value = settings[name];
    if (!Number.isInteger(value) || value < min || value > max) throw new Error(`The settings file has no usable "${name}".`);
    return value;
  };
  const radio = {
    region: whole("region", 1, 13),
    bounds: whole("bounds", 0, 1),
    listen_hz: whole("listen_hz", 150000000, 960000000),
    answer_hz: whole("answer_hz", 150000000, 960000000),
    sf: whole("sf", 5, 12),
    bw: whole("bw", 125, 500),
    cr: whole("cr", 1, 4),
    power: whole("power", POWER_DBM.min, POWER_DBM.max),
  };
  // The radio settings first: the station checks them as a whole and may refuse them.
  const commands = [`lp0 set ${RADIO_NAMES.map((name) => `${name}=${radio[name]}`).join(" ")}`];
  const hasPlace = "slots" in settings || "id" in settings;
  if (hasPlace) {
    const slots = whole("slots", 1, 255);
    commands.push(`lp0 place ${whole("id", 0, slots - 1)} ${slots}`);
  }
  const hasKey = "key" in settings;
  if (hasKey) {
    if (typeof settings.key !== "string" || !/^[0-9a-fA-F]{32}$/.test(settings.key)) throw new Error('The settings file has no usable "key".');
    commands.push(`lp0 key ${settings.key.toUpperCase()}`);
  }
  return { commands, hasKey, hasPlace, station: typeof file.station === "string" ? file.station : "" };
}

// What the page offers for the tracker's intervals, in seconds. 0 is never.
export const TRACKER_INTERVALS = {
  status: [0, 60, 300, 900, 3600],
  position: [0, 30, 60, 300, 900],
  visit: [30, 60, 120, 300, 900],
};

/**
 * The `tracker set` command for what the page holds, checked first: the station gets nothing
 * when a value cannot be right. An empty address or key is left as the tracker has it.
 */
export function trackerCommand({ devaddr, eui, nwkskey, appskey, status_s, position_s, visit_s }) {
  const parts = [];
  const hex = (name, label, value, digits, required = false) => {
    const text = String(value ?? "").trim().toUpperCase();
    if (text === "" && !required) return;
    if (!new RegExp(`^[0-9A-F]{${digits}}$`).test(text)) throw new Error(`${label} is ${digits} hex digits.`);
    parts.push(`${name}=${text}`);
  };
  hex("devaddr", "The device address", devaddr, 8);
  hex("nwkskey", "The network session key", nwkskey, 32);
  hex("appskey", "The application session key", appskey, 32);
  hex("eui", "The tracker EUI", eui, 16, true);
  if (/^0{16}$/.test(String(eui).trim())) throw new Error("The tracker EUI is not all zeros.");
  const seconds = (name, label, value, least) => {
    const number = Number(value);
    if (!Number.isInteger(number) || number < least || number > 86400) throw new Error(`${label} is ${least} to 86400 seconds.`);
    parts.push(`${name}=${number}`);
  };
  seconds("status_s", "The status interval", status_s, 0);
  seconds("position_s", "The position interval", position_s, 0);
  seconds("visit_s", "The time between visits", visit_s, 30);
  return `tracker set ${parts.join(" ")}`;
}

// What the page offers for the GNSS receiver's search: the longest search for a cold and for a
// hot fix, in seconds, and how many hot fixes may fail in a row before the next one is cold.
export const GNSS_CHOICES = {
  cold_s: [60, 120, 200, 300, 600],
  hot_s: [30, 45, 65, 90, 120],
  hot_retries: [0, 1, 2, 4, 6, 10],
};

/**
 * The `gnss set` command for what the page holds, checked first as the station checks it:
 * a cold fix gets 30 to 600 seconds, a hot fix 10 to 300 and not more than a cold one.
 */
export function gnssCommand({ cold_s, hot_s, hot_retries, always_on }) {
  const whole = (label, value, least, most) => {
    const number = Number(value);
    if (!Number.isInteger(number) || number < least || number > most) throw new Error(`${label} is ${least} to ${most}.`);
    return number;
  };
  const cold = whole("The time for a cold fix", cold_s, 30, 600);
  const hot = whole("The time for a hot fix", hot_s, 10, 300);
  const retries = whole("The number of hot tries", hot_retries, 0, 10);
  if (hot > cold) throw new Error("A hot fix does not get more time than a cold one.");
  return `gnss set cold_s=${cold} hot_s=${hot} hot_retries=${retries} always_on=${always_on ? 1 : 0}`;
}

// ---- a tracker's reports: its messages as an OpenCollar device sends them ----

const bytesOf = (hex) => (String(hex).match(/../g) ?? []).map((pair) => parseInt(pair, 16));
const u32 = (bytes, at) => (bytes[at] | (bytes[at + 1] << 8) | (bytes[at + 2] << 16) | (bytes[at + 3] << 24)) >>> 0;
const i32 = (bytes, at) => u32(bytes, at) | 0;
// A byte of 0 to 255 on the firmware's scale of -100 to +100.
const scaled = (byte) => (byte * 200) / 255 - 100;

/**
 * What a report says, from its port and its 16 bytes in hex. A position of port 13 gives the
 * time of the fix, the place in degrees and how far it may be off; a status of port 4 the
 * battery, the temperature and the days since the start. Null for anything else.
 */
export function decodeReport(port, hex) {
  const bytes = bytesOf(hex);
  if (bytes.length !== 16 || bytes[1] !== 14) return null;
  if (Number(port) === 13 && bytes[0] === 0x93) {
    return { kind: "position", fixTime: u32(bytes, 2), lat: i32(bytes, 6) / 1e7, lon: i32(bytes, 10) / 1e7, accuracy: bytes[14] | (bytes[15] << 8) };
  }
  if (Number(port) === 4 && bytes[0] === 0xf4) {
    return {
      kind: "status", reset: bytes[2], errors: bytes[3], batteryMv: bytes[4] === 0 ? 0 : bytes[4] * 10 + 2500,
      temperature: Math.round(scaled(bytes[6]) * 10) / 10, uptimeDays: bytes[7],
    };
  }
  return null;
}

/** A report in a few words, for a list: its title and what it holds. */
export function reportText(report) {
  if (report?.kind === "position") {
    const accuracy = report.accuracy > 0 ? ` · ±${report.accuracy} m` : "";
    return { title: "Position", detail: `${report.lat.toFixed(5)}, ${report.lon.toFixed(5)}${accuracy}` };
  }
  if (report?.kind === "status") {
    const battery = report.batteryMv > 0 ? `${(report.batteryMv / 1000).toFixed(2)} V` : "no battery reading";
    return { title: "Status", detail: `${battery} · ${report.temperature.toFixed(1)} °C · up ${report.uptimeDays} d` };
  }
  return { title: "Message", detail: "not one this page reads" };
}

/**
 * The address of a small OpenStreetMap picture with a marker at a position, a few hundred
 * metres around it. Shown in a frame: the position goes to openstreetmap.org to draw it.
 */
export function mapUrl(lat, lon) {
  const tall = 0.004;
  const wide = tall / Math.max(0.2, Math.cos((lat * Math.PI) / 180));
  const box = [lon - wide, lat - tall, lon + wide, lat + tall].map((value) => value.toFixed(5)).join(",");
  return `https://www.openstreetmap.org/export/embed.html?bbox=${box}&layer=mapnik&marker=${lat.toFixed(5)},${lon.toFixed(5)}`;
}

// ---- stored data, as far as it can be read without keys ----

/**
 * What a stored frame says without its keys: when and how well it was received, who sent it,
 * and the open part of its LoRaWAN header (device address, counter, port). The payload stays
 * encrypted. Null for a line that is no station line.
 */
export function frameSummary(line) {
  let parsed;
  try {
    parsed = JSON.parse(line);
  } catch {
    return null;
  }
  const rxpk = parsed?.rxpk;
  if (!rxpk || typeof rxpk.data !== "string") return null;
  const bytes = [...atob(rxpk.data)].map((character) => character.charCodeAt(0));
  const hex = (list) => list.map((byte) => byte.toString(16).padStart(2, "0")).join("").toUpperCase();
  // A LoRaWAN data frame: type, address low byte first, control, counter, then the port.
  const uplink = bytes.length >= 12 && (bytes[0] & 0xe0) >> 5 >= 2 && (bytes[0] & 0xe0) >> 5 <= 5;
  const options = uplink ? bytes[5] & 0x0f : 0;
  return {
    seq: parsed.station?.seq ?? null,
    time: parsed.station?.time_source === "none" ? null : Number(rxpk.tmst),
    mode: parsed.station?.mode ?? null,
    bytes: bytes.length,
    rssi: rxpk.rssi,
    snr: rxpk.lsnr,
    devaddr: uplink ? hex([bytes[4], bytes[3], bytes[2], bytes[1]]) : null,
    counter: uplink ? bytes[6] | (bytes[7] << 8) : null,
    port: uplink && bytes.length > 12 + options ? bytes[8 + options] : null,
    source: parsed.lp0?.source_eui ?? null,
    session: parsed.lp0?.session ?? null,
    window: parsed.lp0?.window ?? null,
    slot: parsed.lp0?.slot ?? null,
  };
}

/** A tracker's log as a CSV file: one row for each report, the oldest first, decoded. */
export function trackerLogCsv(reports) {
  const iso = (seconds) => (seconds >= 1704067200 ? new Date(seconds * 1000).toISOString().replace(".000", "") : "");
  const rows = [["id", "time_utc", "port", "type", "state", "fix_time_utc", "latitude", "longitude", "accuracy_m", "battery_v", "temperature_c", "uptime_days", "message_hex"]];
  for (const report of [...reports].sort((a, b) => a.id - b.id)) {
    const decoded = decodeReport(report.port, report.message);
    const position = decoded?.kind === "position" ? decoded : null;
    const status = decoded?.kind === "status" ? decoded : null;
    rows.push([
      report.id, iso(report.time), report.port, decoded?.kind ?? "", report.confirmed ? "confirmed" : "waiting",
      position ? iso(position.fixTime) : "", position ? position.lat.toFixed(7) : "", position ? position.lon.toFixed(7) : "",
      position ? position.accuracy : "", status && status.batteryMv > 0 ? (status.batteryMv / 1000).toFixed(2) : "",
      status ? status.temperature.toFixed(1) : "", status ? status.uptimeDays : "", report.message,
    ]);
  }
  return rows.map((row) => row.join(",")).join("\n") + "\n";
}
