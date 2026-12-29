import { ACT, MAP_ENTRIES, defaultAction, defaultLpActions, actionEditorHtml, applyActionField, usesLooper, usesLiveChannel } from './mapper.js';
import { DeviceLink, DATA_TYPE_BITS, ROUTE_NAME_MAX_LEN, PRESET_NAME_MAX_LEN, PRESET_NAME_COUNT, PORTS, PORT_TRS, PORT_USB, BLE_PORTS, SIDECAR_INPUT_PORTS, SIDECAR_OUTPUT_PORTS, SIDECAR_TRS_PORTS, FEATURE, SCALES, LAYOUTS, routeChannelOrder, SWING_AMOUNTS, defaultScale, ARP_SLOTS, ARP_MODES, ARP_MODE_ORDER, ARP_SQUARES, DIVISIONS, defaultArp, defaultEcho, defaultStutter, defaultLooper, defaultLpQuad, noTrigger, STUTTER_RUNOUTS, snapRunout, defaultPlock } from './midi.js';
import { serializePreset, parsePreset, downloadPreset, readPresetFile, channelsToRangeString } from './presetXml.js';
import { imageToPreset, presetToImage } from './slotImage.js';
import { makeZip, readZip } from './zip.js';
import { attachDragReorder } from './dragReorder.js';
import { parseHostReport, hostReportSummary, hostReportText } from './hostReport.js';
import { setupTester } from './tester.js';

// ============================================================================================
// Icons
// Shark/octopus art are Regime Radar's "level" mascot characters (icons/mode-shark.png,
// icons/mode-octopus.png), shrunk down to fit the mode toggle's knob circle.
// ============================================================================================
const SHARK_SVG = `<img src="icons/mode-shark.png" alt="Shark — USB Adaptor Mode">`;
const OCTOPUS_SVG = `<img src="icons/mode-octopus.png" alt="Octopus — Router Mode">`;

const GRIP_SVG = `<svg viewBox="0 0 16 24" fill="currentColor" width="14" height="20"><circle cx="4" cy="4" r="1.6"/><circle cx="12" cy="4" r="1.6"/><circle cx="4" cy="12" r="1.6"/><circle cx="12" cy="12" r="1.6"/><circle cx="4" cy="20" r="1.6"/><circle cx="12" cy="20" r="1.6"/></svg>`;

const TRASH_SVG = `<svg viewBox="0 0 20 20" fill="none" width="16" height="16"><path d="M4 6h12M8 6V4h4v2M6 6l.6 10a1 1 0 001 1h4.8a1 1 0 001-1L14 6" stroke="currentColor" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"/></svg>`;

// Ported from Regime Radar's staple toggle: 9 hand-tuned keyframes per leg/bar so the bend reads
// as a real staple closing/opening rather than a linear morph. Each array runs straight->bent
// (i.e. "turning on"); turning off just plays the same array in reverse.
const STAPLE_LEFT_STEPS = [
  'M 60 30 L 60 80',
  'M 60 31 Q 61 54 63 66 Q 65 78 68 80',
  'M 60 32 Q 62 47 65 62 Q 68 77 70 80',
  'M 60 38 Q 63 53 69 67 Q 75 81 78 85',
  'M 60 44 Q 65 59 72 72 Q 78 84 82 87',
  'M 60 46 Q 65 61 75 71 Q 85 81 90 82',
  'M 60 48 Q 60 63 71 68 Q 83 73 96 66',
  'M 60 49 Q 60 64 71.5 68 Q 84 71 98 64',
  'M 60 50 Q 60 65 72 68 Q 85 70 100 62'
];
const STAPLE_TOP_STEPS = [
  'M 60 30 Q 120 28 180 30',
  'M 60 31 Q 120 29 180 31',
  'M 60 32 Q 120 30 180 32',
  'M 60 38 Q 120 36 180 38',
  'M 60 44 Q 120 42 180 44',
  'M 60 46 Q 120 44 180 46',
  'M 60 48 Q 120 46 180 48',
  'M 60 49 Q 120 47 180 49',
  'M 60 50 Q 120 48 180 50'
];
const STAPLE_RIGHT_STEPS = [
  'M 180 30 L 180 80',
  'M 180 31 Q 179 54 177 66 Q 175 78 172 80',
  'M 180 32 Q 178 47 175 62 Q 172 77 170 80',
  'M 180 38 Q 177 53 171 67 Q 165 81 162 85',
  'M 180 44 Q 175 59 168 72 Q 162 84 158 87',
  'M 180 46 Q 175 61 165 71 Q 155 81 150 82',
  'M 180 48 Q 180 63 169 68 Q 157 73 144 66',
  'M 180 49 Q 180 64 168.5 68 Q 156 71 142 64',
  'M 180 50 Q 180 65 168 68 Q 155 70 140 62'
];

function stapleSvg(enabled, animate) {
  const color = enabled ? 'var(--amber)' : 'var(--text-faint)';
  // enabled=true (turning on): steps run as defined, straight -> bent.
  // enabled=false (turning off): reversed, bent -> straight. Either way steps[0] is the "from"
  // state and steps[steps.length-1] is always the target (matches `enabled`).
  const left = enabled ? STAPLE_LEFT_STEPS : [...STAPLE_LEFT_STEPS].reverse();
  const top = enabled ? STAPLE_TOP_STEPS : [...STAPLE_TOP_STEPS].reverse();
  const right = enabled ? STAPLE_RIGHT_STEPS : [...STAPLE_RIGHT_STEPS].reverse();

  const part = (steps) => {
    const target = steps[steps.length - 1];
    const d = animate ? steps[0] : target;
    const animateTag = animate
      ? `<animate attributeName="d" values="${steps.join(';')}" dur="0.6s" begin="0.05s" fill="freeze"/>`
      : '';
    return `<path d="${d}" stroke="${color}" stroke-width="10" fill="none" stroke-linecap="round">${animateTag}</path>`;
  };

  return `<svg viewBox="0 -5 240 120" xmlns="http://www.w3.org/2000/svg">
    ${part(left)}
    ${part(top)}
    ${part(right)}
  </svg>`;
}

// ============================================================================================
// State
// ============================================================================================
let nextUid = 1;

function defaultGlobal() {
  return {
    mode: 0, buttonAction: 0, buttonParamA: 64, buttonParamB: 0, buttonToggleMomentary: 0, ledBrightnessStep: 10,
    // Global clock, firmware 1.4 and later (protocol 3). Source 15 is Auto, the default from 1.98.
    clockSource: 15, bpm: 120, beatsPerBar: 4, beatUnit: 4, clockOut: 0, tapType: 0, tapChannel: 16, tapNumber: 0
  };
}

function defaultRoute() {
  return {
    _uid: nextUid++,
    _collapsed: false, // UI-only, never sent to the device or saved in presets
    _ccMapEnabled: false, // UI-only — off means the CC Map Start field just mirrors ccStart (no remap)
    name: '',
    enabled: true,
    // Every port this FoxWizard has right now, so a fresh route is a full passthrough. With no unit connected, every port a unit could have.
    inPorts: PORT_TRS | PORT_USB | (sidecarPresent || !device.connected ? sidecarInputPorts() : 0) | (blePresent || !device.connected ? BLE_PORTS : 0),
    inputChannels: 0x0001, // ch1 only
    // All top-level input data types on by default (every bit except bit7/aftertouchMap, which is
    // a sub-switch under Poly Aftertouch, not one of the top-level switches the master toggle
    // controls) — a fresh route works as a full passthrough immediately, narrow down from there.
    typeFlags: 0x7F,
    noteStart: 0, noteEnd: 127,
    ccStart: 0, ccEnd: 127,
    outPorts: PORT_TRS | PORT_USB | (sidecarPresent || !device.connected ? sidecarOutputPorts() : 0) | (blePresent || !device.connected ? BLE_PORTS : 0),
    outputChannels: 0x0001, // ch1 only
    transpose: 0,
    velocityScale: 100,
    ccMapStart: 0,
    atMapCC: 0,
    monoRetrig: false,
    roundRobin: false,
    roundRobinRandom: false,
    roundRobinPriority: false, // 1.108
    roundRobinVelocity: false, // 1.119
    outChOrder: [], // UI and the order block: the output channels in the order they were added, see routeChannelOrder
    commonEnabled: true,
    realtimeEnabled: true,
    clockEnabled: true,
    cpMapEnabled: false,
    cpMapCC: 0,
    features: 0, // FEATURE_* switches, firmware 1.6 and later
    arpSlot: 0
  };
}

// Presets made with no unit connected, kept in this browser, see the section by that name below.
// xml[slot] is the preset as XML, pending[slot] is made here and not yet sent to a unit. names[0-15] are the presets' names, names[16] is the
// bundle's, bundlePending is a bundle name set here and not yet sent.
const bank = { count: 16, active: 0, pending: {}, xml: {}, names: {}, bundlePending: false };
let bankEditorChanged = false; // the preset on screen has changes the bank does not hold yet
let offeringBank = false;

const state = {
  presetNames: Array(PRESET_NAME_COUNT).fill(''), // the unit's preset names while one is connected, see Preset names below
  global: defaultGlobal(),
  routes: [],
  // Feature blocks, shared by the route that switches the feature on (firmware 1.6 and later).
  noteMap: [], // Note to Feature: [{ source note, action }]
  ccMap: [], // CC to Feature: [{ source CC, action }]
  lpActions: defaultLpActions(), // the Launchpad's 16 round buttons, an action each
  scale: defaultScale(), // { root 0-11, scaleType }, each route has its own scaleLayout and chordMask
  arps: Array.from({ length: ARP_SLOTS }, defaultArp), // slot settings, route.arpSlot 1-4 points at one
  echo: defaultEcho(),
  stutter: defaultStutter(),
  looper: defaultLooper(),
  plock: defaultPlock(), // Per-Note Parameter Lock's Delay and Glide, the locks themselves live on the device
  presets: { slots: 1, active: 0, used: 0 } // 1.102: the unit's, not part of a preset. used has a bit per slot that holds a saved preset
};

const device = new DeviceLink();
let dirty = false;

// ============================================================================================
// Overlay / toast helpers
// ============================================================================================
const overlay = document.getElementById('radarOverlay');
const overlayText = document.getElementById('radarOverlayText');
const overlayProgress = document.getElementById('radarOverlayProgress');

function showOverlay(text) {
  overlayText.textContent = text;
  overlayProgress.textContent = '';
  if (overlay.hidden) {
    overlay.hidden = false;
    radarBlip.start();
  }
}
function setOverlayProgress(done, total) {
  overlayProgress.textContent = total ? `${done} / ${total}` : '';
}
function hideOverlay() {
  overlay.hidden = true;
  radarBlip.stop();
}

// The radar's blip wanders and flashes as the sweep passes over it. Ported from Regime Radar's info
// modal (RegimeReferenceModal.js initRadarAnimation), without its crown.
const radarBlip = (() => {
  const CYCLE = 3000;    // ms per sweep turn, matches .mini-sweep
  const FLASH_MS = 4500; // ping length
  const STEP_MAX = 8;    // px per hop
  const MOVE_MIN = 2000; // ms between hops
  const MOVE_MAX = 3500;
  const R = 32.5, rDot = 2; // radar and dot radii
  const sweep = overlay.querySelector('.mini-sweep');
  const blip = overlay.querySelector('.mini-blip');
  let x, y, flashTimer, flashLoop, wanderTimer;

  // The sweep's current angle, degrees clockwise from the right axis.
  function sweepAngle() {
    const m = new DOMMatrixReadOnly(getComputedStyle(sweep).transform);
    return (Math.atan2(m.b, m.a) * 180 / Math.PI + 360) % 360;
  }
  function pulse() {
    blip.style.animation = 'none';
    void blip.offsetWidth; // restarts the animation
    blip.style.animation = `blipFlash ${FLASH_MS}ms ease-out`;
  }
  // Flashes when the bright edge of the sweep reaches the dot.
  function syncFlash() {
    clearTimeout(flashTimer);
    clearInterval(flashLoop);
    const dotAngle = (Math.atan2(y - R, x - R) * 180 / Math.PI + 360) % 360;
    const wait = ((dotAngle - sweepAngle() + 360) % 360) / 360 * CYCLE;
    flashTimer = setTimeout(() => { pulse(); flashLoop = setInterval(pulse, CYCLE); }, wait);
  }
  function wander() {
    let nx, ny;
    do { // a short random hop that stays inside the radar
      const t = Math.random() * 2 * Math.PI, d = Math.random() * STEP_MAX;
      nx = x + d * Math.cos(t);
      ny = y + d * Math.sin(t);
    } while (Math.hypot(nx - R, ny - R) > R - rDot);
    x = nx; y = ny;
    blip.style.left = `${x - rDot}px`;
    blip.style.top = `${y - rDot}px`;
    blip.addEventListener('transitionend', syncFlash, { once: true });
    wanderTimer = setTimeout(wander, MOVE_MIN + Math.random() * (MOVE_MAX - MOVE_MIN));
  }
  return {
    start() {
      x = 0.71 * 65 + rDot;
      y = 0.47 * 65 + rDot;
      blip.style.left = `${x - rDot}px`;
      blip.style.top = `${y - rDot}px`;
      syncFlash();
      wanderTimer = setTimeout(wander, 1500);
    },
    stop() {
      clearTimeout(flashTimer);
      clearInterval(flashLoop);
      clearTimeout(wanderTimer);
    }
  };
})();

let toastStack = document.querySelector('.toast-stack');
if (!toastStack) {
  toastStack = document.createElement('div');
  toastStack.className = 'toast-stack';
  document.body.appendChild(toastStack);
}
// What a pasted report should say about the software that made it.
const APP_VERSION = document.querySelector('.app-footer')?.textContent.match(/v\d+\.\d+/)?.[0] || '';

// Diagnostics: Patchling's notes for support, in the purple card the Diagnostics button opens. Every toast is noted, and the
// status checks Patchling already makes add what the unit reports, so nothing extra is asked of the unit. The card draws only
// while it is open. Levels follow the usual log levels, Error, Warning and Notice. A repeat folds into one line with a count.
const DIAG_LINES_MAX = 200;
const diagLog = [];
let diagTotals = diagFreshTotals();
let diagLastStatus = null;
let diagOpen = false;
function diagFreshTotals() {
  return { since: new Date(), loopUs: 0, linkPct: 0, trsPct: 0, usbPct: 0, linkLimit: 0, heldBack: 0, repeatOn: 0, strayOff: 0, loopOrphanOff: 0, loopRepeatOn: 0 };
}
function diagNote(level, message) {
  const i = diagLog.findIndex((e) => e.level === level && e.message === message);
  const entry = i >= 0 ? diagLog.splice(i, 1)[0] : { level, message, count: 0 };
  entry.count++;
  entry.at = new Date();
  diagLog.push(entry);
  if (diagLog.length > DIAG_LINES_MAX) diagLog.shift();
  if (diagOpen) diagRenderLog();
}
// Every status read: the load figures add up here, and only a sign of a real backup becomes a line.
function diagStatus(status) {
  diagLastStatus = status;
  const p = status.perf;
  if (p) {
    for (const k of ['loopUs', 'linkPct', 'trsPct', 'usbPct']) diagTotals[k] = Math.max(diagTotals[k], p[k]);
    for (const k of ['linkLimit', 'heldBack', 'repeatOn', 'strayOff', 'loopOrphanOff', 'loopRepeatOn']) diagTotals[k] += p[k];
    if (p.heldBack) diagNote('Warning', 'Input was held back while an output queue was filling');
    const full = [['Link', p.linkPct], ['TRS', p.trsPct], ['USB', p.usbPct]].filter(([, v]) => v >= 25).map(([n]) => n);
    if (full.length) diagNote('Warning', `${full.join(', ')} output queue reached 25% or more`);
  }
  if (diagOpen) diagRenderUnit();
}
function diagTime(d) { return d.toLocaleTimeString([], { hour12: false }); }
function diagUnitRows() {
  const v = deviceVersion();
  const st = diagLastStatus;
  const t = diagTotals;
  const browser = (navigator.userAgent.match(/(Edg|OPR|Chrome)\/(\d+)/) || []).slice(1).join(' ').replace('Edg', 'Edge').replace('OPR', 'Opera') || 'unknown';
  const rows = [
    ['Patchling', APP_VERSION.replace('v', '')],
    ['Main Firmware', v ? versionText(v) : 'not connected'],
    ['USB Host Side', sidecarPresent ? String(MODULES.host.version()) : 'none'],
    ['Bluetooth Side', blePresent ? String(MODULES.bluetooth.version()) : 'none'],
    ['Browser', `${browser}, ${navigator.platform}`],
    ['Connection', connectionState],
    ['Counting Since', diagTime(t.since)],
    ['Longest Loop Pass', `${(t.loopUs / 1000).toFixed(1)} ms`],
    ['Fullest Queues', `Link ${t.linkPct}%, TRS ${t.trsPct}%, USB ${t.usbPct}%`],
    ['Input Limit Hit', String(t.linkLimit)],
    ['Input Held Back', String(t.heldBack)],
    ['Repeated Note On', String(t.repeatOn)],
    ['Stray Note Off', String(t.strayOff)],
    ['Loop Overlapping On', String(t.loopRepeatOn)],
    ['Loop Orphan Off', String(t.loopOrphanOff)]
  ];
  if (st?.heapLowest !== undefined) rows.push(['Memory', `lowest free ${Math.round(st.heapLowest / 1024)} KB, deepest stack ${st.stackDeepest} bytes`]);
  if (st?.hangStage !== undefined) rows.push(['Last Hang Restart', st.hangStage ? `stage ${st.hangStage}` : 'none']);
  if (st?.faultAddress !== undefined) rows.push(['Last Fault', st.faultAddress ? `0x${st.faultAddress.toString(16).toUpperCase()}${st.faultWasLast ? ', the last restart' : ''}` : 'none']);
  if (sidecarPresent && st) rows.push(['USB Host Side Restarts', String(st.restartCount)]);
  return rows;
}
function diagRenderUnit() {
  const el = document.getElementById('diagUnit');
  if (!el) return;
  const rows = diagUnitRows();
  el.innerHTML = rows.map(([k, val]) => `<dt>${escapeHtml(k)}</dt><dd>${escapeHtml(val)}</dd>`).join('');
  if (rows.length !== diagUnitCount) { diagUnitCount = rows.length; diagFit(); } // a unit connected or left
}
// Both boxes have the usual drag corner. On a computer they start exactly as tall as the Unit list, and dragging either one
// sizes both. On a phone they stack, start small, and each drags on its own. A dragged size stays until the page reloads.
const DIAG_WIDE = window.matchMedia('(min-width: 721px)');
const diagBoxSet = new WeakMap(); // the height Patchling gave each box, so its own sizing is not taken for a drag
let diagDragged = null; // [unit, log] heights in px once dragged
let diagUnitCount = 0;
function diagBoxes() { return [...document.querySelectorAll('#diagRow .diag-scroll')]; }
function diagSetHeight(el, px) {
  const h = px === null ? '' : `${Math.round(px)}px`;
  diagBoxSet.set(el, h);
  el.style.height = h;
}
function diagFit() {
  const boxes = diagBoxes();
  if (boxes.length < 2) return;
  if (diagDragged) { boxes.forEach((b, i) => diagSetHeight(b, diagDragged[i])); return; }
  if (!DIAG_WIDE.matches) { boxes.forEach((b) => diagSetHeight(b, null)); return; } // the phone size from the style sheet
  const unit = document.getElementById('diagUnit');
  boxes.forEach((b) => diagSetHeight(b, unit.offsetHeight));
}
const diagObserver = new ResizeObserver((entries) => {
  for (const { target } of entries) {
    if (target.style.height === (diagBoxSet.get(target) ?? '')) continue; // Patchling's own sizing
    const boxes = diagBoxes();
    const px = parseFloat(target.style.height);
    diagBoxSet.set(target, target.style.height);
    if (DIAG_WIDE.matches) boxes.forEach((b) => { if (b !== target) diagSetHeight(b, px); });
    diagDragged = boxes.map((b) => parseFloat(b.style.height) || b.offsetHeight);
  }
});
DIAG_WIDE.addEventListener('change', () => { diagDragged = null; diagFit(); });
function diagLine(e) { return `${diagTime(e.at)} ${e.level} ${e.message}${e.count > 1 ? ` (${e.count} times)` : ''}`; }
function diagRenderLog() {
  const el = document.getElementById('diagLog');
  if (!el) return;
  el.innerHTML = diagLog.length
    ? diagLog.map((e) => `<li class="diag-${e.level.toLowerCase()}">${escapeHtml(diagLine(e))}</li>`).join('')
    : '<li class="diag-empty">Nothing noted yet.</li>';
  el.parentElement.scrollTop = el.parentElement.scrollHeight;
}
function diagRender() {
  const row = document.getElementById('diagRow');
  row.hidden = !diagOpen;
  if (!diagOpen) { row.innerHTML = ''; return; }
  row.innerHTML = `
    <div class="diag-row-header">
      <h2 class="diag-row-heading">DIAGNOSTICS</h2>
      <div class="diag-row-actions">
        <button type="button" class="btn btn-ghost btn-tiny" data-diag="copy">Copy All</button>
        <button type="button" class="btn btn-ghost btn-tiny" data-diag="clear">Clear</button>
        <button type="button" class="btn btn-ghost btn-tiny" data-diag="close">Close</button>
      </div>
    </div>
    <div class="diag-areas">
      <div class="diag-area"><h3>Unit</h3><div class="diag-scroll"><dl class="diag-unit" id="diagUnit"></dl></div></div>
      <div class="diag-area"><h3>Log</h3><div class="diag-scroll"><ul class="diag-log" id="diagLog"></ul></div></div>
    </div>`;
  diagUnitCount = 0;
  diagRenderUnit();
  diagRenderLog();
  diagBoxes().forEach((b) => diagObserver.observe(b));
}
function diagText() {
  const copied = new Date().toLocaleString();
  return [`FoxWizard Patchling Diagnostics, ${copied}`, '', ...diagUnitRows().map(([k, val]) => `${k}: ${val}`),
    '', 'Log', ...(diagLog.length ? diagLog.map(diagLine) : ['Nothing noted yet.']), '', `Copied ${copied}`].join('\n');
}
function versionLine() {
  const v = deviceVersion();
  return `Patchling ${APP_VERSION}, firmware ${v ? versionText(v) : 'unknown'}`;
}

// Puts text on the clipboard, the older way too where the page isn't a secure context.
async function copyText(text) {
  try {
    await navigator.clipboard.writeText(text);
    return true;
  } catch (err) {
    const box = document.createElement('textarea');
    box.value = text;
    box.style.position = 'fixed';
    box.style.opacity = '0';
    document.body.appendChild(box);
    box.select();
    let ok = false;
    try { ok = document.execCommand('copy'); } catch (e2) { /* no clipboard */ }
    box.remove();
    return ok;
  }
}

// sticky: stays until dismissed, with a Copy button (copying copyWith when given, else the message),
// an OK button and an x in the corner, for things worth reading and passing on after the fact.
// iPhone and iPad browsers have no Web MIDI. iPadOS reports itself as a Mac, so a touch Mac is an iPad.
const isAppleMobile = /iPhone|iPad|iPod/.test(navigator.userAgent) || (navigator.platform === 'MacIntel' && navigator.maxTouchPoints > 1);
const APPLE_MOBILE_HELP = 'https://woz.lol/patchling-iphone-ipad-android/';

function toast(message, kind, sticky, copyWith) {
  try { diagNote(kind === 'error' ? 'Error' : kind === 'warn' ? 'Warning' : 'Notice', message); } catch (err) { /* a note never stops a toast */ }
  const el = document.createElement('div');
  el.className = 'toast' + (kind ? ` toast-${kind}` : '') + (sticky ? ' toast-sticky' : '');
  if (!sticky) {
    el.textContent = message;
    toastStack.appendChild(el);
    setTimeout(() => el.remove(), 3200);
    return;
  }
  const text = document.createElement('div');
  text.className = 'toast-text';
  text.textContent = message;
  const close = document.createElement('button');
  close.type = 'button';
  close.className = 'toast-close';
  close.title = 'Dismiss';
  close.setAttribute('aria-label', 'Dismiss');
  close.textContent = '\u00D7';
  close.addEventListener('click', () => el.remove());
  const copy = document.createElement('button');
  copy.type = 'button';
  copy.className = 'btn btn-ghost btn-tiny';
  copy.textContent = 'Copy';
  copy.addEventListener('click', async () => {
    copy.textContent = (await copyText(copyWith || message)) ? 'Copied' : 'Copy failed';
    setTimeout(() => { copy.textContent = 'Copy'; }, 1600);
  });
  const ok = document.createElement('button');
  ok.type = 'button';
  ok.className = 'btn btn-primary btn-tiny';
  ok.textContent = 'OK';
  ok.addEventListener('click', () => el.remove());
  const actions = document.createElement('div');
  actions.className = 'toast-actions';
  actions.append(copy, ok);
  el.append(close, text, actions);
  toastStack.appendChild(el);
}

const saveToDeviceBtn = document.getElementById('saveToDeviceBtn');
function markDirty() {
  if (!device.connected) { // no unit: the change is kept in this browser's presets instead
    bank.pending[bank.active] = true;
    bankEditorChanged = true;
    scheduleBankSave();
    return;
  }
  dirty = true;
  saveToDeviceBtn.classList.add('has-unsaved');
  if (enforcePresetButton()) renderGlobalCard();
  scheduleAutosave();
}

// Autosave: a change goes to the device a moment after it's made, without the overlay. Changes made
// while a save is going out are sent once it finishes.
const AUTOSAVE_DELAY_MS = 700;
const autosaveSwitch = document.getElementById('autosaveSwitch');
let autosaveTimer = null;
let autosaving = false;
let autosaveAgain = false;
try { autosaveSwitch.checked = localStorage.getItem('patchling.autosave') === '1'; } catch (err) { /* no storage */ }
autosaveSwitch.addEventListener('change', () => {
  try { localStorage.setItem('patchling.autosave', autosaveSwitch.checked ? '1' : '0'); } catch (err) { /* no storage */ }
  if (autosaveSwitch.checked && dirty) scheduleAutosave();
});

function scheduleAutosave() {
  if (!autosaveSwitch.checked || !device.connected) return;
  clearTimeout(autosaveTimer);
  autosaveTimer = setTimeout(autosave, AUTOSAVE_DELAY_MS);
}

async function autosave() {
  if (!autosaveSwitch.checked || !device.connected || !dirty) return;
  if (autosaving || updateInProgress || !overlay.hidden) { autosaveAgain = true; return; }
  if (state.routes.length > routeLimit()) return; // the Save button explains this one
  autosaving = true;
  autosaveAgain = false;
  try {
    if (!(await unitStillOnPreset())) return; // the editor now shows what the unit runs, nothing is sent
    dirty = false; // a change made during the save marks it dirty again
    const saved = await device.saveAll(state.global, state.routes, { noteMap: state.noteMap, ccMap: state.ccMap, lpActions: state.lpActions, scale: state.scale, arps: state.arps, echo: state.echo, stutter: state.stutter, looper: state.looper, plock: state.plock });
    if (saved?.rrOrderDropped) toast(`${saved.rrOrderDropped} Priority order${saved.rrOrderDropped > 1 ? 's' : ''} did not fit and play lowest channel first`, 'warn');
    if (!dirty) clearDirty();
    refreshPresets().then(paintPresetRow).catch(() => {});
  } catch (err) {
    dirty = true;
    toast('Autosave failed, use Save to Device', 'error');
  } finally {
    autosaving = false;
    if (autosaveAgain || dirty) scheduleAutosave();
  }
}
function clearDirty() {
  dirty = false;
  saveToDeviceBtn.classList.remove('has-unsaved');
}

// ============================================================================================
// Presets (firmware 1.102, protocol 5). The unit keeps up to 16 setups and runs one at a time. Which slot is live and how
// many there are belong to the unit, not to a preset. A slot button makes the unit silence everything, load that slot and
// flash its number, then the editor loads what the unit now runs. Saving, Autosave, Download and Upload work on the slot in use.
// ============================================================================================
let presetSwitching = false;
const PRESET_SLOTS_MAX = 16; // the most slots the unit has, PRESET_SLOTS_MAX in the firmware

function presetsSupported() { return device.connected && device.protocolVersion >= 5; }
function noUnit() { return !device.connected; }
function presetsShown() { return noUnit() || presetsSupported(); } // the preset controls show with no unit too
function unitCanTakeAllPresets() { return presetsSupported() && device.protocolVersion >= 11; }

// ============================================================================================
// Preset names and the bundle name (firmware 2.8, protocol 12). Index 0-15 is a slot, 16 is the bundle, the set of presets in a zip.
// With a unit connected the names are the unit's: state.presetNames holds them and unitNames is what the unit holds. A name typed
// here waits in namesToSend until syncPresetNames writes it. A name that came with an uploaded preset file waits in namesAwaitSave
// until that preset is saved. With no unit the names are in the browser bank. A name is only a label, the unit never reads it.
// ============================================================================================
const BUNDLE_NAME_INDEX = PRESET_SLOTS_MAX;
let unitNames = null;
const namesToSend = new Map();
const namesAwaitSave = new Map();
let namesQueue = Promise.resolve();

function presetNamesShown() { return noUnit() || (presetsSupported() && device.protocolVersion >= 12); }

// What a name is kept as: printable ASCII, 24 characters at most, like a route's name. The placeholder of an unnamed slot (Preset 3)
// and the "Untitled Preset" that older files carry are no name.
function cleanName(name, index) {
  const clean = String(name ?? '').replace(/[^\x20-\x7E]/g, '?').trim().slice(0, PRESET_NAME_MAX_LEN).trim();
  if (clean === 'Untitled Preset' || (index < PRESET_SLOTS_MAX && clean === `Preset ${index + 1}`)) return '';
  return clean;
}

function nameAt(index) { return (noUnit() ? bank.names[index] : state.presetNames[index]) || ''; }

function setNameAt(index, name, awaitSave = false) {
  if (noUnit()) {
    if (name) bank.names[index] = name; else delete bank.names[index];
    return;
  }
  state.presetNames[index] = name;
  if (awaitSave) { namesAwaitSave.set(index, name); return; }
  namesAwaitSave.delete(index);
  namesToSend.set(index, name);
}

// The unit's names into state, nothing waiting to be sent.
async function refreshNames() {
  unitNames = null;
  namesToSend.clear();
  namesAwaitSave.clear();
  state.presetNames = Array(PRESET_NAME_COUNT).fill('');
  if (noUnit() || !presetNamesShown()) return;
  try {
    unitNames = await device.getPresetNames();
    state.presetNames = [...unitNames];
  } catch (err) { /* the boxes show no names. A name typed now reads the unit's names first. */ }
}

// Writes the names that wait to the unit, one after another. Returns whether all of them are written.
function syncPresetNames() {
  namesQueue = namesQueue.then(async () => {
    if (noUnit() || !presetNamesShown() || !namesToSend.size) return true;
    const sending = new Map(namesToSend);
    try {
      const current = unitNames || await device.getPresetNames();
      const next = [...current];
      const indexes = [];
      for (const [i, n] of sending) if ((current[i] || '') !== n) { next[i] = n; indexes.push(i); }
      if (indexes.length) await device.setPresetNames(next, indexes);
      unitNames = next;
      for (const [i, n] of sending) if (namesToSend.get(i) === n) namesToSend.delete(i);
      return true;
    } catch (err) {
      toast('Could not save the names to the unit', 'error');
      return false;
    }
  });
  return namesQueue;
}

