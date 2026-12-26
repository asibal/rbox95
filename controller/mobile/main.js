// RBOX95 mobile controller: the web editor's page, sized for a phone.
// Sections, controls and interactions mirror editor/index.html (presets,
// scenes, every effect with its parameters inline, add effect), over the
// same app SysEx protocol. Device Settings and Global EQ stay Box-page
// only, exactly as in the editor.
import { DemoBox } from '../shared/rbox95-demo.js';
import { openDevice } from '../shared/device.js';
import { FLAG } from '../shared/rbox95-protocol.js';
import {
  ENGINE_BANK, Rbox95State, factoryFromNorm, fmtVal, isLog,
  presetDisplayName, snapVal, toPos,
} from '../shared/rbox95-state.js';
import { target } from '../shared/target.js';

const $ = id => document.getElementById(id);
const esc = s => String(s == null ? '' : s).replace(/[&<>"']/g,
  c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));

// Swipe controls: pixels per step, initial deadzone, popup hold/fade.
const SWIPE_SPEED = 9;
const SWIPE_INIT = 10;
const POP_HOLD = 150;
const POP_FADE = 250;
const HOLD_DELAY = 400;
const HOLD_RATE = 80;

let device = null;
let opening = false;

const state = new Rbox95State({ onStatus: (msg, isError) => setStatus(msg, isError) });

function setStatus(text, isError = false) {
  $('status').textContent = text;
  $('status').classList.toggle('error', !!isError);
  $('errorBox').textContent = isError ? text : '';
}

function toast(text) {
  $('errorBox').textContent = text;
  setTimeout(() => {
    if ($('errorBox').textContent === text) $('errorBox').textContent = '';
  }, 5000);
}

const chainLocked = () => !!(state.chain?.scenesSupported && state.chain?.presentMask);
const sceneLockAlert = () => alert('Delete scenes S2-S5 to edit the chain.');

/* ------------------------------------------------------------ rendering */

function render() {
  const c = $('content');
  if (!state.connected || !state.chain) { c.innerHTML = ''; return; }
  c.innerHTML = presetsHtml() + scenesHtml()
    + '<h2>Effects Chain</h2>' + state.chain.fx.map((x, i) => fxHtml(i, x)).join('')
    + addHtml();
  $('topSaveBtn').disabled = false;
  setTopSaveLabel();
}

function presetsHtml() {
  const ps = state.presets;
  if (!ps) return '';
  const active = ps.slot;
  const opts = ps.slots.map((s, i) => {
    const shown = presetDisplayName(i, s);
    return `<option value="${i}" ${i === active ? 'selected' : ''}>PRESET ${i + 1}${shown ? ' - ' + esc(shown) : ''}${s.used ? '' : ' (empty)'}</option>`;
  }).join('');
  const info = ps.slots[active];
  return `<h2>Presets${ps.dirty ? ' <span class="dot" title="Unsaved changes">●</span>' : ''}</h2>
    <div class="row"><select data-act="preset" id="presetSel" aria-label="Preset slot">${opts}</select></div>
    <div class="row">
      <button type="button" data-act="renamepreset" ${info && info.used ? '' : 'disabled'}>Rename</button>
      <button type="button" data-act="saveaspreset">Save As</button>
    </div>`;
}

function scenesHtml() {
  const chain = state.chain;
  if (!chain) return '';
  const supported = !!chain.scenesSupported;
  const mask = chain.presentMask || 0;
  const active = chain.scene || 1;
  const present = no => no === 1 || (mask & (1 << (no - 2))) !== 0;
  const opts = [1, 2, 3, 4, 5].map(no =>
    `<option value="${no}" ${no === active ? 'selected' : ''} ${present(no) ? '' : 'disabled'}>${no === 1 && mask === 0 ? 'S' : 'S' + no}</option>`).join('');
  const full = (mask & 15) === 15;
  return `<h2>Scenes</h2>
    <div class="row"><select data-act="scene" id="sceneSel" aria-label="Scene" ${supported ? '' : 'disabled'}>${opts}</select></div>
    <div class="row">
      <button type="button" data-act="addscene" ${supported && !full ? '' : 'disabled'}>Add Scene</button>
      <button type="button" data-act="deletescene" ${supported && active > 1 ? '' : 'disabled'}>Delete Scene</button>
    </div>
    <p class="hint">${supported
      ? 'Save the preset before switching scenes. Unsaved changes are discarded.<br>Creating a scene locks the chain. Delete scenes S2-S5 to edit the chain.'
      : 'This Box app version does not report scenes - update the Box app to switch, add or delete scenes here.'}</p>`;
}

