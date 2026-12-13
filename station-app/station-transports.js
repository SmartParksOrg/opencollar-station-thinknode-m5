// Carries the station's command lines over USB serial (Web Serial) or Bluetooth LE
// (Web Bluetooth). Each connect function returns a transport for station-protocol.js:
// `send(text)`, an `onLine` the Station sets, `close()`, and `onClosed`.

import { LineSplitter } from "./station-protocol.js";

const BAUD = 921600;
const SERVICE = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
const TO_STATION = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";
const FROM_STATION = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";
const BLE_PIECE_BYTES = 180;

export const serialSupported = () => "serial" in navigator;
export const bluetoothSupported = () => "bluetooth" in navigator;

/** The makers of USB serial adapters the installer knows: FTDI, Silicon Labs and WCH, twice (D121). */
export const USB_SERIAL_FILTERS = [0x0403, 0x10c4, 0x1a86, 0x4348].map((usbVendorId) => ({ usbVendorId }));

/** The browser asks which port, and lists USB serial adapters only: a computer's own serial port is no M5. */
export const requestSerialPort = () => navigator.serial.requestPort({ filters: USB_SERIAL_FILTERS });

/** Opens the port the person picks; the station's is the USB serial adapter of the M5. */
export async function connectSerial() {
  const port = await requestSerialPort();
  await port.open({ baudRate: BAUD });
  const transport = { kind: "USB", onLine: () => {}, onClosed: () => {} };
  const splitter = new LineSplitter((line) => transport.onLine(line));
  const decoder = new TextDecoder();
  const reader = port.readable.getReader();
  const writer = port.writable.getWriter();
  let open = true;

  (async () => {
    try {
      while (open) {
        const { value, done } = await reader.read();
        if (done) break;
        splitter.push(decoder.decode(value, { stream: true }));
      }
    } catch {
      // the cable was pulled
    }
    if (open) transport.close();
  })();

  transport.send = (text) => writer.write(new TextEncoder().encode(text));
  transport.close = async () => {
    if (!open) return;
    open = false;
    try {
      await reader.cancel();
      writer.releaseLock();
      await port.close();
    } catch {
      // already gone
    }
    transport.onClosed();
  };
  return transport;
}

/**
 * The browser shows stations nearby whose Bluetooth is switched on. There is no pairing:
 * the station takes commands once it has the code on its screen, see Station.unlock().
 */
export async function connectBluetooth() {
  const device = await navigator.bluetooth.requestDevice({
    filters: [{ namePrefix: "OpenCollar" }],
    optionalServices: [SERVICE],
  });
  const server = await device.gatt.connect();
  const service = await server.getPrimaryService(SERVICE);
  const toStation = await service.getCharacteristic(TO_STATION);
  const fromStation = await service.getCharacteristic(FROM_STATION);
  const transport = { kind: "Bluetooth", onLine: () => {}, onClosed: () => {} };
  const splitter = new LineSplitter((line) => transport.onLine(line));
  const decoder = new TextDecoder();

  fromStation.addEventListener("characteristicvaluechanged", (event) => {
    splitter.push(decoder.decode(event.target.value, { stream: true }));
  });
  await fromStation.startNotifications();
  device.addEventListener("gattserverdisconnected", () => transport.onClosed());

  transport.send = async (text) => {
    const bytes = new TextEncoder().encode(text);
    for (let offset = 0; offset < bytes.length; offset += BLE_PIECE_BYTES) {
      await toStation.writeValueWithResponse(bytes.slice(offset, offset + BLE_PIECE_BYTES));
    }
  };
  transport.close = async () => device.gatt.disconnect();
  return transport;
}