// A name box was changed: the name is kept, the unit gets it, and every box for it shows what was kept.
function commitNameInput(input) {
  const index = parseInt(input.dataset.nameIndex, 10);
  const name = cleanName(input.value, index);
  if (name !== nameAt(index)) {
    setNameAt(index, name);
    if (noUnit()) {
      if (index === BUNDLE_NAME_INDEX) { bank.bundlePending = true; saveBank(); } else markDirty();
    } else {
      settleAutosave().then(syncPresetNames);
    }
    paintPresetRow();
  }
  document.querySelectorAll(`input[data-name-index="${index}"]`).forEach((el) => { el.value = name; });
}

// A Note to Feature, CC to Feature or Launchpad button set to Preset.
function presetMapped() {
  return state.noteMap.some((e) => e.action?.type === ACT.PRESET) || state.ccMap.some((e) => e.action?.type === ACT.PRESET) ||
    state.lpActions.some((a) => a?.type === ACT.PRESET);
}

// With several slots, a Preset mapping puts Preset on the front button, so any preset can always be left. The unit does the same.
function presetButtonForced() { return presetsSupported() && state.presets.slots > 1 && presetMapped(); }

function enforcePresetButton() {
  if (!presetButtonForced() || state.global.buttonAction === 12) return false;
  state.global.buttonAction = 12;
  return true;
}

async function refreshPresets() {
  if (noUnit()) { state.presets = offlinePresets(); return; }
  state.presets = { slots: 1, active: 0, used: 0 };
  if (!presetsSupported()) return;
  try { state.presets = await device.getPresets(); } catch (err) { /* the buttons stay hidden */ }
}

function presetRowHtml() {
  const p = state.presets;
  if (!presetsShown() || p.slots < 2) return '';
  const buttons = Array.from({ length: p.slots }, (_, i) => {
    const used = (p.used >> i) & 1;
    return `<button type="button" class="btn preset-slot${i === p.active ? ' active' : ''}${used ? '' : ' empty'}" data-preset-slot="${i}" title="${escapeHtml(slotTitle(i, p))}" aria-pressed="${i === p.active}"${used && canCopyPresets() ? ' draggable="true"' : ''}>${i + 1}</button>`;
  }).join('');
  const nameBox = presetNamesShown() ? `<input type="text" class="preset-name-input" maxlength="${PRESET_NAME_MAX_LEN}" placeholder="Preset ${p.active + 1}" value="${escapeHtml(nameAt(p.active))}" aria-label="Preset Name" data-name-index="${p.active}">` : '';
  const copy = canCopyPresets() ? '<button type="button" class="btn btn-ghost btn-tiny preset-copy" data-action="copyPresetTo" title="Copy the open preset into another slot. Right click a number to copy that one.">Copy To &rarr;</button>' : '';
  // The label and Copy To share one head: on a phone it is the top line with Copy To at its right end, wider it dissolves into the row.
  return `<div class="preset-row${p.slots > 14 ? ' preset-row-many' : ''}"><span class="preset-row-head"><span class="preset-row-label">Preset</span>${copy}</span>${buttons}${nameBox}</div>`;
}

// A slot button's tooltip, with the preset's name after it when it has one.
function slotTitle(i, p) {
  const used = (p.used >> i) & 1;
  const title = i === p.active ? `Preset ${i + 1} is live` : (used ? `Switch to preset ${i + 1}` : `Preset ${i + 1} is empty, switch to start it`);
  return nameAt(i) && presetNamesShown() ? `${title} (${nameAt(i)})` : title;
}

// After a save the slot in use holds a saved preset: restyle the buttons without redrawing the card under a field being edited.
function paintPresetRow() {
  globalCard.querySelectorAll('[data-preset-slot]').forEach((b) => {
    const i = parseInt(b.dataset.presetSlot, 10);
    b.classList.toggle('active', i === state.presets.active);
    b.classList.toggle('empty', !((state.presets.used >> i) & 1));
    b.setAttribute('aria-pressed', String(i === state.presets.active));
    b.title = slotTitle(i, state.presets);
  });
}

// The unit can switch preset by itself: the front button, or a mapped Note, CC or Launchpad button. The editor would then
// still show the old preset, and saving it would write that over the new one. So the status poll and every save check which
// slot is live first, and the editor loads what the unit runs.
async function adoptUnitPreset() {
  clearTimeout(autosaveTimer);
  const from = state.presets.active;
  const hadChanges = dirty;
  dirty = false;
  await loadFromDevice(true);
  if (hadChanges) toast(`The unit switched to preset ${state.presets.active + 1}, so the unsaved changes to preset ${from + 1} were not saved.`, 'warn');
}

// True when the unit still runs the preset the editor shows. If not, the editor is reloaded and false comes back.
async function unitStillOnPreset() {
  if (!presetsSupported() || state.presets.slots < 2) return true;
  try {
    const p = await device.getPresets();
    if (p.active === state.presets.active && p.slots === state.presets.slots) return true;
  } catch (err) {
    return true; // can't tell, the save goes ahead
  }
  await adoptUnitPreset();
  return false;
}

function checkUnitPreset(status) {
  if (!presetsSupported() || status.presetActive === undefined || presetSwitching || autosaving || updateInProgress) return;
  if (status.presetActive === state.presets.active && status.presetSlots === state.presets.slots) return;
  adoptUnitPreset();
}

async function settleAutosave() {
  clearTimeout(autosaveTimer);
  for (let i = 0; i < 20 && autosaving; i++) await new Promise((r) => setTimeout(r, 150));
  if (dirty) await autosave();
}

// The page stays scrolled where it was when the preset changes, so the same spot of two presets can be compared.
function keepScroll(y) {
  requestAnimationFrame(() => requestAnimationFrame(() => window.scrollTo(0, y)));
}

async function selectPreset(slot, dropChanges) {
  const y = window.scrollY;
  if (noUnit()) { selectOfflinePreset(slot); keepScroll(y); return; }
  if (!presetsSupported() || slot === state.presets.active || presetSwitching) return;
  if (dirty && !dropChanges) {
    if (autosaveSwitch.checked) await settleAutosave();
    if (dirty) { askSwitchWithChanges(slot); return; }
  }
  presetSwitching = true;
  try {
    await device.selectPreset(slot);
    await loadFromDevice(true);
    keepScroll(y);
  } catch (err) {
    toast('Could not switch preset', 'error');
    await refreshPresets();
    renderGlobalCard();
  } finally {
    presetSwitching = false;
  }
}

function askSwitchWithChanges(slot) {
  openDialog('Unsaved changes', `<p>Preset ${state.presets.active + 1} has changes that are not saved to the FoxWizard. Switching to preset ${slot + 1} drops them.</p>`, [
    { label: 'Stay', kind: 'ghost' },
    { label: 'Save, Then Switch', kind: 'primary', onClick: async () => { if (await saveToDevice()) selectPreset(slot, true); } },
    { label: 'Switch Without Saving', kind: 'accent', onClick: () => selectPreset(slot, true) }
  ]);
}

async function changePresetSlots(count) {
  if (noUnit()) { changeOfflineSlots(count); return; }
  if (!presetsSupported() || count === state.presets.slots) return;
  const was = state.presets.active;
  try {
    await device.setPresetSlots(count);
    await refreshPresets();
    if (state.presets.active !== was) { await loadFromDevice(true); return; } // the slot in use was cut, the unit moved to the last one
    enforcePresetButton(); // the unit did the same when a mapping is set
  } catch (err) {
    toast('Could not change the number of presets', 'error');
    await refreshPresets();
  }
  renderGlobalCard();
}

// ============================================================================================
// Dialog
// ============================================================================================
const dialogEl = document.getElementById('dialog');
const dialogTitle = document.getElementById('dialogTitle');
const dialogBody = document.getElementById('dialogBody');
const dialogActions = document.getElementById('dialogActions');
const dialogClose = document.getElementById('dialogClose');
dialogClose.addEventListener('click', () => closeDialog());

let dialogPersistent = false; // a window that can only be closed by one of its own buttons
function closeDialog() {
  const focused = document.activeElement;
  if (focused && dialogEl.contains(focused)) focused.blur(); // a name box still being typed in keeps what was typed
  dialogEl.hidden = true;
  dialogPersistent = false;
}

/** actions: [{ label, kind: 'primary'|'accent'|'ghost', href?, onClick? }]. Every action closes the dialog. */
function openDialog(title, bodyHtml, actions, options = {}) {
  dialogTitle.textContent = title;
  dialogBody.innerHTML = bodyHtml;
  dialogPersistent = !!options.persistent;
  dialogClose.hidden = !options.closeX; // the X at the top right
  dialogActions.innerHTML = '';
  dialogActions.hidden = actions.length === 0;
  for (const a of actions) {
    const el = document.createElement(a.href ? 'a' : 'button');
    el.className = `btn btn-${a.kind || 'ghost'}`;
    el.textContent = a.label;
    if (a.href) { el.href = a.href; el.target = '_blank'; el.rel = 'noopener'; } else { el.type = 'button'; }
    el.addEventListener('click', () => { closeDialog(); if (a.onClick) a.onClick(); });
    dialogActions.appendChild(el);
  }
  dialogEl.hidden = false;
  dialogActions.lastElementChild?.focus();
}

dialogEl.addEventListener('click', (e) => { if (e.target === dialogEl && !dialogPersistent) closeDialog(); });
document.addEventListener('keydown', (e) => { if (e.key === 'Escape' && !dialogEl.hidden && !dialogPersistent) closeDialog(); });

// ============================================================================================
// Firmware check
// firmware/firmware.json describes the newest firmware: { major, minor, bin, size, md5, host, bluetooth, previous }. host and bluetooth are
// the modules' own images, { version, bin, size, md5 }, which the FoxWizard passes on to the module (protocol 9). previous is the release
// before this one, the same shape, which the version in the connection pill offers as a roll back. publish_to_server.sh sets it at every
// publish from what the server had.
// Firmware older than FW_UPDATE_MIN can't update over MIDI, so it's updated once by hand with the
// FIRMWARE pads. Everything from FW_UPDATE_MIN on updates from the yellow pill.
// ============================================================================================
const FW_UPDATE_MIN = { major: 1, minor: 2 };
const FIRMWARE_DOWNLOAD_URL = 'https://woz.lol/foxwizard-midi-multitool-firmware/';
const FIRMWARE_DOWNLOAD_LABEL = 'woz.lol/foxwizard-midi-multitool-firmware';
const RECONNECT_WAIT_MS = 30000;
const MODULE_RESTART_WAIT_MS = 40000; // a module installs and restarts in a few seconds, the Bluetooth module's link needs a moment more

// Test channel: Patchling served from this computer (serve.sh) or opened with ?test offers the test
// builds in firmware/test/ (build_firmware.sh --test-channel), falling back to the live firmware if
// there are none. The live site never offers test builds.
const TEST_CHANNEL = ['localhost', '127.0.0.1', '[::1]'].includes(location.hostname) || new URLSearchParams(location.search).has('test');
let firmwareDir = 'firmware/';

let latestFirmware = null; // false if firmware.json couldn't be loaded
function fetchFirmwareJson(dir) {
  return fetch(`${dir}firmware.json`, { cache: 'no-store' })
    .then((r) => (r.ok ? r.json() : Promise.reject(new Error('firmware.json'))))
    .then((j) => { latestFirmware = j; firmwareDir = dir; });
}
const latestFirmwareReady = (TEST_CHANNEL ? fetchFirmwareJson('firmware/test/').catch(() => fetchFirmwareJson('firmware/')) : fetchFirmwareJson('firmware/'))
  .catch(() => { latestFirmware = false; });
if (TEST_CHANNEL) document.getElementById('testTag').hidden = false;

function compareVersion(a, b) { return a.major !== b.major ? a.major - b.major : a.minor - b.minor; }
function versionText(v) { return `v${v.major}.${v.minor}`; }
function deviceVersion() {
  const d = device.deviceInfo;
  return d ? { major: d.fwMajor, minor: d.fwMinor } : null;
}

/** The main firmware alone: 'current', 'updatable' (over MIDI), 'manual' (FIRMWARE pads), or 'unknown' (couldn't check). */
function mainFirmwareStatus() {
  const v = deviceVersion();
  if (!v || !latestFirmware) return 'unknown';
  if (compareVersion(v, latestFirmware) >= 0) return 'current';
  return compareVersion(v, FW_UPDATE_MIN) >= 0 ? 'updatable' : 'manual';
}

// The two modules a FoxWizard can have, each with its own firmware number. min is the first version that takes an update through the
// FoxWizard, an older one is flashed once over its own USB-C. target is the byte FW_BEGIN carries.
const MODULES = {
  host: { label: 'USB Host side', min: 10, target: 1, present: () => sidecarPresent, version: () => lastHostStatus?.hostFwVersion ?? 0 },
  bluetooth: { label: 'Bluetooth side', min: 2, target: 2, present: () => blePresent, version: () => bleInfo?.fw ?? 0 }
};
// Why a relayed module update was refused, the ACK's extra field.
const UPDATE_ERRORS = {
  0x70: "isn't connected",
  0x71: "didn't answer",
  0x72: 'has firmware too old to update from here. Flash it once over its own USB-C',
  0x73: 'is busy with a block',
  0x74: 'kept receiving damaged data',
  0x75: "wasn't ready"
};

/** The modules that are here, new enough to take an update from Patchling, and older than the newest. */
function moduleUpdates() {
  if (!latestFirmware || device.protocolVersion < 9) return [];
  return Object.keys(MODULES).filter((key) => {
    const m = MODULES[key], entry = latestFirmware[key];
    return entry && m.present() && m.version() >= m.min && m.version() < entry.version;
  });
}

/** The modules that are here and older than the newest but too old for that, they need a flash by hand once. */
function modulesNeedingFlash() {
  if (!latestFirmware) return [];
  return Object.keys(MODULES).filter((key) => {
    const m = MODULES[key], entry = latestFirmware[key];
    return entry && m.present() && m.version() > 0 && m.version() < m.min && m.version() < entry.version;
  });
}

/** 'current', 'updatable' (over MIDI, the main firmware or a module), 'manual' (FIRMWARE pads), or 'unknown' (couldn't check). */
function firmwareStatus() {
  const status = mainFirmwareStatus();
  if (status === 'current' && moduleUpdates().length) return 'updatable';
  return status;
}

function openUpdateDialog() {
  const unsavedWarning = dirty && mainFirmwareStatus() === 'updatable'
    ? `<p class="dialog-warn">You have changes that aren't saved to the FoxWizard. When it reconnects after the update, Patchling reloads its saved settings, which replaces them. Click Cancel, then Save to Device, to keep them.</p>`
    : '';
  const mainLine = mainFirmwareStatus() === 'updatable'
    ? `<p>This FoxWizard has firmware ${versionText(deviceVersion())}. Firmware ${versionText(latestFirmware)} is available.</p>`
    : '';
  // A unit that gets new main firmware first may have modules to update after it, which it can only say once it is back.
  const moduleKeys = moduleUpdates();
  const moduleLines = moduleKeys.length
    ? `<p>${mainLine ? 'Then, in this FoxWizard' : 'In this FoxWizard'}:</p><ul>${moduleKeys.map((key) => `<li>${MODULES[key].label}, version ${MODULES[key].version()} to ${latestFirmware[key].version}</li>`).join('')}</ul>`
    : '';
  const flashLines = modulesNeedingFlash().length
    ? `<p>The ${modulesNeedingFlash().map((key) => MODULES[key].label).join(' and ')} must be flashed once over ${modulesNeedingFlash().length > 1 ? 'their' : 'its'} own USB-C before ${modulesNeedingFlash().length > 1 ? 'they' : 'it'} can update from here.</p>`
    : '';
  const time = moduleKeys.includes('bluetooth') ? 'The Bluetooth side takes about a minute, the rest a few seconds.' : 'The update takes a few seconds.';
  openDialog('Firmware update', `
    ${mainLine}${moduleLines}${flashLines}
    <p>${time} Keep the FoxWizard plugged in until it finishes. Saved settings and routes are kept.</p>
    ${unsavedWarning}`,
  [
    { label: 'Cancel', kind: 'ghost' },
    { label: 'Update Now', kind: 'accent', onClick: runFirmwareUpdate }
  ]);
}

function openManualUpdateDialog() {
  openDialog('Firmware update', `
    <p>This FoxWizard has firmware ${versionText(deviceVersion())}, which did not yet have the easy-update ability. Firmware ${versionText(latestFirmware)} is available. If you would please update it manually this one time, it will update easily right here next time with just one click.</p>
    <ol>
      <li>Download the latest <code>.uf2</code> firmware file from <a href="${FIRMWARE_DOWNLOAD_URL}" target="_blank" rel="noopener">${FIRMWARE_DOWNLOAD_LABEL}</a>.</li>
      <li>Unplug the FoxWizard.</li>
      <li>Short the two pads labeled <strong>FIRMWARE</strong> on the circuit board together, with tweezers or a paperclip, and keep them shorted while you plug it into your computer.</li>
      <li>A drive named <strong>RPI-RP2</strong> appears. Release the short.</li>
      <li>Drag the <code>.uf2</code> file onto the RPI-RP2 drive. The FoxWizard restarts by itself when the copy finishes.</li>
    </ol>
    <p>Saved settings and routes are kept.</p>`,
  [
    { label: 'Close, Do This Later', kind: 'ghost' },
    { label: 'Get Firmware', kind: 'accent', href: FIRMWARE_DOWNLOAD_URL }
  ]);
}

function promptForFirmwareIfNeeded() {
  const status = firmwareStatus();
  if (status === 'updatable') openUpdateDialog();
  else if (status === 'manual') openManualUpdateDialog();
}

// Counts connections, so the update can wait for the device to come back after it restarts.
let connectionCount = 0;
let updateInProgress = false;

function waitForReconnect(fromCount, timeoutMs) {
  return new Promise((resolve) => {
    const started = Date.now();
    const timer = setInterval(() => {
      if (connectionCount > fromCount && device.connected) { clearInterval(timer); resolve(true); }
      else if (Date.now() - started > timeoutMs) { clearInterval(timer); resolve(false); }
    }, 200);
  });
}

// The main firmware, then each module that needs it. One overlay, one click. Each part is checked before the next starts, and the
// first that fails stops the rest, so the unit is never left with a half-done chain it doesn't say anything about.
async function runFirmwareUpdate() {
  if (!device.connected || !latestFirmware) return;
  updateInProgress = true;
  try {
    const hadModules = Object.keys(MODULES).filter((key) => MODULES[key].present());
    if (mainFirmwareStatus() === 'updatable') {
      if (!(await runMainUpdate())) return;
      // The unit takes a moment after a restart to hear its modules again.
      for (let i = 0; i < 8; i++) {
        await refreshModuleVersions();
        if (hadModules.every((key) => MODULES[key].present() && MODULES[key].version() > 0)) break;
        await new Promise((r) => setTimeout(r, 1000));
      }
    }
    for (const key of moduleUpdates()) {
      if (!(await runModuleUpdate(key))) return;
    }
  } finally {
    updateInProgress = false;
    hideOverlay();
    renderConnectionPill();
  }
}

/** Sends the main firmware (the newest, or the release a roll back goes to) and waits for the unit to come back. True when it did and has that version. */
async function runMainUpdate(entry = latestFirmware, rollBack = false) {
  const countBefore = connectionCount;
  showOverlay(rollBack ? 'Going back to the earlier firmware. Keep the FoxWizard plugged in.' : 'Updating firmware. Keep the FoxWizard plugged in.');
  try {
    const res = await fetch(`${firmwareDir}${entry.bin}`, { cache: 'no-store' });
    if (!res.ok) throw new Error('download');
    const bin = new Uint8Array(await res.arrayBuffer());
    if (bin.length !== entry.size) throw new Error('size');
    await device.updateFirmware(bin, entry.md5, (sent, total) => {
      overlayProgress.textContent = `${Math.floor((sent * 100) / total)}%`;
    });
  } catch (err) {
    if (!err.fwEndUnconfirmed) {
      toast(`${rollBack ? 'Going back' : 'Firmware update'} failed. The FoxWizard kept its current firmware.`, 'error');
      return false;
    }
    // The last step went unconfirmed, but the device may still be installing. Wait and see.
  }

  overlayText.textContent = 'Installing. The FoxWizard restarts by itself.';
  overlayProgress.textContent = '';
  const back = await waitForReconnect(countBefore, RECONNECT_WAIT_MS);
  if (!back) {
    toast("The FoxWizard didn't reconnect. Unplug it and plug it back in.", 'error');
    return false;
  }
  if (compareVersion(deviceVersion(), entry) !== 0) {
    toast(`${rollBack ? 'Going back' : 'Update'} didn't install, the FoxWizard still has ${versionText(deviceVersion())}`, 'error');
    return false;
  }
  toast(`Firmware ${rollBack ? 'rolled back' : 'updated'} to ${versionText(deviceVersion())}`, 'success');
  return true;
}

/** Reads the modules' versions now, for use while the regular status check is paused. */
async function refreshModuleVersions() {
  try {
    lastHostStatus = await device.getStatus();
    sidecarPresent = lastHostStatus.sidecar;
  } catch (err) { /* the next try will do */ }
  try {
    if (device.protocolVersion >= 8) {
      const info = await device.getSlots(bleGeneration);
      if (info) { blePresent = info.present; bleInfo = info; }
    }
  } catch (err) { /* same */ }
}

/** Waits for a module to report this version, as it does once it has restarted into the new firmware. */
async function waitForModuleVersion(key, version, timeoutMs) {
  const started = Date.now();
  while (Date.now() - started < timeoutMs) {
    await new Promise((r) => setTimeout(r, 1000));
    await refreshModuleVersions();
    if (MODULES[key].present() && MODULES[key].version() === version) return true;
  }
  return false;
}

/** Sends one module's firmware through the FoxWizard. True when the module reports the new version. */
async function runModuleUpdate(key, entry = latestFirmware[key], rollBack = false) {
  const m = MODULES[key];
  showOverlay(`${rollBack ? 'Going back on' : 'Updating'} the ${m.label}. Keep the FoxWizard plugged in.`);
  overlayProgress.textContent = '0%';
  try {
    const res = await fetch(`${firmwareDir}${entry.bin}`, { cache: 'no-store' });
    if (!res.ok) throw new Error('download');
    const bin = new Uint8Array(await res.arrayBuffer());
    if (bin.length !== entry.size) throw new Error('size');
    await device.updateFirmware(bin, entry.md5, (sent, total) => {
      overlayProgress.textContent = `${Math.floor((sent * 100) / total)}%`;
    }, m.target);
  } catch (err) {
    if (!err.fwEndUnconfirmed) {
      const why = UPDATE_ERRORS[err.extra];
      console.error(`${m.label} update`, err);
      // Anything without a plain reason shows its codes, so a report can say what happened.
      const code = why ? '' : ` (${err.status !== undefined ? `status ${err.status}, code ${err.extra}` : err.message})`;
      toast(`The ${m.label} ${rollBack ? 'roll back' : 'update'} failed${why ? `, it ${why}` : ''}. It kept its current firmware.${code}`, 'error');
      return false;
    }
    // The module may have installed it anyway. Wait and see.
  }
  overlayText.textContent = `Installing. The ${m.label} restarts by itself.`;
  overlayProgress.textContent = '';
  if (!(await waitForModuleVersion(key, entry.version, MODULE_RESTART_WAIT_MS))) {
    toast(`The ${m.label} didn't report the new version. Unplug the FoxWizard and plug it back in.`, 'error');
    return false;
  }
  toast(`${m.label} ${rollBack ? 'rolled back' : 'updated'} to version ${entry.version}`, 'success');
  return true;
}

// ============================================================================================
// Connection handling
// Green: connected, firmware up to date. Yellow: connected, firmware update available.
// Red: not connected, click to try again.
// ============================================================================================
const connectionPill = document.getElementById('connectionPill');
const factoryResetBtn = document.getElementById('factoryResetBtn'); // shows while connected, see its handler
const connectionLabel = document.getElementById('connectionLabel');
let connectionState = 'disconnected';

// Sidecar state, from GET_STATUS (firmware 1.4 and later), checked every 2 s while connected.
// Customers buy a FoxWizard or a Hella, so anything they see says "USB Host" or "the USB Host side",
// never "sidecar" or "module".
const SIDECAR_POLL_MS = 2000;
let sidecarPresent = false;
let sidecarHasTrs = true; // true once a TRS board is added on top of the bare sidecar module
let hostPortMask = 0; // bit 0 = a device on USB Host 1, up to bit 6 for USB Host 7
let hostSlots = 4;    // the USB Host slots the host brain has: 7 from host firmware 6, 4 before
// What the host brain says about its hubs (1.71, host firmware 4): jacks is how many downstream ports
// the attached hubs add up to, 0 with no hub. Until it says, all 4 USB Host ports show.
let hostHub = { known: false, jacks: 0, hubs: 0, waiting: 0 };
let hostPortsSeen = 0; // the most USB Host ports needed since connecting, so a chip doesn't vanish when a device is unplugged
let hostPortsShown = 4;
let hostRestartCount = null; // null until the first status after connecting, so only new restarts are announced
let lastHostStatus = null;   // newest GET_STATUS reply, for the badge click

// Bluetooth (2.2, protocol 8): the module is another thing a FoxWizard can have. It shows as a card and as BLE ports on the routes.
// BLE Host and USB Host 5-7 share slots, so the unit says who holds each and what they are called, and the ports read that.
let blePresent = false;
let bleInfo = null;   // the newest summary from the unit
let bleSlots = [];    // by host slot, 1-8, and 9 for BLE Device
let bleGeneration = -1;
let bleBusy = false;
const bluetoothRow = document.getElementById('bluetoothRow');

function escapeHtml(text) {
  return String(text).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
}

function bleRec(slot) { return bleSlots[slot] || null; }

// A port's label: the device's name when the unit knows it, else the port's own name. A Bluetooth device in USB Host 5 reads BLE Host.
function portLabel(p) {
  if (p.bleSlot === 9) return 'BLE Device';
  const slot = p.bleSlot || p.slot;
  const rec = slot ? bleRec(slot) : null;
  if (rec?.name && (rec.kind === 1 || rec.kind === 2)) return rec.name;
  if (p.bleSlot === 8 || rec?.kind === 2) return rec?.kind === 1 ? 'USB Host' : 'BLE Host';
  return p.label;
}

function portLive(p) {
  if (p.bleSlot === 9) return !!(blePresent && bleInfo?.deviceConnected);
  const slot = p.bleSlot || p.slot;
  const rec = slot ? bleRec(slot) : null;
  if (p.bleSlot === 8) return !!rec?.connected;
  if (p.slot && rec?.module) return !!rec.connected;
  return !!(p.slot && sidecarPresent && (hostPortMask & (1 << (p.slot - 1))));
}

function portTitle(p, live) {
  const slot = p.bleSlot || p.slot;
  const rec = slot ? bleRec(slot) : null;
  const kind = p.bleSlot === 9 ? 'BLE Device' : (rec?.kind === 1 && rec?.module) ? `USB device on the Bluetooth-side USB port (${p.label})` : (p.bleSlot === 8 || rec?.kind === 2) ? 'BLE Host' : p.label;
  const named = rec?.name && p.bleSlot !== 9 ? `: ${rec.name}` : '';
  return `${kind}${named}${live ? ', connected' : (named ? ', not connected now' : '')}`;
}

async function refreshBle() {
  if (bleBusy || !device.connected || device.protocolVersion < 8) return false;
  bleBusy = true;
  try {
    const info = await device.getSlots(bleGeneration);
    if (!info) return false;
    const before = blePresent;
    const hadBoardCheck = !!bleInfo?.boardCheck;
    let changed = false;
    blePresent = info.present;
    if (info.slots) { bleSlots = info.slots; changed = true; }
    bleGeneration = info.generation;
    bleInfo = info;
    if (blePresent !== before) {
      changed = true;
      toast(blePresent ? 'Bluetooth connected' : 'Bluetooth disconnected', blePresent ? 'success' : 'error');
    }
    if (info.boardCheck && !hadBoardCheck) toast("Bluetooth did not start properly, its light blinks red. It needs to be flashed again.", 'error');
    renderBluetoothRow();
    return changed;
  } catch (err) {
    return false;
  } finally {
    bleBusy = false;
  }
}

function resetBle() {
  blePresent = false;
  bleInfo = null;
  bleSlots = [];
  bleGeneration = -1;
  renderBluetoothRow();
}

// The slots a Bluetooth device may take, in the order the unit tries them.
const BLE_SLOT_ORDER = [8, 5, 6, 7];
const BLE_HOSTS_MAX = 2; // Bluetooth devices connected at once, BLE_HOSTS_MAX in the Bluetooth side's board_config.h

function renderBluetoothRow() {
  bluetoothRow.hidden = !blePresent;
  if (!blePresent || !bleInfo) { bluetoothRow.innerHTML = ''; return; }
  const i = bleInfo;
  // Only Bluetooth devices are listed here. A USB device on the Bluetooth-side USB port is a USB device, shown in the routes.
  const devices = BLE_SLOT_ORDER.map((slot) => ({ slot, rec: bleRec(slot) })).filter((d) => d.rec?.module && d.rec.kind === 2);
  const bleConnected = devices.filter((d) => d.rec.connected).length;
  const usbOn = (left) => BLE_SLOT_ORDER.some((s) => bleRec(s)?.kind === 1 && !!bleRec(s)?.module === left && bleRec(s)?.connected);
  const usbPlaces = [usbOn(false) && 'USB Host 5 to 7', usbOn(true) && 'the Bluetooth-side USB port'].filter(Boolean).join(' or ');
  const full = i.free === 0 && !i.learning;
  const state = i.radioOff
    ? 'Bluetooth radio off'
    : [
      // With the Bluetooth-side USB port as a Device, a computer on it and a Bluetooth phone or computer share one port
      `${i.usbHost ? 'BLE Device' : 'BLE Device or USB Device'}: ${i.deviceConnected ? 'connected' : 'waiting for a phone or computer'}`,
      `${bleConnected}/${BLE_HOSTS_MAX} Bluetooth devices connected`
    ].join(' · ');
  let note = '';
  if (i.radioOff) note = '<p class="ble-note">The Bluetooth radio is off. No Bluetooth devices connect and the FoxWizard is not visible to phones. Turn the radio on to use Bluetooth.</p>';
  else if (i.peripheral) note = '<p class="ble-note">Waiting for a phone or computer to connect to BLE Device. Your Bluetooth devices reconnect after a minute.</p>';
  else if (i.learning) note = '<p class="ble-note">Turn on the Bluetooth MIDI device you want to add and put it in pairing mode. It connects by itself and is remembered. This stops after a minute.</p>';
  else if (full) note = `<p class="ble-note ble-note-warn">${usbPlaces ? `Every slot is taken. Unplug a USB device from ${usbPlaces} first, then add the Bluetooth device.` : 'Every slot has a Bluetooth device. Forget one first.'}</p>`;
  bluetoothRow.innerHTML = `
    <div class="ble-row-header">
      <h2 class="ble-row-heading">BLUETOOTH</h2>
      <span class="ble-state">${state}</span>
      <button type="button" class="btn btn-ghost btn-tiny" data-ble-action="learn" ${full || i.radioOff ? 'disabled' : ''}>${i.learning ? 'Stop Adding' : 'Add Bluetooth Device'}</button>
    </div>
    <div class="ble-row-sub">
      ${devices.length ? `<ul class="ble-devices">${devices.map(({ slot, rec }) => `<li class="ble-device${rec.connected ? '' : ' ble-device-gone'}">
        <span class="ble-dot${rec.connected ? ' ble-dot-on' : ''}"></span><span>${escapeHtml(rec.name || 'Bluetooth device')}</span>
        <button type="button" class="btn btn-ghost btn-tiny" data-ble-forget="${slot}">Forget</button></li>`).join('')}</ul>` : ''}
      <div class="ble-switches">
        ${device.protocolVersion >= 10 ? `<label class="ble-usb" title="Turns Bluetooth off completely. With it off no Bluetooth device connects and phones cannot see the FoxWizard. Bluetooth restarts when this changes.">
          <span>Bluetooth Radio</span>
          <select data-ble-radio>
            <option value="0" ${i.radioOff ? '' : 'selected'}>On</option>
            <option value="1" ${i.radioOff ? 'selected' : ''}>Off</option>
          </select>
        </label>` : ''}
        <label class="ble-usb" title="The Bluetooth-side USB port. As a Host it plays USB MIDI devices, as a Device it is a USB MIDI port to a computer, the same port as BLE Device. Bluetooth restarts when this changes.">
          <span>USB Port</span>
          <select data-ble-usb>
            <option value="0" ${i.usbHost ? 'selected' : ''}>Host</option>
            <option value="1" ${i.usbHost ? '' : 'selected'}>Device</option>
          </select>
        </label>
      </div>
    </div>
    ${note}`;
}