function fxHtml(idx, x) {
  const bank = x.kind === 1 && x.engine in ENGINE_BANK ? ENGINE_BANK[x.engine] : -1;
  const models = bank >= 0 ? (state.models.get(bank) || []) : [];
  const badges = [`<span class="badge">${x.kind === 1 ? 'FACTORY' : 'RPK'}</span>`];
  if (x.missing) badges.push('<span class="badge bad">MISSING RPK</span>');
  if (x.fault) badges.push('<span class="badge bad">FAULT - RELOAD EFFECTS on the Box</span>');
  const onHtml = `<label class="fx-on"><input type="checkbox" data-act="enabled" data-fx="${idx}" ${x.enabled ? 'checked' : ''}> On</label>`;
  let modelHtml = '';
  if (bank >= 0) {
    const opts = [`<option value="-1" ${x.modelPos < 0 ? 'selected' : ''}>AUTO</option>`]
      .concat(models.map((m, i) =>
        `<option value="${i}" ${x.modelPos === i ? 'selected' : ''}>${esc(m.name || `Slot ${i + 1}`)}</option>`)).join('');
    modelHtml = `<div class="fx-model"><label>Model <select data-act="model" data-fx="${idx}">${opts}</select></label></div>`;
  }
  let typeHtml = '';
  if (x.kind === 1 && x.engine === 1) {
    typeHtml = `<div class="fx-type"><label>Type <select data-act="variant" data-fx="${idx}">
      <option value="0" ${x.variant === 0 ? 'selected' : ''}>Gate</option>
      <option value="1" ${x.variant === 1 ? 'selected' : ''}>Auto Gate</option></select></label></div>`;
  }
  const rows = state.fxParams.get(idx) || [];
  const params = rows.length
    ? rows.map((p, pi) => paramHtml(idx, pi, p)).join('')
    : `<p class="hint">${x.missing ? 'No parameters - reinstall the RPK effect.' : 'No parameters.'}</p>`;
  return `<section class="fx" data-fx="${idx}">
    <div class="fx-head"><span class="fx-title">${idx + 1}. ${esc(x.title)}</span>${badges.join('')}${onHtml}</div>
    <div class="fx-tools">
      <button type="button" data-act="left" data-fx="${idx}" ${idx === 0 ? 'disabled' : ''} aria-label="Move earlier">◀</button>
      <button type="button" data-act="right" data-fx="${idx}" ${idx === state.chain.fx.length - 1 ? 'disabled' : ''} aria-label="Move later">▶</button>
      <button type="button" class="fx-remove" data-act="remove" data-fx="${idx}">Remove</button>
    </div>
    ${modelHtml}${typeHtml}${params}
  </section>`;
}

function addHtml() {
  if (!state.packs.length) return '';
  const opts = state.packs.map((p, i) =>
    `<option value="${i}" ${p.state === 0 ? '' : 'disabled'}>${esc(p.label)}${p.state === 3 ? ' (in chain)' : p.state === 0 ? '' : ' (unavailable)'}</option>`).join('');
  return `<h2>Add an Effect</h2>
    <div class="row"><label>Effect <select id="addPack">${opts}</select></label></div>
    <div class="row"><button type="button" data-act="addfx">Add Effect</button></div>`;
}

