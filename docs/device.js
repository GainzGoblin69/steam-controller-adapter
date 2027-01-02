// Talks to the adapter in setup mode over WebUSB (EP0 vendor requests only).
export const VID = 0xcafe, PID = 0x5c2a;
export const CFG_VERSION = 2, CFG_SIZE = 152, PROFILE_AT = [8, 56, 104], PROFILE_SIZE = 48;
export const MODE = { XBOX: 2, SWITCH: 17, PS5: 15, STEAM: 19, MOUSE: 20, SWITCH_BASIC: 5 }, TIMER = 31, MOUSE_EXTRAS = 30, HAPTICS = 29;
const BOOTLOADER = 0xb007;
const R = { INFO: 1, GET: 2, SET: 3, SAVE: 4, STATUS: 5, LIVE: 6, LEAVE: 7, RUMBLE: 8 };
const sleep = ms => new Promise(r => setTimeout(r, ms));

// ---- settings <-> bytes (mirror of sc2_cfg_t) ----
const F = ['lpadMode', 'rpadMode', 'lpadSens', 'rpadSens', 'lDead', 'rDead', 'trigger', 'rumble',
           'gyroPitch', 'gyroYaw', 'gyroRoll', 'invert'];
export function decode(bytes) {
  const b = new Uint8Array(bytes.buffer ? bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength) : bytes);
  const v1 = b.length === 104 && b[0] === 1;  // 1.0 had no PS5 layout
  if (!v1 && (b.length !== CFG_SIZE || b[0] !== CFG_VERSION)) throw new Error('These settings are from a different version.');
  return { startMode: b[1], idleOff: b[2], mouseSpeed: b[3] || 100, scrollSpeed: b[4] || 100, scrollFlip: b[5], mouseStick: b[6], padHaptics: b[7], p: PROFILE_AT.map((o, n) => {
    if (v1 && n === 2) return defaults().p[2];
    const p = { map: [...b.slice(o, o + 28)] };
    F.forEach((k, i) => p[k] = b[o + 28 + i]);
    return p;
  }) };
}
export function encode(s) {
  const b = new Uint8Array(CFG_SIZE);
  b[0] = CFG_VERSION; b[1] = s.startMode; b[2] = s.idleOff; b[3] = s.mouseSpeed; b[4] = s.scrollSpeed; b[5] = s.scrollFlip; b[6] = s.mouseStick; b[7] = s.padHaptics;
  s.p.forEach((p, n) => { b.set(p.map, PROFILE_AT[n]); F.forEach((k, i) => b[PROFILE_AT[n] + 28 + i] = p[k]); });
  return b;
}
export function check(s) {
  const int = (v, lo, hi) => Number.isInteger(v) && v >= lo && v <= hi;
  return !!s && int(s.startMode, 0, 5) && int(s.idleOff, 0, 120) &&
    int(s.mouseSpeed, 10, 250) && int(s.scrollSpeed, 10, 250) && int(s.scrollFlip, 0, 1) && int(s.mouseStick, 0, 3) && int(s.padHaptics, 0, 3) && Array.isArray(s.p) && s.p.length === 3 && s.p.every(p =>
    p && Array.isArray(p.map) && p.map.length === 28 && p.map.every(v => int(v, 0, 18)) &&
    int(p.lpadMode, 0, 5) && int(p.rpadMode, 0, 5) && int(p.lpadSens, 10, 200) && int(p.rpadSens, 10, 200) &&
    int(p.lDead, 0, 50) && int(p.rDead, 0, 50) && int(p.trigger, 1, 100) && int(p.rumble, 0, 200) &&
    int(p.gyroPitch, 0, 250) && int(p.gyroYaw, 0, 250) && int(p.gyroRoll, 0, 250) && int(p.invert, 0, 31));
}
export function defaults() {
  const map = [1, 2, 3, 4, 5, 6, 7, 8, 11, 12, 9, 10, 13, 14, 15, 16, 17, 18, 4, 2, 3, 1, 0, 12, 0, 0, 0, 0];
  const p = () => ({ map: [...map], lpadMode: 3, rpadMode: 2, lpadSens: 100, rpadSens: 100, lDead: 0, rDead: 0,
    trigger: 16, rumble: 100, gyroPitch: 100, gyroYaw: 100, gyroRoll: 100, invert: 0 });
  const ps5 = p(); ps5.lpadMode = ps5.rpadMode = 5; ps5.map[22] = ps5.map[23] = 14;
  return { startMode: 0, idleOff: 0, mouseSpeed: 100, scrollSpeed: 100, scrollFlip: 0, mouseStick: 0, padHaptics: 0, p: [p(), p(), ps5] };
}