bluetoothRow.addEventListener('change', async (e) => {
  const radio = e.target.closest('[data-ble-radio]');
  const select = radio || e.target.closest('[data-ble-usb]');
  if (!select) return;
  if (!device.connected) { toast('Not connected to a device', 'error'); return; }
  try {
    if (radio) {
      await device.bleAction(4, parseInt(select.value, 10));
      toast(`Bluetooth restarts ${select.value === '0' ? 'turned on. Your Bluetooth devices reconnect' : 'turned off. Devices on the Bluetooth-side USB port come back'} in a few seconds.`, 'success');
    } else {
      await device.bleAction(3, parseInt(select.value, 10));
      toast(`Bluetooth restarts with the Bluetooth-side USB port as a USB MIDI ${select.value === '0' ? 'Host' : 'Device'}. Its devices reconnect in a few seconds.`, 'success');
    }
  } catch (err) {
    toast("Bluetooth didn't answer", 'error');
  }
  setTimeout(refreshBle, 2500);
});

bluetoothRow.addEventListener('click', async (e) => {
  const learn = e.target.closest('[data-ble-action="learn"]');
  const forget = e.target.closest('[data-ble-forget]');
  if (!learn && !forget) return;
  if (!device.connected) { toast('Not connected to a device', 'error'); return; }
  try {
    if (learn) await device.bleAction(1, bleInfo?.learning ? 0 : 1);
    else await device.bleAction(2, parseInt(forget.dataset.bleForget, 10));
  } catch (err) {
    toast("Bluetooth didn't answer", 'error');
    return;
  }
  if (await refreshBle()) { renderRoutes(); renderConnectionPill(); }
});

function restartMessage(status) {
  switch (status.restartReason) {
    case 2: return `USB Host side restarted to recover: USB Host ${status.restartPort} stopped accepting data`;
    case 3: return 'USB Host side restarted to recover: USB data sequence error';
    case 4: return 'USB Host side reset its USB ports after a device change';
    case 5: return 'USB Host side restarted to recover: a USB device stalled';
    default: return 'USB Host side restarted to recover: its USB host stopped responding';
  }
}

// 1.63: the USB Host side's own report of its last restart, null when the firmware can't give one.
async function fetchHostReport() {
  const v = deviceVersion();
  if (!v || v.major < 1 || (v.major === 1 && v.minor < 63)) return null;
  try {
    const { bytes } = await device.getHostReport();
    return parseHostReport(bytes);
  } catch (err) { return null; }
}

async function showHostReport() {
  const report = await fetchHostReport();
  const text = hostReportText(report, `${restartMessage(lastHostStatus)}.\n${versionLine()}`);
  const pre = text.replace(/[&<>]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;' }[c]));
  openDialog('USB Host Side Report', `<pre class="host-report">${pre}</pre>`, [
    { label: 'Copy', kind: 'ghost', onClick: async () => { if (await copyText(text)) toast('Report copied', 'success'); } },
    { label: 'Close', kind: 'primary' }
  ]);
}

// Polls in a row that found no USB Host side. A host brain restarting is gone for a moment, so a
// couple of misses keep the ports showing instead of redrawing every route and back.
let sidecarMisses = 0;

async function refreshSidecarStatus() {
  if (!device.connected || updateInProgress || !overlay.hidden) return;
  let status;
  try { status = await device.getStatus(); } catch (err) { return; }
  if (status.sidecar) sidecarMisses = 0;
  else if (sidecarPresent && ++sidecarMisses < 3) return;
  const sidecarChanged = status.sidecar !== sidecarPresent;
  const trsChanged = status.hasTrs !== sidecarHasTrs;
  const portsChanged = status.hostPortMask !== hostPortMask;
  const waitingBefore = hostHub.waiting;
  sidecarPresent = status.sidecar;
  sidecarHasTrs = status.hasTrs;
  hostPortMask = status.hostPortMask;
  hostSlots = status.hostFwVersion >= 6 ? 7 : 4;
  hostHub = { known: status.sidecar && status.hubKnown, jacks: status.hubJacks, hubs: status.hubCount, waiting: status.hostWaiting };
  const hostShownChanged = updateHostPortsShown();
  if (hostHub.known && hostHub.waiting > waitingBefore) {
    toast(`${hostHub.waiting} USB device${hostHub.waiting > 1 ? 's' : ''} plugged in with no free USB Host port. ${hostHub.waiting > 1 ? 'They start' : 'It starts'} working when a port frees up.`, 'warn');
  }
  lastHostStatus = status;
  checkUnitPreset(status);
  const bleChanged = await refreshBle();
  if (status.sidecar) {
    if (hostRestartCount !== null && status.restartCount > hostRestartCount) {
      // USB driver resets (data sequence 3, device change 4) recover on their own: a brief yellow note.
      // Every other reason stays up in red until clicked.
      // The report arrives over the next second or two, after the restart itself.
      const time = new Date().toLocaleTimeString();
      setTimeout(async () => {
        const report = await fetchHostReport();
        const summary = hostReportSummary(report);
        const more = summary ? ` ${summary} Click the Connected badge for the full report.` : '';
        if (status.restartReason === 3 || status.restartReason === 4) {
          toast(`${restartMessage(status)}.${more}`, 'warn');
        } else {
          // Copy takes the whole report, with the versions, so a paste says everything.
          const headline = `${time} ${restartMessage(status)}.\n${versionLine()}`;
          toast(`${time} ${restartMessage(status)}.${more}`, 'error', true, report ? hostReportText(report, headline) : headline);
        }
      }, 2500);
    }
    hostRestartCount = status.restartCount;
  }
  updateClockReadout(status);
  if (sidecarChanged || trsChanged || hostShownChanged || bleChanged) {
    renderRoutes();
    renderClockRow();
    renderConnectionPill();
    if (sidecarChanged) toast(sidecarPresent ? 'USB Host side connected' : 'USB Host side disconnected', sidecarPresent ? 'success' : 'error');
  } else if (portsChanged) {
    updatePortChipsLive();
  }
}
setInterval(refreshSidecarStatus, SIDECAR_POLL_MS);

// The clock line follows the unit's tempo 4 times a second, so a tap or the Bpm keys show as they happen. Every status read starts
// the unit's load counts over, so each read adds them to Diagnostics.
const TEMPO_POLL_MS = 250;
let tempoReading = false;
async function refreshTempo() {
  if (tempoReading || document.hidden || !device.connected || updateInProgress || autosaving || !overlay.hidden) return;
  tempoReading = true;
  try {
    const status = await device.getStatus();
    diagStatus(status);
    clockReadout = { bpm: status.bpm, status: status.clockStatus };
    updateBpmDisplay();
  } catch (err) {
    // the 2 s check reports a unit that stopped answering
  } finally {
    tempoReading = false;
  }
}
setInterval(refreshTempo, TEMPO_POLL_MS);

document.getElementById('diagBtn').addEventListener('click', () => {
  diagOpen = !diagOpen;
  diagRender();
  if (diagOpen) document.getElementById('diagRow').scrollIntoView({ behavior: 'smooth', block: 'nearest' });
});
document.getElementById('diagRow').addEventListener('click', async (e) => {
  const action = e.target.closest('[data-diag]')?.dataset.diag;
  if (action === 'copy') { if (await copyText(diagText())) toast('Diagnostics copied', 'success'); }
  else if (action === 'clear') { diagLog.length = 0; diagTotals = diagFreshTotals(); diagRenderUnit(); diagRenderLog(); }
  else if (action === 'close') { diagOpen = false; diagRender(); }
});

function renderConnectionPill() {
  connectionPill.className = 'connection-pill';
  factoryResetBtn.hidden = connectionState !== 'connected';
  const s = connectionState;
  connectionPill.dataset.state = s;
  if (s === 'connected') {
    const status = firmwareStatus();
    const version = versionText(deviceVersion());
    if (status === 'updatable' || status === 'manual') {
      connectionPill.classList.add('outdated');
      connectionLabel.textContent = `Connected · Firmware ${version}${sidecarPresent ? ' · Host' : ''}${blePresent ? ' · Bluetooth' : ''} · Update`;
      connectionPill.title = `Click to update to firmware ${versionText(latestFirmware)}`;
    } else {
      connectionPill.classList.add('connected');
      connectionLabel.textContent = `Connected · Firmware ${version}${sidecarPresent ? ' · Host' : ''}${blePresent ? ' · Bluetooth' : ''}`;
      connectionPill.title = status === 'current' ? (canRollBack() ? 'Firmware is up to date. Click to go back to the release before it' : 'Firmware is up to date') : "Couldn't check for firmware updates";
    }
  } else if (s === 'connecting') {
    connectionPill.classList.add('connecting');
    connectionLabel.textContent = 'Connecting…';
    connectionPill.title = '';
  } else if (s === 'unsupported') {
    connectionPill.classList.add('disconnected');
    connectionLabel.textContent = isAppleMobile ? 'iPhone and iPad Need a Web MIDI App' : 'Web MIDI not supported. Use Chrome.';
    connectionPill.title = isAppleMobile ? 'Click for the apps that work' : '';
  } else if (s === 'denied') {
    connectionPill.classList.add('disconnected');
    connectionLabel.textContent = 'MIDI access denied';
    connectionPill.title = 'Click to try again';
  } else {
    connectionPill.classList.add('disconnected');
    connectionLabel.textContent = 'Not connected';
    connectionPill.title = 'Click to try connecting again';
  }
}

let portsViewNoUnit = true; // which port view the routes were last drawn for
device.addEventListener('status', async (e) => {
  connectionState = e.detail.state;
  if (connectionState !== 'connected') {
    hostRestartCount = null;
    lastHostStatus = null;
    hostHub = { known: false, jacks: 0, hubs: 0, waiting: 0 };
    sidecarMisses = 0;
    updateHostPortsShown();
    resetBle();
  }
  if (connectionState !== 'connected' && sidecarPresent) {
    sidecarPresent = false;
    hostPortMask = 0;
  }
  if (connectionState !== 'connected' && !portsViewNoUnit) goOffline();
  if ((connectionState !== 'connected') !== portsViewNoUnit) {
    portsViewNoUnit = connectionState !== 'connected';
    renderRoutes(); // the ports a unit lacks hide when it is connected, and all of them show when none is
  }
  renderConnectionPill();
  if (connectionState !== 'connected') return;

  connectionCount++;
  if (!updateInProgress) toast('Device connected', 'success');
  await refreshSidecarStatus();
  if (bankHasPending() && !updateInProgress && !offeringBank) await offerOfflinePresets(); // asks before anything made with no unit is replaced
  else await loadFromDevice(true);
  await latestFirmwareReady;
  renderConnectionPill();
  if (!updateInProgress) promptForFirmwareIfNeeded();
});

connectionPill.addEventListener('click', async () => {
  if (updateInProgress || connectionState === 'connecting') return;
  if (connectionState === 'unsupported') {
    if (isAppleMobile) window.open(APPLE_MOBILE_HELP, '_blank', 'noopener');
    else toast('Web MIDI needs Chrome or another Chromium-based browser', 'error');
    return;
  }
  if (connectionState !== 'connected') {
    await device.retryConnect();
    if (!device.connected) toast('No FoxWizard found. Check the USB cable.', 'error');
    return;
  }
  await latestFirmwareReady;
  if (sidecarPresent && lastHostStatus?.restartCount > 0) {
    await showHostReport();
    return;
  }
  const status = firmwareStatus();
  if (status === 'current') { if (canRollBack()) openRollBackDialog(); else toast(`Firmware ${versionText(deviceVersion())} is up to date`, 'success'); }
  else if (status === 'unknown') toast("Couldn't check for firmware updates", 'error');
  else promptForFirmwareIfNeeded();
});

// Roll back: the version in the connection pill, when firmware is up to date, offers the release before this one. Which release that is
// was set when the newest was published (firmware.json, previous).
function canRollBack() {
  const prev = latestFirmware && latestFirmware.previous;
  const v = deviceVersion();
  return !!(prev && v && compareVersion(v, prev) > 0);
}

/** The modules that go back with the main firmware: here, able to take an update through the FoxWizard, and not already on that version. */
function rollBackModules(prev) {
  if (device.protocolVersion < 9) return [];
  return Object.keys(MODULES).filter((key) => {
    const m = MODULES[key];
    return prev[key] && m.present() && m.version() >= m.min && m.version() !== prev[key].version;
  });
}

function openRollBackDialog() {
  const prev = latestFirmware.previous;
  const copy = allPresetsAvailable() ? 'Download All' : 'Download';
  const sides = rollBackModules(prev).map((key) => MODULES[key].label);
  const sidesLine = sides.length ? `<p>The ${sides.join(' and ')} go${sides.length > 1 ? '' : 'es'} back too.</p>` : '';
  const unsavedWarning = dirty
    ? `<p class="dialog-warn">You have changes that aren't saved to the FoxWizard. When it reconnects after going back, Patchling reloads its saved settings, which replaces them. Click Close, then Save to Device, to keep them.</p>`
    : '';
  openDialog('Firmware', `
    <p>This FoxWizard has firmware ${versionText(deviceVersion())}, the newest.</p>
    <p>If it is giving you trouble, you can go back to ${versionText(prev)}, the release before it. ${versionText(prev)} may not read settings and presets saved by ${versionText(deviceVersion())}, so click Presets, then ${copy}, first if you want a copy. Patchling will then offer the newest firmware again.</p>
    ${sidesLine}
    <p>Keep the FoxWizard plugged in until it finishes.</p>
    ${unsavedWarning}`,
  [
    { label: 'Close', kind: 'ghost' },
    { label: `Go Back to ${versionText(prev)}`, kind: 'accent', onClick: runRollBack }
  ]);
}

// Each module that goes back first, while the main firmware still passes it on, then the main firmware. The first part that fails stops the rest.
async function runRollBack() {
  if (!device.connected || !canRollBack()) return;
  const prev = latestFirmware.previous;
  updateInProgress = true;
  try {
    for (const key of rollBackModules(prev)) {
      if (!(await runModuleUpdate(key, prev[key], true))) return;
    }
    await runMainUpdate(prev, true);
  } finally {
    updateInProgress = false;
    hideOverlay();
    renderConnectionPill();
  }
}

// ============================================================================================
// Global settings card
// ============================================================================================
const globalCard = document.getElementById('globalSettingsCard');

const BUTTON_ACTIONS = [
  { value: 0, label: 'Panic (default)' },
  { value: 12, label: 'Preset', protocol: 5 },
  { value: 11, label: 'Looper', protocol: 4 },
  { value: 1, label: 'Pitch Up' },
  { value: 2, label: 'Pitch Down' },
  { value: 3, label: 'Mod' },
  { value: 4, label: 'CC Momentary' },
  { value: 5, label: 'CC Toggle' },
  { value: 6, label: 'Octave Up' },
  { value: 7, label: 'Octave Down' },
  { value: 8, label: 'Note Momentary' },
  { value: 9, label: 'Note Toggle' },
  { value: 10, label: 'Tap Tempo', protocol: 3 }
];

// Actions a connected device's firmware supports. Not connected, everything shows.
function availableButtonActions() {
  return BUTTON_ACTIONS.filter((a) => !a.protocol || !device.connected || device.protocolVersion >= a.protocol);
}

// C3 = 60 (Ableton/Logic/FL convention) — there's no universal standard for which octave number
// note 60 gets, so flag this if a different convention (e.g. Cubase-style C4=60) is expected.
const NOTE_LETTER_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
function noteName(n) {
  const octave = Math.floor(n / 12) - 2;
  return `${n} ${NOTE_LETTER_NAMES[n % 12]}${octave}`;
}
function noteSelectOptions(selected) {
  let opts = '';
  for (let n = 0; n <= 127; n++) opts += `<option value="${n}" ${selected === n ? 'selected' : ''}>${noteName(n)}</option>`;
  return opts;
}

function channelSelectOptions(selected) {
  let opts = '';
  for (let c = 1; c <= 16; c++) opts += `<option value="${c - 1}" ${selected === c - 1 ? 'selected' : ''}>${c}</option>`;
  opts += `<option value="16" ${selected === 16 ? 'selected' : ''}>All</option>`;
  return opts;
}

// Wraps a label+control pair so it can be centered as a single unit within a taller .mini-box —
// see the .mini-box-main CSS for how the centering (and, for boxes with a trailing .note-hint,
// bottom-pinning that hint) actually works.
function miniBoxMain(label, controlHtml) {
  return `<div class="mini-box-main"><p class="mini-box-label" title="${label}">${label}</p>${controlHtml}</div>`;
}

function renderGlobalCard() {
  const g = state.global;
  const isUsbAdaptor = g.mode === 0;

  let buttonExtraFields = '';
  if ([1, 2, 3].includes(g.buttonAction)) {
    // Pitch/Mod ramp length (buttonParamA, 1.58): 0 Instant, else a musical division + 1, the same
    // list the mapped ramps use, up to a whole bar.
    const lenOpt = (v, label) => `<option value="${v}" ${g.buttonParamA === v ? 'selected' : ''}>${label}</option>`;
    buttonExtraFields = `
      <div class="mini-box">${miniBoxMain('Length', `<select data-global-field="buttonParamA">${lenOpt(0, 'Instant')}${DIVISIONS.map((d, i) => lenOpt(i + 1, d)).join('')}</select>`)}</div>
      <div class="mini-box">${miniBoxMain('Channel', `<select data-global-field="buttonParamB">${channelSelectOptions(g.buttonParamB)}</select>`)}</div>`;
  } else if ([4, 5].includes(g.buttonAction)) {
    buttonExtraFields = `
      <div class="mini-box">${miniBoxMain('CC Number', `<input type="number" min="0" max="127" value="${g.buttonParamA}" data-global-field="buttonParamA">`)}</div>
      <div class="mini-box">${miniBoxMain('Channel', `<select data-global-field="buttonParamB">${channelSelectOptions(g.buttonParamB)}</select>`)}</div>`;
  } else if ([6, 7].includes(g.buttonAction)) {
    buttonExtraFields = `
      <div class="mini-box">${miniBoxMain('Behavior', `<select data-global-field="buttonToggleMomentary">
          <option value="0" ${g.buttonToggleMomentary == 0 ? 'selected' : ''}>Momentary</option>
          <option value="1" ${g.buttonToggleMomentary == 1 ? 'selected' : ''}>Toggle</option>
        </select>`)}</div>
      <div class="mini-box">${miniBoxMain('Channel', `<select data-global-field="buttonParamB">${channelSelectOptions(g.buttonParamB)}</select>`)}</div>`;
  } else if ([8, 9].includes(g.buttonAction)) {
    buttonExtraFields = `
      <div class="mini-box">${miniBoxMain('Note', `<select data-global-field="buttonParamA">${noteSelectOptions(g.buttonParamA)}</select>`)}</div>
      <div class="mini-box">${miniBoxMain('Channel', `<select data-global-field="buttonParamB">${channelSelectOptions(g.buttonParamB)}</select>`)}</div>`;
  } else if (g.buttonAction === 11) {
    buttonExtraFields = '';
  }

  const presetForced = presetButtonForced();
  const presetSlotsBox = presetsShown() ? `
      <div class="mini-box">
        ${miniBoxMain('Number of Preset Slots Total', `<select data-preset-slots>${Array.from({ length: 16 }, (_, i) => `<option value="${i + 1}" ${state.presets.slots === i + 1 ? 'selected' : ''}>${i + 1}</option>`).join('')}</select>`)}
      </div>` : '';

  const brightnessPct = g.ledBrightnessStep * 10;
  const knobAngle = -150 + (g.ledBrightnessStep / 10) * 300;
  const allCollapsed = state.routes.length > 0 && state.routes.every((r) => r._collapsed);

  renderClockRow();
  renderLooperRow();
  globalCard.innerHTML = `
    <div class="global-card-header">
      <h2 class="main-mode-heading">MAIN MODE</h2>
      <span class="route-header-spacer"></span>
      <span class="staple-toggle" id="masterStaple" data-action="toggleAllCollapsed" title="${allCollapsed ? 'All routes collapsed — click to open all' : 'Click to collapse all routes'}">${stapleSvg(allCollapsed)}</span>
      <button class="btn btn-icon btn-danger" id="resetAllBtn" title="Reset everything — clears all routes and restores default settings">${TRASH_SVG}</button>
    </div>
    <div class="mode-toggle-wrap">
        <div class="mode-toggle-labels">
          <div class="mode-toggle-side left ${isUsbAdaptor ? 'active' : ''}">
            <span class="mode-name">ADAPTOR</span>
            <span class="mode-desc">Factory default USB→DIN / DIN→USB Adaptor.</span>
          </div>
          <div class="mode-toggle-side right ${isUsbAdaptor ? '' : 'active'}">
            <span class="mode-name">ROUTER</span>
            <span class="mode-desc">DIN &amp; USB merged and broadcast to both ports.</span>
          </div>
        </div>
        <div class="mode-toggle" data-mode="${isUsbAdaptor ? 'usbAdaptor' : 'router'}" id="modeToggle" role="button" tabindex="0" aria-label="Toggle mode">
          <div class="mode-toggle-knob">${isUsbAdaptor ? SHARK_SVG : OCTOPUS_SVG}</div>
        </div>
        <p class="note-hint">Custom routes below override the main mode setting above.</p>
      </div>

    ${presetRowHtml()}

    <div class="settings-grid${buttonExtraFields && presetSlotsBox ? ' settings-grid-five' : ''}">
      <div class="mini-box">
        ${miniBoxMain('Button Action', `<select data-global-field="buttonAction" ${presetForced ? 'disabled title="A Preset mapping sets this"' : ''}>
          ${availableButtonActions().map((a) => `<option value="${a.value}" ${g.buttonAction === a.value ? 'selected' : ''}>${a.label}</option>`).join('')}
        </select>`)}
        ${presetForced ? '<p class="note-hint">Stays Preset while there are 2 or more presets and a Note, CC or Launchpad button is set to Preset.</p>' : ''}
      </div>
      ${buttonExtraFields}
      ${presetSlotsBox}
      <div class="mini-box lights-box">
        <div class="lights-info">
          <p class="mini-box-label">Lights</p>
          <div class="knob-readout" id="knobReadout">${brightnessPct}%</div>
        </div>
        <div class="knob" id="brightnessKnob">
          <div class="knob-indicator" style="transform: rotate(${knobAngle}deg)"></div>
        </div>
      </div>
    </div>
  `;

  wireModeToggle();
  wireKnob();
  wireGlobalHeader();
}

// ============================================================================================
// Looper row (green). Always shown: it records unrouted channels by default, so it works without
// changing Button Action. The single-button Looper gesture still needs Button Action set to
// Looper; everything else here is reachable from any route's Note/CC to Feature mapping too.
// ============================================================================================
const looperRow = document.getElementById('looperRow');

// Whether the looper is reachable at all right now: Button Action set to it, or mapped on any
// Note/CC to Feature entry or Launchpad button (all three lists are global, shared by the whole
// device, like the firmware's own tables). Until one of these is true there's nothing to record
// with, so the row stays collapsed to just its title, hint and Looper Button instead of showing dead settings. The hint goes once something activates the Looper.
function looperMapped() {
  // A mapping only counts while some route has that feature switched on, so the default
  // Launchpad table's two Looper buttons don't count with no Launchpad route.
  const featureOn = (bit) => state.routes.some((r) => r.features & bit);
  return state.global.buttonAction === 11 || (state.looper.trigger?.triggerType || 0) !== 0 ||
    (featureOn(FEATURE.LAUNCHPAD) && state.lpActions.some(usesLooper)) ||
    (featureOn(FEATURE.NOTE_TO_CC) && state.noteMap.some((e) => usesLooper(e.action))) ||
    (featureOn(FEATURE.CC_MAP) && state.ccMap.some((e) => usesLooper(e.action)));
}

// The looper's own one-button trigger: a note or CC that works like the front button in Looper
// mode. Shown even while the row is collapsed, since setting it is itself a way in.
function looperTriggerHtml() {
  const t = state.looper.trigger || noTrigger();
  const opt = (v, cur, label) => `<option value="${v}" ${cur === v ? 'selected' : ''}>${label}</option>`;
  let channels = opt(16, t.triggerChannel, 'Any');
  for (let c = 0; c < 16; c++) channels += opt(c, t.triggerChannel, c + 1);
  const number = t.triggerType === 1
    ? `<select data-looper-trigger="triggerNumber">${noteSelectOptions(t.triggerNumber)}</select>`
    : `<input type="number" min="0" max="127" value="${t.triggerNumber}" data-looper-trigger="triggerNumber">`;
  return `<div class="looper-trigger">
      <span class="looper-trigger-label">Looper Button</span>
      <select data-looper-trigger="triggerType">${opt(0, t.triggerType, 'None')}${opt(1, t.triggerType, 'Note')}${opt(2, t.triggerType, 'CC')}</select>
      ${t.triggerType ? `<select data-looper-trigger="triggerChannel" title="Channel">${channels}</select>${number}` : ''}
      <button type="button" class="btn btn-ghost btn-tiny" data-action="learnLooperTrigger">Learn</button>
    </div>`;
}

looperRow.addEventListener('change', (e) => {
  const field = e.target.dataset.looperTrigger;
  if (!field) return;
  const t = (state.looper.trigger = state.looper.trigger || noTrigger());
  let v = parseInt(e.target.value, 10);
  if (Number.isNaN(v)) return;
  t[field] = field === 'triggerNumber' ? Math.min(127, Math.max(0, v)) : v;
  markDirty();
  renderRoutes(); // the trigger can make the looper reachable, which the route Looper switches follow
});

looperRow.addEventListener('click', async (e) => {
  const btn = e.target.closest('[data-action="learnLooperTrigger"]');
  if (!btn) return;
  if (!device.connected) { toast('Not connected to a device', 'error'); return; }
  btn.disabled = true;
  btn.textContent = 'Play a note or move a control…';
  try {
    const r = await device.learn();
    state.looper.trigger = { triggerType: r.type, triggerChannel: r.channel, triggerNumber: r.number };
    markDirty();
    toast(`Learned ${r.type === 1 ? `note ${noteName(r.number)}` : `CC ${r.number}`} on channel ${r.channel + 1}`, 'success');
  } catch (err) {
    toast('Nothing heard in 10 seconds', 'error');
  }
  renderRoutes();
});

function renderLooperRow() {
  looperRow.hidden = false;
  const l = state.looper;
  const mapped = looperMapped();
  const opt = (v, cur, label) => `<option value="${v}" ${cur === v ? 'selected' : ''}>${label}</option>`;
  // Title at top, control under — same shape as the Length/Quantize boxes beside them, instead of
  // the switch's own inline label making these four look like a different kind of control.
  const sw = (field, on, off = false) => `<label class="switch switch-green looper-switch">
      <input type="checkbox" data-looper-field="${field}" ${on ? 'checked' : ''} ${off ? 'disabled' : ''}>
      <span class="switch-track"><span class="switch-thumb"></span></span>
    </label>`;
  looperRow.innerHTML = `
    <div class="looper-row-header">
      <h2 class="looper-row-heading">LOOPER</h2>
      ${mapped ? '' : '<p class="note-hint">The Looper needs something to activate it. For a one-button looper, press Learn below then press a key or button on your MIDI controller. Or, set the Button Action to Looper above. For advanced controls, use CC to Feature or Note to Feature in a Route.</p>'}
      ${looperTriggerHtml()}
    </div>
    ${mapped ? `<div class="looper-settings">${[
      ['Length', `<select data-looper-field="bars">${opt(0, l.bars, 'Free')}${Array.from({ length: 16 }, (_, k) => opt(k + 1, l.bars, `${k + 1} bar${k ? 's' : ''}`)).join('')}</select>`],
      ['Quantize', `<select data-looper-field="quantize">${opt(-1, l.quantize, 'Off')}${DIVISIONS.map((d, i) => opt(i, l.quantize, d)).join('')}</select>`],
      // Swings the Quantize grid, every second line later. Greyed while Quantize is Off, there is no grid to swing.
      ['Quantize Swing', `<select data-looper-field="quantizeSwing" ${l.quantize < 0 ? 'disabled' : ''}>${SWING_AMOUNTS.map(([v, lab]) => opt(v, l.quantizeSwing || 0, lab)).join('')}</select>`, l.quantize < 0 ? 'Not used while Quantize is Off.' : ''],
      // Record After Routes and Record Unrouted Notes sit side by side. With Record After Routes on, the loop already records
      // everything the FoxWizard sends, so Record Unrouted Notes has nothing left to add and is greyed instead of hidden.
      ['Record After Routes', sw('recordAfter', !l.recordInputs)],
      ['Record Unrouted Notes', sw('loopUnrouted', l.loopUnrouted, !l.recordInputs), !l.recordInputs ? 'Not used while Record After Routes is on, the loop records everything the FoxWizard sends.' : ''],
      ['Auto Overdub', sw('autoOverdub', l.autoOverdub)],
      // Off, a double press clears: said in red after the title, on its next line when the title's line is full. It stays in the
      // title track, which the row's tallest title sets, so no box grows.
      ['Hold Clears', sw('holdClears', l.holdClears), '', l.holdClears ? '' : ' <span class="looper-cell-sub">2X Clears</span>'],
      ['Record CC, Bend & Pressure', sw('recordCcs', l.recordCcs !== false)],
      ['Restart on Clock Start', sw('restartOnStart', !!l.restartOnStart)]
    ].map(([title, control, offReason, sub = '']) => `<div class="looper-cell${offReason ? ' looper-cell-off' : ''}" ${offReason ? `title="${offReason}"` : ''}><p class="looper-cell-title">${title}${sub}</p><div class="looper-cell-control">${control}</div></div>`).join('')}</div>` : ''}`;
}

looperRow.addEventListener('change', (e) => {
  const field = e.target.dataset.looperField;
  if (!field) return;
  const l = state.looper;
  if (field === 'recordAfter') l.recordInputs = !e.target.checked; // on records what the routes send
  else if (e.target.type === 'checkbox') l[field] = e.target.checked;
  else l[field] = parseInt(e.target.value, 10);
  markDirty();
  renderLooperRow();
  renderClockRow();
});

// ============================================================================================
// Global clock row (red). Shows while something uses the clock: for now the Tap Tempo button,
// later the looper and timed route features.
// ============================================================================================
const clockRow = document.getElementById('clockRow');
let clockReadout = { bpm: null, status: 0 };

function clockRowActive() {
  const featureOn = (bit) => state.routes.some((r) => r.features & bit);
  const isRamp = (a) => a && [ACT.PITCH_RAMP, ACT.MOD_RAMP, ACT.CC_RAMP].includes(a.type) && a.b > 0;
  const rampMapped = (featureOn(FEATURE.LAUNCHPAD) && state.lpActions.some(isRamp)) ||
    (featureOn(FEATURE.NOTE_TO_CC) && state.noteMap.some((e) => isRamp(e.action))) ||
    (featureOn(FEATURE.CC_MAP) && state.ccMap.some((e) => isRamp(e.action)));
  return [1, 2, 3].includes(state.global.buttonAction) || rampMapped ||
    state.global.buttonAction === 10 || state.global.buttonAction === 11 ||
    state.looper.quantize >= 0 || state.looper.bars > 0 || // the looper needs a clock either way it's triggered now
    state.routes.some((r) => r.arpSlot || (r.features & (FEATURE.ECHO | FEATURE.STUTTER)));
}

const CLOCK_SOURCE_AUTO = 15; // Clock: follow the clock of any port while one arrives, lead with its own while none does (1.92)

// The Bluetooth ports are left out: the unit follows ports 1 to 14 only, and BLE Device's value would be 15, which is Auto.
function clockSourceOptions(g) {
  const ports = PORTS.filter((p) => p.input && !p.ble && (!p.sidecar || sidecarPortShown(p, false) || g.clockSource === p.bit + 1));
  return [`<option value="0" ${g.clockSource === 0 ? 'selected' : ''}>FoxWizard is master</option>`,
    `<option value="${CLOCK_SOURCE_AUTO}" ${g.clockSource === CLOCK_SOURCE_AUTO ? 'selected' : ''}>Auto</option>`]
    .concat(ports.map((p) => `<option value="${p.bit + 1}" ${g.clockSource === p.bit + 1 ? 'selected' : ''}>Follow ${p.label}</option>`))
    .join('');
}

// How hard the main loop worked in the last couple of seconds (1.83): the longest pass round it, then
// anything worth knowing, like input held back because an output queue was filling.

function clockStatusText() {
  if (!device.connected) return '';
  const { status } = clockReadout;
  const port = PORTS.find((p) => p.bit + 1 === state.global.clockSource);
  if (state.global.clockSource === CLOCK_SOURCE_AUTO && status === 4) return 'Auto, leading with its own clock';
  if (state.global.clockSource === CLOCK_SOURCE_AUTO && status === 2) return 'Auto, following the clock that arrives';
  if (status === 1) return 'Master';
  if (status === 2) return `Following ${port ? port.label : ''}`;
  if (status === 3) return `No clock from ${port ? port.label : 'that port'}`;
  return 'Save to Device to start the clock';
}

// The BPM box's big number: the tempo running on the unit, as a red LED matrix, each digit 4 dots wide and 7 tall, 3 places
// with unused places dark. One SVG with a fixed shape, so the dots stay square at every size. Dashes while no tempo runs.
const LED_DIGITS = {
  0: ['.##.', '#..#', '#..#', '#..#', '#..#', '#..#', '.##.'],
  1: ['..#.', '.##.', '..#.', '..#.', '..#.', '..#.', '.###'],
  2: ['.##.', '#..#', '...#', '..#.', '.#..', '#...', '####'],
  3: ['.##.', '#..#', '...#', '.##.', '...#', '#..#', '.##.'],
  4: ['...#', '..##', '.#.#', '#..#', '####', '...#', '...#'],
  5: ['####', '#...', '###.', '...#', '...#', '#..#', '.##.'],
  6: ['.##.', '#...', '#...', '###.', '#..#', '#..#', '.##.'],
  7: ['####', '...#', '...#', '..#.', '.#..', '.#..', '.#..'],
  8: ['.##.', '#..#', '#..#', '.##.', '#..#', '#..#', '.##.'],
  9: ['.##.', '#..#', '#..#', '.###', '...#', '...#', '.##.'],
  '-': ['....', '....', '....', '####', '....', '....', '....']
};
function ledMatrixSvg(text) {
  let lit = '';
  let dark = '';
  text.padStart(3, ' ').slice(-3).split('').forEach((ch, i) => {
    const rows = LED_DIGITS[ch];
    for (let y = 0; y < 7; y++) {
      for (let x = 0; x < 4; x++) {
        const dot = `<rect x="${(i * 5 + x) * 10 + 1}" y="${y * 10 + 1}" width="8" height="8" rx="1"/>`;
        if (rows && rows[y][x] === '#') lit += dot; else dark += dot;
      }
    }
  });
  return `<svg class="led-matrix" viewBox="0 0 140 70" preserveAspectRatio="xMinYMid meet" aria-hidden="true"><g class="led-off">${dark}</g><g class="led-on">${lit}</g></svg>`;
}
function bpmDisplayHtml() {
  const { bpm, status } = clockReadout;
  const running = device.connected && bpm > 0 && [1, 2, 4].includes(status);
  const label = running ? `${bpm} BPM` : 'No tempo running';
  return `<div class="bpm-led" role="img" aria-label="${label}">${ledMatrixSvg(running ? String(bpm) : '---')}</div><p class="bpm-status">${escapeHtml(clockStatusText())}</p>`;
}
let bpmDisplayShown = '';
function updateBpmDisplay() {
  const el = document.getElementById('bpmDisplay');
  if (!el) return;
  const html = bpmDisplayHtml();
  if (html === bpmDisplayShown && el.childElementCount) return; // 4 reads a second, drawn only when something changed
  bpmDisplayShown = html;
  el.innerHTML = html;
}

function renderClockRow() {
  clockRow.hidden = false;
  const relevant = clockRowActive();
  clockRow.classList.toggle('clock-row-dim', !relevant);
  const g = state.global;
  if (!relevant) {
    clockRow.innerHTML = `
      <div class="clock-row-header">
        <h2 class="clock-row-heading">GLOBAL CLOCK</h2>
        <span class="clock-readout">Nothing using the clock yet &middot; BPM ${g.bpm}</span>
      </div>`;
    return;
  }
  const auto = g.clockSource === CLOCK_SOURCE_AUTO;
  const master = g.clockSource === 0 || auto; // the FoxWizard's own tempo and clock out matter here
  const opt = (v, cur, label) => `<option value="${v}" ${cur === v ? 'selected' : ''}>${label}</option>`;
  let beats = '';
  for (let n = 1; n <= 16; n++) beats += opt(n, g.beatsPerBar, n);
  const units = [2, 4, 8, 16].map((u) => opt(u, g.beatUnit, u)).join('');
  let tapChannels = opt(16, g.tapChannel, 'Any');
  for (let c = 0; c < 16; c++) tapChannels += opt(c, g.tapChannel, c + 1);
  const tapNumberField = g.tapType === 1
    ? `<select data-clock-field="tapNumber">${noteSelectOptions(g.tapNumber)}</select>`
    : `<input type="number" min="0" max="127" value="${g.tapNumber}" data-clock-field="tapNumber">`;

  clockRow.innerHTML = `
    <div class="clock-row-header">
      <h2 class="clock-row-heading">GLOBAL CLOCK</h2>
    </div>
    <div class="settings-grid">
      <div class="mini-box bpm-box${master ? ' bpm-box-tap' : ''}"${master ? ' title="Tap or click anywhere in this box, away from the number field and its buttons, to tap a tempo"' : ''}>
        <div class="mini-box-main"><p class="mini-box-label">BPM${master ? ' <span class="bpm-tap-label">(Tap)</span>' : ''}</p><div class="bpm-face">
          <div class="bpm-display" id="bpmDisplay">${bpmDisplayHtml()}</div>
          <div class="bpm-set">
            <input type="number" min="20" max="300" value="${g.bpm}" data-clock-field="bpm" title="The BPM that is saved" ${master ? '' : 'disabled'}>
            <button type="button" class="bpm-step" data-bpm-step="-1" aria-label="BPM Down" ${master ? '' : 'disabled'}><svg viewBox="0 0 12 12" aria-hidden="true"><path d="M2.5 4.5l3.5 3.5 3.5-3.5"/></svg></button>
            <button type="button" class="bpm-step" data-bpm-step="1" aria-label="BPM Up" ${master ? '' : 'disabled'}><svg viewBox="0 0 12 12" aria-hidden="true"><path d="M2.5 7.5l3.5-3.5 3.5 3.5"/></svg></button>
          </div>
        </div></div>
        ${auto ? '<p class="note-hint">Used while no clock arrives. A clock that arrives sets it.</p>' : (master ? '' : '<p class="note-hint">Set by the clock it follows.</p>')}</div>
      <div class="mini-box">${miniBoxMain('Clock', `<select data-clock-field="clockSource">${clockSourceOptions(g)}</select>`)}
        ${master
          ? `<label class="switch switch-red clock-send"><input type="checkbox" data-clock-field="clockOut" ${g.clockOut ? 'checked' : ''}><span class="switch-track"><span class="switch-thumb"></span></span><span class="switch-label">Send Clock to every port</span></label>`
          : '<p class="note-hint">Clock from every other port is ignored.</p>'}
        ${auto ? '<p class="note-hint">Follows the first port that sends a clock. Runs its own clock while none does.</p>' : ''}</div>
      <div class="mini-box">${miniBoxMain('Time Signature', `<div class="time-sig">
          <select data-clock-field="beatsPerBar">${beats}</select><span>/</span><select data-clock-field="beatUnit">${units}</select>
        </div>`)}</div>
      <div class="mini-box">${miniBoxMain('Tap Tempo Trigger', `<div class="tap-trigger">
          <select data-clock-field="tapType">${opt(0, g.tapType, 'None')}${opt(1, g.tapType, 'Note')}${opt(2, g.tapType, 'CC')}</select>
          ${g.tapType ? `<select data-clock-field="tapChannel" title="Channel">${tapChannels}</select>${tapNumberField}` : ''}
          <button type="button" class="btn btn-ghost btn-tiny" data-action="learnTap">Learn</button>
        </div>`)}</div>
    </div>`;
}

// A tempo set on the FoxWizard itself (tap tempo, a Free loop) shows here too. Only a change on the
// device is taken, so a BPM typed here and not saved yet isn't overwritten.
// A tempo changed on the unit (Tap or the BPM keys) is live, like Live Ch: the clock line shows it, and the BPM box, the editor
// and every save keep the tempo last set here. Nothing done on the unit marks Patchling unsaved or starts an autosave, so a power
// cycle always brings back what Patchling saved.
function updateClockReadout(status) {
  diagStatus(status);
  clockReadout = { bpm: status.bpm, status: status.clockStatus };
  updateBpmDisplay();
}

// ============================================================================================
// Scale row (yellow). Shows while a route has Scale on: the key, and the scale on a piano and a
// guitar neck side by side.
// ============================================================================================
const scaleRow = document.getElementById('scaleRow');
const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];