function paramHtml(idx, pidx, p) {
  const name = esc(p.name || `Parameter ${pidx + 1}`);
  if (p.invalid) {
    const raw = esc(String(p.value)) + (p.unit ? ' ' + esc(p.unit) : '');
    return `<div class="param"><span class="name">${name}</span>
      <span class="val" id="pv-${idx}-${pidx}">${raw}</span></div>`;
  }
  if (p.flags & FLAG.TOGGLE) {
    const on = p.value >= (p.min + p.max) / 2;
    return `<div class="param"><span class="name">${name}</span>
      <label><input type="checkbox" data-act="toggle" data-fx="${idx}" data-p="${pidx}" ${on ? 'checked' : ''}> On</label>
      <span class="val" id="pv-${idx}-${pidx}">${on ? 'On' : 'Off'}</span></div>`;
  }
  if (p.flags & FLAG.CHOICE) {
    const step = p.step > 0 ? p.step : 1;
    let opts = '', i = 0;
    for (let v = p.min; v <= p.max + 1e-6 && i < 64; v += step, i++) {
      opts += `<option value="${v}" ${Math.abs(v - p.value) < 1e-6 ? 'selected' : ''}>${i + 1}</option>`;
    }
    return `<div class="param"><span class="name">${name}</span>
      <select data-act="choice" data-fx="${idx}" data-p="${pidx}" aria-label="${name}">${opts}</select>
      <span class="val"></span></div>`;
  }
  const shown = esc(fmtVal(p, p.value)) + (p.unit ? ' ' + esc(p.unit) : '');
  return `<div class="param ctl">
    <div class="swipeCtl" id="pc-${idx}-${pidx}" role="slider" tabindex="0"
      aria-valuemin="${p.min}" aria-valuemax="${p.max}" aria-valuenow="${p.value}"
      aria-valuetext="${shown}" aria-label="${name}" data-fx="${idx}" data-p="${pidx}">
      <div class="swipeCtl-lines"></div>
      <span class="swipeCtl-btn swipeCtl-minus" aria-hidden="true">−</span>
      <span class="swipeCtl-btn swipeCtl-plus" aria-hidden="true">+</span>
      <div class="swipeCtl-pop" aria-hidden="true"><span class="swipeCtl-pop-row"><span class="swipeCtl-pop-value">${shown}</span></span><span class="popPctBar"><span class="popPctFill" style="width:${toPos(p, p.value) / 10}%"></span></span></div>
      <div class="swipeCtl-readout"><span class="swipeCtl-name">${name}</span><span class="swipeCtl-value" id="pv-${idx}-${pidx}">${shown}</span></div>
      <div class="pctBar"><div class="pctFill" style="width:${toPos(p, p.value) / 10}%"></div></div>
    </div></div>`;
}

/* ------------------------------------------------- parameter interaction */

function paintParam(idx, pidx, dir) {
  const row = state.fxParams.get(idx)?.[pidx];
  const el = document.getElementById(`pc-${idx}-${pidx}`);
  if (!row || !el) return;
  if (dir !== undefined) {
    el.classList.remove('dir-up', 'dir-down');
    if (dir) el.classList.add(dir > 0 ? 'dir-up' : 'dir-down');
  }
  const text = `${fmtVal(row, row.value)}${row.unit ? ' ' + row.unit : ''}`;
  el.querySelector('.swipeCtl-value').textContent = text;
  el.querySelector('.swipeCtl-pop-value').textContent = text;
  el.setAttribute('aria-valuenow', String(row.value));
  el.setAttribute('aria-valuetext', text);
  const pos = toPos(row, row.value) / 10;
  el.querySelector('.pctFill').style.width = pos + '%';
  el.querySelector('.popPctFill').style.width = pos + '%';
}

// Value after `steps` steps from `base`. Converted factory log params
// (CAB cuts) step by percent in the normalized domain, like the device.
function stepValue(row, pidx, steps, base) {
  const from = base !== undefined ? base : row.value;
  if (row.wxNorm && isLog(row)) {
    const norm = Math.log(Math.max(from, row.min) / row.min) / Math.log(row.max / row.min);
    const nn = Math.max(0, Math.min(1, norm + steps * 0.01));
    return factoryFromNorm(row.wxEngine, row.wxVariant, pidx, nn, row.wxUnit, row.wxName);
  }
  const inc = row.step > 0 ? row.step : (row.max - row.min) / 100;
  return from + steps * inc;
}

function commitParamValue(idx, pidx, row, v, dir) {
  // Converted log params already sit on the device percent grid; a linear
  // snap in engineering units would knock them off it.
  if (row.step > 0 && !(row.wxNorm && isLog(row))) v = snapVal(row, v);
  v = Math.max(row.min, Math.min(row.max, Number(v.toFixed(6))));
  if (v === row.value) return false;
  state.setParam(idx, pidx, v);
  paintParam(idx, pidx, dir || 0);
  return true;
}

let holdTarget = null, holdDelayTimer = null, holdTimer = null;
function stopHoldRepeat(pointerId) {
  if (pointerId !== undefined && holdTarget && holdTarget.pointerId !== pointerId) return;
  clearTimeout(holdDelayTimer); holdDelayTimer = null;
  clearInterval(holdTimer); holdTimer = null;
  if (holdTarget) {
    const { idx, pidx } = holdTarget;
    holdTarget = null;
    paintParam(idx, pidx, 0);
  }
}
function startHoldRepeat(idx, pidx, dir, pointerId) {
  stopHoldRepeat();
  holdTarget = { idx, pidx, pointerId };
  holdDelayTimer = setTimeout(() => {
    holdTimer = setInterval(() => {
      const row = state.fxParams.get(idx)?.[pidx];
      if (!row) { stopHoldRepeat(); return; }
      commitParamValue(idx, pidx, row, stepValue(row, pidx, dir), dir);
    }, HOLD_RATE);
  }, HOLD_DELAY);
}

