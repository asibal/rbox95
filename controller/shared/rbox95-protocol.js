// RBOX95 Box App SysEx protocol (F0 7D 42 33) for Creator Lab controllers.
// Mirrors wx_handle in src/chain.c and the Client in editor/index.html.
//
// Frame: F0 7D 42 33 CMD SEQ args... F7                 (request, CMD < 0x40)
//        F0 7D 42 33 CMD|0x40 SEQ STATUS payload... F7  (reply)
// Integers are 7-bit-safe (five little-endian groups for u32/i32/f32),
// strings are a u8 length plus ASCII bytes.

export const HEAD = [0xf0, 0x7d, 0x42, 0x33];

export const CMD = Object.freeze({
  HELLO: 0x01, GET_CHAIN: 0x02, GET_FX_PARAMS: 0x03, SET_PARAM: 0x04,
  SET_ENABLED: 0x05, SET_MODEL: 0x06, GET_MODELS: 0x07, SET_VARIANT: 0x08,
  GET_PACKS: 0x09, ADD_PACK: 0x0a, REMOVE_FX: 0x0b, MOVE_FX: 0x0c,
  GET_PRESETS: 0x0d, LOAD_PRESET: 0x0e, SAVE_PRESET: 0x0f, SET_BYPASS: 0x10,
  GET_SETTINGS: 0x11, SET_SETTING: 0x12, SET_EQ: 0x13,
  GET_USER_CATALOG: 0x14, ADD_USER_CATALOG: 0x15, DEL_USER_CATALOG: 0x16,
  GET_STORE_PAGE: 0x17, SET_STORE_PAGE: 0x18, RELOAD_STORE: 0x19,
  SET_SCENE: 0x1a, ADD_SCENE: 0x1b, DELETE_SCENE: 0x1c, RENAME_PRESET: 0x1d,
  GET_CPU: 0x1e, GET_MIDI_MAP: 0x1f, ADD_MIDI_MAP: 0x20, DEL_MIDI_MAP: 0x21,
});

export const ST = Object.freeze({
  OK: 0, ARG: 1, CONFIRM: 2, FAILED: 3, NO_MEM: 4, CPU: 5, FULL: 6, OLD: 7,
});

export const FLAG = Object.freeze({ STEPPED: 1, TOGGLE: 2, CHOICE: 4, LOG: 8 });

// Setting ids for SET_SETTING (mirror WX_SET_* in src/chain.c).
export const SET = Object.freeze({
  VOLUME: 0, INPUT_GAIN: 1, LOOPBACK: 2, BT_ENABLE: 3, BT_VOLUME: 4,
  USB_VOLUME: 5, MIDI_CHANNEL: 6, USB_SPLIT: 7,
});

export const STORE_PAGE = 64; // store transfer page size for SET/GET_STORE_PAGE
// BLE MIDI hosts (Lab Control / BLE stacks) cap a single SysEx message below
// 256 bytes. Keep each paged reply comfortably under that: parameter rows are
// up to 54 bytes (name 15 + unit 7 + 6 numeric fields), model rows up to 29,
// pack rows up to 24, and catalog rows up to ~85. The Box-side handler and
// editor/index.html use the same page sizes.
export const PARAMS_PAGE = 3;
export const MODELS_PAGE = 5;
export const PACKS_PAGE = 6;
export const CATALOG_PAGE = 2;
export const MIDI_MAP_PAGE = 4;

export function encU32(v) {
  v = v >>> 0;
  const o = [];
  for (let i = 0; i < 5; i++) { o.push(v & 0x7f); v >>>= 7; }
  return o;
}

export function f32bits(v) {
  const b = new ArrayBuffer(4);
  new DataView(b).setFloat32(0, v, true);
  return new DataView(b).getUint32(0, true);
}

export function bytesToHex(b) {
  let s = "";
  for (const x of b) s += x.toString(16).padStart(2, "0");
  return s;
}

export function hexToBytes(s) {
  if (!/^[0-9a-fA-F]*$/.test(s) || s.length % 2) throw new Error("data is not valid hex");
  const out = new Uint8Array(s.length / 2);
  for (let i = 0; i < out.length; i++) out[i] = parseInt(s.substr(i * 2, 2), 16);
  return out;
}