// The row always shows. Root and scale only apply, and only color the graphics, while a route has
// Scale on. Notes the FoxWizard sends to the computer show live either way.
function scaleInUse() {
  return state.routes.some((r) => r.features & FEATURE.SCALE);
}

function scalePitchClasses() {
  if (!scaleInUse()) return new Set();
  const steps = SCALES[state.scale.scaleType]?.steps || SCALES[0].steps;
  return new Set(steps.map((s) => (s + state.scale.root) % 12));
}

// Held notes from the FoxWizard's USB output, note number -> the channels holding it. As on a synth, a Note Off ends the note on
// its channel however many Note Ons came before it, so a loop that plays the same key twice never leaves it drawn down.
const liveNotes = new Map();

// Both graphics share one viewBox height and one top line (GRAPHIC_TOP), so at the same rendered
// height the piano's top lines up with the guitar nut.
const GRAPHIC_TOP = 10;
const GRAPHIC_HEIGHT = 91;
const PRESSED_STROKE = '#0f172a';

// Two octaves from C. Scale notes yellow, the root orange. A held note (shown by note % 24) gets a dark
// inner outline, so the key looks pressed.
// The piano's keys play C3 to B4 (48-71, middle C and the octave below) on every port and channel.
const pianoPointers = new Map(); // pointerId -> note held down
scaleRow.addEventListener('pointerdown', (e) => {
  const key = e.target.closest('.scale-piano [data-note]');
  if (!key || !device.connected) return;
  e.preventDefault();
  const note = parseInt(key.dataset.note, 10);
  pianoPointers.set(e.pointerId, note);
  device.playNote(true, note);
});
function pianoRelease(e) {
  const note = pianoPointers.get(e.pointerId);
  if (note === undefined) return;
  pianoPointers.delete(e.pointerId);
  device.playNote(false, note);
}
document.addEventListener('pointerup', pianoRelease);
document.addEventListener('pointercancel', pianoRelease);

function pianoSvg(pcs, root, held) {
  const whitePcs = [0, 2, 4, 5, 7, 9, 11];
  const blackPcs = { 1: 0, 3: 1, 6: 3, 8: 4, 10: 5 }; // black key pc: the white key index it sits after
  const W = 18, H = 70, BW = 11, BH = 44, Y = GRAPHIC_TOP;
  const fill = (pc, black) => pc === root ? '#f97316' : pcs.has(pc) ? (black ? '#ca8a04' : '#fde047') : (black ? '#1f2937' : '#f8fafc');
  const pressed = (x, w, h) => `<rect x="${x + 1.5}" y="${Y + 1.5}" width="${w - 3}" height="${h - 3}" rx="1.5" fill="none" stroke="${PRESSED_STROKE}" stroke-width="3"/>`;
  let keys = '';
  for (let o = 0; o < 2; o++) {
    whitePcs.forEach((pc, i) => {
      const x = (o * 7 + i) * W;
      keys += `<rect x="${x}" y="${Y}" width="${W}" height="${H}" rx="2" fill="${fill(pc, false)}" stroke="#334155" stroke-width="1" data-note="${48 + o * 12 + pc}"/>`;
      if (held.has(o * 12 + pc)) keys += pressed(x, W, H);
    });
  }
  for (let o = 0; o < 2; o++) {
    for (const [pcText, after] of Object.entries(blackPcs)) {
      const pc = Number(pcText);
      const x = (o * 7 + after + 1) * W - BW / 2;
      keys += `<rect x="${x}" y="${Y}" width="${BW}" height="${BH}" rx="2" fill="${fill(pc, true)}" stroke="#0f172a" stroke-width="1" data-note="${48 + o * 12 + pc}"/>`;
      // Dark outline on a highlighted black key, light on a plain one where dark wouldn't show.
      const stroke = (pc === root || pcs.has(pc)) ? PRESSED_STROKE : '#e2e8f0';
      if (held.has(o * 12 + pc)) keys += `<rect x="${x + 1.5}" y="${Y + 1.5}" width="${BW - 3}" height="${BH - 3}" rx="1.5" fill="none" stroke="${stroke}" stroke-width="2.5"/>`;
    }
  }
  return `<svg class="scale-piano" viewBox="-1 0 ${14 * W + 2} ${GRAPHIC_HEIGHT}" role="img" aria-label="Scale on a piano">${keys}</svg>`;
}

// Standard tuning, high E on top like a tab. Frets 0-12, spaced like a real neck: fret n sits at
// 1 - 2^(-n/12) of the scale length, so the 12th is halfway. Scale notes yellow, the root orange. A
// held note marks every octave of it on the neck: an inner dark outline on its dot, or an outlined
// empty dot where it isn't in the scale. The outline is drawn inside the dot, which keeps its size.
const GUITAR_TUNING = [64, 59, 55, 50, 45, 40];
const GUITAR_FRETS = 12;
const DOT_R = 5;
const HELD_STROKE = 3;

function guitarSvg(pcs, root, held, viewWidth) {
  const SH = 13, X0 = 22, Y0 = GRAPHIC_TOP, RIGHT_PAD = 8;
  const neck = viewWidth - X0 - RIGHT_PAD;
  const fretX = (n) => X0 + neck * (1 - Math.pow(2, -n / 12)) / (1 - Math.pow(2, -GUITAR_FRETS / 12));
  const dotX = (f) => (f === 0 ? X0 - 11 : (fretX(f - 1) + fretX(f)) / 2);
  const heldPcs = new Set([...held].map((n) => n % 12));
  const markerY = Y0 + 5 * SH + 9;
  let g = '';
  for (let f = 0; f <= GUITAR_FRETS; f++) g += `<line x1="${fretX(f)}" y1="${Y0}" x2="${fretX(f)}" y2="${Y0 + 5 * SH}" stroke="${f === 0 ? '#e2e8f0' : '#475569'}" stroke-width="${f === 0 ? 3 : 1}"/>`;
  GUITAR_TUNING.forEach((_, s) => { g += `<line x1="${X0}" y1="${Y0 + s * SH}" x2="${fretX(GUITAR_FRETS)}" y2="${Y0 + s * SH}" stroke="#94a3b8" stroke-width="${0.6 + s * 0.25}"/>`; });
  for (const f of [3, 5, 7, 9]) g += `<circle cx="${dotX(f)}" cy="${markerY}" r="2.5" fill="#475569"/>`;
  g += `<circle cx="${dotX(12) - 5}" cy="${markerY}" r="2.5" fill="#475569"/><circle cx="${dotX(12) + 5}" cy="${markerY}" r="2.5" fill="#475569"/>`;
  GUITAR_TUNING.forEach((open, s) => {
    for (let f = 0; f <= GUITAR_FRETS; f++) {
      const note = open + f, pc = note % 12;
      const inScale = pcs.has(pc), isHeld = heldPcs.has(pc);
      if (!inScale && !isHeld) continue;
      const fill = inScale ? (pc === root ? '#f97316' : '#fde047') : 'none';
      const cx = dotX(f), cy = Y0 + s * SH;
      if (!isHeld) {
        g += `<circle cx="${cx}" cy="${cy}" r="${DOT_R}" fill="${fill}" stroke="${PRESSED_STROKE}" stroke-width="1"/>`;
      } else {
        // Shrunk by half the stroke, so the thick outline sits inside the dot's usual edge.
        g += `<circle cx="${cx}" cy="${cy}" r="${DOT_R - HELD_STROKE / 2}" fill="${fill}" stroke="${inScale ? PRESSED_STROKE : '#e2e8f0'}" stroke-width="${HELD_STROKE}"/>`;
      }
    }
  });
  return `<svg class="scale-guitar" viewBox="0 0 ${viewWidth} ${GRAPHIC_HEIGHT}" role="img" aria-label="Scale on a guitar neck">${g}</svg>`;
}

// On desktop the neck fills the space right of the piano, at the shared 130px height. Its viewBox
// width is worked out from that space, so dots stay round. On a phone it has a fixed shape and
// scales to the full width.
const GRAPHIC_PX_HEIGHT = 130;
const PIANO_VIEW_WIDTH = 14 * 18 + 2;
const GUITAR_MOBILE_VIEW_WIDTH = 420;
const GRAPHICS_GAP_PX = 18;

function guitarViewWidth() {
  const el = document.getElementById('scaleGraphics');
  if (!el || window.matchMedia('(max-width: 640px)').matches) return GUITAR_MOBILE_VIEW_WIDTH;
  const pianoPx = PIANO_VIEW_WIDTH * GRAPHIC_PX_HEIGHT / GRAPHIC_HEIGHT;
  const spacePx = el.clientWidth - pianoPx - GRAPHICS_GAP_PX;
  if (spacePx < 200) return GUITAR_MOBILE_VIEW_WIDTH; // wraps under the piano at this width anyway
  return Math.floor(spacePx * GRAPHIC_HEIGHT / GRAPHIC_PX_HEIGHT);
}

let guitarResizeTimer = null;
window.addEventListener('resize', () => {
  clearTimeout(guitarResizeTimer);
  guitarResizeTimer = setTimeout(queueScaleGraphics, 100);
});

function scaleGraphicsHtml() {
  const pcs = scalePitchClasses();
  const root = scaleInUse() ? state.scale.root : -1;
  const held = new Set(liveNotes.keys());
  const byTwoOctaves = new Set([...liveNotes.keys()].map((n) => n % 24));
  return pianoSvg(pcs, root, byTwoOctaves) + guitarSvg(pcs, root, held, guitarViewWidth());
}

function renderScaleRow() {
  scaleRow.hidden = false;
  const sc = state.scale;
  const active = scaleInUse();
  scaleRow.classList.toggle('scale-row-idle', !active);
  scaleRow.innerHTML = `
    <div class="scale-row-header">
      <h2 class="scale-row-heading">SCALE</h2>
      <select data-scale-field="root" aria-label="Root" ${active ? '' : 'disabled'}>${NOTE_NAMES.map((n, i) => `<option value="${i}" ${sc.root === i ? 'selected' : ''}>${n}</option>`).join('')}</select>
      <select data-scale-field="scaleType" aria-label="Scale" ${active ? '' : 'disabled'}>${SCALES.map((s, i) => `<option value="${i}" ${sc.scaleType === i ? 'selected' : ''}>${s.name}</option>`).join('')}</select>
    </div>
    <div class="scale-graphics" id="scaleGraphics"></div>`;
  document.getElementById('scaleGraphics').innerHTML = scaleGraphicsHtml(); // measured once it's in the page
}

// Live notes redraw only the graphics, at most once per frame.
let scaleGraphicsQueued = false;
function queueScaleGraphics() {
  if (scaleGraphicsQueued) return;
  scaleGraphicsQueued = true;
  requestAnimationFrame(() => {
    scaleGraphicsQueued = false;
    const el = document.getElementById('scaleGraphics');
    if (el) el.innerHTML = scaleGraphicsHtml();
  });
}

device.addEventListener('note', (e) => {
  const { note, on, channel } = e.detail;
  const channels = liveNotes.get(note) || new Set();
  if (on) channels.add(channel);
  else channels.delete(channel);
  if (channels.size) liveNotes.set(note, channels);
  else liveNotes.delete(note);
  queueScaleGraphics();
});

device.addEventListener('allNotesOff', (e) => {
  const { channel } = e.detail;
  for (const [note, channels] of liveNotes) {
    channels.delete(channel);
    if (!channels.size) liveNotes.delete(note);
  }
  queueScaleGraphics();
});

device.addEventListener('status', (e) => {
  if (e.detail.state !== 'connected' && liveNotes.size) {
    liveNotes.clear();
    queueScaleGraphics();
  }
});

scaleRow.addEventListener('change', (e) => {
  const field = e.target.dataset.scaleField;
  if (!field) return;
  state.scale[field] = parseInt(e.target.value, 10);
  trimChordMasks(); // a smaller scale drops its leftover chord positions
  markDirty();
  renderScaleRow();
  state.routes.forEach((r, i) => { if (r.features & FEATURE.AUTO_CHORD) refreshRouteCard(i); });
});

const CLOCK_STRUCTURAL = new Set(['clockSource', 'tapType']);

clockRow.addEventListener('change', (e) => {
  const field = e.target.dataset.clockField;
  if (!field) return;
  const g = state.global;
  if (field === 'clockOut') {
    g.clockOut = e.target.checked ? 1 : 0;
  } else {
    let v = parseInt(e.target.value, 10);
    if (Number.isNaN(v)) return;
    if (field === 'bpm') v = Math.min(300, Math.max(20, v));
    if (field === 'tapNumber') v = Math.min(127, Math.max(0, v));
    g[field] = v;
    if (String(v) !== e.target.value) e.target.value = v;
  }
  if (CLOCK_STRUCTURAL.has(field)) renderClockRow();
  markDirty();
});

// The BPM up and down buttons: a press steps 1 at once, held it repeats, each step as if the number were typed in the box.
let bpmRepeat = null;
function bpmStep(btn) {
  const input = btn.isConnected && btn.parentElement.querySelector('input[data-clock-field="bpm"]');
  if (!input || input.disabled) return false;
  const v = Math.min(300, Math.max(20, (parseInt(input.value, 10) || state.global.bpm) + Number(btn.dataset.bpmStep)));
  if (String(v) === input.value) return false;
  input.value = v;
  input.dispatchEvent(new Event('change', { bubbles: true }));
  return true;
}
function bpmStepStop() { clearTimeout(bpmRepeat); bpmRepeat = null; }
clockRow.addEventListener('pointerdown', (e) => {
  const btn = e.target.closest('[data-bpm-step]');
  if (!btn || btn.disabled || e.button > 0) return;
  e.preventDefault(); // no text selection or focus jump while held
  bpmStepStop();
  bpmStep(btn);
  const again = (delay) => { bpmRepeat = setTimeout(() => { if (bpmStep(btn)) again(70); }, delay); };
  again(400);
});
clockRow.addEventListener('pointerout', (e) => { if (e.target.closest('[data-bpm-step]')) bpmStepStop(); });
document.addEventListener('pointerup', bpmStepStop);
document.addEventListener('pointercancel', bpmStepStop);
// Tap tempo in the BPM box, the unit's own way (tapTempo in FoxWizard_Main.ino): a tap under 200 ms after the last is a double
// fire and is ignored, a gap over 2 s starts over, the tempo is the median of the last 8 intervals, and once 3 taps are in an
// interval far off that median starts a new tempo. The tempo goes in the BPM field as if typed, so it marks Patchling unsaved
// and autosave sends it. The box flashes on every tap at once, the first tap included.
const PTAP_RESET_MS = 2000;
const PTAP_MIN_MS = 200;
const PTAP_HISTORY = 8;
let ptapTimes = [];
function ptapMedian() {
  const iv = ptapTimes.slice(1).map((t, i) => t - ptapTimes[i]).sort((a, b) => a - b);
  const n = iv.length;
  return n % 2 ? iv[(n - 1) / 2] : (iv[n / 2 - 1] + iv[n / 2]) / 2;
}
function ptap(now) {
  const last = ptapTimes[ptapTimes.length - 1];
  if (ptapTimes.length && now - last < PTAP_MIN_MS) return null;
  if (ptapTimes.length && now - last > PTAP_RESET_MS) ptapTimes = [];
  if (ptapTimes.length >= 3) {
    const interval = now - ptapTimes[ptapTimes.length - 1];
    const med = ptapMedian();
    if (interval * 10 < med * 6 || interval * 10 > med * 14) ptapTimes = [ptapTimes[ptapTimes.length - 1]];
  }
  if (ptapTimes.length === PTAP_HISTORY) ptapTimes.shift();
  ptapTimes.push(now);
  if (ptapTimes.length < 2) return null;
  const med = ptapMedian();
  return med > 0 ? Math.min(300, Math.max(20, Math.round(60000 / med))) : null;
}
clockRow.addEventListener('pointerdown', (e) => {
  const box = e.target.closest('.bpm-box-tap');
  if (!box || e.button > 0 || e.target.closest('input, button, select, a')) return;
  box.classList.remove('bpm-tapped');
  void box.offsetWidth; // restarts the flash
  box.classList.add('bpm-tapped');
  const bpm = ptap(e.timeStamp);
  const input = box.querySelector('input[data-clock-field="bpm"]');
  if (bpm === null || !input || input.disabled || String(bpm) === input.value) return;
  input.value = bpm;
  input.dispatchEvent(new Event('change', { bubbles: true }));
});

clockRow.addEventListener('click', (e) => { // Enter or Space on a focused button
  const btn = e.target.closest('[data-bpm-step]');
  if (btn && e.detail === 0) bpmStep(btn);
});

clockRow.addEventListener('click', async (e) => {
  const btn = e.target.closest('[data-action="learnTap"]');
  if (!btn) return;
  if (!device.connected) { toast('Not connected to a device', 'error'); return; }
  if (device.protocolVersion < 3) { toast('Learn needs FoxWizard firmware 1.4 or later', 'error'); return; }
  btn.disabled = true;
  btn.textContent = 'Play a note or move a control…';
  try {
    const r = await device.learn();
    Object.assign(state.global, { tapType: r.type, tapChannel: r.channel, tapNumber: r.number });
    markDirty();
    toast(`Learned ${r.type === 1 ? `note ${noteName(r.number)}` : `CC ${r.number}`} on channel ${r.channel + 1}`, 'success');
  } catch (err) {
    toast('Nothing heard in 10 seconds', 'error');
  }
  renderClockRow();
});

// Mutates the toggle in place rather than re-rendering the whole card: a fresh element already
// sitting at its final position never actually transitions (there's no "before" state to animate
// from), which is what was silently skipping the slide. Keeping the same knob element alive lets
// the left/right CSS transition play, then a jiggle settles it once the slide finishes.
function applyModeVisual(animate) {
  const isUsbAdaptor = state.global.mode === 0;
  const toggleEl = document.getElementById('modeToggle');
  const knob = toggleEl.querySelector('.mode-toggle-knob');
  toggleEl.dataset.mode = isUsbAdaptor ? 'usbAdaptor' : 'router';
  knob.innerHTML = isUsbAdaptor ? SHARK_SVG : OCTOPUS_SVG;
  document.querySelector('.mode-toggle-side.left')?.classList.toggle('active', isUsbAdaptor);
  document.querySelector('.mode-toggle-side.right')?.classList.toggle('active', !isUsbAdaptor);

  if (animate) {
    // Jiggle (transform: scale/rotate) and the slide (left, a different property) run concurrently
    // from the moment of the click — they don't fight each other since they're separate properties,
    // so there's no need to wait for the slide to land before the wobble starts.
    knob.classList.remove('jiggle');
    void knob.offsetWidth; // restart the animation cleanly if clicked again mid-jiggle
    knob.classList.add('jiggle');
    knob.addEventListener('animationend', () => knob.classList.remove('jiggle'), { once: true });
  }
}

// Factory Reset of the unit itself (its routes, presets and settings), only from here. Holding the button while plugging in used to do it, which an
// accidental press could. A small button that shows while connected, and one plain question.
factoryResetBtn.addEventListener('click', async () => {
  if (connectionState !== 'connected' || !confirm('Factory reset the FoxWizard? This clears its routes, presets, settings and Bluetooth devices, and sets it back to how it came.')) return;
  showOverlay('Resetting the FoxWizard…');
  try {
    await device.factoryReset();
  } catch (err) {
    hideOverlay();
    toast('Factory reset failed', 'error');
    return;
  }
  hideOverlay();
  unitNames = null; // the reset cleared the names
  await loadFromDevice(true);
  toast('FoxWizard reset to factory settings', 'success');
});

function wireGlobalHeader() {
  document.getElementById('resetAllBtn').addEventListener('click', resetEverything);
  document.getElementById('masterStaple').addEventListener('click', toggleAllRoutesCollapsed);
}

