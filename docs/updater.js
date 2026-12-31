// Installs firmware through the RP2040's built-in update program (PICOBOOT).
// That program is in ROM, so a failed update can always be repeated.
export const VID = 0x2e8a, PID = 0x0003;
const FLASH = 0x10000000, SECTOR = 4096, PAGE = 256;
const LIMIT = 8 * 1024 * 1024 - 64 * 1024;           // settings live above this
const CMD = { EXCLUSIVE: 0x01, REBOOT: 0x02, ERASE: 0x03, WRITE: 0x05, EXIT_XIP: 0x06, READ: 0x84 };

export async function askUpdater() { return navigator.usb.requestDevice({ filters: [{ vendorId: VID, productId: PID }] }); }
export async function knownUpdater() { return (await navigator.usb.getDevices()).find(d => d.vendorId === VID && d.productId === PID) || null; }

export async function sha256(buf) {
  return [...new Uint8Array(await crypto.subtle.digest('SHA-256', buf))].map(b => b.toString(16).padStart(2, '0')).join('');
}

export function checkImage(bytes) {
  if (bytes.length < SECTOR || bytes.length > LIMIT) throw new Error('This firmware file has the wrong size.');
  // The first 256 bytes must carry the CRC the chip itself checks at start-up.
  let c = 0xffffffff;
  for (let i = 0; i < 252; i++) { c ^= bytes[i] << 24; for (let k = 0; k < 8; k++) c = c & 0x80000000 ? (c << 1) ^ 0x04c11db7 : c << 1; }
  const want = bytes[252] | bytes[253] << 8 | bytes[254] << 16 | bytes[255] << 24;
  if ((c | 0) !== (want | 0)) throw new Error('This file is not firmware for this adapter.');
}

// Nothing here takes long. Without a limit, a missing driver or a bad cable waits forever.
export const soon = (p, ms = 10000) => { let t; return Promise.race([p, new Promise((_, no) => { t = setTimeout(() => no(new Error("The adapter didn't answer.")), ms); })]).finally(() => clearTimeout(t)); };

export class Updater {
  constructor(usb) { this.usb = usb; this.token = 1; }
  async open() {
    if (!this.usb.opened) await soon(this.usb.open());
    if (!this.usb.configuration) await soon(this.usb.selectConfiguration(1));
    const itf = this.usb.configuration.interfaces.find(i => i.alternates[0].interfaceClass === 0xff);
    if (!itf) throw new Error('The adapter did not offer its update connection.');
    this.itf = itf.interfaceNumber;
    await soon(this.usb.claimInterface(this.itf));
    const ep = itf.alternates[0].endpoints;
    this.in = ep.find(e => e.direction === 'in').endpointNumber;
    this.out = ep.find(e => e.direction === 'out').endpointNumber;
    // Clear anything left over from an interrupted attempt.
    await soon(this.usb.controlTransferOut({ requestType: 'vendor', recipient: 'interface', request: 0x41, value: 0, index: this.itf }));
    await this._cmd(CMD.EXCLUSIVE, [1], 1);
    await this._cmd(CMD.EXIT_XIP, [], 0);
  }
  async _cmd(id, args, argSize, data, readLen = 0) {
    const b = new ArrayBuffer(32), v = new DataView(b);
    v.setUint32(0, 0x431fd10b, true); v.setUint32(4, this.token++, true);
    v.setUint8(8, id); v.setUint8(9, argSize);
    v.setUint32(12, data ? data.length : readLen, true);
    if (argSize === 1) v.setUint8(16, args[0]); else args.forEach((a, i) => v.setUint32(16 + 4 * i, a, true));
    const ok = r => { if (r.status !== 'ok') throw new Error('The adapter stopped responding during the update.'); return r; };
    ok(await soon(this.usb.transferOut(this.out, b)));
    if (id & 0x80) {
      const got = new Uint8Array(readLen); let n = 0;
      while (n < readLen) {
        const r = ok(await soon(this.usb.transferIn(this.in, readLen - n)));
        if (!r.data.byteLength) throw new Error('The adapter stopped responding during the update.');
        got.set(new Uint8Array(r.data.buffer, r.data.byteOffset, r.data.byteLength), n); n += r.data.byteLength;
      }
      ok(await soon(this.usb.transferOut(this.out, new Uint8Array(0))));
      return got;
    }
    if (data) ok(await soon(this.usb.transferOut(this.out, data)));
    ok(await soon(this.usb.transferIn(this.in, 64)));       // empty packet = done
  }
  // progress(phase, 0..1)
  async install(bytes, progress = () => {}) {
    checkImage(bytes);
    const size = Math.ceil(bytes.length / SECTOR) * SECTOR;
    const img = new Uint8Array(size).fill(0xff); img.set(bytes);
    const sectors = size / SECTOR;
    // Sector 0 is erased first and written last: if anything interrupts this,
    // the chip finds no valid start and returns to update mode by itself.
    for (let i = 0; i < sectors; i++) { await this._cmd(CMD.ERASE, [FLASH + i * SECTOR, SECTOR], 8); progress('Erasing', (i + 1) / sectors); }
    const order = [...Array(sectors - 1).keys()].map(i => i + 1).concat(0);
    for (let n = 0; n < sectors; n++) {
      const a = order[n] * SECTOR;
      if (n === sectors - 1) await this._verify(img, order.slice(0, -1), progress);
      await this._cmd(CMD.WRITE, [FLASH + a, SECTOR], 8, img.slice(a, a + SECTOR));
      if (n < sectors - 1) progress('Writing', (n + 1) / sectors);
    }
    await this._verify(img, [0], () => {});
    progress('Checking', 1);
  }
  async _verify(img, list, progress) {
    for (let n = 0; n < list.length; n++) {
      const a = list[n] * SECTOR, got = await this._cmd(CMD.READ, [FLASH + a, SECTOR], 8, null, SECTOR);
      for (let i = 0; i < SECTOR; i++) if (got[i] !== img[a + i]) throw new Error('The copy on the adapter did not match. Run the update again.');
      progress('Checking', (n + 1) / list.length);
    }
  }
  async restart() { await this._cmd(CMD.REBOOT, [0, 0, 500], 12).catch(() => {}); await soon(this.usb.close()).catch(() => {}); }
}