export class Writer {
  constructor() { this.b = []; }
  u8(v) { this.b.push(v & 0x7f); }
  u32(v) { this.b.push(...encU32(v)); }
  i32(v) { this.u32(v | 0); }
  f32(v) { this.u32(f32bits(v)); }
  str(s) {
    const e = new TextEncoder().encode(String(s == null ? "" : s)
      .replace(/[^\x20-\x7e]/g, "?").slice(0, 127));
    this.u8(e.length);
    this.b.push(...e);
  }
  bytes() { return Uint8Array.from(this.b); }
}

export class Reader {
  constructor(bytes) { this.b = bytes; this.at = 0; }
  u8() {
    if (this.at >= this.b.length) throw new Error("truncated reply from the Box");
    return this.b[this.at++];
  }
  u32() {
    let v = 0;
    for (let i = 0; i < 5; i++) v += this.u8() * (2 ** (7 * i));
    return v >>> 0;
  }
  i32() { return this.u32() | 0; }
  f32() {
    const b = new ArrayBuffer(4);
    const dv = new DataView(b);
    dv.setUint32(0, this.u32(), true);
    return dv.getFloat32(0, true);
  }
  str() {
    const n = this.u8();
    const s = new TextDecoder().decode(this.b.subarray(this.at, this.at + n));
    this.at += n;
    return s;
  }
}

export const concat = (...parts) => {
  const out = [];
  for (const p of parts) out.push(...p);
  return Uint8Array.from(out);
};