// Local-only, same as every other edit — nothing reaches the device until Save to Device. Still
// asks first since it's a total wipe of whatever's currently configured, not a small edit.
function resetEverything() {
  if (!confirm("Clear all settings? Remember to click 'Save to Device' next.")) return;
  // The whole open preset starts over, the same as a slot that was never used. Its name is a label and stays.
  applyPresetToEditor({ ...emptyPresetData(), name: nameAt(state.presets.active) }, true);
  toast('Routes cleared and settings reset to default', 'success');
}

// Smart toggle: if anything is currently expanded, collapse everything; only once every route is
// already collapsed does clicking again expand everything back out.
function toggleAllRoutesCollapsed() {
  const allCollapsed = state.routes.length > 0 && state.routes.every((r) => r._collapsed);
  const target = !allCollapsed;
  state.routes.forEach((r) => { r._collapsed = target; });
  renderRoutes();
  refreshMasterStaple(true);
}

// The master staple lives in the global card, but its correct open/closed state depends on
// state.routes, which changes from a bunch of other places (individual route staples, add,
// delete, load, preset upload) — so it's resynced explicitly rather than only on its own click.
function refreshMasterStaple(animate) {
  const el = document.getElementById('masterStaple');
  if (!el) return;
  const allCollapsed = state.routes.length > 0 && state.routes.every((r) => r._collapsed);
  el.title = allCollapsed ? 'All routes collapsed — click to open all' : 'Click to collapse all routes';
  el.innerHTML = stapleSvg(allCollapsed, animate);
}

function wireModeToggle() {
  const el = document.getElementById('modeToggle');
  const setMode = (mode) => {
    if (state.global.mode === mode) return;
    state.global.mode = mode;
    applyModeVisual(true);
    syncGlobalLive();
  };
  const toggle = () => setMode(state.global.mode === 0 ? 1 : 0);
  el.addEventListener('click', toggle);
  // Clicking the Adaptor or Router title picks that mode.
  document.querySelector('.mode-toggle-side.left')?.addEventListener('click', () => setMode(0));
  document.querySelector('.mode-toggle-side.right')?.addEventListener('click', () => setMode(1));
  el.addEventListener('keydown', (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); toggle(); } });
}

function wireKnob() {
  const knob = document.getElementById('brightnessKnob');
  const indicator = knob.querySelector('.knob-indicator');
  const readout = document.getElementById('knobReadout');
  let lastStep = state.global.ledBrightnessStep;

  function angleToStep(angle) {
    const clamped = Math.max(-150, Math.min(150, angle));
    return Math.round(((clamped + 150) / 300) * 10);
  }

  function pointerToAngle(clientX, clientY) {
    const rect = knob.getBoundingClientRect();
    const cx = rect.left + rect.width / 2;
    const cy = rect.top + rect.height / 2;
    const deg = Math.atan2(clientX - cx, -(clientY - cy)) * (180 / Math.PI);
    return Math.max(-150, Math.min(150, deg));
  }

  function applyStep(step, live) {
    if (step === lastStep) return;
    lastStep = step;
    state.global.ledBrightnessStep = step;
    const angle = -150 + (step / 10) * 300;
    indicator.style.transform = `rotate(${angle}deg)`;
    readout.textContent = `${step * 10}%`;
    if (live && device.connected) {
      // Fire-and-forget: the device's own LEDs are the confirmation here. Dragging the knob fires
      // this rapidly and the device briefly blocks while it flashes each preview, so an ACK can
      // legitimately arrive late or get superseded by the next step — that's not a real failure,
      // just this control being live/best-effort by nature. Only the final synced value (on
      // pointer-up, via syncGlobalLive) needs to be reliably confirmed.
      device.previewBrightness(step).catch(() => {});
    }
  }

  function onMove(e) {
    const point = e.touches ? e.touches[0] : e;
    const angle = pointerToAngle(point.clientX, point.clientY);
    applyStep(angleToStep(angle), true);
  }
  function onUp() {
    document.removeEventListener('pointermove', onMove);
    document.removeEventListener('pointerup', onUp);
    knob.classList.remove('active');
    syncGlobalLive();
  }
  knob.addEventListener('pointerdown', (e) => {
    knob.setPointerCapture?.(e.pointerId);
    knob.classList.add('active');
    onMove(e);
    document.addEventListener('pointermove', onMove);
    document.addEventListener('pointerup', onUp);
  });
}

globalCard.addEventListener('click', (e) => {
  const button = e.target.closest('[data-preset-slot]');
  if (button) selectPreset(parseInt(button.dataset.presetSlot, 10));
});
globalCard.addEventListener('keydown', (e) => {
  if (e.key === 'Enter' && e.target.matches?.('.preset-name-input')) e.target.blur(); // leaving the box keeps the name
});
globalCard.addEventListener('change', (e) => {
  if (e.target.matches?.('.preset-name-input')) { commitNameInput(e.target); return; }
  if (e.target.dataset.presetSlots !== undefined) { changePresetSlots(parseInt(e.target.value, 10)); return; }
  const field = e.target.dataset.globalField;
  if (!field) return;
  state.global[field] = parseInt(e.target.value, 10);
  // Pitch/Mod read buttonParamA as a ramp length: a CC or note number left from another mode isn't one.
  if (field === 'buttonAction' && [1, 2, 3].includes(state.global.buttonAction) && state.global.buttonParamA > DIVISIONS.length) state.global.buttonParamA = 6;
  if (field === 'buttonAction' || field === 'buttonToggleMomentary') renderGlobalCard();
  syncGlobalLive();
});
globalCard.addEventListener('input', (e) => {
  const field = e.target.dataset.globalField;
  if (!field || e.target.type !== 'range') return;
  state.global[field] = parseInt(e.target.value, 10);
  syncGlobalLive();
});

// Local-only: edits no longer push to the device automatically. They used to (an earlier design
// for "live audition"), but that meant routine edits — including add/delete/reorder — could race
// with each other and with an explicit Load/Save click (DeviceLink only allows one in-flight
// SysEx exchange at a time), causing confusing "could not sync" errors and even making a
// subsequent Load from Device fail outright if it landed while an edit's auto-push was still in
// flight. Now nothing touches the device until you explicitly click "Save to Device", which is
// unambiguous and can't race with anything else you're doing in the UI.
function syncGlobalLive() {
  markDirty();
}

// ============================================================================================
// Route cards
// ============================================================================================
const routesContainer = document.getElementById('routesContainer');
const emptyHint = document.getElementById('emptyRoutesHint');

// A TRS port is a hardware fact about the attached sidecar, not a transient "unplugged" state: it
// shows only while a sidecar that says it has a TRS board is connected (1.76). Not for one without,
// and not while none is there at all, even for a route already using it (every route defaults to
// every port on, so that fallback would otherwise defeat this entirely, and a hub being unplugged
// would bring all of them back).
function trsUnavailable(p) {
  return p.trs && !(sidecarPresent && sidecarHasTrs);
}

// How many USB Host ports there is room for: one with no hub (a device plugged straight in), else the
// hubs' jacks, up to the 4 the FoxWizard has.
function hostCapacity() { return hostHub.jacks ? Math.min(hostSlots, hostHub.jacks) : (hostHub.hubs ? hostSlots : 1); }

// Works out how many USB Host chips show: the highest port with a device plus one to plug into next, at
// least one, at most the room the hubs have. Only grows while connected. True if it changed.
function updateHostPortsShown() {
  const before = hostPortsShown;
  if (!sidecarPresent || !hostHub.known) {
    hostPortsSeen = 0;
    hostPortsShown = 4;
  } else {
    let highest = 0;
    for (let i = 0; i < hostSlots; i++) if (hostPortMask & (1 << i)) highest = i + 1;
    hostPortsSeen = Math.max(hostPortsSeen, highest + 1, 1);
    // A device on a port means there's room for it, whatever the hub report says.
    hostPortsShown = Math.min(Math.max(hostCapacity(), highest), hostPortsSeen);
  }
  return hostPortsShown !== before;
}

// Whether a sidecar port's chip shows. With no unit connected every port a unit could have shows, TRS 2 to 6 excepted (they
// need a TRS board on the USB Host side, which no edition has yet), so presets can be made before a unit is there. With a unit
// connected, USB Host chips follow the room the hubs have once the host brain says, and the rest show only while the USB Host
// side is detected, even when a route has them on. Those port settings stay in the preset and a unit without them ignores them.
function sidecarPortShown(p, used) {
  if (trsUnavailable(p)) return false;
  if (!device.connected) return true;
  if (p.slot && sidecarPresent && p.slot > hostSlots) return false; // a host brain with fewer slots than this port
  if (p.slot && sidecarPresent && hostHub.known) return p.slot <= hostPortsShown;
  return sidecarPresent;
}

// Port switches. Each switch and its label sit inside one chip, so it's always clear which label
// goes with which switch. Sidecar ports (USB Host 1-4, TRS 2-6) only show while a sidecar is
// detected, or when the route already uses them (TRS 2-6 excepted, see trsUnavailable above).
function visiblePorts(route, field) {
  return PORTS.filter((p) => (field === 'outPorts' || p.input) && portShown(p, route, field));
}

// The Bluetooth module's ports show while it is there, and with no unit connected. A Bluetooth device holding USB Host 5-7 shows that port whatever the hubs say.
function portShown(p, route, field) {
  const used = !!(route[field] & (1 << p.bit));
  if (p.ble) return blePresent || !device.connected;
  if (p.slot >= 5 && bleRec(p.slot)?.module) return true;
  return !p.sidecar || sidecarPortShown(p, used);
}

// Sidecar port masks this board actually has: Host 1-4 always, TRS 2-6 only when a TRS board is
// added on top of the bare sidecar module.
function sidecarInputPorts() { return sidecarPresent && sidecarHasTrs ? SIDECAR_INPUT_PORTS : (SIDECAR_INPUT_PORTS & ~SIDECAR_TRS_PORTS); }
function sidecarOutputPorts() { return sidecarPresent && sidecarHasTrs ? SIDECAR_OUTPUT_PORTS : (SIDECAR_OUTPUT_PORTS & ~SIDECAR_TRS_PORTS); }

function visiblePortMask(route, field) {
  return visiblePorts(route, field).reduce((mask, p) => mask | (1 << p.bit), 0);
}

function allPortsOn(route, field) {
  const mask = visiblePortMask(route, field);
  return (route[field] & mask) === mask;
}

// The Input/Output title leads the row of chips, followed by the purple All Ins/All Outs chip.
function portSwitchesHtml(route, index, field, title) {
  const allField = field === 'inPorts' ? 'allInPorts' : 'allOutPorts';
  const allLabel = field === 'inPorts' ? 'All Ins' : 'All Outs';
  const allChip = `<label class="switch switch-purple port-chip" title="${allLabel}">
      <input type="checkbox" data-route-index="${index}" data-field="${allField}" ${allPortsOn(route, field) ? 'checked' : ''}>
      <span class="switch-track"><span class="switch-thumb"></span></span>
      <span class="switch-label">${allLabel}</span>
    </label>`;
  const chips = visiblePorts(route, field).map((p) => {
    const live = portLive(p);
    const slot = p.bleSlot || p.slot;
    const remembered = !live && !!bleRec(slot)?.name && p.bleSlot !== 9;
    return `<label class="switch switch-port port-chip${live ? ' port-chip-live' : ''}${remembered ? ' port-chip-remembered' : ''}" data-port-bit="${p.bit}" title="${escapeHtml(portTitle(p, live))}">
      <input type="checkbox" data-route-index="${index}" data-field="${field}" data-bit="${p.bit}" ${route[field] & (1 << p.bit) ? 'checked' : ''}>
      <span class="switch-track"><span class="switch-thumb"></span></span>
      <span class="switch-label">${escapeHtml(portLabel(p))}</span>
    </label>`;
  }).join('');
  return `<div class="port-switches"><h3>${title}</h3>${allChip}${chips}</div>`;
}

// Marks which USB Host chips have a device plugged in, without re-rendering the route list.
function updatePortChipsLive() {
  for (const p of PORTS.filter((x) => x.slot)) {
    const live = portLive(p);
    routesContainer.querySelectorAll(`.port-chip[data-port-bit="${p.bit}"]`).forEach((el) => {
      el.classList.toggle('port-chip-live', live);
      el.title = portTitle(p, live);
    });
  }
}

function selectOptions(options, selected) {
  return options.map((o) => `<option value="${o.v}" ${o.v === selected ? 'selected' : ''}>${o.l}</option>`).join('');
}

// Round Robin Priority (1.108): the firmware has to be new enough, and each selected output channel shows its rank in the corner.
function priorityRobinSupported() { return !device.connected || device.protocolVersion >= 6; }
function velocityRobinSupported() { return !device.connected || device.protocolVersion >= 7; } // 1.119

function rankOf(route, c) { return routeChannelOrder(route).indexOf(c) + 1; }

function showsRank(route) { return !!(route?.roundRobin && (route.roundRobinPriority || route.roundRobinVelocity)); }

// Redraws the rank numbers on a route's output channels without redrawing the card, which would move the click that made the change.
function paintRankBadges(index) {
  const route = state.routes[index];
  const order = routeChannelOrder(route);
  routesContainer.querySelectorAll(`input[data-field="outputChannels"][data-route-index="${index}"]`).forEach((input) => {
    const chip = input.closest('.channel-chip');
    chip.querySelector('.chip-rank')?.remove();
    const rank = order.indexOf(parseInt(input.dataset.bit, 10)) + 1;
    if (showsRank(route) && input.checked && rank > 0) chip.insertAdjacentHTML('beforeend', `<span class="chip-rank">${rank}</span>`);
  });
}

function channelGrid(index, field, mask) {
  const route = field === 'outputChannels' ? state.routes[index] : null;
  const order = showsRank(route) ? routeChannelOrder(route) : null;
  let html = '<div class="channel-grid">';
  for (let c = 0; c < 16; c++) {
    const checked = mask & (1 << c) ? 'checked' : '';
    const rank = order && (mask & (1 << c)) ? `<span class="chip-rank">${order.indexOf(c) + 1}</span>` : '';
    html += `<div class="channel-chip">
      <input type="checkbox" id="ch-${field}-${index}-${c}" data-route-index="${index}" data-field="${field}" data-bit="${c}" ${checked}>
      <label for="ch-${field}-${index}-${c}">${c + 1}</label>${rank}
    </div>`;
  }
  html += '</div>';
  return html;
}

function switchHtml(index, field, checked, label, extraClass) {
  const id = `sw-${field}-${index}`;
  return `<label class="switch${extraClass ? ` ${extraClass}` : ''}">
    <input type="checkbox" id="${id}" data-route-index="${index}" data-field="${field}" ${checked ? 'checked' : ''}>
    <span class="switch-track"><span class="switch-thumb"></span></span>
    <span class="switch-label">${label}</span>
  </label>`;
}

function portsShort(mask) {
  const names = PORTS.filter((p) => mask & (1 << p.bit)).map((p) => p.short);
  return names.length ? names.join('+') : 'None';
}
const TYPE_SHORT_LABELS = [
  [DATA_TYPE_BITS.note, 'Note'],
  [DATA_TYPE_BITS.cc, 'CC'],
  [DATA_TYPE_BITS.programChange, 'PC'],
  [DATA_TYPE_BITS.pitchBend, 'Bend'],
  [DATA_TYPE_BITS.pressure, 'Ch AT'],
  [DATA_TYPE_BITS.aftertouch, 'Poly AT'],
  [DATA_TYPE_BITS.sysex, 'Sysex']
];

// System Common/Realtime/Clock aren't typeFlags bits (typeFlags is full — they live in flags2
// instead, as plain boolean route fields), so they're not part of TYPE_SHORT_LABELS' bit-filter
// scheme and need their own check here and in routeSummary below.
function allInputTypesOn(route) {
  return (route.typeFlags & 0x7F) === 0x7F && !!route.commonEnabled && !!route.realtimeEnabled && !!route.clockEnabled;
}

function allInputChannelsOn(route) {
  return route.inputChannels === 0xFFFF;
}

// Plain-language one-liner shown in place of the full settings when a route is collapsed — the
// collapsed card is only as tall as the header, so this is the only thing conveying what it does.
function routeSummary(route) {
  const inCh = route.inputChannels === 0xFFFF ? 'All Ch' : `Ch ${channelsToRangeString(route.inputChannels) || 'None'}`;
  const outCh = route.outputChannels === 0xFFFF ? 'All Ch' : `Ch ${channelsToRangeString(route.outputChannels) || 'None'}`;
  const types = TYPE_SHORT_LABELS.filter(([bit]) => route.typeFlags & bit).map(([bit, label]) => {
    if (bit === DATA_TYPE_BITS.aftertouch && (route.typeFlags & DATA_TYPE_BITS.aftertouchMap)) return `Poly AT → CC ${route.atMapCC}`;
    if (bit === DATA_TYPE_BITS.pressure && route.cpMapEnabled) return `Ch AT → CC ${route.cpMapCC}`;
    return label;
  });
  if (route.commonEnabled) types.push('Common');
  if (route.realtimeEnabled) types.push('Transport');
  if (route.clockEnabled) types.push('Clock');
  const typesText = types.length ? types.join(', ') : 'Nothing Selected';
  const transposeText = (route.typeFlags & DATA_TYPE_BITS.note) && route.transpose !== 0
    ? `, Transpose ${route.transpose > 0 ? '+' : ''}${route.transpose}` : '';
  const velocityText = (route.typeFlags & DATA_TYPE_BITS.note) && route.velocityScale !== 100
    ? `, Velocity ${route.velocityScale}%` : '';
  const monoRobin = [];
  if (route.monoRetrig) monoRobin.push('Mono');
  if (route.roundRobin) monoRobin.push(route.roundRobinVelocity ? 'Velocity Robin' : (route.roundRobinPriority ? 'Priority Robin' : (route.roundRobinRandom ? 'Rand Robin' : 'Round Robin')));
  const monoRobinText = monoRobin.length ? `, ${monoRobin.join(', ')}` : '';
  return `${portsShort(route.inPorts)} ${inCh} → ${portsShort(route.outPorts)} ${outCh} · ${typesText}${transposeText}${velocityText}${monoRobinText}`;
}

function renderRouteCard(route, index, animateStaple) {
  const noteOn = !!(route.typeFlags & DATA_TYPE_BITS.note);
  const ccOn = !!(route.typeFlags & DATA_TYPE_BITS.cc);
  const ccSpan = route.ccEnd - route.ccStart;
  const ccMapEnabled = !!route._ccMapEnabled;
  const ccMapDisplayValue = ccMapEnabled ? route.ccMapStart : route.ccStart;
  const ccMapInvalid = ccMapEnabled && (route.ccMapStart + ccSpan > 127);
  const aftertouchOn = !!(route.typeFlags & DATA_TYPE_BITS.aftertouch);
  const aftertouchMapOn = !!(route.typeFlags & DATA_TYPE_BITS.aftertouchMap);
  const pressureOn = !!(route.typeFlags & DATA_TYPE_BITS.pressure);
  const pressureMapOn = !!route.cpMapEnabled;
  const collapsed = !!route._collapsed;
  const toggles = collapsed ? null : toggleRowsHtml(route, index);

  const headerCenter = collapsed
    ? `<div class="route-collapsed-info" data-route-index="${index}" data-action="expand" title="Click to expand">
        <span class="route-collapsed-title"><span class="route-collapsed-name">${(route.name || `Route ${index + 1}`).replace(/</g, '&lt;')}</span>${toggleRowsHtml(route, index).pills.map((p) => `<span class="route-feature-pill">${p}</span>`).join('')}</span>
        <span class="route-collapsed-summary">${routeSummary(route)}</span>
      </div>`
    : `<input class="route-title-input" type="text" maxlength="${ROUTE_NAME_MAX_LEN}" placeholder="Route ${index + 1}" value="${route.name.replace(/"/g, '&quot;')}" data-route-index="${index}" data-field="name">`;

  return `
  <div class="card card-full route-card ${collapsed ? 'collapsed' : ''}" data-route-index="${index}">
    <div class="route-card-header">
      <span class="route-drag-handle" draggable="true" title="Drag to reorder">${GRIP_SVG}</span>
      <span class="route-order-badge">${index + 1}</span>
      ${headerCenter}
      <span class="staple-toggle" data-route-index="${index}" data-action="toggleCollapsed" title="${collapsed ? 'Collapsed — click to open and show settings' : 'Open — click to close and hide settings'}">${stapleSvg(collapsed, animateStaple)}</span>
      <button class="btn btn-icon btn-danger" data-route-index="${index}" data-action="delete" title="Delete route">${TRASH_SVG}</button>
    </div>

    ${collapsed ? '' : `<div class="route-body">
      <div class="route-io-columns">
        <div class="route-input-col">
          <div class="col-header-row">${portSwitchesHtml(route, index, 'inPorts', 'Input')}</div>
          <div class="field-row">
            <label>Input Channels</label>
            ${channelGrid(index, 'inputChannels', route.inputChannels)}
          </div>
          <div class="switches-master-row">
            ${switchHtml(index, 'allInputChannels', allInputChannelsOn(route), 'All Channels', 'switch-purple')}
            ${switchHtml(index, 'allInputTypes', allInputTypesOn(route), 'All Data', 'switch-purple')}
          </div>
          <div class="switches-cols">
            <div class="switches-col">
              <div class="field-row">
                ${switchHtml(index, 'note', noteOn, 'Note Range')}
                ${noteOn ? `<div class="range-row">
                  <input type="number" min="0" max="127" value="${route.noteStart}" data-route-index="${index}" data-field="noteStart">
                  <span>to</span>
                  <input type="number" min="0" max="127" value="${route.noteEnd}" data-route-index="${index}" data-field="noteEnd">
                  <button type="button" class="btn btn-ghost btn-tiny" data-route-index="${index}" data-action="setNoteRangeAll">All</button>
                </div>` : ''}
              </div>
              <div class="field-row">
                ${switchHtml(index, 'cc', ccOn, 'CC Range')}
                ${ccOn ? `<div class="range-row">
                  <input type="number" min="0" max="127" value="${route.ccStart}" data-route-index="${index}" data-field="ccStart">
                  <span>to</span>
                  <input type="number" min="0" max="127" value="${route.ccEnd}" data-route-index="${index}" data-field="ccEnd">
                  <button type="button" class="btn btn-ghost btn-tiny" data-route-index="${index}" data-action="setCcRangeAll">All</button>
                </div>` : ''}
              </div>
              <div class="field-row">
                ${switchHtml(index, 'programChange', !!(route.typeFlags & DATA_TYPE_BITS.programChange), 'Program Change')}
              </div>
              <div class="field-row">
                ${switchHtml(index, 'pitchBend', !!(route.typeFlags & DATA_TYPE_BITS.pitchBend), 'Pitch Bend')}
              </div>
              <div class="field-row">
                ${switchHtml(index, 'clock', !!route.clockEnabled, 'Clock')}
              </div>
            </div>
            <div class="switches-col">
              <div class="field-row">
                ${switchHtml(index, 'pressure', pressureOn, 'Ch Pressure AT')}
                ${pressureOn ? `<div class="cc-map-row cc-map-row-indent">
                  ${switchHtml(index, 'pressureMap', pressureMapOn, '↳ AT to CC')}
                  <input type="number" min="0" max="127" value="${route.cpMapCC}" data-route-index="${index}" data-field="cpMapCC" ${pressureMapOn ? '' : 'disabled'}>
                </div>` : ''}
              </div>
              <div class="field-row">
                ${switchHtml(index, 'aftertouch', aftertouchOn, 'Poly AT')}
                ${aftertouchOn ? `<div class="cc-map-row cc-map-row-indent">
                  ${switchHtml(index, 'aftertouchMap', aftertouchMapOn, '↳ AT to CC')}
                  <input type="number" min="0" max="127" value="${route.atMapCC}" data-route-index="${index}" data-field="atMapCC" ${aftertouchMapOn ? '' : 'disabled'}>
                </div>` : ''}
              </div>
              <div class="field-row">
                ${switchHtml(index, 'sysex', !!(route.typeFlags & DATA_TYPE_BITS.sysex), 'Sysex')}
              </div>
              <div class="field-row">
                ${switchHtml(index, 'common', !!route.commonEnabled, 'Common')}
              </div>
              <div class="field-row">
                ${switchHtml(index, 'realtime', !!route.realtimeEnabled, 'Realtime (Transport)')}
              </div>
            </div>
          </div>
          <p class="note-hint">Unselected data types pass through normally based on the Main Mode above.</p>
        </div>

        <div class="route-output-col">
          <div class="col-header-row">${portSwitchesHtml(route, index, 'outPorts', 'Output')}</div>
          <div class="field-row">
            <label>Output Channels <span class="channel-warning">${channelWarningText(route)}</span></label>
            ${channelGrid(index, 'outputChannels', route.outputChannels)}
          </div>
          <div class="field-row-cols">
            <div class="field-row-cols">
              <div class="field-subrow">
                <label>Transpose</label>
                <input type="number" min="-64" max="63" value="${route.transpose}" data-route-index="${index}" data-field="transpose">
              </div>
              <div class="field-subrow">
                <label>Velocity %</label>
                <input type="number" min="10" max="200" step="10" value="${route.velocityScale}" data-route-index="${index}" data-field="velocityScale">
              </div>
            </div>
            <div class="field-row">
              <div class="cc-map-row">
                ${switchHtml(index, 'ccMapEnabled', ccMapEnabled, `CC Map Start${ccMapInvalid ? ' — too high' : ''}`)}
                <input type="number" min="0" max="127" value="${ccMapDisplayValue}" data-route-index="${index}" data-field="ccMapStart" ${ccMapEnabled ? '' : 'disabled'} ${ccMapInvalid ? 'style="border-color:var(--red)"' : ''}>
              </div>
              <p class="note-hint cc-map-hint">CC range now begins with this CC.</p>
            </div>
            ${toggles.off}
          </div>
        </div>
      </div>
      ${toggles.on ? `<div class="route-features-on">${toggles.on}</div>` : ''}
    </div>`}
  </div>`;
}

// The "many channels" warning is computed at render time only — channel checkboxes don't trigger
// a re-render (the whole point is avoiding a full-list rebuild on every click), so it needs its
// own tiny direct DOM update or it just goes stale after the first render.
// Notes sent to several channels are cloned to all of them. With Round Robin on they go to one at a time, so no caution.
function channelWarningText(route) {
  return !route.roundRobin && countBits(route.outputChannels) > 2 ? 'Caution: dense data may lag if cloned to too many channels.' : '';
}

function updateChannelWarning(index) {
  const card = routesContainer.querySelector(`.route-card[data-route-index="${index}"]`);
  const warningEl = card?.querySelector('.channel-warning');
  if (!warningEl) return;
  warningEl.textContent = channelWarningText(state.routes[index]);
}

// Same idea as updateChannelWarning above — "All Channels"/"All Data" only reflect the current
// combined state at render time, and most of the individual switches/checkboxes they summarize
// don't trigger a full re-render (only the ones with their own nested sub-content do, for that
// unrelated reason), so without this targeted sync the master switches would silently go stale
// the moment you turn off anything that doesn't happen to also cause a re-render. Called after
// every route field change, refresh or not, so it always reflects the state accurately.
function syncMasterSwitches(index) {
  const card = routesContainer.querySelector(`.route-card[data-route-index="${index}"]`);
  if (!card) return;
  const route = state.routes[index];
  const allTypesEl = card.querySelector('[data-field="allInputTypes"]');
  if (allTypesEl) allTypesEl.checked = allInputTypesOn(route);
  const allChEl = card.querySelector('[data-field="allInputChannels"]');
  if (allChEl) allChEl.checked = allInputChannelsOn(route);
  const allInEl = card.querySelector('[data-field="allInPorts"]');
  if (allInEl) allInEl.checked = allPortsOn(route, 'inPorts');
  const allOutEl = card.querySelector('[data-field="allOutPorts"]');
  if (allOutEl) allOutEl.checked = allPortsOn(route, 'outPorts');
}

function countBits(mask) {
  let n = 0;
  for (let i = 0; i < 16; i++) if (mask & (1 << i)) n++;
  return n;
}

// ============================================================================================
// Route features (firmware 1.6 and later). Each one is a switch on the route's output side, with its
// controls hidden while it's off. A feature that is on opens below both columns. Only one route can have Note to CC on.
// ============================================================================================
function featuresSupported() {
  return !device.connected || device.protocolVersion >= 4;
}

// Note to Feature and CC to Feature: each note or CC the route hears that has an entry runs its
// action instead of passing through. The Launchpad's round buttons run an action each too.
function mapListFor(owner) { return owner === 'cc' ? state.ccMap : state.noteMap; }
function actionFor(owner, i) { return owner === 'lp' ? state.lpActions[i] : mapListFor(owner)[i]?.action; }

function mapSectionHtml(route, index, owner) {
  const isCc = owner === 'cc';
  const bit = isCc ? FEATURE.CC_MAP : FEATURE.NOTE_TO_CC;
  const on = !!(route.features & bit);
  const label = isCc ? 'CC to Feature' : 'Note to Feature';
  const field = isCc ? 'ccMapOn' : 'noteToCc';
  const list = mapListFor(owner);
  const rows = list.map((e, i) => {
    const ids = `data-act-owner="${owner}" data-act-index="${i}" data-route-index="${index}"`;
    const source = isCc
      ? `<input type="number" min="0" max="127" value="${e.source}" data-map-source ${ids} title="CC number">`
      : `<select data-map-source ${ids} title="Note">${noteSelectOptions(e.source)}</select>`;
    return `<div class="notecc-row">
        ${source}
        <button type="button" class="btn btn-ghost btn-tiny" data-action="learnMapSource" ${ids}>Learn</button>
        <span class="notecc-arrow">→</span>
        ${actionEditorHtml(e.action, ids, noteSelectOptions, false, DIVISIONS)}
        <button type="button" class="btn btn-icon btn-danger btn-tiny" data-action="removeMapEntry" ${ids} title="Remove">${TRASH_SVG}</button>
      </div>`;
  }).join('');
  return `<div class="${featureRowClass(on)}">
      ${switchHtml(index, field, on, label)}
      ${on ? `<div class="notecc-table">${rows}
        ${list.length < MAP_ENTRIES ? `<button type="button" class="btn btn-ghost btn-tiny" data-action="addMapEntry" data-act-owner="${owner}" data-route-index="${index}">+ Add ${isCc ? 'CC' : 'Note'}</button>` : ''}
      </div>` : ''}
    </div>`;
}

// Launchpad: remaps an older Launchpad's grid to a normal drum pad (from note 36), and gives each of
// its 16 round buttons an action.
const LP_BUTTON_LABELS = [...Array.from({ length: 8 }, (_, i) => `Top ${i + 1}`), ...Array.from({ length: 8 }, (_, i) => `Side ${i + 1}`)];

const QUAD_BLOCK_LABELS = ['Lower Left', 'Upper Left', 'Lower Right', 'Upper Right'];

