// RBOX95 controller state: device snapshots, display conversion and the
// action layer shared by the controller interfaces.
//
// Factory effects (kind 1) are reported by the Box normalized (min 0,
// max 1, no unit, step 0.01, no flags); the device screen converts the
// percent to display units with per-engine formulas (build_editor_rows in
// src/chain.c). Mirror those formulas here so a controller shows exactly
// what the Box shows, and convert back when sending.
import { FLAG, SET, ST, Rbox95Client } from './rbox95-protocol.js';

export const ENGINE_BANK = { 3: 0, 4: 1, 5: 2 }; // Resona/NAM/Cab factory engine -> model bank
export const SLIDER = 1000;

export const isLog = p => !!(p.flags & FLAG.LOG) && p.min > 0;

export function snapVal(p, v) {
  v = Math.max(p.min, Math.min(p.max, v));
  if (p.step > 0) v = p.min + Math.round((v - p.min) / p.step) * p.step;
  return Math.max(p.min, Math.min(p.max, Number(v.toFixed(6))));
}

export function toPos(p, v) {
  return p.max <= p.min ? 0
    : Math.round(Math.max(0, Math.min(1, isLog(p)
      ? Math.log(Math.max(v, p.min) / p.min) / Math.log(p.max / p.min)
      : (v - p.min) / (p.max - p.min))) * SLIDER);
}

export function fromPos(p, pos) {
  const t = pos / SLIDER;
  return snapVal(p, isLog(p) ? p.min * Math.pow(p.max / p.min, t)
    : p.min + t * (p.max - p.min));
}

// CAB cut frequencies as the device formats them: tenths below 100 Hz
// (low cut only), whole Hz, and kHz with one decimal from 10 kHz.
export function fmtCabHz(p, v) {
  const hz = Math.round(v);
  if (p.cabHz === 0 && v < 100) {
    const t = Math.round(v * 10);
    return t % 10 === 0 ? `${t / 10} HZ` : `${Math.trunc(t / 10)}.${Math.abs(t % 10)} HZ`;
  }
  if (hz >= 10000) {
    const tk = Math.trunc((hz + 50) / 100);
    return tk % 10 === 0 ? `${tk / 10} KHZ` : `${Math.trunc(tk / 10)}.${Math.abs(tk % 10)} KHZ`;
  }
  return `${hz} HZ`;
}

export const decimals = p => {
  if (typeof p.dec === "number") return p.dec;
  const s = p.step > 0 ? p.step : (p.max - p.min) / 100;
  return s >= 1 ? 0 : s >= 0.1 ? 1 : 2;
};

export const fmtVal = (p, v) => {
  if (p.invalid) return String(v); // unusable pack metadata: show raw
  if (p.cabHz !== undefined) return fmtCabHz(p, v);
  return (p.flags & FLAG.TOGGLE)
    ? (v >= (p.min + p.max) / 2 ? "On" : "Off")
    : Number(v).toFixed(decimals(p)).replace(/^-0(\.0+)?$/, "0");
};

export const fmtParam = (p, v) => `${fmtVal(p, v)}${p.unit ? " " + p.unit : ""}`;

const pctOf = norm => Math.max(0, Math.min(100, Math.round(norm * 100)));

function factorySpec(engine, variant, i, orig) {
  const S = (min, max, step, unit, extra) => Object.assign({ min, max, step, unit, flags: 0 }, extra);
  switch (engine) {
    case 1: // GATE
      if (variant === 1) return i === 0 ? S(-6, 6, 0.12, "dB") : i === 1 ? S(20, 300, 2.8, "ms") : null;
      return i === 0 ? S(-100, 0, 1, "dB") : i === 1 ? S(5, 100, 0.95, "ms", { dec: 0 }) : null;
    case 2: // COMP
      return [
        S(-60, 0, 0.6, "dB"), S(1, 20, 0.19, ":1"), S(0, 24, 0.24, "dB"),
        S(0, 200, 2, "ms"), S(0, 1000, 10, "ms"), S(-24, 24, 0.48, "dB"),
      ][i] || null;
    case 3: // RESONA amp: unit/name decide, as on the device
      if (orig.unit === "dB") return S(-10, 10, 0.2, "dB");
      if (orig.name === "LEVEL") return S(0, 100, 1, "");
      return S(0, 10, 0.1, "");
    case 4: // NAM
      return i === 0 ? S(-10, 10, 0.2, "dB") : S(0, 10, 0.1, "");
    case 5: // CAB
      if (i === 0) return S(20, 500, 1, "", { flags: FLAG.LOG, cabHz: 0 });
      if (i === 1) return S(2000, 20000, 10, "", { flags: FLAG.LOG, cabHz: 1 });
      if (i === 2) return S(-12, 12, 0.5, "dB");
      return null;
    default:
      return null;
  }
}