export class Adapter {
  constructor(usb) { this.usb = usb; this.q = Promise.resolve(); }
  static async ask() { return new Adapter(await navigator.usb.requestDevice({ filters: [{ vendorId: VID, productId: PID }] })); }
  static async known() {
    const d = (await navigator.usb.getDevices()).find(d => d.vendorId === VID && d.productId === PID);
    return d ? new Adapter(d) : null;
  }
  // One request at a time: the live view and saving share a single pipe.
  _run(f) { const r = this.q.then(f, f); this.q = r.catch(() => {}); return r; }
  _in(request, length) {
    return this._run(async () => {
      const r = await this.usb.controlTransferIn({ requestType: 'vendor', recipient: 'device', request, value: 0, index: 0 }, length);
      if (r.status !== 'ok') throw new Error('The adapter refused a request.');
      return r.data;
    });
  }
  _out(request, value = 0, data) {
    return this._run(async () => {
      const setup = { requestType: 'vendor', recipient: 'device', request, value, index: 0 };
      const r = data ? await this.usb.controlTransferOut(setup, data) : await this.usb.controlTransferOut(setup);
      if (r.status !== 'ok') throw new Error('The adapter refused a request.');
    });
  }
  async open() {
    if (!this.usb.opened) await this.usb.open();
    if (!this.usb.configuration) await this.usb.selectConfiguration(1);
    await this.usb.claimInterface(0);
    const v = await this._in(R.INFO, 40), txt = (a, n) => { let s = ''; for (let i = a; i < a + n && v.getUint8(i); i++) s += String.fromCharCode(v.getUint8(i)); return s; };
    if (txt(0, 4) !== 'SC2A') throw new Error('That device is not the controller adapter.');
    this.info = { proto: v.getUint8(4), cfgVersion: v.getUint8(5), cfgSize: v.getUint16(6, true), liveSize: v.getUint16(8, true),
      modes: v.getUint32(10, true), firmware: txt(16, 16) };
    return this.info;
  }
  can(mode) { return !!(this.info.modes >>> mode & 1); }
  get outdated() { return this.info.proto === 1 && this.info.cfgVersion < CFG_VERSION; }
  get compatible() { return this.info.proto === 1 && this.info.cfgVersion === CFG_VERSION && this.info.cfgSize === CFG_SIZE; }
  async read() { return decode(await this._in(R.GET, CFG_SIZE)); }
  async save(settings) {
    if (!check(settings)) throw new Error('One of the settings is out of range.');
    const bytes = encode(settings);
    await this._out(R.SET, 0, bytes);
    await this._out(R.SAVE);
    for (let i = 0; i < 40; i++) {
      await sleep(50);
      const s = (await this._in(R.STATUS, 1)).getUint8(0);
      if (s === 2) {
        const back = encode(await this.read());
        if (back.every((v, i) => v === bytes[i])) return;
        break;
      }
      if (s === 3) break;
    }
    throw new Error('The adapter could not store the settings. Your previous settings are still on it. Try saving again.');
  }
  async live() {
    const v = await this._in(R.LIVE, 26);
    const n = i => v.getInt16(12 + 2 * i, true) * 2000 / 32768;
    return { pressed: v.getUint32(0, true), sticks: [4, 5, 6, 7].map(i => v.getUint8(i)), triggers: [v.getUint8(8), v.getUint8(9)],
      connected: !!(v.getUint8(10) & 1), touch: [!!(v.getUint8(10) & 2), !!(v.getUint8(10) & 4)], battery: v.getUint8(11),
      gyro: [n(0), n(1), n(2)], pads: [0, 1, 2, 3].map(i => v.getUint16(18 + 2 * i, true)) };
  }
  buzz(strength) { return this._out(R.RUMBLE, Math.min(255, Math.round(strength))); }
  leave(mode) { return this._out(R.LEAVE, mode); }
  toUpdater() { return this._out(R.LEAVE, BOOTLOADER); }
  close() { return this.usb.close().catch(() => {}); }
}