const btnFlashTimers = new WeakMap();
function flashBtn(btn) {
  if (!btn) return;
  btn.classList.add('flash');
  clearTimeout(btnFlashTimers.get(btn));
  btnFlashTimers.set(btn, setTimeout(() => btn.classList.remove('flash'), 200));
}

const popTimers = new WeakMap();
let swipeDrag = null;

document.addEventListener('contextmenu', e => {
  if (e.target.closest && e.target.closest('.swipeCtl')) e.preventDefault();
});

document.addEventListener('pointerdown', e => {
  const el = e.target.closest && e.target.closest('.swipeCtl');
  if (!el || !state.connected || swipeDrag) return;
  if (e.pointerType === 'mouse' && e.button !== 0) return;
  const idx = Number(el.dataset.fx), pidx = Number(el.dataset.p);
  const row = state.fxParams.get(idx)?.[pidx];
  if (!row) return;
  const btn = e.target.closest('.swipeCtl-btn');
  if (btn) {
    const dir = btn.classList.contains('swipeCtl-minus') ? -1 : 1;
    flashBtn(btn);
    el.classList.add(dir > 0 ? 'dir-up' : 'dir-down');
    commitParamValue(idx, pidx, row, stepValue(row, pidx, dir), dir);
    startHoldRepeat(idx, pidx, dir, e.pointerId);
    return;
  }
  swipeDrag = { id: e.pointerId, el, idx, pidx, value: row.value,
    lastX: e.clientX, startX: e.clientX, steppedPx: 0, grid: 0, changed: false };
  el.classList.remove('stepped', 'popshow');
  clearTimeout(popTimers.get(el));
  el.classList.add('dragging');
  try { el.setPointerCapture(e.pointerId); } catch (_) { /* best effort */ }
});

document.addEventListener('pointermove', e => {
  const d = swipeDrag;
  if (!d || e.pointerId !== d.id) return;
  const row = state.fxParams.get(d.idx)?.[d.pidx];
  if (!row) return;
  const dx = e.clientX - d.lastX;
  d.lastX = e.clientX;
  const lines = d.el.querySelector('.swipeCtl-lines');
  if (lines) {
    d.grid = (d.grid + dx) % 24;
    lines.style.backgroundPositionX = d.grid + 'px';
  }
  const total = e.clientX - d.startX;
  if (Math.abs(total) >= 8) {
    d.el.classList.add('stepped', 'popshow');
    clearTimeout(popTimers.get(d.el));
  }
  const eff = total > SWIPE_INIT ? total - SWIPE_INIT : total < -SWIPE_INIT ? total + SWIPE_INIT : 0;
  const steps = Math.trunc((eff - d.steppedPx) / SWIPE_SPEED);
  if (!steps) return;
  d.steppedPx += steps * SWIPE_SPEED;
  const v = stepValue(row, d.pidx, steps, d.value);
  if (commitParamValue(d.idx, d.pidx, row, v, steps > 0 ? 1 : -1)) {
    d.value = row.value;
    d.changed = true;
    d.el.classList.add('stepped', 'popshow');
    clearTimeout(popTimers.get(d.el));
  }
  if (row.value === row.min || row.value === row.max) d.steppedPx = eff;
});

function endSwipe(e) {
  const d = swipeDrag;
  if (!d || e.pointerId !== d.id) return;
  d.el.classList.remove('dragging', 'dir-up', 'dir-down');
  d.el.classList.remove('stepped');
  clearTimeout(popTimers.get(d.el));
  popTimers.set(d.el, setTimeout(() => d.el.classList.remove('popshow'), POP_HOLD + POP_FADE + 40));
  swipeDrag = null;
}
document.addEventListener('pointerup', e => { endSwipe(e); stopHoldRepeat(e.pointerId); });
document.addEventListener('pointercancel', e => { endSwipe(e); stopHoldRepeat(e.pointerId); });