export function factoryFromNorm(engine, variant, i, norm, origUnit, origName) {
  const p = pctOf(norm);
  switch (engine) {
    case 1:
      if (variant === 1) return i === 0 ? (-60 + Math.trunc(p * 120 / 100)) / 10 : 20 + Math.trunc(p * 280 / 100);
      return i === 0 ? -100 + p : 5 + Math.trunc(p * 95 / 100);
    case 2:
      switch (i) {
        case 0: return (-600 + p * 6) / 10;
        case 1: return (10 + Math.trunc(p * 190 / 100)) / 10;
        case 2: return Math.trunc(p * 240 / 100) / 10;
        case 3: return p * 2;
        case 4: return p * 10;
        case 5: return (-240 + Math.trunc(p * 48 / 10)) / 10;
        default: return norm;
      }
    case 3:
      if (origUnit === "dB") return (p - 50) * 0.2;
      if (origName === "LEVEL") return p;
      return p / 10;
    case 4:
      return i === 0 ? (p - 50) * 0.2 : p / 10;
    case 5: {
      const n = Math.max(0, Math.min(1, norm));
      if (i === 0) return 20 * Math.pow(500 / 20, p / 100);
      if (i === 1) return 2000 * Math.pow(20000 / 2000, p / 100);
      if (i === 2) return (Math.floor(n * 240 + 0.5) - 120) / 10;
      return norm;
    }
    default:
      return norm;
  }
}

export function toDisplayParams(fx, rows) {
  if (!rows) return rows;
  if (!fx || fx.kind !== 1) {
    // RPK pack: trust its self-described metadata as-is; only a
    // structurally unusable range falls back to raw display.
    rows.forEach((row, i) => {
      const bad = !Number.isFinite(row.min) || !Number.isFinite(row.max)
        || !Number.isFinite(row.value) || row.max <= row.min
        || !Number.isFinite(row.step) || row.step < 0;
      if (bad) rows[i] = Object.assign({}, row, { invalid: true });
    });
    return rows;
  }
  rows.forEach((row, i) => {
    const normalized = row.min === 0 && row.max === 1 && row.step > 0 && row.step < 0.03
      && !(row.flags & (FLAG.TOGGLE | FLAG.CHOICE));
    if (!normalized) return;
    const spec = factorySpec(fx.engine, fx.variant, i, row);
    if (!spec) return;
    rows[i] = Object.assign({}, row, {
      wxNorm: true, wxEngine: fx.engine, wxVariant: fx.variant,
      wxUnit: row.unit, wxName: row.name,
      unit: spec.unit, min: spec.min, max: spec.max, step: spec.step,
      flags: spec.flags, dec: spec.dec, cabHz: spec.cabHz,
      def: factoryFromNorm(fx.engine, fx.variant, i, row.def, row.unit, row.name),
      value: factoryFromNorm(fx.engine, fx.variant, i, row.value, row.unit, row.name),
    });
  });
  return rows;
}

// Display name for a preset slot, mirroring preset_name_for on the Box:
// preset 1 shows the RBOX placeholder while it is empty or unnamed (an
// auto-stamped "PATCH 1" counts as unnamed); other slots show their stored
// name, or "" (the dropdown then shows just "PRESET n").
export function presetDisplayName(i, s) {
  if (s.used && s.name && !(i === 0 && s.name === "PATCH 1")) return s.name;
  return i === 0 ? "RBOX" : "";
}

export function scenePresent(chain, no) {
  if (!chain) return no === 1;
  return no === 1 || ((chain.presentMask || 0) & (1 << (no - 2))) !== 0;
}