export class Rbox95Client {
  constructor(send) {
    this.send = send;
    this.seq = 0;
    this.waiting = null;
    this.partial = null;
    this.chain = Promise.resolve();
    this.closed = false;
    this.timeoutMs = 5000; // per-request reply timeout
  }
  close() {
    this.closed = true;
    if (this.waiting) { clearTimeout(this.waiting.timer); this.waiting.reject(new Error("disconnected")); this.waiting = null; }
  }
  handleMessage(data) {
    let m = data instanceof Uint8Array ? data : Uint8Array.from(data);
    if (!m.length) return;
    if (this.partial) { m = concat(this.partial, m); this.partial = null; }
    if (m[0] !== 0xf0) return;
    if (m[m.length - 1] !== 0xf7) { this.partial = m; return; }
    if (m.length < 7 || m[1] !== 0x7d || m[2] !== 0x42 || m[3] !== 0x33) return;
    const cmd = m[4], seq = m[5], status = m[6];
    if (!(cmd & 0x40)) return;
    const w = this.waiting;
    if (!w || w.seq !== seq || w.cmd !== (cmd & 0x3f)) return;
    this.waiting = null;
    clearTimeout(w.timer);
    w.resolve({ status, payload: m.subarray(7, m.length - 1) });
  }
  request(cmd, args = [], timeoutMs = this.timeoutMs) {
    // send() may be async; awaiting it lets a failed or fragmented write
    // surface here instead of as a bare timeout. The chain below already
    // serializes requests, and transports queue overlapping sends, so at
    // most one frame is on the wire at a time.
    const run = () => new Promise(async (resolve, reject) => {
      if (this.closed) return reject(new Error("disconnected"));
      this.seq = (this.seq + 1) & 0x7f;
      const seq = this.seq;
      const timer = setTimeout(() => {
        if (this.waiting && this.waiting.seq === seq) this.waiting = null;
        reject(new Error(`No reply from the Box (command 0x${cmd.toString(16)}). Is rbox95 running?`));
      }, timeoutMs);
      this.waiting = { cmd, seq, resolve, reject, timer };
      try { await this.send(concat(HEAD, [cmd, seq], args, [0xf7])); }
      catch (e) {
        clearTimeout(timer);
        if (this.waiting && this.waiting.seq === seq) this.waiting = null;
        reject(new Error(`Sending to the Box failed: ${e.message || e}`));
      }
    });
    const p = this.chain.then(run, run);
    this.chain = p.catch(() => undefined);
    return p;
  }
  async call(cmd, args = []) {
    const r = await this.request(cmd, args);
    if (r.status !== ST.OK) {
      const e = new Error(r.status === ST.ARG ? "The Box refused that (bad argument)."
        : r.status === ST.CONFIRM ? "That slot already holds a preset."
        : r.status === ST.NO_MEM ? "NO MEMORY - the Box ran out of memory for that change, so nothing was added. Remove an effect (or switch to a smaller model) and try again."
        : r.status === ST.CPU ? "NOT ENOUGH CPU - the Box refused that change: CPU budget exceeded. Remove or turn off an effect and try again."
        : r.status === ST.FULL ? "CHAIN FULL - the chain already holds the maximum of 8 effects. Remove one before adding another."
        : r.status === ST.OLD ? "OLD VERSION - older versions cannot be added. Use the newest installed version."
        : "The Box could not do that (see the Box screen).");
      e.status = r.status;
      throw e;
    }
    return new Reader(r.payload);
  }
  async hello() {
    const r = await this.call(CMD.HELLO);
    return { protocol: r.u32(), appId: r.str(), version: r.str(), name: r.str() };
  }
  async getChain() {
    const r = await this.call(CMD.GET_CHAIN);
    const out = { count: r.u8(), bypass: !!r.u8(), slot: r.u8(), dirty: !!r.u8(), volume: r.u8(), fx: [],
      scene: 1, presentMask: 0, scenesSupported: false };
    for (let i = 0; i < out.count; i++) {
      out.fx.push({ kind: r.u8(), engine: r.u8(), variant: r.u8(), enabled: !!r.u8(),
        missing: !!r.u8(), fault: !!r.u8(), modelPos: r.i32(), paramCount: r.u8(), title: r.str() });
    }
    // Trailing scene bytes: absent on older Boxes (scene controls stay
    // disabled there), present from the scene-aware build on.
    if (r.at < r.b.length) {
      out.scene = r.u8();
      out.presentMask = r.u8();
      out.scenesSupported = true;
    }
    return out;
  }
  async getFxParams(idx) {
    const rows = [];
    for (let start = 0; ; ) {
      const w = new Writer(); w.u32(idx); w.u32(start); w.u32(PARAMS_PAGE);
      const r = await this.call(CMD.GET_FX_PARAMS, w.bytes());
      r.u8(); const st = r.u32(); const total = r.u32();
      if (st !== start) throw new Error("parameter page mismatch");
      let got = 0;
      while (r.at < r.b.length) {
        rows.push({ name: r.str(), unit: r.str(), min: r.f32(), max: r.f32(), def: r.f32(),
          step: r.f32(), flags: r.u32(), value: r.f32() });
        got++;
      }
      start += got;
      if (start >= total) return rows;
      if (!got) throw new Error("short parameter page from the Box");
    }
  }
  async setParam(idx, pidx, value) {
    const w = new Writer(); w.u32(idx); w.u32(pidx); w.f32(value);
    return (await this.call(CMD.SET_PARAM, w.bytes())).f32();
  }
  async setEnabled(idx, on) {
    const w = new Writer(); w.u32(idx); w.u32(on ? 1 : 0);
    return !!(await this.call(CMD.SET_ENABLED, w.bytes())).u8();
  }
  async setModel(idx, pos) {
    const w = new Writer(); w.u32(idx); w.i32(pos);
    return (await this.call(CMD.SET_MODEL, w.bytes())).i32();
  }
  async getModels(bank) {
    const rows = [];
    for (let start = 0; ; ) {
      const w = new Writer(); w.u32(bank); w.u32(start); w.u32(MODELS_PAGE);
      const r = await this.call(CMD.GET_MODELS, w.bytes());
      r.u32(); const st = r.u32(); const total = r.u32();
      if (st !== start) throw new Error("model page mismatch");
      let got = 0;
      while (r.at < r.b.length) { rows.push({ name: r.str(), id: r.u32() }); got++; }
      start += got;
      if (start >= total) return rows;
      if (!got) throw new Error("short model page from the Box");
    }
  }
  async setVariant(idx, variant) {
    const w = new Writer(); w.u32(idx); w.u32(variant);
    return (await this.call(CMD.SET_VARIANT, w.bytes())).u8();
  }
  async getPacks() {
    const rows = [];
    for (let start = 0; ; ) {
      const w = new Writer(); w.u32(start); w.u32(PACKS_PAGE);
      const r = await this.call(CMD.GET_PACKS, w.bytes());
      const st = r.u32(); const total = r.u32();
      if (st !== start) throw new Error("pack page mismatch");
      let got = 0;
      while (r.at < r.b.length) { rows.push({ state: r.u8(), label: r.str() }); got++; }
      start += got;
      if (start >= total) return rows;
      if (!got) throw new Error("short pack page from the Box");
    }
  }
  async addPack(packPos, pos) {
    const w = new Writer(); w.u32(packPos); w.u32(pos);
    return (await this.call(CMD.ADD_PACK, w.bytes())).u8();
  }
  // Last CPU recorded on-device (i32 percent, -1 = none yet) plus its
  // cpu_max flag (u8). Reading this never polls the platform; the device
  // records/polls internally after each add/remove.
  async getCpu() {
    const r = await this.call(CMD.GET_CPU);
    const pct = r.i32();
    const cpuMax = !!r.u8();
    return { pct: pct < 0 ? null : pct, cpuMax };
  }
  async removeFx(idx) {
    const w = new Writer(); w.u32(idx);
    return (await this.call(CMD.REMOVE_FX, w.bytes())).u8();
  }
  async moveFx(from, to) {
    const w = new Writer(); w.u32(from); w.u32(to);
    return (await this.call(CMD.MOVE_FX, w.bytes())).u8();
  }
  async getPresets() {
    const r = await this.call(CMD.GET_PRESETS);
    const out = { slot: r.u8(), dirty: !!r.u8(), count: r.u8(), slots: [] };
    for (let i = 0; i < out.count; i++) out.slots.push({ used: !!r.u8(), name: r.str() });
    return out;
  }
  async loadPreset(slot) {
    const w = new Writer(); w.i32(slot);
    return (await this.call(CMD.LOAD_PRESET, w.bytes())).u8();
  }
  async savePreset(slot, force) {
    const w = new Writer(); w.i32(slot); w.u32(force ? 1 : 0);
    const r = await this.request(CMD.SAVE_PRESET, w.bytes());
    if (r.status === ST.CONFIRM) { const e = new Error("confirm"); e.status = ST.CONFIRM; throw e; }
    if (r.status !== ST.OK) throw new Error("The Box could not save that preset.");
    const rd = new Reader(r.payload);
    return { slot: rd.u8(), dirty: !!rd.u8() };
  }
  async renamePreset(slot, name) {
    const w = new Writer(); w.i32(slot); w.str(name);
    return (await this.call(CMD.RENAME_PRESET, w.bytes())).u8();
  }
  // Scene replies are (active scene, present mask, aux): aux is the
  // requested scene for setScene, the created scene for addScene (the
  // Box refuses with FAILED once S5 exists), and the deleted scene for
  // deleteScene, which deletes the active scene like the Box UI.
  async setScene(no) {
    const w = new Writer(); w.u32(no);
    const r = await this.call(CMD.SET_SCENE, w.bytes());
    return { scene: r.u8(), presentMask: r.u8(), requested: r.u8() };
  }
  async addScene() {
    const r = await this.call(CMD.ADD_SCENE);
    return { scene: r.u8(), presentMask: r.u8(), created: r.u8() };
  }
  async deleteScene() {
    const r = await this.call(CMD.DELETE_SCENE);
    return { scene: r.u8(), presentMask: r.u8(), deleted: r.u8() };
  }
  async setBypass(on) {
    const w = new Writer(); w.u32(on ? 1 : 0);
    return !!(await this.call(CMD.SET_BYPASS, w.bytes())).u8();
  }
  async getSettings() {
    const r = await this.call(CMD.GET_SETTINGS);
    const bands = [];
    const out = { volume: r.i32(), inputGain: r.i32(), loopback: !!r.u8(), btEnabled: !!r.u8(),
      btVolume: r.i32(), usbVolume: r.i32(), midiChannel: r.i32(), usbSplit: !!r.u8(),
      eqEnabled: !!r.u8(), eqLevel: r.i32(), eqBands: bands };
    for (let i = 0; i < 5; i++) bands.push(r.i32());
    return out;
  }
  async setSetting(id, value) {
    const w = new Writer(); w.u32(id); w.i32(value);
    return (await this.call(CMD.SET_SETTING, w.bytes())).i32();
  }
  async setEq(enabled, level, bands, persist) {
    const w = new Writer(); w.u32(enabled ? 1 : 0); w.i32(level);
    for (const b of bands) w.i32(b);
    w.u32(persist ? 1 : 0);
    await this.call(CMD.SET_EQ, w.bytes());
  }
  // ---- Manager commands (saved effect IDs + whole-store transfer) ----
  async getCatalog() {
    const rows = [];
    let total0 = -1;
    for (let start = 0; ; ) {
      const w = new Writer(); w.u32(start); w.u32(CATALOG_PAGE);
      const r = await this.call(CMD.GET_USER_CATALOG, w.bytes());
      const st = r.u32(), total = r.u32();
      if (st !== start) throw new Error("catalog page mismatch");
      if (total0 < 0) total0 = total;
      else if (total !== total0) throw new Error("saved-ID list changed while reading");
      let got = 0;
      while (r.at < r.b.length) { rows.push({ name: r.str(), id: r.str() }); got++; }
      start += got;
      if (start >= total0) return rows;
      if (!got) throw new Error("short saved-ID page from the box");
    }
  }
  async addCatalog(name, id) {
    const w = new Writer(); w.str(name); w.str(id);
    return (await this.call(CMD.ADD_USER_CATALOG, w.bytes())).u8();
  }
  async delCatalog(idx) {
    const w = new Writer(); w.u32(idx);
    return (await this.call(CMD.DEL_USER_CATALOG, w.bytes())).u8();
  }
  async getCustomMidi() {
    const rows = [];
    let total0 = -1;
    for (let start = 0; ; ) {
      const w = new Writer(); w.u32(start); w.u32(MIDI_MAP_PAGE);
      const r = await this.call(CMD.GET_MIDI_MAP, w.bytes());
      const st = r.u32(), total = r.u32();
      if (st !== start) throw new Error("custom MIDI page mismatch");
      if (total0 < 0) total0 = total;
      else if (total !== total0) throw new Error("custom MIDI list changed while reading");
      let got = 0;
      while (r.at < r.b.length) {
        rows.push({ cc: r.u8(), mode: r.u8(), preset: r.u8(), paramIndex: r.u32(),
          kind: r.u8(), engine: r.u8(), effectLabel: r.str(), paramName: r.str() });
        got++;
      }
      start += got;
      if (start >= total0) return rows;
      if (!got) throw new Error("short custom MIDI page from the box");
    }
  }
  async addCustomMidi(cc, mode, preset, fxIdx, paramIdx) {
    const w = new Writer();
    w.u32(cc); w.u32(mode); w.u32(preset); w.u32(fxIdx); w.u32(paramIdx);
    return (await this.call(CMD.ADD_MIDI_MAP, w.bytes())).u8();
  }
  async delCustomMidi(idx) {
    const w = new Writer(); w.u32(idx);
    return (await this.call(CMD.DEL_MIDI_MAP, w.bytes())).u8();
  }
  async getStorePage(off, count) {
    const w = new Writer(); w.u32(off); w.u32(count);
    const r = await this.call(CMD.GET_STORE_PAGE, w.bytes());
    const o = r.u32(), total = r.u32(), n = r.u8();
    const hex = new TextDecoder().decode(r.b.subarray(r.at, r.at + 2 * n));
    const bytes = hexToBytes(hex);
    if (o !== off || bytes.length !== n) throw new Error("store page mismatch");
    return { off: o, total, bytes };
  }
  async setStorePage(off, bytes) {
    const w = new Writer(); w.u32(off); w.u8(bytes.length);
    w.b.push(...new TextEncoder().encode(bytesToHex(bytes)));
    await this.call(CMD.SET_STORE_PAGE, w.bytes());
  }
  async reloadStore() { await this.call(CMD.RELOAD_STORE); }
}