// Double-tap a bar resets it to its default; arrows step it from a keyboard.
document.addEventListener('dblclick', e => {
  const el = e.target.closest && e.target.closest('.swipeCtl');
  if (!el || !state.connected) return;
  const idx = Number(el.dataset.fx), pidx = Number(el.dataset.p);
  const row = state.fxParams.get(idx)?.[pidx];
  if (row) commitParamValue(idx, pidx, row, snapVal(row, row.def));
});
document.addEventListener('keydown', e => {
  const el = e.target.closest && e.target.closest('.swipeCtl');
  if (!el || !state.connected) return;
  const dir = e.key === 'ArrowRight' ? 1 : e.key === 'ArrowLeft' ? -1 : 0;
  if (!dir) return;
  e.preventDefault();
  const idx = Number(el.dataset.fx), pidx = Number(el.dataset.p);
  const row = state.fxParams.get(idx)?.[pidx];
  if (row) commitParamValue(idx, pidx, row, stepValue(row, pidx, dir));
});

/* --------------------------------------------------------- page actions */

$('content').addEventListener('change', e => {
  const el = e.target;
  const act = el.dataset && el.dataset.act;
  if (!act || !state.connected) return;
  const idx = Number(el.dataset.fx), pidx = Number(el.dataset.p);
  const row = () => state.fxParams.get(idx)?.[pidx];
  if (act === 'preset') {
    const slot = Number(el.value);
    if (state.presets && slot === state.presets.slot && !state.presets.dirty) return;
    if (state.presets?.dirty && !confirm('Loading this preset discards unsaved changes. Continue?')) {
      el.value = String(state.presets.slot);
      return;
    }
    state.loadPreset(slot);
  } else if (act === 'scene') {
    state.setScene(Number(el.value));
  } else if (act === 'enabled') {
    state.setEnabled(idx, el.checked);
  } else if (act === 'model') {
    if (chainLocked()) { sceneLockAlert(); el.value = String(state.chain.fx[idx]?.modelPos ?? -1); return; }
    state.setModel(idx, Number(el.value));
  } else if (act === 'variant') {
    if (chainLocked()) { sceneLockAlert(); el.value = String(state.chain.fx[idx]?.variant ?? 0); return; }
    state.setVariant(idx, Number(el.value));
  } else if (act === 'toggle') {
    const r = row();
    if (!r) return;
    state.setParam(idx, pidx, el.checked ? r.max : r.min);
    const val = document.getElementById(`pv-${idx}-${pidx}`);
    if (val) val.textContent = el.checked ? 'On' : 'Off';
  } else if (act === 'choice') {
    state.setParam(idx, pidx, Number(el.value));
  }
});

$('content').addEventListener('click', e => {
  const el = e.target.closest && e.target.closest('[data-act]');
  if (!el || !state.connected) return;
  const act = el.dataset.act;
  const idx = Number(el.dataset.fx);
  if (act === 'left' || act === 'right') {
    if (chainLocked()) { sceneLockAlert(); return; }
    const to = act === 'left' ? idx - 1 : idx + 1;
    if (to >= 0 && to < state.chain.fx.length) state.moveFx(idx, to);
  } else if (act === 'remove') {
    if (chainLocked()) { sceneLockAlert(); return; }
    if (confirm('Remove this effect from the chain?')) state.removeFx(idx);
  } else if (act === 'addfx') {
    if (chainLocked()) { sceneLockAlert(); return; }
    const pack = Number($('addPack').value);
    if (Number.isInteger(pack)) state.addPack(pack, state.chain.fx.length);
  } else if (act === 'renamepreset') {
    renameActivePreset();
  } else if (act === 'saveaspreset') {
    saveAsPreset();
  } else if (act === 'addscene') {
    state.addScene();
  } else if (act === 'deletescene') {
    const no = state.chain?.scene || 1;
    if (no > 1 && confirm(`Delete scene S${no}? The Box switches back to S1. Save the preset to keep the deletion.`)) {
      state.deleteScene();
    }
  }
});

// A preset name is 1-5 printable ASCII (the rename input cap); stored slots
// may still hold older longer names, which load as before.
function renameActivePreset() {
  if (!state.presets) return;
  const sel = $('presetSel');
  const slot = sel ? Number(sel.value) : state.presets.slot;
  const info = state.presets.slots[slot];
  if (!info || !info.used) {
    alert('That preset slot is empty - save a preset there first, then rename it.');
    return;
  }
  const current = presetDisplayName(slot, info) || `PRESET ${slot + 1}`;
  const entered = prompt(`New name for preset ${slot + 1} (up to 5 characters):`, current);
  if (entered === null) return;
  const name = entered.trim();
  if (name === current) return;
  if (!/^[\x20-\x7e]{1,5}$/.test(name)) {
    alert('Preset names must be 1-5 printable ASCII characters. Rename cancelled.');
    return;
  }
  state.renamePreset(slot, name);
}