export class Rbox95State extends EventTarget {
  connected = false;
  transport = null;
  hello = null;
  chain = null;
  fxParams = new Map();
  models = new Map();
  packs = [];
  presets = null;
  settings = null;
  selectedFx = 0;
  cpu = null;
  busy = false;
  _pendingParams = new Map();
  _draining = false;
  _cpuTimer = null;

  constructor({ onStatus } = {}) {
    super();
    this._onStatus = onStatus || (() => {});
    this.client = null;
  }

  // A new client per connection: disconnect() closes the old one, so
  // pending requests reject instead of timing out.
  setTransport(transport) {
    this.transport = transport;
    this.client = new Rbox95Client(bytes => transport.send(bytes));
    this.connected = true;
    this.emitChange();
  }

  emitChange() { this.dispatchEvent(new Event('change')); }

  status(msg, isError = false) { this._onStatus(msg, isError); }

  // Every reply is matched to its request by the client; nothing here is
  // unsolicited, so incoming bytes only feed the client.
  receive(bytes) { this.client?.handleMessage(bytes); }

  async refresh() {
    if (!this.connected) return;
    if (!this.hello) this.hello = await this.client.hello();
    const chain = await this.client.getChain();
    const params = new Map();
    for (let i = 0; i < chain.fx.length; i++) {
      const x = chain.fx[i];
      params.set(i, toDisplayParams(x, await this.client.getFxParams(i)));
      const bank = x.kind === 1 ? ENGINE_BANK[x.engine] : undefined;
      if (bank != null && !this.models.has(bank)) this.models.set(bank, await this.client.getModels(bank));
    }
    this.chain = chain;
    this.fxParams = params;
    this.packs = await this.client.getPacks();
    this.presets = await this.client.getPresets();
    if (this.selectedFx >= chain.fx.length) this.selectedFx = Math.max(0, chain.fx.length - 1);
    this.emitChange();
  }

  async refreshPresets() {
    if (!this.connected) return;
    this.presets = await this.client.getPresets();
    this.emitChange();
  }

  async refreshSettings() {
    if (!this.connected) return null;
    this.settings = await this.client.getSettings();
    this.emitChange();
    return this.settings;
  }

  selectFx(i) { this.selectedFx = i; this.emitChange(); }

  disconnect() {
    clearTimeout(this._cpuTimer);
    this._cpuTimer = null;
    this._pendingParams.clear();
    this.client?.close();
    this.client = null;
    this.connected = false;
    this.transport = null;
    this.hello = null;
    this.settings = null;
    this.cpu = null;
    this.emitChange();
  }

  _scheduleCpuRead() {
    clearTimeout(this._cpuTimer);
    this._cpuTimer = setTimeout(() => { this.readCpu().catch(() => undefined); }, 1500);
  }

  async readCpu() {
    if (!this.connected) return null;
    this.cpu = await this.client.getCpu();
    this.emitChange();
    return this.cpu;
  }

  async setBypass(on) {
    try {
      const applied = await this.client.setBypass(on);
      if (this.chain) this.chain.bypass = applied;
      this.emitChange();
    } catch (e) { this.status(e.message || String(e), true); }
  }

  async setVolume(v) {
    if (this.chain) { this.chain.volume = v; this.emitChange(); }
    try {
      const applied = await this.client.setSetting(SET.VOLUME, v);
      if (this.chain) { this.chain.volume = applied; this.emitChange(); }
    } catch (e) { this.status(e.message || String(e), true); }
  }

  async setEnabled(idx, on) {
    try {
      const applied = await this.client.setEnabled(idx, on);
      if (this.chain?.fx[idx]) this.chain.fx[idx].enabled = applied;
      this.emitChange();
    } catch (e) { this.status(e.message || String(e), true); }
  }

  async addPack(pack, pos) {
    try {
      await this.client.addPack(pack, pos);
      this.status('Effect added.');
      await this.refresh();
      this._scheduleCpuRead();
    } catch (e) {
      this.status(e.message || String(e), true);
      await this.refresh().catch(() => undefined);
    }
  }

  async removeFx(idx) {
    try {
      await this.client.removeFx(idx);
      this.status('Effect removed.');
      await this.refresh();
      this._scheduleCpuRead();
    } catch (e) {
      this.status(e.message || String(e), true);
      await this.refresh().catch(() => undefined);
    }
  }