function launchpadSectionHtml(route, index) {
  const on = !!(route.features & FEATURE.LAUNCHPAD);
  const buttons = state.lpActions.map((act, i) => `<div class="lp-button">
        <span class="lp-button-label">${LP_BUTTON_LABELS[i]}</span>
        ${actionEditorHtml(act, `data-act-owner="lp" data-act-index="${i}" data-route-index="${index}"`, noteSelectOptions, true, DIVISIONS)}
      </div>`).join('');
  const opt = (v, cur, l) => `<option value="${v}" ${cur === v ? 'selected' : ''}>${l}</option>`;
  const octave = Math.min(2, route.lpOctave || 0);
  const quad = route.lpQuad || defaultLpQuad();
  const qAttrs = `data-route-index="${index}"`;
  return `<div class="${featureRowClass(on)}">
      ${on ? `<div class="feature-head">
        ${switchHtml(index, 'launchpad', on, 'Launchpad')}
        ${switchHtml(index, 'lpQuadEnabled', quad.enabled, 'Break Off a Quad')}
      </div>
      <div class="arp-fields">
        <div class="arp-field"><label>Octave</label><select data-field="lpOctave" ${qAttrs}>${opt(0, octave, '0')}${opt(1, octave, '-1')}${opt(2, octave, '-2')}</select></div>
        ${quad.enabled ? `<div class="arp-field"><label>Quadrant</label><select data-lp-quad-field="block" ${qAttrs}>${QUAD_BLOCK_LABELS.map((l, i2) => opt(i2, quad.block, l)).join('')}</select></div>
        <div class="arp-field"><label>Quadrant Channel</label><select data-lp-quad-field="channel" ${qAttrs}>${Array.from({ length: 16 }, (_, c) => opt(c, quad.channel, c + 1)).join('')}</select></div>
        <div class="arp-field"><label>Quadrant Start Note</label><select data-lp-quad-field="startNote" ${qAttrs}>${noteSelectOptions(quad.startNote)}</select></div>` : ''}
      </div>` : switchHtml(index, 'launchpad', on, 'Launchpad')}
      ${on ? `<div class="lp-buttons-header">
        <p class="note-hint">Buttons light to show what they're doing. Button light color is a raw Launchpad velocity, used while the button is on. 0 keeps the usual colors.</p>
        <button type="button" class="btn btn-ghost btn-tiny" data-action="resetLpDefaults">Reset to Defaults</button>
      </div>
      <div class="lp-buttons">${buttons}</div>` : ''}
    </div>`;
}

routesContainer.addEventListener('change', (e) => {
  const field = e.target.dataset.lpQuadField;
  if (!field) return;
  const route = state.routes[parseInt(e.target.dataset.routeIndex, 10)];
  const quad = (route.lpQuad = route.lpQuad || defaultLpQuad());
  quad[field] = parseInt(e.target.value, 10);
  markDirty();
});

// Mapping anything to a looper action puts the button in Looper mode, the looper only runs there.
function ensureLooperMode() {
  if (state.global.buttonAction === 11) return;
  state.global.buttonAction = 11;
  renderGlobalCard();
  toast('Button Action set to LOOPER for the looper mapping', 'warn');
}

routesContainer.addEventListener('change', (e) => {
  const owner = e.target.dataset.actOwner;
  if (!owner) return;
  const index = parseInt(e.target.dataset.routeIndex, 10);
  const i = parseInt(e.target.dataset.actIndex, 10);
  if (e.target.dataset.mapSource !== undefined) {
    const entry = mapListFor(owner)[i];
    let v = parseInt(e.target.value, 10);
    if (!entry || Number.isNaN(v)) return;
    v = Math.min(127, Math.max(0, v));
    e.target.value = v;
    entry.source = v;
    markDirty();
    return;
  }
  const act = actionFor(owner, i);
  const field = e.target.dataset.actField;
  if (!act || !field) return;
  const wasLooper = usesLooper(act); // before applyActionField reassigns act's fields on a type change
  const redraw = applyActionField(act, field, e.target.type === 'checkbox' ? (e.target.checked ? 1 : 0) : e.target.value);
  if (usesLooper(act)) ensureLooperMode();
  markDirty();
  // A type change here can make looperMapped() flip either way (first Looper mapping added, or
  // the last one removed), which the per-route Looper switch and the Looper row's own collapse
  // both depend on — refresh every route, not just this one, to pick that up everywhere.
  if (redraw && (wasLooper || usesLooper(act))) renderRoutes();
  else if (redraw) refreshRouteCard(index);
  if (redraw || usesLiveChannel(act)) refreshArpCards();
});

routesContainer.addEventListener('click', async (e) => {
  const el = e.target.closest('[data-action="addMapEntry"], [data-action="removeMapEntry"], [data-action="learnMapSource"], [data-action="learnActOut"]');
  if (!el) return;
  const owner = el.dataset.actOwner;
  const index = parseInt(el.dataset.routeIndex, 10);
  const i = parseInt(el.dataset.actIndex, 10);
  const action = el.dataset.action;
  if (action === 'addMapEntry') {
    const list = mapListFor(owner);
    const last = list[list.length - 1];
    list.push({ source: last ? Math.min(127, last.source + 1) : (owner === 'cc' ? 20 : 36), action: last ? { ...last.action } : defaultAction(ACT.CC_MOMENTARY) });
  } else if (action === 'removeMapEntry') {
    mapListFor(owner).splice(i, 1);
    refreshArpCards();
  } else {
    if (!device.connected) { toast('Not connected to a device', 'error'); return; }
    const wantCc = action === 'learnActOut' || owner === 'cc';
    el.disabled = true;
    el.textContent = wantCc ? 'Move a control…' : 'Play a note…';
    try {
      const r = await device.learn();
      if (wantCc && r.type !== 2) toast('That was a note, move a control', 'error');
      else if (!wantCc && r.type !== 1) toast('That was a CC, play a note', 'error');
      else if (action === 'learnActOut') actionFor(owner, i).a = r.number;
      else mapListFor(owner)[i].source = r.number;
    } catch (err) {
      toast('Nothing heard in 10 seconds', 'error');
    }
  }
  markDirty();
  refreshRouteCard(index);
});

// A route with a Live Out Channel mapped on it shows its arp's Follows Live Ch Change switch.
function routeHasLiveChannel(route) {
  const inList = (list) => list.some((e) => usesLiveChannel(e.action));
  return ((route.features & FEATURE.NOTE_TO_CC) && inList(state.noteMap)) ||
    ((route.features & FEATURE.CC_MAP) && inList(state.ccMap)) ||
    ((route.features & FEATURE.LAUNCHPAD) && state.lpActions.some(usesLiveChannel));
}

function refreshArpCards() {
  state.routes.forEach((r, i) => { if (r.arpSlot) refreshRouteCard(i); });
}

// Scale: snaps notes to the key set in the yellow Scale row, with this route's Layout for how notes map in.
function scaleSectionHtml(route, index) {
  const on = !!(route.features & FEATURE.SCALE);
  if (!on) return `<div class="${featureRowClass(false)}">${switchHtml(index, 'scaleOn', false, 'Scale', 'switch-yellow')}</div>`;
  return `<div class="${featureRowClass(true)}">
      <div class="feature-head">
        ${switchHtml(index, 'scaleOn', true, 'Scale', 'switch-yellow')}
        <div class="scale-layout"><label>Layout</label>
          <select data-scale-field="layout" data-route-index="${index}">${LAYOUTS.map((l, i) => `<option value="${i}" ${(route.scaleLayout || 0) === i ? 'selected' : ''}>${l}</option>`).join('')}</select>
        </div>
      </div>
    </div>`;
}

routesContainer.addEventListener('change', (e) => {
  if (e.target.dataset.scaleField !== 'layout') return;
  state.routes[parseInt(e.target.dataset.routeIndex, 10)].scaleLayout = parseInt(e.target.value, 10);
  markDirty();
});

// Auto Chord: each note plays a chord. With Scale on the same route, the positions are scale
// degrees from the played note, so the chord stays in key. Without it, they're the 12 semitones.
const CHROMATIC_POSITION_LABELS = ['Root', 'm2', 'M2', 'm3', 'M3', 'P4', 'TT', 'P5', 'm6', 'M6', 'm7', 'M7'];

function chordPositionCount(route) {
  return (route.features & FEATURE.SCALE) ? (SCALES[state.scale.scaleType]?.steps.length || 7) : 12;
}

// Keeps only positions a route's chord can show, so no hidden position ever sounds.
function trimChordMask(route) {
  route.chordMask = (route.chordMask || 0) & ((1 << chordPositionCount(route)) - 1);
}

function trimChordMasks() {
  state.routes.forEach((r) => { if (r.features & FEATURE.AUTO_CHORD) trimChordMask(r); });
}

function autoChordSectionHtml(route, index) {
  const on = !!(route.features & FEATURE.AUTO_CHORD);
  const count = chordPositionCount(route);
  const diatonic = count !== 12;
  const chips = Array.from({ length: count }, (_, k) => `
    <label class="switch switch-port port-chip" title="${diatonic ? `Scale position ${k + 1}` : CHROMATIC_POSITION_LABELS[k]}">
      <input type="checkbox" data-chord-bit="${k}" data-route-index="${index}" ${(route.chordMask || 0) & (1 << k) ? 'checked' : ''}>
      <span class="switch-track"><span class="switch-thumb"></span></span>
      <span class="switch-label">${diatonic ? k + 1 : CHROMATIC_POSITION_LABELS[k]}</span>
    </label>`).join('');
  return `<div class="${featureRowClass(on)}">
      ${switchHtml(index, 'autoChord', on, 'Auto Chord', 'switch-yellow')}
      ${on ? `<div class="port-switches chord-positions">${chips}</div>` : ''}
    </div>`;
}

routesContainer.addEventListener('change', (e) => {
  const bit = e.target.dataset.chordBit;
  if (bit === undefined) return;
  const k = parseInt(bit, 10);
  const route = state.routes[parseInt(e.target.dataset.routeIndex, 10)];
  route.chordMask = e.target.checked ? ((route.chordMask || 0) | (1 << k)) : ((route.chordMask || 0) & ~(1 << k));
  markDirty();
});

// Arp: up to 4 routes, each in its own slot, all on the global clock's grid.
function arpSectionHtml(route, index) {
  const on = !!route.arpSlot;
  if (!on) return `<div class="${featureRowClass(false)}">${switchHtml(index, 'arpOn', false, 'Arp', 'switch-red')}</div>`;
  const s = route.arpSlot - 1;
  const a = state.arps[s];
  const opt = (v, cur, label) => `<option value="${v}" ${cur === v ? 'selected' : ''}>${label}</option>`;
  const field = (name, html) => `<div class="arp-field"><label>${name}</label>${html}</div>`;
  let holdChannels = opt(16, a.holdChannel, 'Any');
  for (let c = 0; c < 16; c++) holdChannels += opt(c, a.holdChannel, c + 1);
  const attrs = (f) => `data-arp-field="${f}" data-arp-slot="${s}" data-route-index="${index}"`;
  const velMode = a.aftertouch ? (a.aftertouchLite ? 3 : 2) : (a.velocity ? 1 : 0);
  const liteOk = !device.connected || device.protocolVersion >= 14 || velMode === 3; // Aftertouch Lite, firmware 2.17
  const chOptions = (cur) => opt(0, cur, 'Off') + Array.from({ length: 16 }, (_, c) => opt(c + 1, cur, c + 1)).join('');
  const table = divisionTableHtml(a, s, index, 'Default, on/off');
  return `<div class="${featureRowClass(true)}">
      ${switchHtml(index, 'arpOn', true, `Arp ${route.arpSlot}`, 'switch-red')}
      <div class="arp-fields">
        ${field('Mode', `<select ${attrs('mode')}>${ARP_MODE_ORDER.map((i) => opt(i, a.mode, ARP_MODES[i])).join('')}</select>`)}
        ${field('Octaves', `<select ${attrs('octaves')}>${[1, 2, 3, 4].map((o) => opt(o, a.octaves, o)).join('')}</select>`)}
        ${field('Gate %', `<input type="number" min="5" max="100" value="${a.gate}" ${attrs('gate')}>`)}
        ${field('Swing', `<select ${attrs('swing')}>${SWING_AMOUNTS.map(([v, l]) => opt(v, a.swing || 0, l)).join('')}</select>`)}
        ${a.swing ? field('Swing Base', `<select ${attrs('swingBase')}>${opt(0, a.swingBase || 0, '1/16')}${opt(1, a.swingBase || 0, '1/8')}</select>`) : ''}
        ${field('Velocity', `<select ${attrs('velocityMode')}>${opt(0, velMode, 'Played')}${opt(1, velMode, 'Fixed')}${opt(2, velMode, 'Aftertouch')}${liteOk ? opt(3, velMode, 'Aftertouch Lite') : ''}</select>
          ${velMode === 1 ? `<input type="number" min="1" max="127" value="${a.velocity}" ${attrs('velocity')}>` : ''}`)}
        ${routeHasLiveChannel(route) ? field('&nbsp;', `<label class="switch"><input type="checkbox" ${attrs('followsLiveChannel')} ${a.followsLiveChannel ? 'checked' : ''}><span class="switch-track"><span class="switch-thumb"></span></span><span class="switch-label">Follows Live Ch Change</span></label>`) : ''}
        ${field('Bypass ch', `<select ${attrs('bypassChannel')}>${chOptions(a.bypassChannel)}</select>`)}
        ${field('Bass ch', `<select ${attrs('bassChannel')}>${chOptions(a.bassChannel)}</select>`)}
        ${field('Hold', `<select ${attrs('holdType')}>${opt(0, a.holdType, 'None')}${opt(2, a.holdType, 'CC')}</select>
          ${a.holdType ? `<select ${attrs('holdChannel')} title="Channel">${holdChannels}</select>
          <input type="number" min="0" max="127" value="${a.holdNumber}" ${attrs('holdNumber')} title="CC number">` : ''}
          <button type="button" class="btn btn-ghost btn-tiny" data-action="learnArpHold" data-arp-slot="${s}" data-route-index="${index}">Learn</button>`)}
      </div>
      <label class="arp-table-label">Division</label>
      ${table}
    </div>`;
}

// Echo: each note the route sends repeats at the echo division, fading out over its repeats. A
// division square's trigger latches its division, pressed again it goes back to the default.
// Bounce (1.64): each gap is a harmonic fraction of the last. Bounce 1/2 halves it every repeat, a
// ball settling fast, out to 8/9. Slow is the same fractions upside down, so the gaps grow.
// Stored as -8..8, 8 the strongest Bounce.
const ECHO_BOUNCES = [
  ...Array.from({ length: 8 }, (_, k) => [-(8 - k), `Slow ${k + 2}/${k + 1}`]),
  [0, 'Off'],
  ...Array.from({ length: 8 }, (_, k) => [k + 1, `Bounce ${8 - k}/${9 - k}`])
];

routesContainer.addEventListener('change', (e) => {
  if (!('echoBounce' in e.target.dataset)) return;
  state.echo.bounce = parseInt(e.target.value, 10) || 0;
  markDirty();
});

// Per-Note Parameter Lock (1.59): hold a key on this route and move a CC, and that value is locked
// to the key, played back the next time it plays. One route at a time.
function plockSectionHtml(route, index) {
  const on = !!(route.features & FEATURE.PLOCK);
  if (!on) return `<div class="${featureRowClass(false)}">${switchHtml(index, 'plockOn', false, 'Per-Note Parameter Lock')}</div>`;
  const p = state.plock || defaultPlock();
  const opt = (v, l) => `<option value="${v}" ${p.delay === v ? 'selected' : ''}>${l}</option>`;
  return `<div class="${featureRowClass(true)}">
      <div class="feature-head">
        ${switchHtml(index, 'plockOn', true, 'Per-Note Parameter Lock')}
        ${switchHtml(index, 'plockGlide', !!p.glide, 'Glide')}
      </div>
      <div class="arp-fields">
        <div class="arp-field"><label>Delay</label><select data-plock-delay data-route-index="${index}">${DIVISIONS.map((d, i) => opt(i + 1, d)).join('')}${opt(0, 'None')}</select></div>
        <div class="arp-field arp-field-switch"><button type="button" class="btn btn-ghost btn-tiny" data-action="clearPlocks">Clear Locks</button></div>
      </div>
    </div>`;
}

routesContainer.addEventListener('change', (e) => {
  if (!('plockDelay' in e.target.dataset)) return;
  state.plock = state.plock || defaultPlock();
  state.plock.delay = parseInt(e.target.value, 10) || 0;
  markDirty();
});

routesContainer.addEventListener('click', (e) => {
  if (!e.target.closest('[data-action="clearPlocks"]')) return;
  if (!device.connected) { toast('Not connected to a device', 'error'); return; }
  device.clearParameterLocks();
  toast('Parameter locks cleared', 'success');
});

function echoSectionHtml(route, index) {
  const on = !!(route.features & FEATURE.ECHO);
  if (!on) return `<div class="${featureRowClass(false)}">${switchHtml(index, 'echoOn', false, 'Echo', 'switch-red')}</div>`;
  const e = state.echo;
  const attrs = (f) => `data-echo-field="${f}" data-route-index="${index}"`;
  return `<div class="${featureRowClass(true)}">
      <div class="feature-head">
        ${switchHtml(index, 'echoOn', true, 'Echo', 'switch-red')}
        ${switchHtml(index, 'echoGlobal', !!e.global, 'Global Echo (All Ch)')}
        ${switchHtml(index, 'echoLatching', e.latching !== false, 'Echo Latching')}
        ${e.global ? '' : switchHtml(index, 'echoAfter', e.afterRoute !== false, 'Echo After Route')}
      </div>
      <div class="arp-fields">
        <div class="arp-field"><label>Repeats</label><input type="number" min="1" max="32" value="${e.repeats}" ${attrs('repeats')}></div>
        <div class="arp-field"><label>Level %</label><input type="number" min="1" max="100" value="${e.level}" ${attrs('level')}></div>
        <div class="arp-field"><label>Bounce</label><select data-echo-bounce data-route-index="${index}">${ECHO_BOUNCES.map(([v, l]) => `<option value="${v}" ${(e.bounce || 0) === v ? 'selected' : ''}>${l}</option>`).join('')}</select></div>
        <div class="arp-field arp-field-switch">${switchHtml(index, 'echoNatural', !!e.naturalFade, 'Natural Fade')}</div>
      </div>
      <label class="arp-table-label">Division</label>
      ${divisionTableHtml(e, 'echo', index, e.latching !== false ? 'Default, on/off' : 'Default')}
    </div>`;
}

// Stutter: holding a division square's note or CC loops that length of what the route just played,
// muting it live, until released or the runout. Every square is momentary, the default too.
function stutterSectionHtml(route, index) {
  const on = !!(route.features & FEATURE.STUTTER);
  if (!on) return `<div class="${featureRowClass(false)}">${switchHtml(index, 'stutterOn', false, 'Stutter', 'switch-red')}</div>`;
  const st = state.stutter;
  return `<div class="${featureRowClass(true)}">
      <div class="feature-head">
        ${switchHtml(index, 'stutterOn', true, 'Stutter', 'switch-red')}
        ${switchHtml(index, 'stutterGlobal', !!st.global, 'Global Stutter (All Ch)')}
        ${switchHtml(index, 'stutterLatching', !!st.latching, 'Stutter Latching')}
        ${st.global ? '' : switchHtml(index, 'stutterAfter', st.afterRoute !== false, 'Stutter After Route')}
      </div>
      <div class="arp-fields">
        <div class="arp-field"><label>Runout Bars</label><select data-stutter-field="maxBars" data-route-index="${index}">${STUTTER_RUNOUTS.map((v) => `<option value="${v}" ${st.maxBars === v ? 'selected' : ''}>${v === 0 ? 'Off' : v}</option>`).join('')}</select></div>
      </div>
      <label class="arp-table-label">Division</label>
      ${divisionTableHtml(st, 'stutter', index, '')}
    </div>`;
}

routesContainer.addEventListener('change', (e) => {
  if (e.target.dataset.stutterField !== 'maxBars') return;
  const v = parseInt(e.target.value, 10);
  state.stutter.maxBars = STUTTER_RUNOUTS.includes(v) ? v : 0;
  markDirty();
});

routesContainer.addEventListener('change', (e) => {
  const field = e.target.dataset.echoField;
  if (!field) return;
  const limits = { repeats: [1, 32], level: [1, 100] }[field];
  let v = parseInt(e.target.value, 10);
  if (Number.isNaN(v)) v = defaultEcho()[field];
  v = Math.min(limits[1], Math.max(limits[0], v));
  e.target.value = v;
  state.echo[field] = v;
  markDirty();
});

// A division table: the default square, then up to 7 squares a learned note or CC switches to. The
// default square's trigger turns the arp or echo off and on, and stutters like the others.
// owner is an arp slot's settings (key 0-3), the echo's (key 'echo') or the stutter's (key 'stutter').
function divisionTableHtml(owner, key, index, defaultLabel) {
  const opt = (v, cur, label) => `<option value="${v}" ${cur === v ? 'selected' : ''}>${label}</option>`;
  const ids = `data-arp-slot="${key}" data-route-index="${index}"`;
  // Stutter also has 4 and 2 bars, listed longest first above the musical divisions.
  const list = key === 'stutter' ? [[20, '4 bars'], [19, '2 bars'], ...DIVISIONS.map((d, i) => [i, d])] : DIVISIONS.map((d, i) => [i, d]);
  const divSelect = (k, cur) => `<select data-arp-square="${k}" ${ids}>${list.map(([i, d]) => opt(i, cur, d)).join('')}</select>`;
  const squares = owner.squares.map((sq, k) => sq && `
      <div class="arp-square">
        ${divSelect(k, sq.division)}
        <span class="arp-trigger">${triggerLabel(sq)}</span>
        <span class="arp-square-actions">
          <button type="button" class="btn btn-ghost btn-tiny" data-action="learnArpSquare" data-square="${k}" ${ids}>Learn</button>
          <button type="button" class="btn btn-ghost btn-tiny" data-action="removeArpSquare" data-square="${k}" ${ids} title="Remove">×</button>
        </span>
      </div>`).filter(Boolean).join('');
  const canAdd = owner.squares.some((sq) => !sq);
  const def = owner.defaultTrigger || noTrigger();
  return `<div class="arp-divisions">
      <div class="arp-square arp-square-default">
        ${divSelect(-1, owner.division)}
        <span class="arp-trigger">${[defaultLabel, def.triggerType ? triggerLabel(def) : ''].filter(Boolean).join(' · ') || 'No trigger'}</span>
        <span class="arp-square-actions">
          <button type="button" class="btn btn-ghost btn-tiny" data-action="learnArpSquare" data-square="-1" ${ids}>Learn</button>
          ${def.triggerType ? `<button type="button" class="btn btn-ghost btn-tiny" data-action="removeArpSquare" data-square="-1" ${ids} title="Clear the trigger">×</button>` : ''}
        </span>
      </div>
      ${squares}
      ${canAdd ? `<button type="button" class="arp-square arp-square-add" data-action="addArpSquare" ${ids} title="Add a division">+</button>` : ''}
    </div>`;
}

function tableOwner(key) {
  if (key === 'echo') return state.echo;
  if (key === 'stutter') return state.stutter;
  return state.arps[parseInt(key, 10)];
}

function triggerLabel(sq) {
  if (!sq.triggerType) return 'No trigger';
  const ch = sq.triggerChannel > 15 ? 'any ch' : `ch ${sq.triggerChannel + 1}`;
  return `${sq.triggerType === 1 ? 'Note' : 'CC'} ${sq.triggerNumber} · ${ch}`;
}

routesContainer.addEventListener('change', (e) => {
  const k = e.target.dataset.arpSquare;
  if (k === undefined) return;
  const a = tableOwner(e.target.dataset.arpSlot);
  const v = parseInt(e.target.value, 10);
  if (k === '-1') a.division = v;
  else a.squares[parseInt(k, 10)].division = v;
  markDirty();
});

routesContainer.addEventListener('click', async (e) => {
  const el = e.target.closest('[data-action="addArpSquare"], [data-action="removeArpSquare"], [data-action="learnArpSquare"]');
  if (!el) return;
  const a = tableOwner(el.dataset.arpSlot);
  const routeIndex = parseInt(el.dataset.routeIndex, 10);
  const action = el.dataset.action;
  if (action === 'addArpSquare') {
    const free = a.squares.findIndex((sq) => !sq);
    if (free >= 0) a.squares[free] = { division: 8, triggerType: 0, triggerChannel: 16, triggerNumber: 0 }; // 1/8
  } else if (action === 'removeArpSquare') {
    const k = parseInt(el.dataset.square, 10);
    if (k < 0) a.defaultTrigger = noTrigger();
    else a.squares[k] = null;
  } else {
    if (!device.connected) { toast('Not connected to a device', 'error'); return; }
    el.disabled = true;
    el.textContent = 'Play a note or move a control…';
    try {
      const r = await device.learn();
      const k = parseInt(el.dataset.square, 10);
      const trigger = { triggerType: r.type === 1 ? 1 : 2, triggerChannel: r.channel, triggerNumber: r.number };
      if (k < 0) a.defaultTrigger = trigger;
      else Object.assign(a.squares[k], trigger);
    } catch (err) {
      toast('Nothing heard in 10 seconds', 'error');
    }
  }
  markDirty();
  refreshRouteCard(routeIndex);
});

const ARP_STRUCTURAL = new Set(['velocityMode', 'holdType', 'swing']);

routesContainer.addEventListener('change', (e) => {
  const field = e.target.dataset.arpField;
  if (!field) return;
  const a = state.arps[parseInt(e.target.dataset.arpSlot, 10)];
  if (a && field === 'followsLiveChannel') {
    a.followsLiveChannel = e.target.checked;
    markDirty();
    return;
  }
  let v = parseInt(e.target.value, 10);
  if (!a || Number.isNaN(v)) return;
  if (field === 'velocityMode') {
    a.aftertouch = v === 2 || v === 3;
    a.aftertouchLite = v === 3;
    a.velocity = v === 1 ? (a.velocity || 100) : 0;
  } else {
    const limits = { gate: [5, 100], velocity: [1, 127], holdNumber: [0, 127] }[field];
    if (limits) { v = Math.min(limits[1], Math.max(limits[0], v)); e.target.value = v; }
    a[field] = v;
  }
  markDirty();
  if (ARP_STRUCTURAL.has(field)) refreshRouteCard(parseInt(e.target.dataset.routeIndex, 10));
});

routesContainer.addEventListener('click', async (e) => {
  const el = e.target.closest('[data-action="learnArpHold"]');
  if (!el) return;
  if (!device.connected) { toast('Not connected to a device', 'error'); return; }
  const a = state.arps[parseInt(el.dataset.arpSlot, 10)];
  el.disabled = true;
  el.textContent = 'Move a control…';
  try {
    const r = await device.learn();
    if (r.type !== 2) toast('That was a note, move a control', 'error');
    else Object.assign(a, { holdType: 2, holdChannel: r.channel, holdNumber: r.number });
    markDirty();
  } catch (err) {
    toast('Nothing heard in 10 seconds', 'error');
  }
  refreshRouteCard(parseInt(el.dataset.routeIndex, 10));
});

// A feature switch that's off takes half the column, so off switches sit two to a row. Its section
// takes the whole width once it's on.
// The switch rows under CC Map Start. Closed ones stay on top in their usual order, and the ones
// opened up (settings or a hint showing) pile up below, so no closed switch sits between open ones.
function toggleRowsHtml(route, index) {
  const rows = [];
  if (looperMapped()) rows.push([false, `<div class="field-row">
              ${switchHtml(index, 'looperEnabled', route.looperEnabled !== false, 'Looper', 'switch-green')}
            </div>`]);
  rows.push([!!route.monoRetrig, `<div class="${featureRowClass(!!route.monoRetrig)}">
              ${switchHtml(index, 'monoRetrig', !!route.monoRetrig, 'Mono Retrig')}
              ${route.monoRetrig ? '<p class="note-hint">Poly to Mono. Helps samplers play more like analog CV synths. Lifting a key recalls the next still-held key.</p>' : ''}
            </div>`]);
  rows.push([!!route.roundRobin, `<div class="${featureRowClass(!!route.roundRobin)}">
              <div class="round-robin-row">
                ${switchHtml(index, 'roundRobin', !!route.roundRobin, 'Round Robin')}
                ${route.roundRobin ? switchHtml(index, 'roundRobinRandom', !!route.roundRobinRandom, 'Rand', 'cc-map-row-indent') : ''}
                ${route.roundRobin && priorityRobinSupported() ? switchHtml(index, 'roundRobinPriority', !!route.roundRobinPriority, 'Priority', 'cc-map-row-indent') : ''}
                ${route.roundRobin && velocityRobinSupported() ? switchHtml(index, 'roundRobinVelocity', !!route.roundRobinVelocity, 'Velocity', 'cc-map-row-indent') : ''}
              </div>
              ${route.roundRobin ? `<p class="note-hint">Mono to Poly. ${route.roundRobinVelocity ? 'Each new note goes to a selected channel by how hard it is played, the softest to the channel numbered 1 and the hardest to the last. Route Velocity % moves the split.' : route.roundRobinPriority ? 'Each new note takes the first free selected channel, numbered in the order you added them. When all are down the oldest note gives up its channel.' : (route.roundRobinRandom ? 'Picks a random selected channel for each new note.' : 'Cycles each new note to a different selected channel.')}</p>` : ''}
            </div>`]);
  if (featuresSupported()) {
    const sections = [mapSectionHtml(route, index, 'note'), mapSectionHtml(route, index, 'cc'), launchpadSectionHtml(route, index),
      scaleSectionHtml(route, index), autoChordSectionHtml(route, index), arpSectionHtml(route, index),
      echoSectionHtml(route, index), stutterSectionHtml(route, index), plockSectionHtml(route, index)];
    for (const html of sections) rows.push([html.trimStart().startsWith(`<div class="${featureRowClass(true)}"`), html]);
  }
  // Off ones stay in the output column. On ones open below both columns and pile up on both sides.
  // pills: each on one's switch label, shown after the name of a collapsed route.
  const pills = rows.filter(r => r[0]).map(r => (r[1].match(/class="switch-label">([^<]*)</) || [])[1]).filter(Boolean);
  return { off: rows.filter(r => !r[0]).map(r => r[1]).join(''), on: rows.filter(r => r[0]).map(r => r[1]).join(''), pills };
}
function featureRowClass(on) {
  return on ? 'field-row field-row-wide feature-open' : 'field-row';
}

// Turning a single-route feature on in one route turns it off everywhere else.
function claimFeature(index, bit, label) {
  state.routes.forEach((r, i) => {
    if (i !== index && (r.features & bit)) {
      r.features &= ~bit;
      toast(`${label} moved here from route ${i + 1}`, 'warn');
      refreshRouteCard(i);
    }
  });
}

function renderRoutes() {
  renderScaleRow();
  renderLooperRow();
  emptyHint.hidden = state.routes.length !== 0;
  const snaps = motionArmed() ? [...routesContainer.querySelectorAll('.route-card')].filter(motionOnScreen).map((el) => [el.dataset.routeIndex, motionBegin(el)]) : [];
  routesContainer.innerHTML = state.routes.map((r, i) => renderRouteCard(r, i)).join('');
  for (const [i, snap] of snaps) motionEnd(snap, routesContainer.querySelector(`.route-card[data-route-index="${i}"]`));
}

