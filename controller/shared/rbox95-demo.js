// DemoBox: an in-memory RBOX95 for ?demo=1, so the mobile controller can be
// used and verified without hardware. Mirrors the payload layouts in
// wx_handle (and the FakeBox in editor/index.html); state is plain JS.
import { HEAD, CMD, ST, FLAG, SET, Writer, Reader, concat } from './rbox95-protocol.js';

const FP = (name, unit, min, max, def, step = 0, flags = 0) => ({ name, unit, min, max, def, step, flags });
const FACTORY_PARAMS = {
  1: v => v ? [FP("Sensitivity", "dB", -60, 60, -40, 1), FP("Release", "ms", 20, 300, 80, 1)]
           : [FP("Threshold", "dB", -100, 0, -60, 1), FP("Release", "ms", 5, 100, 30, 1)],
  2: () => [FP("Threshold", "dB", -60, 0, -24, 0.6), FP("Ratio", ":1", 1, 20, 4, 0.19),
           FP("Knee", "dB", 0, 24, 12, 0.24), FP("Attack", "ms", 0, 200, 10, 2),
           FP("Release", "ms", 0, 1000, 120, 10), FP("Makeup", "dB", -24, 24, 0, 0.48)],
  3: () => [FP("Gain", "", 0, 10, 5, 0.1), FP("Bass", "", 0, 10, 5, 0.1), FP("Mid", "", 0, 10, 5, 0.1),
           FP("Treble", "", 0, 10, 5, 0.1), FP("Presence", "", 0, 10, 5, 0.1),
           FP("Bright", "", 0, 1, 0, 1, FLAG.TOGGLE), FP("Level", "dB", -12, 12, 0, 0.5)],
  4: () => [FP("Level", "dB", -10, 10, 0, 0.2), FP("Bass", "", 0, 10, 5, 0.1),
           FP("Mid", "", 0, 10, 5, 0.1), FP("Treble", "", 0, 10, 5, 0.1)],
  5: () => [FP("Low Cut", "Hz", 20, 500, 80, 1, FLAG.LOG), FP("High Cut", "Hz", 2000, 20000, 9000, 10, FLAG.LOG),
           FP("Level", "dB", -12, 12, 0, 0.5)],
};
const ENGINE_TITLES = { 1: "GATE", 2: "COMP", 3: "RESONA", 4: "NAM", 5: "CAB" };
const PACK_PARAMS = [
  [FP("Time", "ms", 0, 2000, 350, 1), FP("Feedback", "%", 0, 80, 35, 1), FP("Mix", "%", 0, 100, 40, 1)],
  [FP("Decay", "s", 0.2, 8, 2, 0.1), FP("Tone", "Hz", 800, 9000, 3500, 10, FLAG.LOG), FP("Mix", "%", 0, 100, 30, 1)],
  [FP("Amount", "%", 0, 100, 50, 1), FP("Rate", "Hz", 0.1, 12, 5, 0.1)],
];
const FAKE_MODELS = [
  ["Glass Drive", "Clean Sky", "British 800", "Blues Combo", "Plexi 68", "Rect Hi", "Jazz 120", "Tweed Lux"],
  ["JCM Edge", "5150 Ch3", "Dumble OD", "AC Top Booster", "Recto Mod"],
  ["4x12 V30 57", "2x12 Blue", "1x12 Jensen", "4x12 G12M", "2x10 Tweed", "OD 4x12 121"],
];
const FAKE_PACKS = [
  { state: 0, label: "digital delay" }, { state: 0, label: "spring reverb" },
  { state: 4, label: "spring reverb" },
  { state: 0, label: "velvet comb" }, { state: 0, label: "reverb2" },
  { state: 0, label: "JClones_DaTube" }, { state: 0, label: "JClones_DuTape" },
  { state: 0, label: "JClones_LMC1" }, { state: 0, label: "JClones_RS124" },
  { state: 0, label: "JClones_TapeHead" }, { state: 0, label: "JClones_TubeDriver" },
  { state: 0, label: "sdk allpass" }, { state: 0, label: "sdk chorus" },
  { state: 0, label: "sdk clip" }, { state: 0, label: "sdk comb" },
  { state: 0, label: "sdk compressor" }, { state: 0, label: "sdk crush" },
  { state: 0, label: "sdk delay" }, { state: 0, label: "sdk delayline" },
  { state: 0, label: "sdk drive" }, { state: 0, label: "sdk eq" },
  { state: 0, label: "sdk filter" }, { state: 0, label: "sdk flanger" },
  { state: 0, label: "sdk fold" }, { state: 0, label: "sdk gain" },
  { state: 0, label: "sdk gate" }, { state: 0, label: "sdk mixer" },
  { state: 0, label: "sdk multiply" }, { state: 0, label: "sdk onepole" },
  { state: 0, label: "sdk phase" }, { state: 0, label: "sdk phaser" },
  { state: 0, label: "sdk polezero" }, { state: 0, label: "sdk rectify" },
  { state: 0, label: "sdk reverb" }, { state: 0, label: "sdk room" },
  { state: 0, label: "sdk tremolo" }, { state: 0, label: "sdk unitdelay" },
  { state: 1, label: "mystery rpk" },
];
// Demo-only fast-RAM model, roughly the device's: NAM and the reverbs are
// the big fast-RAM users. The budget/costs only exist so ?demo=1 can show
// the same NO MEMORY alert as the real Box.
const FAKE_FAST_BUDGET = 300000;
const FAKE_FAST_COST = { NAM: 120000, RESONA: 90000, CAB: 20000, COMP: 10000,
  GATE: 10000, "SPRING REVERB": 66000, "SDK REVERB": 46000 };