  async moveFx(from, to) {
    try { await this.client.moveFx(from, to); await this.refresh(); }
    catch (e) { this.status(e.message || String(e), true); }
  }

  async setModel(idx, pos) {
    try { await this.client.setModel(idx, pos); await this.refresh(); }
    catch (e) { this.status(e.message || String(e), true); await this.refresh().catch(() => undefined); }
  }

  async setVariant(idx, variant) {
    try { await this.client.setVariant(idx, variant); await this.refresh(); }
    catch (e) { this.status(e.message || String(e), true); await this.refresh().catch(() => undefined); }
  }

  async loadPreset(slot) {
    try {
      await this.client.loadPreset(slot);
      this.cpu = null; // the device resets its recorded CPU state on preset load
      await this.refresh();
    }
    catch (e) { this.status(e.message || String(e), true); await this.refresh().catch(() => undefined); }
  }

  async savePreset(slot, force = false) {
    try {
      await this.client.savePreset(slot, force);
      this.status('Saved.');
      await this.refresh();
    } catch (e) {
      if (e.status === ST.CONFIRM) {
        this.dispatchEvent(new CustomEvent('confirm-save', { detail: { slot } }));
        return;
      }
      this.status(e.message || String(e), true);
    }
  }

  async renamePreset(slot, name) {
    try { await this.client.renamePreset(slot, name); await this.refreshPresets(); }
    catch (e) { this.status(e.message || String(e), true); }
  }

  async setScene(no) {
    try { await this.client.setScene(no); await this.refresh(); }
    catch (e) { this.status(e.message || String(e), true); }
  }

  async addScene() {
    try { await this.client.addScene(); await this.refresh(); }
    catch (e) { this.status(e.message || String(e), true); }
  }

  async deleteScene() {
    try { await this.client.deleteScene(); await this.refresh(); }
    catch (e) { this.status(e.message || String(e), true); }
  }

  async setSetting(id, value) {
    try {
      await this.client.setSetting(id, value);
      await this.refreshSettings();
    } catch (e) { this.status(e.message || String(e), true); }
  }

  async setEq(enabled, level, bands, persist) {
    try {
      await this.client.setEq(enabled, level, bands, persist);
      if (this.settings) {
        this.settings.eqEnabled = enabled;
        this.settings.eqLevel = level;
        this.settings.eqBands = [...bands];
        this.emitChange();
      }
    } catch (e) { this.status(e.message || String(e), true); }
  }

  // Coalesced parameter writes: one request in flight, latest value wins.
  setParam(idx, pidx, value) {
    const row = this.fxParams.get(idx)?.[pidx];
    if (!row || row.invalid) return;
    row.value = value;
    this._pendingParams.set(`${idx}:${pidx}`, { idx, pidx, value });
    this._drainParams();
  }

  resetParam(idx, pidx) {
    const row = this.fxParams.get(idx)?.[pidx];
    if (!row) return;
    this.setParam(idx, pidx, snapVal(row, row.def));
  }

  async _drainParams() {
    if (this._draining) return;
    this._draining = true;
    try {
      while (this._pendingParams.size) {
        const [key, it] = this._pendingParams.entries().next().value;
        this._pendingParams.delete(key);
        try {
          const before = this.fxParams.get(it.idx)?.[it.pidx];
          // Normalized wire values (factory effects) go back in that domain
          // (log-inverse for CAB cuts); the reply is converted for display.
          const sendValue = before?.wxNorm
            ? (isLog(before)
              ? Math.log(Math.max(it.value, before.min) / before.min) / Math.log(before.max / before.min)
              : (it.value - before.min) / (before.max - before.min))
            : it.value;
          const applied = await this.client.setParam(it.idx, it.pidx, sendValue);
          const row = this.fxParams.get(it.idx)?.[it.pidx];
          if (row && !this._pendingParams.has(key)) {
            row.value = row.wxNorm
              ? factoryFromNorm(row.wxEngine, row.wxVariant, it.pidx, applied, row.wxUnit, row.wxName)
              : applied;
            this.dispatchEvent(new CustomEvent('param', { detail: { idx: it.idx, pidx: it.pidx } }));
          }
        } catch (e) {
          this.status(e.message || String(e), true);
        }
      }
    } finally { this._draining = false; }
  }
}