// Toggling a single card's note/cc range doesn't shift anyone else's index or badge, so refresh
// just that card instead of re-rendering the whole (possibly 256-long) list.
function refreshRouteCard(index, animateStaple) {
  const el = routesContainer.querySelector(`.route-card[data-route-index="${index}"]`);
  if (!el) { renderRoutes(); return; }
  const snap = motionBegin(el);
  el.outerHTML = renderRouteCard(state.routes[index], index, animateStaple);
  motionEnd(snap, routesContainer.querySelector(`.route-card[data-route-index="${index}"]`));
}

// Motion for what a click changes. A block that appears swings out like a switchblade with a flash, and a feature
// block also flashes the bottom edge of the screen. What has to make room slides over, what goes away folds up.
// Only right after a click or a switch, so a re-render from the unit or a timer never measures or moves anything.
const MOTION_MS = 200;
const SWING_MS = 340;
const MOTION_BLOCKS = '.field-row, .feature-open, .looper-cell, .mini-box, .note-hint, .notecc-row';
let motionArmedUntil = 0;
for (const type of ['click', 'change']) document.addEventListener(type, () => { motionArmedUntil = performance.now() + 400; }, true);
function motionKey(el, counts) {
  const ctrl = el.querySelector('input, select, button');
  const attr = ctrl && [...ctrl.attributes].find((a) => /^data-[a-z-]*(field|action)$/.test(a.name));
  const base = attr ? `${attr.name}=${attr.value}` : `${el.className}|${el.textContent.trim().slice(0, 40)}`;
  counts[base] = (counts[base] || 0) + 1;
  return `${base}#${counts[base]}`;
}
// A block inside another block is measured from that block, so it moves only by what changed inside it.
function motionBlocks(root) {
  const map = new Map(), counts = {}, top = root.getBoundingClientRect(), keys = new Map();
  for (const el of root.querySelectorAll(MOTION_BLOCKS)) {
    let outer = el.parentElement.closest(MOTION_BLOCKS);
    if (outer && !root.contains(outer)) outer = null;
    const o = outer ? outer.getBoundingClientRect() : top;
    const r = el.getBoundingClientRect();
    const key = (outer ? `${keys.get(outer)}>` : '') + motionKey(el, counts);
    keys.set(el, key);
    map.set(key, { el, outer: outer && keys.get(outer), x: r.left - o.left, y: r.top - o.top, ax: r.left - top.left, ay: r.top - top.top, w: r.width, h: r.height, open: el.classList.contains('feature-open') });
  }
  return map;
}
function motionArmed() {
  return performance.now() <= motionArmedUntil && !matchMedia('(prefers-reduced-motion: reduce)').matches;
}
function motionOnScreen(el) {
  const r = el.getBoundingClientRect();
  return r.bottom > 0 && r.top < innerHeight;
}
function motionBegin(root) {
  if (!root || !motionArmed()) return null;
  return { height: root.getBoundingClientRect().height, blocks: motionBlocks(root) };
}
function motionEnd(snap, root) {
  if (!snap || !root) return;
  const ease = 'cubic-bezier(0.2, 0.8, 0.2, 1)';
  const height = root.getBoundingClientRect().height;
  const now = motionBlocks(root);
  let featureOpened = false;
  if (Math.abs(height - snap.height) > 1) {
    root.style.overflow = 'hidden';
    root.animate([{ height: `${snap.height}px`, boxSizing: 'border-box' }, { height: `${height}px`, boxSizing: 'border-box' }], { duration: MOTION_MS, easing: ease })
      .finished.then(() => { root.style.overflow = ''; }, () => { root.style.overflow = ''; });
  }
  const grew = height - snap.height > 1;
  const swung = new Set();
  for (const [key, b] of now) {
    const was = snap.blocks.get(key);
    if (!was || (b.open && !was.open)) { // new, or a feature block just opened
      swung.add(key);
      if (b.outer && swung.has(b.outer)) continue; // rides along with the block it is in
      featureOpened ||= b.open;
      // The room opens first, then the block swings out into it.
      b.el.animate([
        { transform: 'rotate(-12deg) scale(0.5, 0.1)', opacity: 0, filter: 'brightness(2.4)' },
        { transform: 'rotate(1.5deg) scale(1.01, 1.04)', opacity: 1, filter: 'brightness(1.6)', offset: 0.6 },
        { transform: 'none', opacity: 1, filter: 'brightness(1)' }
      ], { duration: SWING_MS, delay: grew ? MOTION_MS * 0.6 : 0, fill: 'backwards', easing: 'cubic-bezier(0.2, 0.9, 0.3, 1.2)' });
      b.el.style.transformOrigin = 'top left';
      continue;
    }
    const dx = was.x - b.x, dy = was.y - b.y;
    if (Math.abs(dx) > 1 || Math.abs(dy) > 1) b.el.animate([{ transform: `translate(${dx}px, ${dy}px)` }, { transform: 'none' }], { duration: MOTION_MS, easing: ease });
  }
  for (const [key, was] of snap.blocks) { // gone: a copy folds up where it was
    if (now.has(key) || (was.outer && !now.has(was.outer))) continue;
    const ghost = was.el.cloneNode(true);
    Object.assign(ghost.style, { position: 'absolute', left: `${was.ax}px`, top: `${was.ay}px`, width: `${was.w}px`, height: `${was.h}px`, margin: '0', pointerEvents: 'none', transformOrigin: 'top left' });
    if (getComputedStyle(root).position === 'static') root.style.position = 'relative';
    root.appendChild(ghost);
    ghost.animate([{ transform: 'none', opacity: 1 }, { transform: 'scale(0.96, 0.1)', opacity: 0 }], { duration: MOTION_MS - 40, easing: ease, fill: 'forwards' })
      .finished.then(() => ghost.remove(), () => ghost.remove());
  }
  if (featureOpened) edgeFlash(grew ? MOTION_MS * 0.6 : 0);
}
function edgeFlash(delay = 0) {
  let el = document.getElementById('edgeFlash');
  if (!el) { el = document.createElement('div'); el.id = 'edgeFlash'; document.body.appendChild(el); }
  el.animate([{ opacity: 0 }, { opacity: 1, offset: 0.25 }, { opacity: 0 }], { duration: 450, delay, fill: 'backwards', easing: 'ease-out' });
}

// Structural changes (need a re-render): checkboxes that reveal/hide fields, staple toggle, delete
const STRUCTURAL_FIELDS = new Set(['note', 'cc', 'ccMapEnabled', 'aftertouch', 'aftertouchMap', 'pressure', 'pressureMap', 'allInputTypes', 'allInputChannels', 'allInPorts', 'allOutPorts', 'monoRetrig', 'roundRobin', 'roundRobinRandom', 'roundRobinPriority', 'roundRobinVelocity', 'noteToCc', 'ccMapOn', 'launchpad', 'scaleOn', 'autoChord', 'arpOn', 'echoOn', 'stutterOn', 'lpQuadEnabled', 'stutterGlobal', 'echoGlobal', 'echoLatching', 'plockOn']);

routesContainer.addEventListener('click', (e) => {
  const actionEl = e.target.closest('[data-action]');
  if (!actionEl) return;
  const index = parseInt(actionEl.dataset.routeIndex, 10);
  const action = actionEl.dataset.action;
  if (action === 'resetLpDefaults') {
    state.lpActions = defaultLpActions();
    markDirty();
    renderRoutes();
    toast('Launchpad buttons reset to defaults', 'success');
    return;
  }
  if (action === 'delete') {
    deleteRoute(index);
  } else if (action === 'toggleCollapsed' || action === 'expand') {
    const route = state.routes[index];
    route._collapsed = action === 'expand' ? false : !route._collapsed;
    refreshRouteCard(index, true); // SMIL <animate> plays on insertion even after a full rebuild
    refreshMasterStaple(true);
  } else if (action === 'setNoteRangeAll') {
    state.routes[index].noteStart = 0;
    state.routes[index].noteEnd = 127;
    refreshRouteCard(index);
    syncRouteLive(index);
  } else if (action === 'setCcRangeAll') {
    state.routes[index].ccStart = 0;
    state.routes[index].ccEnd = 127;
    refreshRouteCard(index);
    syncRouteLive(index);
  }
});


routesContainer.addEventListener('change', (e) => {
  const index = e.target.dataset.routeIndex;
  const field = e.target.dataset.field;
  if (index === undefined || !field) return;
  const route = state.routes[parseInt(index, 10)];
  applyRouteFieldChange(route, field, e.target);
  // These three decide whether the looper is reachable, which every route's Looper switch and
  // the Looper row itself follow, so they redraw everything rather than just this card.
  if (field === 'launchpad' || field === 'noteToCc' || field === 'ccMapOn') renderRoutes();
  else if (STRUCTURAL_FIELDS.has(field)) refreshRouteCard(parseInt(index, 10));
  if (field === 'outputChannels') { updateChannelWarning(parseInt(index, 10)); paintRankBadges(parseInt(index, 10)); }
  syncMasterSwitches(parseInt(index, 10));
  syncRouteLive(parseInt(index, 10));
});

// Double-clicking a channel box (1.68) leaves only that channel selected on that side of the route.
// The two clicks of the double-click have already flipped it twice, so this sets it outright.
routesContainer.addEventListener('dblclick', (e) => {
  const label = e.target.closest('.channel-chip label');
  const box = label && document.getElementById(label.htmlFor);
  const field = box?.dataset.field;
  if (field !== 'inputChannels' && field !== 'outputChannels') return;
  e.preventDefault();
  const index = parseInt(box.dataset.routeIndex, 10);
  state.routes[index][field] = 1 << parseInt(box.dataset.bit, 10);
  if (field === 'outputChannels') state.routes[index].outChOrder = [parseInt(box.dataset.bit, 10)];
  box.closest('.channel-grid').querySelectorAll('input').forEach((el) => { el.checked = el === box; });
  if (field === 'outputChannels') { updateChannelWarning(index); paintRankBadges(index); }
  syncMasterSwitches(index);
  syncRouteLive(index);
});

routesContainer.addEventListener('input', (e) => {
  const index = e.target.dataset.routeIndex;
  const field = e.target.dataset.field;
  if (index === undefined || !field) return;
  if (e.target.tagName === 'SELECT') return; // handled on 'change'
  const route = state.routes[parseInt(index, 10)];
  applyRouteFieldChange(route, field, e.target);
  syncRouteLive(parseInt(index, 10));
});

// Enter doesn't submit anything here (no <form>), so without this it looked like it did nothing —
// blurring gives the same "committed" visual as clicking away, which also fires 'change' on these
// text/number fields (blur is a change trigger) so the value is actually saved at that point too.
routesContainer.addEventListener('keydown', (e) => {
  if (e.key !== 'Enter') return;
  const el = e.target;
  if (el.matches('.route-title-input, input[type="number"]')) {
    e.preventDefault();
    el.blur();
  }
});

function applyRouteFieldChange(route, field, el) {
  if (field === 'name') {
    // Belt-and-suspenders beyond the input's own maxlength — the wire format is a fixed 24-byte
    // ASCII field, so anything longer or outside printable ASCII would just get silently truncated
    // or replaced with '?' at save time. Keeping it in sync here means what's on screen is always
    // exactly what will actually get stored.
    const clean = el.value.slice(0, ROUTE_NAME_MAX_LEN).replace(/[^\x20-\x7E]/g, '?');
    route.name = clean;
    if (clean !== el.value) el.value = clean;
    return;
  }
  if (field === 'inputChannels' || field === 'outputChannels' || field === 'inPorts' || field === 'outPorts') {
    const bit = parseInt(el.dataset.bit, 10);
    // Round Robin Priority ranks the output channels in the order they were added, so that order is kept as they come and go.
    const before = field === 'outputChannels' ? routeChannelOrder(route) : null;
    if (el.checked) route[field] |= (1 << bit); else route[field] &= ~(1 << bit);
    if (before) route.outChOrder = el.checked ? [...before, bit] : before.filter((c) => c !== bit);
    return;
  }
  if (field === 'note') { setTypeFlag(route, DATA_TYPE_BITS.note, el.checked); return; }
  if (field === 'cc') { setTypeFlag(route, DATA_TYPE_BITS.cc, el.checked); return; }
  if (field === 'programChange') { setTypeFlag(route, DATA_TYPE_BITS.programChange, el.checked); return; }
  if (field === 'pitchBend') { setTypeFlag(route, DATA_TYPE_BITS.pitchBend, el.checked); return; }
  if (field === 'aftertouch') { setTypeFlag(route, DATA_TYPE_BITS.aftertouch, el.checked); return; }
  if (field === 'aftertouchMap') { setTypeFlag(route, DATA_TYPE_BITS.aftertouchMap, el.checked); return; }
  if (field === 'pressure') { setTypeFlag(route, DATA_TYPE_BITS.pressure, el.checked); return; }
  if (field === 'pressureMap') { route.cpMapEnabled = el.checked; return; }
  if (field === 'sysex') { setTypeFlag(route, DATA_TYPE_BITS.sysex, el.checked); return; }
  if (field === 'common') { route.commonEnabled = el.checked; return; }
  if (field === 'realtime') { route.realtimeEnabled = el.checked; return; }
  if (field === 'clock') { route.clockEnabled = el.checked; return; }
  if (field === 'monoRetrig') { route.monoRetrig = el.checked; return; }
  if (field === 'looperEnabled') { route.looperEnabled = el.checked; renderLooperRow(); return; }
  if (field === 'roundRobin') { route.roundRobin = el.checked; return; }
  // Rand, Priority and Velocity are three ways to pick the channel, only one at a time.
  if (field === 'roundRobinRandom') { route.roundRobinRandom = el.checked; if (el.checked) route.roundRobinPriority = route.roundRobinVelocity = false; return; }
  if (field === 'roundRobinPriority') { route.roundRobinPriority = el.checked; if (el.checked) route.roundRobinRandom = route.roundRobinVelocity = false; return; }
  if (field === 'roundRobinVelocity') { route.roundRobinVelocity = el.checked; if (el.checked) route.roundRobinRandom = route.roundRobinPriority = false; return; }
  if (field === 'ccMapEnabled') {
    route._ccMapEnabled = el.checked;
    if (!el.checked) route.ccMapStart = route.ccStart; // switching off: snap back to "no remap"
    return;
  }
  if (field === 'allInputTypes') {
    // Flips every top-level input data-type switch at once — Note Range, CC Range, Program Change,
    // Pitch Bend, Clock, Ch Pressure Aftertouch, Poly Aftertouch, Sysex, Common, Realtime.
    // Deliberately leaves the sub-switches (AT to CC, Map, and the actual note/cc range values)
    // untouched, and leaves Mono Retrig/Round Robin alone too, since those are Output-side, not Input.
    const on = el.checked;
    route.typeFlags = on ? (route.typeFlags | 0x7F) : (route.typeFlags & ~0x7F);
    route.commonEnabled = on;
    route.realtimeEnabled = on;
    route.clockEnabled = on;
    return;
  }
  if (field === 'noteToCc' || field === 'ccMapOn') {
    const isCc = field === 'ccMapOn';
    const bit = isCc ? FEATURE.CC_MAP : FEATURE.NOTE_TO_CC;
    if (el.checked) {
      claimFeature(state.routes.indexOf(route), bit, isCc ? 'CC to Feature' : 'Note to Feature');
      const list = mapListFor(isCc ? 'cc' : 'note');
      if (!list.length) list.push({ source: isCc ? 20 : 36, action: defaultAction(ACT.CC_MOMENTARY) });
    }
    route.features = el.checked ? (route.features | bit) : (route.features & ~bit);
    refreshArpCards();
    return;
  }
  if (field === 'scaleOn') {
    route.features = el.checked ? (route.features | FEATURE.SCALE) : (route.features & ~FEATURE.SCALE);
    if (route.features & FEATURE.AUTO_CHORD) trimChordMask(route);
    renderScaleRow();
    return;
  }
  if (field === 'arpOn') {
    if (el.checked) {
      const used = new Set(state.routes.filter((r) => r !== route).map((r) => r.arpSlot));
      const free = [1, 2, 3, 4].find((n) => !used.has(n));
      if (!free) {
        el.checked = false;
        toast('All 4 arps are in use', 'error');
        return;
      }
      route.arpSlot = free;
    } else {
      route.arpSlot = 0;
    }
    renderClockRow();
    return;
  }
  if (field === 'autoChord') {
    if (el.checked) {
      route.features |= FEATURE.AUTO_CHORD;
      trimChordMask(route);
      // Starts as a major chord: positions 1, 3, 5 in a scale, or root, M3, P5 without one.
      if (!route.chordMask) route.chordMask = (route.features & FEATURE.SCALE) ? 0b10101 : 0b10010001;
    } else {
      route.features &= ~FEATURE.AUTO_CHORD;
    }
    return;
  }
  if (field === 'stutterOn') {
    if (el.checked) claimFeature(state.routes.indexOf(route), FEATURE.STUTTER, 'Stutter');
    route.features = el.checked ? (route.features | FEATURE.STUTTER) : (route.features & ~FEATURE.STUTTER);
    renderClockRow();
    return;
  }
  if (field === 'echoOn') {
    if (el.checked) claimFeature(state.routes.indexOf(route), FEATURE.ECHO, 'Echo');
    route.features = el.checked ? (route.features | FEATURE.ECHO) : (route.features & ~FEATURE.ECHO);
    renderClockRow();
    return;
  }
  if (field === 'stutterAfter') { state.stutter.afterRoute = el.checked; return; }
  if (field === 'stutterLatching') { state.stutter.latching = el.checked; return; }
  if (field === 'stutterGlobal') { state.stutter.global = el.checked; return; }
  if (field === 'echoAfter') { state.echo.afterRoute = el.checked; return; }
  if (field === 'echoLatching') { state.echo.latching = el.checked; return; }
  if (field === 'echoNatural') { state.echo.naturalFade = el.checked; return; }
  if (field === 'plockGlide') { state.plock = state.plock || defaultPlock(); state.plock.glide = el.checked; return; }
  if (field === 'plockOn') {
    if (el.checked) claimFeature(state.routes.indexOf(route), FEATURE.PLOCK, 'Per-Note Parameter Lock');
    route.features = el.checked ? (route.features | FEATURE.PLOCK) : (route.features & ~FEATURE.PLOCK);
    return;
  }
  if (field === 'echoGlobal') { state.echo.global = el.checked; return; }
  if (field === 'lpOctave') {
    route.lpOctave = parseInt(el.value, 10);
    return;
  }
  if (field === 'lpQuadEnabled') {
    const quad = (route.lpQuad = route.lpQuad || defaultLpQuad());
    quad.enabled = el.checked;
    return;
  }
  if (field === 'launchpad') {
    if (el.checked) claimFeature(state.routes.indexOf(route), FEATURE.LAUNCHPAD, 'Launchpad');
    route.features = el.checked ? (route.features | FEATURE.LAUNCHPAD) : (route.features & ~FEATURE.LAUNCHPAD);
    return;
  }
  if (field === 'allInPorts' || field === 'allOutPorts') {
    // Flips every port switch shown in that row, leaving hidden sidecar ports alone.
    const portField = field === 'allInPorts' ? 'inPorts' : 'outPorts';
    const mask = visiblePortMask(route, portField);
    route[portField] = el.checked ? (route[portField] | mask) : (route[portField] & ~mask);
    return;
  }
  if (field === 'allInputChannels') {
    route.inputChannels = el.checked ? 0xFFFF : 0;
    return;
  }
  if (['noteStart', 'noteEnd', 'ccStart', 'ccEnd', 'transpose', 'velocityScale', 'ccMapStart', 'atMapCC', 'cpMapCC'].includes(field)) {
    const raw = el.value.trim();
    // "-" (and "") are valid in-progress states while typing a negative transpose value — bail
    // without touching state or the field so the next keystroke can complete the number. Clamping
    // eagerly here used to stomp "-" back to "0" before a second digit could ever be typed.
    if (raw === '' || raw === '-') return;
    let value = parseInt(raw, 10);
    if (Number.isNaN(value)) return;
    // Clamp to the field's own min/max (transpose is -64..63, velocityScale is 10..200, everything
    // else is 0..127) instead of just storing whatever was typed — a value outside the wire
    // format's range would either get silently truncated on the device or corrupt the byte, so
    // clamp here where it's visible.
    const min = el.min !== '' ? parseInt(el.min, 10) : -Infinity;
    const max = el.max !== '' ? parseInt(el.max, 10) : Infinity;
    value = Math.min(max, Math.max(min, value));
    route[field] = value;
    if (String(value) !== el.value) el.value = value;
    // While CC mapping is off, CC Map Start just mirrors ccStart (visibly, and in the data actually
    // sent to the device) — a targeted DOM write, not a refresh, so this field doesn't steal focus
    // away from whatever's still being typed in ccStart.
    if (field === 'ccStart' && !route._ccMapEnabled) {
      route.ccMapStart = value;
      const mapInput = routesContainer.querySelector(`.route-card[data-route-index="${el.dataset.routeIndex}"] [data-field="ccMapStart"]`);
      if (mapInput) mapInput.value = value;
    }
    return;
  }
}

function setTypeFlag(route, bit, on) {
  route.typeFlags = on ? (route.typeFlags | bit) : (route.typeFlags & ~bit);
}

function syncRouteLive(index) {
  markDirty();
}

// Firmware 1.2 and later hold 64 routes and report it in IDENTITY_REPLY. Firmware 1.0 reports 256
// but only keeps 99 after a restart, so the limit never goes above 64.
const ROUTE_LIMIT = 64;
function routeLimit() {
  return Math.min(ROUTE_LIMIT, device.deviceInfo?.maxRoutes || ROUTE_LIMIT);
}

function addRoute() {
  if (state.routes.length >= routeLimit()) {
    toast(`The FoxWizard holds up to ${routeLimit()} routes`, 'error');
    return;
  }
  state.routes.push(defaultRoute());
  renderRoutes();
  refreshMasterStaple();
  markDirty();
}

function deleteRoute(index) {
  state.routes.splice(index, 1);
  renderRoutes();
  refreshMasterStaple();
  markDirty();
}

function reorderRoutes(from, to) {
  const [moved] = state.routes.splice(from, 1);
  state.routes.splice(to, 0, moved);
  renderRoutes();
  markDirty();
}

attachDragReorder(routesContainer, { itemSelector: '.route-card', onReorder: reorderRoutes });

// ============================================================================================
// Toolbar: preset file + device bulk sync
// ============================================================================================
document.getElementById('addRouteBtn').addEventListener('click', addRoute);
document.getElementById('addRouteBtnTop').addEventListener('click', addRoute);
document.getElementById('emptyHintAddRoute').addEventListener('click', (e) => { e.preventDefault(); addRoute(); });

// ============================================================================================
// Presets button. This preset as one XML file. With firmware 2.7 and several preset slots, every saved preset as one zip, read
// from and written to the unit without switching it to each slot.
// ============================================================================================
function currentPresetData() {
  return { name: nameAt(state.presets.active), global: state.global, routes: state.routes, noteMap: state.noteMap, ccMap: state.ccMap, lpActions: state.lpActions, scale: state.scale, arps: state.arps, echo: state.echo, stutter: state.stutter, looper: state.looper, plock: state.plock };
}

// Puts a preset on screen. Nothing reaches the unit until Save to Device.
function applyPresetToEditor(preset, markChanged = true) {
  if (markChanged) setNameAt(state.presets.active, cleanName(preset.name, state.presets.active), true); // the file's name, kept when the preset is saved
  state.global = { ...defaultGlobal(), ...preset.global };
  state.noteMap = preset.noteMap || [];
  state.ccMap = preset.ccMap || [];
  state.lpActions = preset.lpActions || defaultLpActions();
  state.scale = preset.scale || defaultScale();
  state.arps = preset.arps || Array.from({ length: ARP_SLOTS }, defaultArp);
  state.echo = preset.echo || defaultEcho();
  state.stutter = preset.stutter || defaultStutter();
  state.looper = preset.looper || defaultLooper();
  state.plock = preset.plock || defaultPlock();
  state.routes = preset.routes.map((r) => ({
    _uid: nextUid++, _collapsed: false, _ccMapEnabled: r.ccMapStart !== r.ccStart, ...r
  }));
  renderGlobalCard();
  renderRoutes();
  if (markChanged) markDirty(); else clearDirty();
}

function downloadBlob(blob, filename) {
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  URL.revokeObjectURL(url);
}

function allPresetsAvailable() { return noUnit() || (unitCanTakeAllPresets() && state.presets.slots > 1); }

function openPresetsDialog() {
  const several = presetsShown() && state.presets.slots > 1;
  const names = presetNamesShown();
  const nameField = (label, index, placeholder) => `<label class="presets-name-field"><span>${label}</span><input type="text" maxlength="${PRESET_NAME_MAX_LEN}" placeholder="${placeholder}" value="${escapeHtml(nameAt(index))}" data-name-index="${index}"></label>`;
  // The 16 slots on top, 8 to a row, each number always in its place. Numbers past the slot count are blank spaces. A number
  // switches preset and closes the box, and the page stays scrolled where it was, so two presets can be compared.
  const p = state.presets;
  const grid = presetsShown() ? `<div class="presets-section presets-switch">
        <div class="presets-grid">${Array.from({ length: PRESET_SLOTS_MAX }, (_, i) => i < p.slots
          ? `<button type="button" class="btn preset-slot${i === p.active ? ' active' : ''}${(p.used >> i) & 1 ? '' : ' empty'}" data-presets-switch="${i}" title="${escapeHtml(slotTitle(i, p))}" aria-pressed="${i === p.active}">${i + 1}</button>`
          : '<span class="btn preset-slot empty presets-grid-blank" aria-hidden="true">&nbsp;</span>').join('')}</div>
        <div class="presets-switch-fields">
          ${names ? nameField('Preset Name', p.active, `Preset ${p.active + 1}`) : ''}
          <label class="presets-name-field presets-count-field"><span>Preset Slots</span><select data-presets-count>${Array.from({ length: PRESET_SLOTS_MAX }, (_, i) => `<option value="${i + 1}" ${p.slots === i + 1 ? 'selected' : ''}>${i + 1}</option>`).join('')}</select></label>
        </div>
      </div>` : '';
  openDialog('Presets', `<div class="presets-dialog">
      ${grid}
      <div class="presets-section">
        <div class="presets-heading-row">
          <p class="presets-heading">${several ? `Preset ${state.presets.active + 1}` : 'This Preset'}</p>
          ${canCopyPresets() ? '<button type="button" class="btn btn-ghost btn-tiny presets-copy-to" data-presets-action="copyTo" title="Put a copy of this preset in another slot">Copy To &rarr;</button>' : ''}
        </div>
        ${names && !grid ? nameField('Preset Name', state.presets.active, `Preset ${state.presets.active + 1}`) : ''}
        <div class="presets-buttons">
          <button type="button" class="btn btn-ghost" data-presets-action="download">Download</button>
          <button type="button" class="btn btn-ghost" data-presets-action="upload">Upload</button>
        </div>
        <p class="note-hint">Download saves this preset from the screen to a file on your computer. Upload opens a file from your computer and puts it on the screen. Then click Save to Device to send it to the FoxWizard.</p>
      </div>
      ${allPresetsAvailable() ? `<div class="presets-section">
        <p class="presets-heading">All Presets</p>
        ${names ? nameField('Bundle Name', BUNDLE_NAME_INDEX, 'Preset Bundle') : ''}
        <div class="presets-buttons">
          <button type="button" class="btn btn-ghost" data-presets-action="downloadAll">Download All</button>
          <button type="button" class="btn btn-ghost" data-presets-action="uploadAll">Upload All</button>
        </div>
        <p class="note-hint">Download All saves every preset to one zip file on your computer. Upload All opens a zip file from your computer and puts each preset into its slot. Slots not in the zip stay as they are.${noUnit() ? ' With no FoxWizard connected the presets are kept in this browser, so Download All is also the backup.' : ''}</p>
      </div>` : ''}
    </div>`, [{ label: 'Close', kind: 'ghost' }], { closeX: true });
  dialogBody.querySelectorAll('input[data-name-index]').forEach((input) => {
    input.addEventListener('change', () => commitNameInput(input));
    input.addEventListener('keydown', (e) => { if (e.key === 'Enter') input.blur(); });
  });
  dialogBody.querySelectorAll('[data-presets-switch]').forEach((btn) => btn.addEventListener('click', () => {
    closeDialog();
    selectPreset(parseInt(btn.dataset.presetsSwitch, 10));
  }));
  dialogBody.querySelector('[data-presets-count]')?.addEventListener('change', async (e) => {
    await changePresetSlots(parseInt(e.target.value, 10));
    if (!dialogEl.hidden) openPresetsDialog(); // the grid shows the new count
  });
  dialogBody.querySelectorAll('[data-presets-action]').forEach((btn) => btn.addEventListener('click', () => {
    closeDialog();
    const action = btn.dataset.presetsAction;
    if (action === 'download') { downloadPreset(currentPresetData()); toast('Preset downloaded', 'success'); }
    else if (action === 'upload') document.getElementById('uploadPresetInput').click();
    else if (action === 'downloadAll') downloadAllPresets();
    else if (action === 'uploadAll') document.getElementById('uploadPresetsZipInput').click();
    else if (action === 'copyTo') openCopyPresetDialog(state.presets.active);
  }));
}
document.getElementById('presetsBtn').addEventListener('click', openPresetsDialog);

// ============================================================================================
// Copy a preset into another slot. Copy To (the Preset row and the Presets box) copies the open preset as it is on screen. A right
// click on a slot number copies that slot. The copy takes the preset's name. The unit stays on the preset it is on: copying into the
// open preset puts the copy on screen and saves it, as Upload does. Slots past the number of slots add slots up to that one.
// ============================================================================================
function canCopyPresets() { return noUnit() || unitCanTakeAllPresets(); }

function presetSlotUsed(i) { return i < state.presets.slots && !!((state.presets.used >> i) & 1); }

function openCopyPresetDialog(from) {
  if (!canCopyPresets()) { toast('Copying presets needs FoxWizard firmware 2.7 or later', 'error'); return; }
  if (!presetSlotUsed(from)) { toast(`Preset ${from + 1} is empty, there is nothing to copy`, 'error'); return; }
  const open = from === state.presets.active;
  const name = nameAt(from);
  // Every number keeps its place. The preset being copied shows greyed out and can't be picked.
  const buttons = Array.from({ length: PRESET_SLOTS_MAX }, (_, i) => i === from
    ? `<button type="button" class="btn preset-slot copy-from" disabled title="Preset ${i + 1} is the one being copied">${i + 1}</button>`
    : `<button type="button" class="btn preset-slot${presetSlotUsed(i) ? '' : ' empty'}${i === state.presets.active ? ' active' : ''}" data-copy-to="${i}" title="${presetSlotUsed(i) ? `Replace preset ${i + 1}${nameAt(i) ? ` (${escapeHtml(nameAt(i))})` : ''}` : `Copy into empty preset ${i + 1}`}">${i + 1}</button>`).join('');
  openDialog(`Copy Preset ${from + 1}`, `<p>Copy preset ${from + 1}${name ? ` (${escapeHtml(name)})` : ''}${open ? ', as it is on screen,' : ''} to:</p>
    <div class="copy-to-slots">${buttons}</div>
    <p class="note-hint">Dashed numbers are empty. A number past the last slot adds slots up to it.</p>`, [{ label: 'Cancel', kind: 'ghost' }]);
  dialogBody.querySelectorAll('[data-copy-to]').forEach((b) => b.addEventListener('click', () => {
    const to = parseInt(b.dataset.copyTo, 10);
    closeDialog();
    if (!presetSlotUsed(to)) { copyPreset(from, to); return; }
    const replacesOpen = to === state.presets.active;
    openDialog(`Replace Preset ${to + 1}?`, `<p>Preset ${to + 1}${nameAt(to) ? ` (${escapeHtml(nameAt(to))})` : ''} is replaced by a copy of preset ${from + 1}.${replacesOpen ? ' It is the open preset, so the copy goes on screen and is saved.' : ''}</p>`, [
      { label: 'Cancel', kind: 'ghost' },
      { label: `Replace Preset ${to + 1}`, kind: 'accent', onClick: () => copyPreset(from, to) }
    ]);
  }));
}