function saveAsPreset() {
  if (!state.presets) return;
  const count = state.presets.count;
  const entered = prompt(`Save the current chain as preset number (1-${count}):`,
    String(state.presets.slot + 1));
  if (entered === null) return;
  const text = entered.trim();
  if (!/^\d+$/.test(text) || Number(text) < 1 || Number(text) > count) {
    alert(`Enter a preset number from 1 to ${count}. Save As cancelled.`);
    return;
  }
  const slot = Number(text) - 1;
  if (slot !== state.presets.slot && state.presets.slots[slot].used &&
      !confirm(`Preset ${slot + 1} already holds a preset. Overwrite it?`)) {
    return;
  }
  state.savePreset(slot, true);
}

// Top-bar Save Preset: first tap arms ("Save?"), second tap within 3s saves
// to the dropdown-selected slot with no confirm popup.
let saveArmed = false, saveArmTimer = null;
function setTopSaveLabel() {
  const b = $('topSaveBtn');
  if (!b) return;
  const dirty = !!state.presets?.dirty;
  b.textContent = saveArmed ? (dirty ? 'Save? ●' : 'Save?')
    : (dirty ? 'Save Preset ●' : 'Save Preset');
  b.classList.toggle('arming', saveArmed);
}
function disarmTopSave() {
  saveArmed = false;
  clearTimeout(saveArmTimer);
  setTopSaveLabel();
}
$('topSaveBtn').addEventListener('click', () => {
  if (!state.connected) return;
  if (!saveArmed) {
    saveArmed = true;
    setTopSaveLabel();
    clearTimeout(saveArmTimer);
    saveArmTimer = setTimeout(disarmTopSave, 3000);
    return;
  }
  disarmTopSave();
  const sel = $('presetSel');
  const slot = sel ? Number(sel.value) : (state.presets?.slot ?? 0);
  state.savePreset(slot, true);
});

state.addEventListener('confirm-save', e => {
  const slot = e.detail.slot;
  if (confirm(`Preset ${slot + 1} already holds a preset. Overwrite it?`)) state.savePreset(slot, true);
});
state.addEventListener('param', e => paintParam(e.detail.idx, e.detail.pidx));
state.addEventListener('change', render);

/* ----------------------------------------------------------- connection */

const connectBtn = $('connectBtn');

async function connect() {
  if (opening || state.connected) return;
  opening = true;
  connectBtn.disabled = true;
  setStatus('Connecting...');
  try {
    device = await openDevice(
      target,
      bytes => state.receive(bytes),
      onDisconnect,
      { demo: onMessage => new DemoBox(onMessage) },
    );
    state.setTransport(device);
    connectBtn.textContent = 'Connected';
    await state.refresh();
    $('appInfo').textContent = state.hello
      ? `${state.hello.name} ${state.hello.version} · protocol ${state.hello.protocol}${device.transport === 'demo' ? ' · demo (simulated Box)' : ''}`
      : '';
    setStatus(device.transport === 'demo' ? 'Demo.' : 'Connected.');
    $('topSaveBtn').disabled = false;
    await state.readCpu().catch(() => undefined);
  } catch (e) {
    device = null;
    state.disconnect();
    connectBtn.textContent = 'Connect';
    setStatus(e.message || String(e), true);
  } finally {
    opening = false;
    connectBtn.disabled = state.connected;
  }
}

function onDisconnect() {
  device = null;
  state.disconnect();
  connectBtn.textContent = 'Connect';
  connectBtn.disabled = false;
  $('topSaveBtn').disabled = true;
  $('appInfo').textContent = '';
  disarmTopSave();
  setStatus('Disconnected.', true);
  render();
}

connectBtn.addEventListener('click', connect);

if (window.CreatorHost) {
  connectBtn.hidden = true;
  window.addEventListener('creatorstatechange', e => {
    if (e.detail.connected) connect();
    else { device?.close(); device = null; onDisconnect(); }
  });
  window.creator.connection().then(s => { if (s.connected) connect(); });
}
if (new URLSearchParams(location.search).get('demo') === '1') {
  connectBtn.textContent = 'Connect demo Box';
  connect();
}

document.addEventListener('visibilitychange', () => {
  if (!document.hidden && state.connected) state.refresh().catch(() => undefined);
});

render();