function fakeFactoryFx(engine) {
  const params = FACTORY_PARAMS[engine](0);
  return { kind: 1, engine, variant: 0, enabled: true, missing: false, fault: false,
    modelPos: engine >= 3 ? 0 : -1, title: ENGINE_TITLES[engine], params,
    values: params.map(p => p.def) };
}

export class DemoBox {
  constructor(onMessage) {
    this.onMessage = onMessage;
    this.fx = [];
    this.bypass = false;
    this.dirty = false;
    this.volume = 70;
    this.settings = { inputGain: 0, loopback: false, btEnabled: true, btVolume: 80,
      usbVolume: 90, midiChannel: 0, usbSplit: true };
    this.eq = { enabled: true, level: 0, bands: [0, 0, 2, 4, 2] };
    this.slot = 0;
    this.presets = [0, 1, 2, 3].map(i => ({ used: i === 0, name: i === 0 ? "GLASS DRIVE" : "", snap: null }));
    this.presets[0].snap = JSON.stringify({ fx: [1, 2, 3, 4, 5].map(fakeFactoryFx), bypass: false });
    // Start on preset 0's chain, like a Box that just booted into it.
    this.restore(this.presets[0].snap);
    this.slot = 0;
    this.scene = 1;
    this.scenePresent = [false, false, false, false]; // S2..S5
    this.sceneData = {}; // scene no -> {enabled:[], values:[[...]]}
    this.baseData = null; // S1's logical values, captured on save/load
    this.tablesDirty = false; // scene tables diverge from the stored preset
    this.userCatalog = []; // saved effect IDs (Manager section)
    this.customMidi = []; // custom MIDI controls (Manager section)
    this.resolvedPacks = new Set(); // lower-case labels taught an ID via the Manager
    this.demoStore = new Uint8Array(4096);
    for (let i = 0; i < this.demoStore.length; i++) this.demoStore[i] = i & 0xff;
    // Device-recorded CPU state (GET_CPU reads this; never polls live).
    this.lastCpu = -1;
    this.cpuMax = false;
    this._cpuTimer = null;
  }
  get transport() { return 'demo'; }
  async send(bytes) {
    const reply = this.handle(bytes);
    if (reply) queueMicrotask(() => this.onMessage(reply));
  }
  close() { if (this._cpuTimer) clearTimeout(this._cpuTimer); }
  // Live demo CPU % from the fake costs (budget = 100%); a faulted
  // (bypassed) effect draws no CPU, like the real guard.
  cpuPctNow() {
    const used = this.fx.reduce((s, x) => s + (x.fault ? 0 : (FAKE_FAST_COST[x.title] ?? 12000)), 0);
    return Math.min(999, Math.round(used / (FAKE_FAST_BUDGET / 100)));
  }
  // Emulate the on-device recording: 1s after a successful add/remove,
  // record the CPU; adds also set cpuMax on a >10-point drop vs before.
  scheduleCpuRecord(beforeCpu) {
    if (this._cpuTimer) clearTimeout(this._cpuTimer);
    this._cpuTimer = setTimeout(() => {
      const after = this.cpuPctNow();
      this.cpuMax = beforeCpu !== null && beforeCpu - after > 10;
      this.lastCpu = after;
    }, 1000);
  }
  // Add catalog: the five factory engines first (state 3 = already in chain),
  // then the installed packs. Mirrors g_packs in chain.c.
  catalog() {
    return [1, 2, 3, 4, 5].map(engine => ({
      state: this.fx.some(x => x.kind === 1 && x.engine === engine) ? 3 : 0,
      label: ENGINE_TITLES[engine] }))
      .concat(FAKE_PACKS.map(p => p.state === 1 && this.resolvedPacks.has(p.label.toLowerCase())
        ? { ...p, state: 0 } : p));
  }
  snapshot() {
    return JSON.stringify({ fx: this.fx, bypass: this.bypass, scene: this.scene,
      scenePresent: this.scenePresent, sceneData: this.sceneData, baseData: this.baseData });
  }
  restore(s) {
    const o = JSON.parse(s);
    this.fx = o.fx; this.bypass = o.bypass;
    this.scenePresent = (o.scenePresent || []).slice(0, 4);
    while (this.scenePresent.length < 4) this.scenePresent.push(false);
    this.sceneData = o.sceneData || {};
    this.baseData = o.baseData || null;
    this.scene = 1; // loading a preset activates S1
    this.tablesDirty = false;
    if (this.baseData) this.restoreValues(1);
    else this.baseData = this.captureValues();
  }
  sceneMask() {
    let m = 0;
    this.scenePresent.forEach((p, i) => { if (p) m |= 1 << i; });
    return m;
  }
  anyScenes() { return this.scenePresent.some(Boolean); }
  captureValues() {
    return { enabled: this.fx.map(x => x.enabled), values: this.fx.map(x => [...x.values]) };
  }
  captureScene(no) {
    if (no === 1) this.baseData = this.captureValues();
    else this.sceneData[no] = this.captureValues();
  }
  restoreValues(no) {
    const d = no === 1 ? this.baseData : this.sceneData[no];
    if (!d) return;
    this.fx.forEach((x, i) => {
      if (d.enabled && d.enabled[i] != null) x.enabled = d.enabled[i];
      if (d.values && d.values[i]) x.values = [...d.values[i]];
    });
  }
  // While any optional scene exists the chain structure is locked.
  scenesLocked() { return this.anyScenes(); }
  reply(cmd, seq, status, writer) {
    return concat(HEAD, [cmd | 0x40, seq & 0x7f, status], writer ? writer.bytes() : [], [0xf7]);
  }
  fxHeader(w, x) {
    w.u8(x.kind); w.u8(x.engine); w.u8(x.variant); w.u8(x.enabled ? 1 : 0);
    w.u8(x.missing ? 1 : 0); w.u8(x.fault ? 1 : 0); w.i32(x.modelPos);
    w.u8(x.params.length); w.str(x.title);
  }
  handle(bytes) {
    const m = bytes instanceof Uint8Array ? bytes : Uint8Array.from(bytes);
    if (m.length < 7 || m[0] !== 0xf0 || m[1] !== 0x7d || m[2] !== 0x42 || m[3] !== 0x33 || m[m.length - 1] !== 0xf7) return null;
    const cmd = m[4], seq = m[5];
    if (cmd >= 0x40) return null;
    const r = new Reader(m.subarray(6, m.length - 1));
    const w = new Writer();
    try {
      switch (cmd) {
        case CMD.HELLO:
          w.u32(1); w.str("org.tonio.rbox95"); w.str("0.2.121-demo"); w.str("RBOX95");
          return this.reply(cmd, seq, ST.OK, w);
        case CMD.GET_CHAIN:
          w.u8(this.fx.length); w.u8(this.bypass ? 1 : 0); w.u8(this.slot);
          w.u8(this.dirty ? 1 : 0); w.u8(this.volume);
          for (const x of this.fx) this.fxHeader(w, x);
          w.u8(this.scene); w.u8(this.sceneMask());
          return this.reply(cmd, seq, ST.OK, w);
        case CMD.GET_CPU: {
          w.i32(this.lastCpu);
          w.u8(this.cpuMax ? 1 : 0);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.GET_FX_PARAMS: {
          const idx = r.u32(), start = r.u32(), count = Math.min(r.u32(), 6);
          const x = this.fx[idx];
          if (!x) return this.reply(cmd, seq, ST.ARG, null);
          w.u8(idx); w.u32(start); w.u32(x.params.length);
          for (let i = start; i < Math.min(x.params.length, start + count); i++) {
            const p = x.params[i];
            w.str(p.name); w.str(p.unit); w.f32(p.min); w.f32(p.max); w.f32(p.def);
            w.f32(p.step); w.u32(p.flags); w.f32(x.values[i]);
          }
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.SET_PARAM: {
          const idx = r.u32(), pidx = r.u32(), v = r.f32();
          const x = this.fx[idx], p = x && x.params[pidx];
          if (!p || !Number.isFinite(v)) return this.reply(cmd, seq, ST.ARG, null);
          let val = Math.max(p.min, Math.min(p.max, v));
          if (p.step > 0) val = p.min + Math.round((val - p.min) / p.step) * p.step;
          x.values[pidx] = Math.max(p.min, Math.min(p.max, Number(val.toFixed(6))));
          this.dirty = true;
          w.f32(x.values[pidx]);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.SET_ENABLED: {
          const idx = r.u32(), on = r.u32() !== 0;
          const x = this.fx[idx];
          if (!x) return this.reply(cmd, seq, ST.ARG, null);
          x.enabled = on; this.dirty = true;
          w.u8(on ? 1 : 0);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.SET_MODEL: {
          const idx = r.u32(), pos = r.i32();
          const x = this.fx[idx];
          const bank = x && x.engine >= 3 ? x.engine - 3 : -1;
          if (this.scenesLocked()) return this.reply(cmd, seq, ST.FAILED, null);
          if (!x || bank < 0 || pos < -1 || pos >= FAKE_MODELS[bank].length) return this.reply(cmd, seq, ST.ARG, null);
          x.modelPos = pos; this.dirty = true;
          w.i32(pos);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.GET_MODELS: {
          const bank = r.u32(), start = r.u32(), count = Math.min(r.u32(), 12);
          if (bank > 2) return this.reply(cmd, seq, ST.ARG, null);
          w.u32(bank); w.u32(start); w.u32(FAKE_MODELS[bank].length);
          for (let i = start; i < Math.min(FAKE_MODELS[bank].length, start + count); i++) {
            w.str(FAKE_MODELS[bank][i]); w.u32(1000 + bank * 100 + i);
          }
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.SET_VARIANT: {
          const idx = r.u32(), variant = r.u32();
          const x = this.fx[idx];
          if (this.scenesLocked()) return this.reply(cmd, seq, ST.FAILED, null);
          if (!x || x.engine !== 1 || variant > 1) return this.reply(cmd, seq, ST.ARG, null);
          const old = x.values;
          x.variant = variant;
          x.params = FACTORY_PARAMS[1](variant);
          x.values = x.params.map((p, i) => old[i] == null ? p.def
            : Math.max(p.min, Math.min(p.max, old[i])));
          this.dirty = true;
          w.u8(variant);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.GET_PACKS: {
          const start = r.u32(), count = Math.min(r.u32(), 16);
          const cat = this.catalog();
          w.u32(start); w.u32(cat.length);
          for (let i = start; i < Math.min(cat.length, start + count); i++) {
            w.u8(cat[i].state); w.str(cat[i].label);
          }
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.ADD_PACK: {
          const pack = r.u32(), pos = r.u32();
          const pk = this.catalog()[pack];
          if (this.scenesLocked()) return this.reply(cmd, seq, ST.FAILED, null);
          if (pk && pk.state === 4) { w.u8(this.fx.length); return this.reply(cmd, seq, ST.OLD, w); }
          if (!pk || pk.state !== 0) return this.reply(cmd, seq, ST.FAILED, null);
          // Mirror the Box refusals (status + count payload): chain full at
          // CG_MAX_FX=8, then fast-RAM budget.
          if (this.fx.length >= 8) { w.u8(this.fx.length); return this.reply(cmd, seq, ST.FULL, w); }
          const title = pack < 5 ? ENGINE_TITLES[pack + 1] : pk.label.toUpperCase();
          const used = this.fx.reduce((s, x) => s + (FAKE_FAST_COST[x.title] ?? 12000), 0);
          if (used + (FAKE_FAST_COST[title] ?? 12000) > FAKE_FAST_BUDGET) {
            w.u8(this.fx.length); return this.reply(cmd, seq, ST.NO_MEM, w);
          }
          const beforeCpu = this.cpuPctNow(); // device "before" capture
          const at = Math.min(pos, this.fx.length);
          let item;
          if (pack < 5) {
            item = fakeFactoryFx(pack + 1);
          } else {
            const params = PACK_PARAMS[(pack - 5) % PACK_PARAMS.length].map(p => ({ ...p }));
            item = { kind: 2, engine: 0, variant: 0,
              enabled: true, missing: false, fault: false, modelPos: -1,
              title: pk.label.toUpperCase(), params, values: params.map(p => p.def) };
          }
          this.fx.splice(at, 0, item);
          // Mirror the measured device timing: in a 5+ effect chain the CPU
          // guard faults NAM ~0.5s after an add commits.
          const nam = this.fx.find(x => x.kind === 1 && x.engine === 4);
          if (nam && this.fx.length >= 5 && !nam.fault) {
            setTimeout(() => { nam.fault = true; }, 600);
          }
          this.scheduleCpuRecord(beforeCpu);
          this.dirty = true;
          this.baseData = null; this.sceneData = {};
          w.u8(this.fx.length);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.REMOVE_FX: {
          const idx = r.u32();
          const x = this.fx[idx];
          if (this.scenesLocked() || !x) { w.u8(this.fx.length); return this.reply(cmd, seq, ST.FAILED, w); }
          this.fx.splice(idx, 1); this.dirty = true;
          this.scheduleCpuRecord(null); // remove: record only, clears cpuMax
          this.baseData = null; this.sceneData = {};
          w.u8(this.fx.length);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.MOVE_FX: {
          const from = r.u32(), to = r.u32();
          if (this.scenesLocked()) return this.reply(cmd, seq, ST.FAILED, null);
          if (from >= this.fx.length || to >= this.fx.length) return this.reply(cmd, seq, ST.ARG, null);
          const [x] = this.fx.splice(from, 1);
          this.fx.splice(to, 0, x);
          this.dirty = true;
          w.u8(this.fx.length);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.GET_PRESETS:
          w.u8(this.slot); w.u8(this.dirty ? 1 : 0); w.u8(4);
          for (const p of this.presets) { w.u8(p.used ? 1 : 0); w.str(p.name); }
          return this.reply(cmd, seq, ST.OK, w);
        case CMD.LOAD_PRESET: {
          const slot = r.i32();
          if (slot < 0 || slot > 3) return this.reply(cmd, seq, ST.ARG, null);
          if (this.presets[slot].used && this.presets[slot].snap) {
            this.restore(this.presets[slot].snap);
          } else {
            this.scene = 1;
            this.scenePresent = [false, false, false, false];
            this.sceneData = {};
            this.tablesDirty = false;
            this.baseData = this.captureValues();
          }
          this.slot = slot;
          this.dirty = !this.presets[slot].used;
          // Device resets its recorded CPU state on preset load.
          if (this._cpuTimer) clearTimeout(this._cpuTimer);
          this._cpuTimer = null; this.lastCpu = -1; this.cpuMax = false;
          w.u8(this.slot);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.SAVE_PRESET: {
          const slot = r.i32(), force = r.u32() !== 0;
          if (slot < 0 || slot > 3) return this.reply(cmd, seq, ST.ARG, null);
          if (slot !== this.slot) { this.slot = slot; this.dirty = true; }
          if (this.presets[slot].used && this.dirty && !force) {
            w.u8(this.slot); w.u8(1);
            return this.reply(cmd, seq, ST.CONFIRM, w);
          }
          this.captureScene(this.scene); // live values belong to the active scene
          this.presets[slot].used = true;
          // A first save leaves the name blank (mirrors slot_from_chain).
          this.presets[slot].snap = this.snapshot();
          this.dirty = false;
          this.tablesDirty = false;
          w.u8(this.slot); w.u8(0);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.RENAME_PRESET: {
          const slot = r.i32(), name = r.str();
          if (slot < 0 || slot > 3 || !this.presets[slot].used ||
              !/^[\x20-\x7e]{1,5}$/.test(name)) {
            return this.reply(cmd, seq, ST.ARG, null);
          }
          this.presets[slot].name = name;
          w.u8(slot);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.SET_SCENE: {
          const no = r.u32();
          if (no < 1 || no > 5 || (no > 1 && !this.scenePresent[no - 2])) {
            return this.reply(cmd, seq, ST.ARG, null);
          }
          this.restoreValues(no);
          this.scene = no;
          this.dirty = this.tablesDirty || !this.presets[this.slot].used;
          w.u8(this.scene); w.u8(this.sceneMask()); w.u8(no);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.ADD_SCENE: {
          let next = 2;
          this.scenePresent.forEach((p, i) => { if (p) next = i + 3; });
          if (next > 5) {
            w.u8(this.scene); w.u8(this.sceneMask()); w.u8(0);
            return this.reply(cmd, seq, ST.FAILED, w);
          }
          this.sceneData[next] = this.captureValues(); // copy of the live values
          this.scenePresent[next - 2] = true;
          this.scene = next;
          this.dirty = true; // creation is unsaved until SAVE (no auto-save)
          this.tablesDirty = true;
          w.u8(this.scene); w.u8(this.sceneMask()); w.u8(next);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.DELETE_SCENE: {
          if (this.scene <= 1) {
            w.u8(this.scene); w.u8(this.sceneMask()); w.u8(0);
            return this.reply(cmd, seq, ST.FAILED, w);
          }
          const no = this.scene;
          delete this.sceneData[no];
          this.scenePresent[no - 2] = false;
          this.scene = 1;
          this.restoreValues(1); // the deleted scene's live tweaks go with it
          this.dirty = true; // persisted on the next SAVE
          this.tablesDirty = true;
          w.u8(this.scene); w.u8(this.sceneMask()); w.u8(no);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.SET_BYPASS:
          this.bypass = r.u32() !== 0; this.dirty = true;
          w.u8(this.bypass ? 1 : 0);
          return this.reply(cmd, seq, ST.OK, w);
        case CMD.GET_SETTINGS:
          w.i32(this.volume); w.i32(this.settings.inputGain); w.u8(this.settings.loopback ? 1 : 0);
          w.u8(this.settings.btEnabled ? 1 : 0); w.i32(this.settings.btVolume);
          w.i32(this.settings.usbVolume); w.i32(this.settings.midiChannel);
          w.u8(this.settings.usbSplit ? 1 : 0); w.u8(this.eq.enabled ? 1 : 0); w.i32(this.eq.level);
          for (const b of this.eq.bands) w.i32(b);
          return this.reply(cmd, seq, ST.OK, w);
        case CMD.SET_SETTING: {
          const id = r.u32(); let val = r.i32();
          const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));
          switch (id) {
            case SET.VOLUME: val = clamp(val, 0, 100); this.volume = val; break;
            case SET.INPUT_GAIN: val = clamp(val, -20, 20); this.settings.inputGain = val; break;
            case SET.LOOPBACK: val = val !== 0 ? 1 : 0; this.settings.loopback = !!val; break;
            case SET.BT_ENABLE: val = val !== 0 ? 1 : 0; this.settings.btEnabled = !!val; break;
            case SET.BT_VOLUME: val = clamp(val, 0, 100); this.settings.btVolume = val; break;
            case SET.USB_VOLUME: val = clamp(val, 0, 100); this.settings.usbVolume = val; break;
            case SET.MIDI_CHANNEL: val = clamp(val, 0, 16); this.settings.midiChannel = val; break;
            case SET.USB_SPLIT: val = val !== 0 ? 1 : 0; this.settings.usbSplit = !!val; break;
            default: return this.reply(cmd, seq, ST.ARG, null);
          }
          w.i32(val);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.SET_EQ: {
          const enabled = r.u32() !== 0, level = r.i32();
          const bands = [r.i32(), r.i32(), r.i32(), r.i32(), r.i32()];
          r.u32();
          this.eq = { enabled, level: Math.max(-24, Math.min(24, level)),
            bands: bands.map(b => Math.max(-30, Math.min(30, b))) };
          return this.reply(cmd, seq, ST.OK, null);
        }
        case CMD.GET_USER_CATALOG: {
          const start = r.u32(), count = Math.min(r.u32(), 4);
          w.u32(start); w.u32(this.userCatalog.length);
          for (let i = start; i < Math.min(this.userCatalog.length, start + count); i++) {
            w.str(this.userCatalog[i].name); w.str(this.userCatalog[i].id);
          }
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.ADD_USER_CATALOG: {
          const name = r.str(), id = r.str();
          let status = ST.OK;
          const idOk = id.length >= 3 && id.length <= 60 && !id.startsWith(".") &&
            !id.endsWith(".") && !id.includes("..") && /^[A-Za-z0-9._-]+$/.test(id);
          if (!idOk) status = ST.ARG;
          else {
            const at = this.userCatalog.findIndex(e => e.name.toLowerCase() === name.toLowerCase());
            if (at >= 0) this.userCatalog[at].id = id;
            else if (this.userCatalog.length < 20) this.userCatalog.push({ name, id });
            else status = ST.FAILED;
            if (status === ST.OK) this.resolvedPacks.add(name.toLowerCase());
          }
          w.u8(this.userCatalog.length);
          return this.reply(cmd, seq, status, w);
        }
        case CMD.DEL_USER_CATALOG: {
          const idx = r.u32();
          if (idx < this.userCatalog.length) this.userCatalog.splice(idx, 1);
          else return this.reply(cmd, seq, ST.ARG, null);
          w.u8(this.userCatalog.length);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.GET_MIDI_MAP: {
          const start = r.u32(), count = Math.min(r.u32(), 4);
          w.u32(start); w.u32(this.customMidi.length);
          for (let i = start; i < Math.min(this.customMidi.length, start + count); i++) {
            const m = this.customMidi[i];
            w.u8(m.cc); w.u8(m.mode); w.u8(m.preset); w.u32(m.paramIndex);
            w.u8(m.kind); w.u8(m.engine); w.str(m.effectLabel); w.str(m.paramName);
          }
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.ADD_MIDI_MAP: {
          const cc = r.u32(), mode = r.u32(), preset = r.u32(), fxIdx = r.u32(), paramIdx = r.u32();
          const x = this.fx[fxIdx];
          const toggleTarget = paramIdx === 0xff;
          const p = x && (toggleTarget ? { name: "Toggle Effect", min: 0, max: 1 } : x.params[paramIdx]);
          let status = ST.OK;
          if (cc > 127 || (cc >= 20 && cc <= 24) || mode > 1 || preset > 12 ||
              !x || !p || this.customMidi.length >= 20) status = ST.ARG;
          else if (x.kind === 1 && !toggleTarget && mode !== 0) status = ST.ARG;
          else if (mode === 1 && !toggleTarget && (p.min < 0 || p.max > 127)) status = ST.ARG;
          else this.customMidi.push({ cc, mode, preset, paramIndex: paramIdx,
            kind: x.kind, engine: x.kind === 1 ? x.engine : 0,
            effectLabel: String(x.title).slice(0, 23), paramName: String(p.name).slice(0, 15) });
          w.u8(this.customMidi.length);
          return this.reply(cmd, seq, status, w);
        }
        case CMD.DEL_MIDI_MAP: {
          const idx = r.u32();
          if (idx < this.customMidi.length) this.customMidi.splice(idx, 1);
          else return this.reply(cmd, seq, ST.ARG, null);
          w.u8(this.customMidi.length);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.GET_STORE_PAGE: {
          const off = r.u32(); let count = Math.min(r.u32(), 64);
          if (off > this.demoStore.length) return this.reply(cmd, seq, ST.ARG, null);
          count = Math.min(count, this.demoStore.length - off);
          w.u32(off); w.u32(this.demoStore.length); w.u8(count);
          const hex = Array.from(this.demoStore.subarray(off, off + count), b => b.toString(16).padStart(2, "0")).join("");
          w.b.push(...new TextEncoder().encode(hex));
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.SET_STORE_PAGE: {
          const off = r.u32(), n = r.u8();
          const hex = new TextDecoder().decode(r.b.subarray(r.at, r.at + 2 * n));
          const bytes = new Uint8Array(n);
          for (let i = 0; i < n; i++) bytes[i] = parseInt(hex.substr(i * 2, 2), 16);
          if (bytes.length !== n || off + bytes.length > this.demoStore.length)
            return this.reply(cmd, seq, ST.ARG, null);
          this.demoStore.set(bytes, off);
          w.u32(off);
          return this.reply(cmd, seq, ST.OK, w);
        }
        case CMD.RELOAD_STORE:
          return this.reply(cmd, seq, ST.OK, null);
        default:
          return this.reply(cmd, seq, ST.ARG, null);
      }
    } catch (e) {
      return this.reply(cmd, seq, ST.ARG, null);
    }
  }
}