async function copyPreset(from, to) {
  const open = state.presets.active;
  const name = nameAt(from);
  try {
    if (noUnit()) {
      flushEditorToBank();
      const xml = from === open ? serializePreset(currentPresetData()) : bank.xml[from];
      if (!xml) throw userError(`Preset ${from + 1} is empty, there is nothing to copy`);
      if (to >= bank.count) bank.count = to + 1;
      setNameAt(to, name);
      if (to === open) { applyPresetToEditor(parsePreset(xml)); flushEditorToBank(); }
      else { bank.xml[to] = xml; bank.pending[to] = true; saveBank(); }
      state.presets = offlinePresets();
      renderGlobalCard();
    } else {
      await settleAutosave();
      showOverlay(`Copying preset ${from + 1} to preset ${to + 1}…`);
      const preset = from === open ? currentPresetData() : imageToPreset(await device.getPresetImage(from));
      const entry = presetEntry(to, preset);
      if (to + 1 > state.presets.slots) await device.setPresetSlots(to + 1);
      if (to === open) {
        hideOverlay();
        applyPresetToEditor(preset);
        if (!(await saveToDevice())) { toast(`The copy is on screen in preset ${to + 1} and not saved yet. Click Save to Device.`, 'warn'); return; }
      } else {
        await device.putPresetImage(to, entry.image);
      }
      if (presetNamesShown()) { setNameAt(to, name); await syncPresetNames(); }
      await refreshPresets();
      renderGlobalCard();
    }
    toast(to === open ? `Preset ${from + 1} copied into the open preset ${to + 1}` : `Preset ${from + 1} copied to preset ${to + 1}. Click ${to + 1} to open it.`, 'success');
  } catch (err) {
    toast(err.userMessage || `Could not copy preset ${from + 1} to preset ${to + 1}`, 'error');
    if (!noUnit()) { try { await refreshPresets(); renderGlobalCard(); } catch (e) { /* the buttons stay as they were */ } }
  } finally {
    hideOverlay();
  }
}

globalCard.addEventListener('click', (e) => {
  if (e.target.closest('[data-action="copyPresetTo"]')) openCopyPresetDialog(state.presets.active);
});

// ============================================================================================
// Drag a preset number to a new place in the row, as route cards are dragged: hold and drag on a touch screen. The presets between
// move over by one, names with them. Each preset that moved is written into its new slot. A slot left with no preset gets the
// factory defaults, which is what the unit plays in an empty slot, so its number shows filled. The unit follows the open preset to
// its new number, so what plays does not change. Unsaved changes on screen are saved first.
// ============================================================================================
let presetsMoving = false;

// Slot n of the new order holds what slot order[n] held.
function movedOrder(count, from, to) {
  const order = Array.from({ length: count }, (_, i) => i);
  const [moved] = order.splice(from, 1);
  order.splice(to, 0, moved);
  return order;
}

async function movePreset(from, to) {
  if (presetsMoving || from === to || !canCopyPresets()) return;
  const count = state.presets.slots;
  const open = state.presets.active;
  const order = movedOrder(count, from, to);
  const changed = order.map((src, i) => (src !== i ? i : -1)).filter((i) => i >= 0);
  const newOpen = order.indexOf(open);
  const names = order.map((src) => nameAt(src));
  presetsMoving = true;
  try {
    if (noUnit()) {
      flushEditorToBank();
      const xml = order.map((src) => bank.xml[src]);
      for (const i of changed) {
        if (xml[i]) { bank.xml[i] = xml[i]; bank.pending[i] = true; } else { delete bank.xml[i]; delete bank.pending[i]; }
        setNameAt(i, names[i]);
      }
      saveBank();
      showBankSlot(newOpen);
      renderGlobalCard();
    } else {
      await settleAutosave();
      if (dirty && !(await saveToDevice())) { toast('Preset not moved. Save the open preset first.', 'error'); return; }
      showOverlay('Moving presets…');
      // Every preset that moves is read before anything is written, so nothing is written over before it was read.
      const images = new Map();
      for (let k = 0; k < changed.length; k++) {
        const i = changed[k];
        const src = order[i];
        setOverlayProgress(k, changed.length * 2);
        const preset = src === open ? currentPresetData()
          : presetSlotUsed(src) ? imageToPreset(await device.getPresetImage(src)) : emptyPresetData();
        images.set(i, presetEntry(i, preset).image);
      }
      // The open slot cannot be written while it is live: the others first, then the unit moves to the open preset's new number.
      let k = changed.length;
      for (const i of changed) {
        if (i === open) continue;
        setOverlayProgress(k++, changed.length * 2);
        await device.putPresetImage(i, images.get(i));
      }
      if (newOpen !== open) {
        await device.selectPreset(newOpen);
        await device.putPresetImage(open, images.get(open));
      }
      if (presetNamesShown()) {
        for (const i of changed) setNameAt(i, names[i]);
        await syncPresetNames();
      }
      hideOverlay();
      await loadFromDevice(true);
    }
    toast(`Preset ${from + 1} moved to ${to + 1}`, 'success');
  } catch (err) {
    toast(err.userMessage || 'Could not move the presets. Some may be in their new place already, check each one.', 'error');
    if (!noUnit()) { try { await loadFromDevice(true); } catch (e) { /* the buttons stay as they were */ } }
  } finally {
    hideOverlay();
    presetsMoving = false;
  }
}

attachDragReorder(globalCard, {
  itemSelector: '.preset-slot',
  indexAttr: 'presetSlot',
  handleSelector: '.preset-slot',
  holdMs: 400,
  canDrag: (i) => canCopyPresets() && presetSlotUsed(i) && !presetsMoving && !presetSwitching,
  canDrop: (i) => i < state.presets.slots,
  onReorder: (from, to) => { movePreset(from, to); }
});
globalCard.addEventListener('contextmenu', (e) => {
  const button = e.target.closest('[data-preset-slot]');
  if (!button || !canCopyPresets()) return;
  e.preventDefault();
  openCopyPresetDialog(parseInt(button.dataset.presetSlot, 10));
});

document.getElementById('uploadPresetInput').addEventListener('change', async (e) => {
  const file = e.target.files[0];
  e.target.value = '';
  if (!file) return;
  try {
    const preset = await readPresetFile(file);
    applyPresetToEditor(preset);
    if (state.routes.length > routeLimit()) {
      toast(`This preset has ${state.routes.length} routes. The FoxWizard holds ${routeLimit()}, delete some before saving.`, 'error');
    } else {
      toast('Preset loaded — click "Save to Device" to push it', 'success');
    }
  } catch (err) {
    toast('Could not read that preset file', 'error');
  }
});

const pad2 = (n) => String(n).padStart(2, '0');
function presetFileName(slot, name) { return `${pad2(slot + 1)} ${name.replace(/[^a-z0-9\-_ ]+/gi, '_')}.xml`; }

// The zip is named after the bundle, and the bundle's name is also inside it in bundle.txt, so renaming the zip loses nothing.
const BUNDLE_FILE = 'bundle.txt';
function bundleZipName(bundle) { return `${bundle ? bundle.replace(/[^a-z0-9\-_ ]+/gi, '_') : `foxwizard-presets-${new Date().toISOString().slice(0, 10)}`}.zip`; }
function bundleFiles(bundle, enc) { return bundle ? [{ name: BUNDLE_FILE, data: enc.encode(bundle) }] : []; }

async function downloadAllPresets() {
  if (!allPresetsAvailable()) return;
  if (noUnit()) { await downloadAllOffline(); return; }
  await settleAutosave();
  showOverlay('Reading every preset from the unit…');
  try {
    await refreshPresets();
    await syncPresetNames();
    const p = state.presets;
    const slots = [];
    for (let s = 0; s < p.slots; s++) if ((p.used >> s) & 1) slots.push(s);
    const enc = new TextEncoder();
    const files = [];
    for (let i = 0; i < slots.length; i++) {
      const slot = slots[i];
      setOverlayProgress(i, slots.length);
      // The preset open now comes from the screen, the others from their saved files on the unit. Names come from the unit's names.
      const preset = slot === p.active ? currentPresetData() : imageToPreset(await device.getPresetImage(slot));
      const name = nameAt(slot);
      files.push({ name: presetFileName(slot, name || `Preset ${slot + 1}`), data: enc.encode(serializePreset({ ...preset, name })) });
    }
    const bundle = nameAt(BUNDLE_NAME_INDEX);
    files.push(...bundleFiles(bundle, enc));
    downloadBlob(new Blob([await makeZip(files)], { type: 'application/zip' }), bundleZipName(bundle));
    toast(`Downloaded ${slots.length} preset${slots.length === 1 ? '' : 's'}`, 'success');
  } catch (err) {
    toast('Could not read every preset from the unit', 'error');
  } finally {
    hideOverlay();
  }
}

function userError(message) { const e = new Error(message); e.userMessage = message; return e; }

function numberList(nums) {
  if (nums.length < 2) return String(nums[0]);
  return `${nums.slice(0, -1).join(', ')} and ${nums[nums.length - 1]}`;
}

// One preset ready to write: its slot, the preset, its image for the unit and its XML for the browser. Throws when the unit could not hold it.
function presetEntry(slot, preset, xml) {
  if (preset.routes.length > routeLimit()) throw userError(`Preset ${slot + 1} has ${preset.routes.length} routes. The FoxWizard holds ${routeLimit()}.`);
  let image;
  try { image = presetToImage({ ...preset, global: { ...defaultGlobal(), ...preset.global } }); } catch (err) { throw userError(`Preset ${slot + 1} is too big for the FoxWizard to hold.`); }
  return { slot, preset, image, xml };
}

// Reads the zip into what would be written: each preset with its slot and its image. A leading number in the file name is the slot,
// files without one take the lowest free slots in the order they are listed. bundle.txt holds the bundle's name, bundle is null when
// the zip has none. Nothing is sent here.
async function planPresetZip(bytes) {
  const all = (await readZip(bytes)).filter((f) => !/(^|\/)(__MACOSX|\.)/.test(f.name));
  const found = all.filter((f) => /\.xml$/i.test(f.name));
  const bundleFile = all.find((f) => /(^|\/)bundle\.txt$/i.test(f.name));
  const bundle = bundleFile ? cleanName(new TextDecoder().decode(bundleFile.data), BUNDLE_NAME_INDEX) : null;
  if (!found.length) throw userError('That zip has no preset files.');
  found.sort((a, b) => a.name.localeCompare(b.name, undefined, { numeric: true }));
  if (found.length > PRESET_SLOTS_MAX) throw userError(`That zip has ${found.length} presets. The most the FoxWizard holds is ${PRESET_SLOTS_MAX}.`);
  const dec = new TextDecoder();
  const taken = new Set();
  const slotOf = found.map((f) => {
    const m = /^(\d{1,2})(?!\d)/.exec(f.name.split('/').pop());
    const n = m ? parseInt(m[1], 10) : 0;
    if (n >= 1 && n <= PRESET_SLOTS_MAX) {
      if (taken.has(n - 1)) throw userError(`Two files are for preset ${n}.`);
      taken.add(n - 1);
      return n - 1;
    }
    return null;
  });
  let free = 0;
  const entries = found.map((f, i) => {
    let slot = slotOf[i];
    if (slot === null) { while (taken.has(free)) free++; slot = free; taken.add(slot); }
    let preset;
    try { preset = parsePreset(dec.decode(f.data)); } catch (err) { throw userError(`${f.name.split('/').pop()} is not a preset file.`); }
    return presetEntry(slot, preset, dec.decode(f.data));
  });
  entries.sort((a, b) => a.slot - b.slot);
  return { entries, highest: entries[entries.length - 1].slot, bundle };
}

document.getElementById('uploadPresetsZipInput').addEventListener('change', async (e) => {
  const file = e.target.files[0];
  e.target.value = '';
  if (!file) return;
  if (!allPresetsAvailable()) { toast('Connect a FoxWizard with preset slots first', 'error'); return; }
  try {
    askUploadAll(await planPresetZip(new Uint8Array(await file.arrayBuffer())));
  } catch (err) {
    toast(err.userMessage || 'Could not read that zip', 'error');
  }
});

function askUploadAll(plan) {
  const offline = noUnit();
  const have = offline ? bank.count : state.presets.slots;
  const active = offline ? bank.active : state.presets.active;
  const nums = plan.entries.map((e) => e.slot + 1);
  const many = nums.length !== 1;
  const grows = plan.highest + 1 > have;
  const open = plan.entries.some((e) => e.slot === active);
  openDialog('Upload All Presets', `<p>This zip has ${nums.length} preset${many ? 's' : ''}. It replaces preset${many ? 's' : ''} ${numberList(nums)} ${offline ? 'in this browser' : 'on the FoxWizard'}. Other presets stay as they are.</p>
    ${grows ? `<p>Number of Preset Slots Total goes from ${have} to ${plan.highest + 1}.</p>` : ''}
    ${presetNamesShown() ? `<p>Preset names come from the files.${plan.bundle !== null ? ` Bundle Name ${plan.bundle ? `becomes ${escapeHtml(plan.bundle)}` : 'is cleared'}.` : ''}</p>` : ''}
    ${open ? `<p>Preset ${active + 1} is open now, so what is on screen is replaced${!offline && dirty ? ' and its unsaved changes are lost' : ''}.</p>` : ''}`, [
    { label: 'Cancel', kind: 'ghost' },
    { label: 'Replace', kind: 'primary', onClick: () => (offline ? runUploadAllOffline(plan) : runUploadAll(plan)) }
  ]);
}

// Writes the plan to the unit. Returns whether all of it was written.
async function runUploadAll(plan) {
  if (!unitCanTakeAllPresets()) return false;
  await settleAutosave();
  showOverlay('Writing presets to the unit…');
  let at = null;
  let namesOk = true;
  try {
    await refreshPresets();
    if (plan.highest + 1 > state.presets.slots) await device.setPresetSlots(plan.highest + 1);
    await refreshPresets();
    const others = plan.entries.filter((e) => e.slot !== state.presets.active);
    for (let i = 0; i < others.length; i++) {
      at = others[i].slot;
      setOverlayProgress(i, others.length);
      await device.putPresetImage(others[i].slot, others[i].image);
    }
    at = null;
    await refreshPresets();
    if (presetNamesShown()) { // each preset takes the name in its file, an unnamed file clears the slot's name
      for (const e of plan.entries) setNameAt(e.slot, cleanName(e.preset.name, e.slot));
      if (plan.bundle !== null && plan.bundle !== undefined) setNameAt(BUNDLE_NAME_INDEX, plan.bundle);
      namesOk = await syncPresetNames();
    }
    const open = plan.entries.find((e) => e.slot === state.presets.active);
    hideOverlay();
    if (open) {
      applyPresetToEditor(open.preset);
      if (!(await saveToDevice())) { toast(`Preset ${open.slot + 1} is open and not saved yet. Click Save to Device.`, 'warn'); return false; }
    }
    await refreshPresets();
    renderGlobalCard();
    toast(`Wrote ${plan.entries.length} preset${plan.entries.length === 1 ? '' : 's'} to the unit`, 'success');
    return namesOk;
  } catch (err) {
    toast(at === null ? 'Could not write the presets to the unit' : `Could not write preset ${at + 1}. Presets before it were written.`, 'error');
    try { await refreshPresets(); renderGlobalCard(); } catch (e) { /* the buttons stay as they were */ }
    return false;
  } finally {
    hideOverlay();
  }
}

// ============================================================================================
// Presets with no unit connected. Patchling keeps a bank of presets in this browser, one per slot, and the slot controls work on it
// the way they do on a unit. Every change is kept as it is made. A preset made here is marked pending until it has been sent to a
// unit, and connecting a unit asks before anything pending is replaced. Browser storage can be cleared, so Presets, Download All
// is the backup.
// ============================================================================================
const BANK_KEY = 'patchling.presetBank';
let bankTimer = null;
let bankStorageToldOnce = false;

function loadBank() {
  try {
    const b = JSON.parse(localStorage.getItem(BANK_KEY) || 'null');
    if (b && b.xml && typeof b.xml === 'object') {
      bank.count = Math.min(PRESET_SLOTS_MAX, Math.max(1, (b.count | 0) || 16));
      bank.active = Math.min(bank.count - 1, Math.max(0, b.active | 0));
      bank.pending = b.pending && typeof b.pending === 'object' ? b.pending : {};
      bank.xml = b.xml;
      bank.bundlePending = !!b.bundlePending;
      if (b.names && typeof b.names === 'object') bank.names = b.names;
      else { // a bank kept before names existed: the names its files carry
        bank.names = {};
        for (const s of Object.keys(bank.xml)) {
          try { const n = cleanName(parsePreset(bank.xml[s]).name, Number(s)); if (n) bank.names[s] = n; } catch (err) { /* that slot has no name */ }
        }
      }
    }
  } catch (err) { /* no storage, or nothing kept yet: the bank starts empty */ }
}

function saveBank() {
  try {
    localStorage.setItem(BANK_KEY, JSON.stringify(bank));
  } catch (err) {
    if (!bankStorageToldOnce) { bankStorageToldOnce = true; toast('This browser would not keep the presets. Use Presets, Download All to keep them.', 'warn'); }
  }
}

function bankUsedMask() {
  let mask = 0;
  for (let s = 0; s < bank.count; s++) if (bank.xml[s] || s === bank.active) mask |= 1 << s;
  return mask;
}

function offlinePresets() { return { slots: bank.count, active: bank.active, used: bankUsedMask() }; }

function bankPendingSlots() {
  return Object.keys(bank.pending).map(Number).filter((s) => s < bank.count && bank.xml[s]).sort((a, b) => a - b);
}

function clearBankPending(clearBundle = true) { bank.pending = {}; if (clearBundle) bank.bundlePending = false; saveBank(); }

// Something made with no unit that a connected unit has not been asked about. A bundle name waits for a unit that keeps names.
function bankHasPending() { return bankPendingSlots().length > 0 || (bank.bundlePending && presetNamesShown() && device.connected); }

function emptyPresetData() {
  return {
    name: 'Untitled Preset', global: defaultGlobal(), routes: [], noteMap: [], ccMap: [], lpActions: defaultLpActions(), scale: defaultScale(),
    arps: Array.from({ length: ARP_SLOTS }, defaultArp), echo: defaultEcho(), stutter: defaultStutter(), looper: defaultLooper(), plock: defaultPlock()
  };
}

function scheduleBankSave() { clearTimeout(bankTimer); bankTimer = setTimeout(flushEditorToBank, 400); }

// What is on screen into its slot of the bank, when it has changed.
function flushEditorToBank() {
  clearTimeout(bankTimer);
  if (!bankEditorChanged) return;
  bankEditorChanged = false;
  bank.xml[bank.active] = serializePreset(currentPresetData());
  saveBank();
}
window.addEventListener('pagehide', () => { if (noUnit()) flushEditorToBank(); });
document.addEventListener('visibilitychange', () => { if (document.hidden && noUnit()) flushEditorToBank(); });

// Puts a slot of the bank on screen. An empty slot starts from the defaults, nothing is stored for it until it is changed.
function showBankSlot(slot, carry = {}) {
  let preset = emptyPresetData();
  if (bank.xml[slot]) {
    try { preset = parsePreset(bank.xml[slot]); } catch (err) { toast(`Preset ${slot + 1} could not be read, it starts empty`, 'error'); }
  }
  preset = { ...preset, global: { ...defaultGlobal(), ...preset.global } };
  if (carry.buttonPreset) preset.global.buttonAction = 12; // the unit keeps the front button on Preset across slots too
  if (carry.brightness !== undefined) preset.global.ledBrightnessStep = carry.brightness;
  bank.active = slot;
  saveBank();
  state.presets = offlinePresets();
  applyPresetToEditor(preset, false);
  bankEditorChanged = false;
}

function selectOfflinePreset(slot) {
  if (slot === bank.active || slot < 0 || slot >= bank.count) return;
  flushEditorToBank();
  showBankSlot(slot, { buttonPreset: state.global.buttonAction === 12 && bank.count > 1, brightness: state.global.ledBrightnessStep });
}

function changeOfflineSlots(count) {
  if (count === bank.count) return;
  if (bank.active >= count) selectOfflinePreset(count - 1); // the slot in use is cut, the last one takes over
  bank.count = count;
  saveBank();
  state.presets = offlinePresets();
  renderGlobalCard();
}

// The unit went away. What is on screen carries on as the same slot, kept in this browser.
function goOffline() {
  const carried = state.presetNames[state.presets.active] || ''; // the open preset keeps the name the unit had for it
  bank.active = Math.min(bank.count - 1, state.presets.active || 0);
  if (carried) bank.names[bank.active] = carried; else delete bank.names[bank.active];
  unitNames = null;
  namesToSend.clear();
  namesAwaitSave.clear();
  state.presetNames = Array(PRESET_NAME_COUNT).fill('');
  bankEditorChanged = true;
  flushEditorToBank();
  clearDirty();
  state.presets = offlinePresets();
  renderGlobalCard();
}

async function downloadAllOffline() {
  flushEditorToBank();
  const enc = new TextEncoder();
  const files = [];
  for (let s = 0; s < bank.count; s++) {
    if (!bank.xml[s]) continue;
    const name = bank.names[s] || '';
    let xml = bank.xml[s];
    try { xml = serializePreset({ ...parsePreset(xml), name }); } catch (err) { /* the file is kept as it is */ }
    files.push({ name: presetFileName(s, name || `Preset ${s + 1}`), data: enc.encode(xml) });
  }
  if (!files.length) { toast('No presets made yet', 'error'); return; }
  const count = files.length;
  const bundle = bank.names[BUNDLE_NAME_INDEX] || '';
  files.push(...bundleFiles(bundle, enc));
  try {
    downloadBlob(new Blob([await makeZip(files)], { type: 'application/zip' }), bundleZipName(bundle));
    toast(`Downloaded ${count} preset${count === 1 ? '' : 's'}`, 'success');
  } catch (err) {
    toast('Could not make the zip', 'error');
  }
}

function runUploadAllOffline(plan) {
  flushEditorToBank();
  if (plan.highest + 1 > bank.count) bank.count = plan.highest + 1;
  for (const e of plan.entries) {
    bank.xml[e.slot] = e.xml;
    bank.pending[e.slot] = true;
    setNameAt(e.slot, cleanName(e.preset.name, e.slot)); // the file's name, an unnamed file clears the slot's name
  }
  if (plan.bundle !== null && plan.bundle !== undefined) { setNameAt(BUNDLE_NAME_INDEX, plan.bundle); bank.bundlePending = true; }
  saveBank();
  state.presets = offlinePresets();
  if (plan.entries.some((e) => e.slot === bank.active)) showBankSlot(bank.active); else renderGlobalCard();
  toast(`Wrote ${plan.entries.length} preset${plan.entries.length === 1 ? '' : 's'} to this browser`, 'success');
}

// A unit just connected and presets were made without one. Nothing is replaced until the choice is made.
function offerOfflinePresets() {
  offeringBank = true;
  flushEditorToBank();
  const slots = bankPendingSlots();
  const nums = slots.map((s) => s + 1);
  const many = nums.length !== 1;
  const canAll = unitCanTakeAllPresets();
  const sendBundle = bank.bundlePending && presetNamesShown();
  const bundleName = bank.names[BUNDLE_NAME_INDEX] || '';
  const bundleText = `Bundle Name is ${bundleName ? escapeHtml(bundleName) : 'empty'}`;
  const body = `${nums.length
    ? `<p>You made ${nums.length} preset${many ? 's' : ''} with no FoxWizard connected: ${numberList(nums)}.${sendBundle ? ` ${bundleText}.` : ''}</p>`
    : `<p>You set the bundle name with no FoxWizard connected. ${bundleText}.</p>`}
    ${!nums.length
    ? '<p><b>Send to Unit</b> sets Bundle Name on the FoxWizard. Its presets stay as they are.</p>'
    : canAll
      ? `<p><b>Send to Unit</b> replaces preset${many ? 's' : ''} ${numberList(nums)} on the FoxWizard${sendBundle ? ' and sets Bundle Name' : ''}. Its other presets stay as they are, and Number of Preset Slots Total goes up if it has to.</p>`
      : `<p>This FoxWizard needs firmware 2.7 to take more than one preset at a time. <b>Send to Unit</b> sends the preset that is open (preset ${bank.active + 1}) into the one open on the FoxWizard.</p>`}
    <p><b>Load from Unit</b> shows what the FoxWizard holds. Your presets stay in this browser.</p>`;
  return new Promise((resolve) => {
    const done = () => { offeringBank = false; resolve(); };
    openDialog('Presets Made Without a Unit', body, [
      { label: 'Load from Unit', kind: 'ghost', onClick: async () => { clearBankPending(); await loadFromDevice(true); done(); } },
      { label: 'Send to Unit', kind: 'primary', onClick: async () => { await sendBankToUnit(slots); done(); } }
    ], { persistent: true });
  });
}

async function sendBankToUnit(slots) {
  let sent = false;
  const bundle = bank.bundlePending && presetNamesShown() ? (bank.names[BUNDLE_NAME_INDEX] || '') : null; // null: nothing to send
  try {
    await refreshPresets();
    await refreshNames();
    if (!slots.length) {
      if (bundle !== null) { setNameAt(BUNDLE_NAME_INDEX, bundle); sent = await syncPresetNames(); }
    } else if (unitCanTakeAllPresets()) {
      const entries = slots.map((s) => presetEntry(s, { ...parsePreset(bank.xml[s]), name: bank.names[s] || '' }, bank.xml[s]));
      sent = await runUploadAll({ entries, highest: entries[entries.length - 1].slot, bundle });
    } else {
      markDirty();
      sent = await saveToDevice();
    }
  } catch (err) {
    toast(err.userMessage || 'Could not send the presets to the unit', 'error');
  }
  if (sent) clearBankPending(bundle !== null); // what stays pending is offered again the next time a unit connects
  await loadFromDevice(true);
}

document.getElementById('loadFromDeviceBtn').addEventListener('click', () => loadFromDevice(false));

async function loadFromDevice(silent) {
  if (!device.connected) { if (!silent) toast('Not connected to a device', 'error'); return; }
  showOverlay('Loading settings from device…');
  try {
    const { global, routes, features } = await device.loadAll((done, total) => setOverlayProgress(done, total));
    state.noteMap = features.noteMap || [];
    state.ccMap = features.ccMap || [];
    state.lpActions = features.lpActions || defaultLpActions();
    state.scale = features.scale || defaultScale();
    state.arps = features.arps || Array.from({ length: ARP_SLOTS }, defaultArp);
    state.echo = features.echo || defaultEcho();
    state.stutter = features.stutter || defaultStutter();
    state.looper = features.looper || defaultLooper();
    state.plock = features.plock || defaultPlock();
    state.global = { ...defaultGlobal(), ...global }; // older firmware sends no clock settings
    state.routes = routes.map((r) => ({
      _uid: nextUid++, _collapsed: false, _ccMapEnabled: r.ccMapStart !== r.ccStart, name: '', ...r
    }));
    await refreshPresets();
    if (!silent || unitNames === null) await refreshNames(); // names belong to no slot, so switching presets does not read them again
    renderGlobalCard();
    renderRoutes();
    clearDirty(); // freshly pulled from the device, so local state now matches it exactly
    if (!silent) toast('Loaded settings from device', 'success');
  } catch (err) {
    toast('Failed to load settings from device', 'error');
  } finally {
    hideOverlay();
  }
}

// Returns whether it saved.
async function saveToDevice() {
  if (!device.connected) { toast('Not connected to a device', 'error'); return false; }
  if (state.routes.length > routeLimit()) {
    toast(`The FoxWizard holds up to ${routeLimit()} routes. Delete ${state.routes.length - routeLimit()} before saving.`, 'error');
    return false;
  }
  if (!(await unitStillOnPreset())) return false;
  showOverlay('Sending settings to device…');
  try {
    const saved = await device.saveAll(state.global, state.routes, { noteMap: state.noteMap, ccMap: state.ccMap, lpActions: state.lpActions, scale: state.scale, arps: state.arps, echo: state.echo, stutter: state.stutter, looper: state.looper, plock: state.plock }, (done, total) => setOverlayProgress(done, total));
    clearDirty();
    toast('Saved to device', 'success');
    for (const [i, n] of namesAwaitSave) namesToSend.set(i, n); // a name that came with an uploaded preset is kept now that its preset is
    namesAwaitSave.clear();
    await syncPresetNames();
    if (saved?.rrOrderDropped) toast(`${saved.rrOrderDropped} Priority order${saved.rrOrderDropped > 1 ? 's' : ''} did not fit and play lowest channel first`, 'warn');
    refreshPresets().then(paintPresetRow).catch(() => {});
    return true;
  } catch (err) {
    toast('Failed to save settings to device', 'error');
    return false;
  } finally {
    hideOverlay();
  }
}
saveToDeviceBtn.addEventListener('click', saveToDevice);

// ============================================================================================
// Install prompt (PWA)
// ============================================================================================
// Best-effort "already installed" detection — supported browsers report this via matchMedia,
// Safari on iOS via navigator.standalone. If neither is available/true we just fall back to the
// normal beforeinstallprompt flow, which Chrome typically won't fire anyway once installed.
const runningStandalone = window.matchMedia?.('(display-mode: standalone)').matches || window.navigator.standalone === true;

let deferredInstallPrompt = null;
if (!runningStandalone) {
  window.addEventListener('beforeinstallprompt', (e) => {
    e.preventDefault();
    deferredInstallPrompt = e;
    document.getElementById('installBtn').hidden = false;
  });
  document.getElementById('installBtn').addEventListener('click', async () => {
    if (!deferredInstallPrompt) return;
    deferredInstallPrompt.prompt();
    await deferredInstallPrompt.userChoice;
    deferredInstallPrompt = null;
    document.getElementById('installBtn').hidden = true;
  });
}

// ============================================================================================
// Boot
// ============================================================================================
loadBank();
state.presets = offlinePresets();
if (bank.xml[bank.active]) showBankSlot(bank.active); // the preset that was open when this page was last used
// The rows above the routes get the same motion as a route card, see motionBegin.
const motionWrap = (fn, el) => (...args) => { const snap = motionBegin(el); const r = fn(...args); motionEnd(snap, el); return r; };
renderGlobalCard = motionWrap(renderGlobalCard, globalCard);
renderClockRow = motionWrap(renderClockRow, clockRow);
renderLooperRow = motionWrap(renderLooperRow, looperRow);
renderScaleRow = motionWrap(renderScaleRow, scaleRow);
renderBluetoothRow = motionWrap(renderBluetoothRow, bluetoothRow);

renderGlobalCard();
renderRoutes();
setupTester(device);
device.init();
