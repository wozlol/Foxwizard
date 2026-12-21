import { mapToBytes, bytesToMap, lpActionsToBytes, bytesToLpActions, defaultLpActions } from './mapper.js';
// Web MIDI + SysEx transport for the FoxWizard Mini MIDI Multitool.
// Wire format: see ../SYSEX_PROTOCOL.md — keep this file and the firmware's command table in sync.
// The device talks the same protocol over USB or DIN; Chrome's Web MIDI only ever exposes it via
// USB, so that's the only path this file actually drives, but nothing here assumes USB-only.

export const CMD = {
  IDENTITY_REQUEST: 0x01,
  IDENTITY_REPLY: 0x02,
  GET_GLOBAL: 0x10,
  GET_STATUS: 0x13,
  STATUS_DATA: 0x14,
  LEARN: 0x15,
  LEARN_DATA: 0x16,
  GET_FEATURE: 0x17,
  FEATURE_DATA: 0x18,
  SET_FEATURE: 0x19,
  GLOBAL_DATA: 0x11,
  SET_GLOBAL: 0x12,
  GET_ROUTE_COUNT: 0x20,
  ROUTE_COUNT: 0x21,
  GET_ROUTE: 0x22,
  ROUTE_DATA: 0x23,
  ADD_ROUTE: 0x24,
  SET_ROUTE: 0x25,
  DELETE_ROUTE: 0x26,
  MOVE_ROUTE: 0x27,
  CLEAR_ALL_ROUTES: 0x28,
  PREVIEW_BRIGHTNESS: 0x30,
  PLAY_NOTE: 0x33,
  CLEAR_PLOCKS: 0x34,
  GET_HOST_REPORT: 0x35,
  HOST_REPORT_DATA: 0x36,
  GET_PRESETS: 0x37,
  PRESET_DATA: 0x38,
  SET_PRESET_SLOTS: 0x39,
  SELECT_PRESET: 0x3A,
  GET_SLOTS: 0x3B,
  SLOT_DATA: 0x3C,
  BLE_ACTION: 0x3D,
  GET_PRESET_IMAGE: 0x3E,
  PRESET_IMAGE: 0x3F,
  PUT_PRESET_IMAGE: 0x43,
  GET_PRESET_NAMES: 0x44,
  PRESET_NAMES: 0x45,
  SET_PRESET_NAMES: 0x46,
  TESTER: 0x47,
  TESTER_DATA: 0x48,
  COMMIT: 0x31,
  FACTORY_RESET: 0x32,
  FW_BEGIN: 0x40,
  FW_DATA: 0x41,
  FW_END: 0x42,
  ACK: 0x7E
};

const MFR_ID = 0x7D;
const DEVICE_ID = 0x4D;
export const ROUTE_NAME_MAX_LEN = 24; // must match ROUTE_NAME_MAX_LEN in the firmware

// Ports, one bit each, same as PORT_* in the firmware. Inputs are bits 0-6, 11-13 and 14-15, TRS 3-6 are outputs
// only. USB Host 5-7 (1.74) took the spare bits 11-13, and slot is the host's 1-7 number. The Bluetooth module's
// ports (2.2) are bits 14 and 15, bleSlot is their host slot, 9 BLE Device and 8 a BLE Host. A Bluetooth device can
// also hold USB Host 5-7, then that port reads BLE Host and the device's name (see the slots, getSlots).
// Routes carry them as inPorts/outPorts. Protocol 1 firmware (1.0-1.3) only has TRS/DIN and USB Device.
export const PORTS = [
  { bit: 0, key: 'trs', label: 'TRS/DIN', short: 'TRS', input: true, sidecar: false },
  { bit: 1, key: 'usb', label: 'USB Device', short: 'USB', input: true, sidecar: false },
  { bit: 2, key: 'host1', label: 'USB Host 1', short: 'Host1', input: true, sidecar: true, slot: 1 },
  { bit: 3, key: 'host2', label: 'USB Host 2', short: 'Host2', input: true, sidecar: true, slot: 2 },
  { bit: 4, key: 'host3', label: 'USB Host 3', short: 'Host3', input: true, sidecar: true, slot: 3 },
  { bit: 5, key: 'host4', label: 'USB Host 4', short: 'Host4', input: true, sidecar: true, slot: 4 },
  { bit: 11, key: 'host5', label: 'USB Host 5', short: 'Host5', input: true, sidecar: true, slot: 5 },
  { bit: 12, key: 'host6', label: 'USB Host 6', short: 'Host6', input: true, sidecar: true, slot: 6 },
  { bit: 13, key: 'host7', label: 'USB Host 7', short: 'Host7', input: true, sidecar: true, slot: 7 },
  { bit: 6, key: 'trs2', label: 'TRS 2', short: 'TRS2', input: true, sidecar: true, trs: true },
  { bit: 7, key: 'trs3', label: 'TRS 3', short: 'TRS3', input: false, sidecar: true, trs: true },
  { bit: 8, key: 'trs4', label: 'TRS 4', short: 'TRS4', input: false, sidecar: true, trs: true },
  { bit: 9, key: 'trs5', label: 'TRS 5', short: 'TRS5', input: false, sidecar: true, trs: true },
  { bit: 10, key: 'trs6', label: 'TRS 6', short: 'TRS6', input: false, sidecar: true, trs: true },
  { bit: 15, key: 'ble8', label: 'BLE Host', short: 'BLE', input: true, sidecar: false, ble: true, bleSlot: 8 },
  { bit: 14, key: 'bleDevice', label: 'BLE Device', short: 'BLEDev', input: true, sidecar: false, ble: true, bleSlot: 9 }
];
export const BLE_PORTS = (1 << 14) | (1 << 15);
export const PORT_TRS = 1 << 0;
export const PORT_USB = 1 << 1;
export const SIDECAR_INPUT_PORTS = 0x387C;
export const SIDECAR_OUTPUT_PORTS = 0x3FFC;
export const SIDECAR_TRS_PORTS = 0x07C0; // TRS 2-6, wired only when a TRS board is added on top of the bare sidecar module

// Protocol 1 routes are 41 raw bytes. Protocol 2 adds inPorts and outPorts (2 bytes each, little
// endian) at the end, used when flags bit6 is set. Protocol 4 adds features (2 bytes, FEATURE_*
// switches), arpSlot, and 5 spare bytes.
const ROUTE_BYTES_V1 = 17 + ROUTE_NAME_MAX_LEN;
const ROUTE_BYTES_V2 = ROUTE_BYTES_V1 + 4;
export const ROUTE_BYTES_V4 = ROUTE_BYTES_V2 + 10; // +2 in 1.48 for Break Off a Quad

// Route feature switches (route.features), same as FEATURE_* in the firmware.
export const FEATURE = { NOTE_TO_CC: 1 << 0, LAUNCHPAD: 1 << 1, SCALE: 1 << 2, AUTO_CHORD: 1 << 3, ECHO: 1 << 4, STUTTER: 1 << 5, CC_MAP: 1 << 6, PLOCK: 1 << 7 };

// Feature blocks, shared by the routes that switch a feature on. Same as FEATURE_TYPE_* in the firmware.
export const FEATURE_TYPE = { NOTE_TO_CC: 1, LAUNCHPAD: 2, SCALE: 3, ARP_1: 4, ECHO: 8, STUTTER: 9, LOOPER: 10, NOTE_MAP: 11, CC_MAP: 12, LP_ACTIONS: 13, PLOCK: 14, RR_ORDER: 15 }; // arp slots 1-4 are 4-7

// Round Robin Priority (1.108, protocol 6) and Velocity (1.119, protocol 7, flags2 bit7) share this order. A route with Round Robin and Priority on gives each new note the first free channel of its
// output channels in rank order. The rank is the lowest channel first, unless the order the channels were added in differs from
// that: those orders live in one block shared by every route, 96 bytes. An entry is the route's index + 1, the channel count, then
// the channels 4 bits each, the first in the high nibble. A route in the default order has no entry. The firmware keeps the same
// block, see src/rr_priority.h.
export const RR_ORDER_POOL_BYTES = 96;

// The channels a route sends to in rank order: the order kept for it that is still selected, then any selected channel that
// order doesn't name, lowest first.
export function routeChannelOrder(route) {
  const mask = route.outputChannels;
  const seen = new Set();
  const order = [];
  for (const c of route.outChOrder || []) {
    if (((mask >> c) & 1) && !seen.has(c)) { seen.add(c); order.push(c); }
  }
  for (let c = 0; c < 16; c++) {
    if (((mask >> c) & 1) && !seen.has(c)) order.push(c);
  }
  return order;
}

// The block's bytes for these routes, and how many routes' orders didn't fit.
export function rrOrderToBytes(routes) {
  const bytes = [];
  let dropped = 0;
  routes.forEach((r, i) => {
    if (!r.roundRobin || !(r.roundRobinPriority || r.roundRobinVelocity)) return;
    const order = routeChannelOrder(r);
    if (order.length < 2 || order.every((c, k) => k === 0 || order[k - 1] < c)) return; // lowest first is the default
    const entry = [i + 1, order.length];
    for (let k = 0; k < order.length; k += 2) entry.push((order[k] << 4) | (order[k + 1] ?? 0));
    if (i + 1 > 255 || bytes.length + entry.length > RR_ORDER_POOL_BYTES) { dropped++; return; }
    bytes.push(...entry);
  });
  return { bytes, dropped };
}

// Puts the orders in the block onto their routes.
export function applyRrOrder(routes, bytes) {
  let pos = 0;
  while (pos + 2 <= bytes.length && bytes[pos] !== 0) {
    const count = bytes[pos + 1];
    const size = (count + 1) >> 1;
    if (count < 1 || count > 16 || pos + 2 + size > bytes.length) break;
    const order = [];
    for (let k = 0; k < count; k++) {
      const b = bytes[pos + 2 + (k >> 1)];
      order.push(k % 2 === 0 ? b >> 4 : b & 0x0F);
    }
    const route = routes[bytes[pos] - 1];
    if (route) route.outChOrder = order;
    pos += 2 + size;
  }
}

// Arp, firmware 1.13. Same order as the firmware's ARP_* modes and fw::MusicalDivision.
export const ARP_SLOTS = 4;
export const ARP_MODES = ['Up', 'Down', 'Up-Down 1', 'Up-Down 2', 'Drum Roll/Chord Pulse', 'Random',
  'Up 4-Step', 'Rhythm', 'Ostinato', 'Octave Walk', 'Fifth', 'Bass+Chord', 'Chord+Run',
  'As Played', 'Converge', 'Diverge', 'Thumb', 'Pinky']; // 1.20
// The order modes are listed in: the note orders together, then ARPnMIDI's patterns.
export const ARP_MODE_ORDER = [0, 1, 2, 3, 4, 5, 13, 14, 15, 16, 17, 6, 7, 8, 9, 10, 11, 12];
export const ARP_SQUARES = 7; // division table squares besides the default
export const DIVISIONS = ['1/1', '1/2D', '1/2', '1/4D', '1/2T', '1/4', '1/8D', '1/4T', '1/8', '1/16D', '1/8T', '1/16', '1/32D', '1/16T', '1/32', '1/64D', '1/32T', '1/64', '1/64T'];
export const DEFAULT_DIVISION = 11; // 1/16
export function defaultArp() {
  return {
    mode: 0, division: DEFAULT_DIVISION, octaves: 1, gate: 50, velocity: 0, aftertouch: false, aftertouchLite: false, bypassChannel: 0, bassChannel: 0, defaultTrigger: noTrigger(), holdType: 0, holdChannel: 16, holdNumber: 64,
    swing: 0, swingBase: 0, // 1.116: 0 off, else 51-75 percent, and 0 a 16th, 1 an 8th
    squares: Array.from({ length: ARP_SQUARES }, () => null) // { division, triggerType 0 none 1 note 2 CC, triggerChannel 0-15 16 any, triggerNumber }
  };
}
// 48 bytes: mode, division + 1, octaves, gate %, velocity (0 = played), holdType (0 none, 2 CC), holdChannel,
// holdNumber, aftertouch velocity, bypass channel (0 off, 1-16), bass channel (0 off, 1-16), default trigger (3,
// turns the arp off and on), follows live channel, swing percent (1.116, 0 off), then 7 division squares of (division + 1, 0 = unused, triggerType,
// triggerChannel, triggerNumber), swing base (1.116, 0 a 16th, 1 an 8th), 3 spare.
export function arpToBytes(a) {
  const b = [a.mode, a.division + 1, a.octaves, a.gate, a.aftertouch ? 0 : a.velocity, a.holdType, a.holdChannel, a.holdNumber, a.aftertouch ? (a.aftertouchLite ? 2 : 1) : 0, a.bypassChannel || 0, a.bassChannel || 0, ...triggerToBytes(a.defaultTrigger), a.followsLiveChannel ? 1 : 0, swingValue(a.swing)];
  for (let k = 0; k < ARP_SQUARES; k++) {
    const sq = a.squares?.[k];
    b.push(...(sq ? [sq.division + 1, sq.triggerType, sq.triggerChannel, sq.triggerNumber] : [0, 0, 0, 0]));
  }
  return b.concat([a.swingBase ? 1 : 0, 0, 0, 0]);
}
// Swing as the firmware keeps it: 0 for off, else 51 to 75 percent.
export const SWING_AMOUNTS = [[0, 'Off'], [54, '54%'], [58, '58%'], [62, '62%'], [66, '66% Triplet'], [70, '70%'], [75, '75%']];
function swingValue(v) { return v >= 51 && v <= 75 ? v : 0; }
// A division table's default square trigger (1.24), 3 bytes: type (0 none, 1 note, 2 CC), channel (16 any), number.
export function noTrigger() { return { triggerType: 0, triggerChannel: 16, triggerNumber: 0 }; }
function triggerToBytes(t) { return t ? [t.triggerType, t.triggerChannel, t.triggerNumber] : [0, 16, 0]; }
function bytesToTrigger(b, o) {
  return { triggerType: b[o] <= 2 ? b[o] : 0, triggerChannel: b[o + 1] <= 16 ? b[o + 1] : 16, triggerNumber: (b[o + 2] || 0) & 0x7F };
}

// Division squares, 4 bytes each: division + 1 (0 = unused), triggerType, triggerChannel, triggerNumber.
function squaresToBytes(squares) {
  const b = [];
  for (let k = 0; k < ARP_SQUARES; k++) {
    const sq = squares?.[k];
    b.push(...(sq ? [sq.division + 1, sq.triggerType, sq.triggerChannel, sq.triggerNumber] : [0, 0, 0, 0]));
  }
  return b;
}
function bytesToSquares(b, offset, divisions = DIVISIONS) {
  return Array.from({ length: ARP_SQUARES }, (_, k) => {
    const o = offset + k * 4;
    if (!(b[o] >= 1 && b[o] <= divisions.length)) return null;
    return { division: b[o] - 1, triggerType: b[o + 1] <= 2 ? b[o + 1] : 0, triggerChannel: b[o + 2] <= 16 ? b[o + 2] : 16, triggerNumber: (b[o + 3] || 0) & 0x7F };
  });
}

// Echo, firmware 1.23. 48 bytes: division + 1 (0 = 1/8), repeats (1-32, 0 = 4), level % (1-100, 0 = 70),
// 13 spare, 7 division squares whose triggers latch, 4 spare.
export function defaultEcho() {
  return { division: 8, repeats: 4, level: 70, defaultTrigger: noTrigger(), afterRoute: true, latching: true, global: false, bounce: 0, naturalFade: false, squares: Array.from({ length: ARP_SQUARES }, () => null) };
}
// Default trigger (bytes 3-5) turns Echo off and on. Byte 6 (1.49): 1 = before the route. Byte 7 (1.58):
// 1 = momentary (Latching off). Byte 8 (1.58): 1 = Global Echo.
export function echoToBytes(e) {
  return [e.division + 1, e.repeats, e.level, ...triggerToBytes(e.defaultTrigger), e.afterRoute === false ? 1 : 0, e.latching === false ? 1 : 0, e.global ? 1 : 0, (e.bounce || 0) & 0xFF, e.naturalFade ? 1 : 0, ...new Array(5).fill(0), ...squaresToBytes(e.squares), 0, 0, 0, 0];
}
export function bytesToEcho(b) {
  const d = defaultEcho();
  return {
    division: b[0] >= 1 && b[0] <= DIVISIONS.length ? b[0] - 1 : d.division,
    repeats: b[1] >= 1 && b[1] <= 32 ? b[1] : d.repeats,
    level: b[2] >= 1 && b[2] <= 100 ? b[2] : d.level,
    defaultTrigger: bytesToTrigger(b, 3),
    afterRoute: b[6] !== 1,
    latching: b[7] !== 1,
    global: b[8] === 1,
    bounce: (() => { const v = b[9] > 127 ? b[9] - 256 : (b[9] || 0); return v >= -8 && v <= 8 ? v : 0; })(), // 1.59, signed
    naturalFade: b[10] === 1,
    squares: bytesToSquares(b, 16)
  };
}

// Looper (the button's Looper mode), firmware 1.27. 48 bytes: bars (0 Free, 1-16), quantize (0 off, else
// division + 1), auto overdub (1.29), record inputs (0 outputs, 1 inputs), double tap clears (1.29, 0 =
// holding the button clears and a double tap stops, 1 the other way), play/arm trigger (3), stop/clear
// trigger (3), 37 spare. 1.93 takes the first spare for Restart on Clock Start.
export function defaultLooper() {
  return { bars: 0, quantize: -1, autoOverdub: false, recordInputs: false, holdClears: true, loopUnrouted: true, trigger: noTrigger(), restartOnStart: false, quantizeSwing: 0, recordCcs: true };
}
export function looperToBytes(l) {
  return [l.bars, l.quantize + 1, l.autoOverdub ? 1 : 0, l.recordInputs ? 1 : 0, l.holdClears ? 0 : 1,
    l.loopUnrouted ? 0 : 1, ...triggerToBytes(l.trigger), 0, l.restartOnStart ? 1 : 0, swingValue(l.quantizeSwing), l.recordCcs === false ? 1 : 0, ...new Array(35).fill(0)];
}
export function bytesToLooper(b) {
  return {
    bars: b[0] <= 16 ? b[0] : 0,
    quantize: b[1] >= 1 && b[1] <= DIVISIONS.length ? b[1] - 1 : -1,
    autoOverdub: b[2] === 1,
    recordInputs: b[3] === 1,
    holdClears: b[4] !== 1,
    loopUnrouted: b[5] !== 1,
    trigger: bytesToTrigger(b, 6), // 1.49: the looper's own one-button trigger
    restartOnStart: b[10] === 1, // 1.93
    quantizeSwing: swingValue(b[11]), // 1.116, only used while Quantize is on
    recordCcs: b[12] !== 1 // 2.28: CCs, pitch bend and pressure, on unless turned off
  };
}

// Stutter, firmware 1.24. 48 bytes: default division + 1 (0 = 1/8), runout bars (1-16, 0 = 16), default
// trigger (3), 11 spare, 7 division squares, 4 spare. Every square is momentary, the default too.
export function defaultStutter() {
  return { division: 8, maxBars: 0, defaultTrigger: noTrigger(), afterRoute: true, latching: false, global: false, squares: Array.from({ length: ARP_SQUARES }, () => null) };
}
// Runout Bars: Off, 2, 4, 8 or 16. 0 here is Off, sent as 127 (the firmware keeps 1-16 as bar counts).
export const STUTTER_RUNOUTS = [0, 2, 4, 8, 16];
export function snapRunout(bars) {
  if (bars === 0 || bars === 127) return 0;
  return STUTTER_RUNOUTS.find((v) => v >= bars && v > 0) || 16;
}
// Byte 5 (1.49): 1 = before the route. Byte 6 (1.50): 1 = squares latch. Byte 7 (1.56): 1 = Global Stutter.
export function stutterToBytes(st) {
  return [st.division + 1, st.maxBars === 0 ? 127 : st.maxBars, ...triggerToBytes(st.defaultTrigger), st.afterRoute === false ? 1 : 0, st.latching ? 1 : 0, st.global ? 1 : 0, ...new Array(8).fill(0), ...squaresToBytes(st.squares), 0, 0, 0, 0];
}
// Per-Note Parameter Lock, 1.59. 8 bytes: Delay (0 None, else division + 1), Glide, 6 spare.
export function defaultPlock() { return { delay: 0, glide: false }; }
export function plockToBytes(p) { return [p.delay & 0x7F, p.glide ? 1 : 0, 0, 0, 0, 0, 0, 0]; }
export function bytesToPlock(b) {
  return { delay: b[0] >= 1 && b[0] <= DIVISIONS.length ? b[0] : 0, glide: b[1] === 1 };
}

// Stutter's divisions: the musical ones, then 2 and 4 bars (firmware codes 20 and 21), 1.58.
export const STUTTER_DIVISIONS = [...DIVISIONS, '2 bars', '4 bars'];
export function bytesToStutter(b) {
  const d = defaultStutter();
  return {
    division: b[0] >= 1 && b[0] <= STUTTER_DIVISIONS.length ? b[0] - 1 : d.division,
    maxBars: b[1] >= 1 && b[1] <= 16 ? snapRunout(b[1]) : 0, // 0 and 127 are Off
    defaultTrigger: bytesToTrigger(b, 2),
    afterRoute: b[5] !== 1,
    latching: b[6] === 1,
    global: b[7] === 1,
    squares: bytesToSquares(b, 16, STUTTER_DIVISIONS)
  };
}

export function bytesToArp(b) {
  const d = defaultArp();
  return {
    mode: b[0] < ARP_MODES.length ? b[0] : d.mode,
    division: b[1] >= 1 && b[1] <= DIVISIONS.length ? b[1] - 1 : d.division,
    octaves: b[2] >= 1 && b[2] <= 4 ? b[2] : d.octaves,
    gate: b[3] >= 5 && b[3] <= 100 ? b[3] : d.gate,
    velocity: b[4] || 0,
    holdType: b[5] === 2 ? 2 : 0,
    holdChannel: b[6] <= 16 ? b[6] : 16,
    holdNumber: (b[7] || 0) & 0x7F,
    aftertouch: b[8] === 1 || b[8] === 2,
    aftertouchLite: b[8] === 2,
    bypassChannel: b[9] <= 16 ? b[9] : 0,
    bassChannel: b[10] <= 16 ? b[10] : 0,
    defaultTrigger: bytesToTrigger(b, 11),
    followsLiveChannel: b[14] === 1,
    swing: swingValue(b[15]),
    swingBase: b[44] === 1 ? 1 : 0,
    squares: Array.from({ length: ARP_SQUARES }, (_, k) => {
      const o = 16 + k * 4;
      if (!(b[o] >= 1 && b[o] <= DIVISIONS.length)) return null;
      return { division: b[o] - 1, triggerType: b[o + 1] <= 2 ? b[o + 1] : 0, triggerChannel: b[o + 2] <= 16 ? b[o + 2] : 16, triggerNumber: (b[o + 3] || 0) & 0x7F };
    })
  };
}

// Same order and steps as SCALES in the firmware. steps are semitones above the root.
export const SCALES = [
  { name: 'Major', steps: [0, 2, 4, 5, 7, 9, 11] },
  { name: 'Minor', steps: [0, 2, 3, 5, 7, 8, 10] },
  { name: 'Harmonic Major', steps: [0, 2, 4, 5, 7, 8, 11] },
  { name: 'Harmonic Minor', steps: [0, 2, 3, 5, 7, 8, 11] },
  { name: 'Melodic Major', steps: [0, 2, 4, 5, 7, 8, 10] },
  { name: 'Melodic Minor', steps: [0, 2, 3, 5, 7, 9, 11] },
  { name: 'Major Blues', steps: [0, 2, 3, 4, 7, 9] },
  { name: 'Minor Blues', steps: [0, 3, 5, 6, 7, 10] },
  { name: 'Major Pentatonic', steps: [0, 2, 4, 7, 9] },
  { name: 'Minor Pentatonic', steps: [0, 3, 5, 7, 10] },
  { name: 'Dorian', steps: [0, 2, 3, 5, 7, 9, 10] },
  { name: 'Mixolydian', steps: [0, 2, 4, 5, 7, 9, 10] }
];
export const LAYOUTS = ['Next Note Up', 'White Keys', 'Drum Pad 5ths', 'Drum Pad 4ths', 'Drum Pad 3rds'];

// Scale block: root (0-11), scaleType, layout (unused since 1.14) and chordMask (unused since 1.15), each route has its own, 3 spare.
export function defaultScale() {
  return { root: 0, scaleType: 0 };
}
export function scaleToBytes(sc) {
  return [sc.root, sc.scaleType, 0, 0, 0, 0, 0, 0];
}
export function bytesToScale(b) {
  return { root: (b[0] || 0) % 12, scaleType: b[1] < SCALES.length ? b[1] : 0 };
}

const DEFAULT_TIMEOUT_MS = 1500;
const PRESET_SELECT_TIMEOUT_MS = 4000; // the first change away from a slot also writes its file

// Firmware update over SysEx (FW_BEGIN/FW_DATA/FW_END). Must match FW_CHUNK_BYTES in the firmware.
export const FW_CHUNK_BYTES = 128;
const FW_BEGIN_TIMEOUT_MS = 10000; // first use may have to format the device's update partition
const FW_DATA_TIMEOUT_MS = 3000;   // a chunk can land on a 4 KB flash write
const FW_END_TIMEOUT_MS = 10000;   // device re-reads the whole file to check its MD5
const FW_DATA_ATTEMPTS = 4;
export const PRESET_IMAGE_CHUNK = 64; // must match PRESET_IMAGE_CHUNK in the firmware
export const PRESET_NAME_MAX_LEN = 24; // must match PRESET_NAME_LEN in the firmware
export const PRESET_NAME_COUNT = 17; // names 0-15 belong to the preset slots, name 16 is the bundle's
const PRESET_NAMES_PER_PAGE = 4; // must match PRESET_NAMES_PER_PAGE in the firmware
const LEARN_TIMEOUT_MS = 10500; // the device listens for 10 s

// Fixed-length, zero-padded ASCII — matches the firmware's raw char[ROUTE_NAME_MAX_LEN] field
// exactly, so there's no separate length byte to keep in sync.
function encodeName(name, length = ROUTE_NAME_MAX_LEN) {
  const bytes = [];
  for (let i = 0; i < length; i++) {
    const ch = (name || '')[i];
    // restrict to printable ASCII — anything else (emoji, accents, etc.) would need multiple raw
    // bytes per character and break the fixed-length assumption on both ends of the wire
    const code = ch ? ch.charCodeAt(0) : 0;
    bytes.push(code >= 32 && code <= 126 ? code : (ch ? 0x3F /* '?' */ : 0));
  }
  return bytes;
}

function decodeName(bytes) {
  let out = '';
  for (const b of bytes) {
    if (b === 0) break;
    out += String.fromCharCode(b);
  }
  return out;
}

export function pack7(raw) {
  const out = [];
  for (let i = 0; i < raw.length; i += 7) {
    const group = raw.slice(i, i + 7);
    let msbs = 0;
    for (let j = 0; j < group.length; j++) msbs |= ((group[j] >> 7) & 1) << j;
    out.push(msbs);
    for (let j = 0; j < group.length; j++) out.push(group[j] & 0x7F);
  }
  return out;
}

export function unpack7(packed) {
  const out = [];
  let i = 0;
  while (i < packed.length) {
    const msbs = packed[i++];
    const groupLen = Math.min(7, packed.length - i);
    for (let j = 0; j < groupLen; j++) {
      out.push(packed[i + j] | (((msbs >> j) & 1) << 7));
    }
    i += groupLen;
  }
  return out;
}

export function checksum7(bytes) {
  let sum = 0;
  for (const b of bytes) sum += b;
  return sum % 128;
}

function read16(bytes, offset) {
  return bytes[offset] | (bytes[offset + 1] << 7);
}

function write16(v) {
  return [v & 0x7F, (v >> 7) & 0x7F];
}

// Legacy input value (0 TRS/DIN, 1 USB Device, 2 both) for protocol 1 firmware and old Patchlings.
function legacyInput(inPorts) {
  const trs = !!(inPorts & PORT_TRS), usb = !!(inPorts & PORT_USB);
  return trs && !usb ? 0 : usb && !trs ? 1 : 2;
}

/** Route field object <-> raw wire bytes: 41 for protocol 1, 45 for protocol 2. */
export function routeToBytes(r, protocolVersion = 2) {
  const v2 = protocolVersion >= 2;
  const bytes = [
    (r.enabled ? 0x80 : 0) | (v2 ? 0x40 : 0) | legacyInput(r.inPorts),
    // Full 8-bit low/high bytes, not 7-bit masked — inChLow/inChHigh each carry 8 channel bits
    // (ch1-8, ch9-16) on the firmware side, and pack7 (applied after this array is built) is what
    // actually makes every byte MIDI-safe, so masking to 7 bits here would silently drop channel
    // 8 and channel 16 (bit 7 of each byte) before pack7 ever sees them.
    r.inputChannels & 0xFF,
    (r.inputChannels >> 8) & 0xFF,
    // Full byte, not masked to 7 bits — bit7 (aftertouchMap) needs to survive pack7, which already
    // extracts each raw byte's true 8th bit into a separate MSB byte on the wire.
    r.typeFlags & 0xFF,
    r.noteStart & 0x7F,
    r.noteEnd & 0x7F,
    r.ccStart & 0x7F,
    r.ccEnd & 0x7F,
    r.outPorts & (PORT_TRS | PORT_USB), // legacy outDevice
    r.outputChannels & 0xFF,
    (r.outputChannels >> 8) & 0xFF,
    (r.transpose + 64) & 0x7F,
    // Full byte, not masked to 7 bits — range is 10-200, well past 0x7F, and pack7 already handles
    // any raw byte up to 255 safely.
    r.velocityScale & 0xFF,
    r.ccMapStart & 0x7F,
    r.atMapCC & 0x7F,
    // bit7=channel pressure remapped to CC, bits6-0=destination CC number — packed into one byte
    // since the CC number itself only needs 7 bits, same trick the firmware uses.
    (r.cpMapEnabled ? 0x80 : 0) | (r.cpMapCC & 0x7F),
    // bit0=Mono Retrig (poly->mono, last-note priority), bit1=Round Robin (cycles each new note
    // to a different selected output channel), bit2=System Common, bit3=System Realtime (Transport,
    // everything but Clock), bit4=MIDI Clock (split from Transport — continuous chatter, not a
    // one-off event, so worth gating independently), bit5=Round Robin Random (true random channel
    // pick instead of cycling — only meaningful with bit1 set).
    (r.monoRetrig ? 0x01 : 0) | (r.roundRobin ? 0x02 : 0) | (r.commonEnabled ? 0x04 : 0) |
      (r.realtimeEnabled ? 0x08 : 0) | (r.clockEnabled ? 0x10 : 0) | (r.roundRobinRandom ? 0x20 : 0) | (r.roundRobinPriority ? 0x40 : 0) | (r.roundRobinVelocity ? 0x80 : 0),
    ...encodeName(r.name)
  ];
  if (v2) bytes.push(r.inPorts & 0xFF, (r.inPorts >> 8) & 0xFF, r.outPorts & 0xFF, (r.outPorts >> 8) & 0xFF);
  if (protocolVersion >= 4) {
    const q = r.lpQuad || defaultLpQuad();
    const quadByte = (q.enabled ? 1 : 0) | ((q.block & 0x03) << 1) | ((q.channel & 0x0F) << 3);
    bytes.push((r.features || 0) & 0xFF, ((r.features || 0) >> 8) & 0xFF, r.arpSlot || 0, r.scaleLayout || 0,
      (r.chordMask || 0) & 0xFF, ((r.chordMask || 0) >> 8) & 0xFF, Math.min(2, r.lpOctave || 0), quadByte,
      q.startNote & 0x7F, r.looperEnabled === false ? 1 : 0);
  }
  return bytes;
}

export function bytesToRoute(b) {
  const hasPorts = (b[0] & 0x40) && b.length >= ROUTE_BYTES_V1 + 4;
  const legacyIn = [PORT_TRS, PORT_USB, PORT_TRS | PORT_USB][b[0] & 0x03] ?? (PORT_TRS | PORT_USB);
  return {
    enabled: !!(b[0] & 0x80),
    inPorts: hasPorts ? b[ROUTE_BYTES_V1] | (b[ROUTE_BYTES_V1 + 1] << 8) : legacyIn,
    outPorts: hasPorts ? b[ROUTE_BYTES_V1 + 2] | (b[ROUTE_BYTES_V1 + 3] << 8) : (b[8] & (PORT_TRS | PORT_USB)),
    inputChannels: b[1] | (b[2] << 8),
    typeFlags: b[3],
    noteStart: b[4],
    noteEnd: b[5],
    ccStart: b[6],
    ccEnd: b[7],
    outputChannels: b[9] | (b[10] << 8),
    transpose: b[11] - 64,
    velocityScale: b[12],
    ccMapStart: b[13],
    atMapCC: b[14],
    cpMapEnabled: !!(b[15] & 0x80),
    cpMapCC: b[15] & 0x7F,
    monoRetrig: !!(b[16] & 0x01),
    roundRobin: !!(b[16] & 0x02),
    commonEnabled: !!(b[16] & 0x04),
    realtimeEnabled: !!(b[16] & 0x08),
    clockEnabled: !!(b[16] & 0x10),
    roundRobinRandom: !!(b[16] & 0x20),
    roundRobinPriority: !!(b[16] & 0x40), // 1.108
    roundRobinVelocity: !!(b[16] & 0x80), // 1.119
    outChOrder: [], // filled from the order block, see applyRrOrder
    name: decodeName(b.slice(17, ROUTE_BYTES_V1)),
    features: b.length >= ROUTE_BYTES_V4 ? b[ROUTE_BYTES_V2] | (b[ROUTE_BYTES_V2 + 1] << 8) : 0,
    arpSlot: b.length >= ROUTE_BYTES_V4 ? b[ROUTE_BYTES_V2 + 2] : 0,
    scaleLayout: b.length >= ROUTE_BYTES_V4 && b[ROUTE_BYTES_V2 + 3] < LAYOUTS.length ? b[ROUTE_BYTES_V2 + 3] : 0,
    chordMask: b.length >= ROUTE_BYTES_V4 ? (b[ROUTE_BYTES_V2 + 4] | (b[ROUTE_BYTES_V2 + 5] << 8)) & 0xFFF : 0,
    lpOctave: b.length >= ROUTE_BYTES_V4 ? Math.min(2, b[ROUTE_BYTES_V2 + 6] || 0) : 0,
    lpQuad: b.length >= ROUTE_BYTES_V4 ? {
      enabled: (b[ROUTE_BYTES_V2 + 7] & 0x01) === 1,
      block: (b[ROUTE_BYTES_V2 + 7] >> 1) & 0x03,
      channel: (b[ROUTE_BYTES_V2 + 7] >> 3) & 0x0F,
      startNote: b[ROUTE_BYTES_V2 + 8] & 0x7F
    } : defaultLpQuad(),
    looperEnabled: b.length < ROUTE_BYTES_V4 || (b[ROUTE_BYTES_V2 + 9] & 0x01) === 0
  };
}

// Break Off a Quad: block 0-3 matches the firmware's own grid-block numbering (0 lower-left, 1
// upper-left, 2 lower-right, 3 upper-right), default upper-right, channel 10, note 36.
export function defaultLpQuad() {
  return { enabled: false, block: 3, channel: 9, startNote: 36 };
}

export const DATA_TYPE_BITS = {
  note: 0x01, cc: 0x02, programChange: 0x04, pitchBend: 0x08,
  aftertouch: 0x10, pressure: 0x20, sysex: 0x40, aftertouchMap: 0x80
};

export class DeviceLink extends EventTarget {
  constructor() {
    super();
    this.access = null;
    this.input = null;
    this.output = null;
    this.connected = false;
    this.deviceInfo = null;
    this._connecting = false;
    this._pending = null; // { resolve, reject, matchCmd, timer }
  }

  emit(name, detail) { this.dispatchEvent(new CustomEvent(name, { detail })); }

  async init() {
    if (!navigator.requestMIDIAccess) {
      this.emit('status', { state: 'unsupported' });
      return;
    }
    try {
      this.access = await navigator.requestMIDIAccess({ sysex: true });
    } catch (err) {
      this.emit('status', { state: 'denied' });
      return;
    }
    this.access.onstatechange = (e) => {
      // Our port going away (unplugged, or rebooting after a firmware update) ends the connection,
      // so the replugged or rebooted device connects fresh instead of being treated as still open.
      if (this.connected && e.port.state === 'disconnected' && (e.port === this.input || e.port === this.output)) {
        this.disconnectManually();
      }
      this._tryAutoConnect();
    };
    await this._tryAutoConnect();
  }

  /** Tries again after a failed or lost connection, asking for MIDI access again if it was never granted. */
  async retryConnect() {
    if (!this.access) { await this.init(); return; }
    await this._tryAutoConnect();
  }

  async _tryAutoConnect() {
    if (this.connected || this._connecting) return;
    let foundInput = null, foundOutput = null;
    for (const input of this.access.inputs.values()) {
      if (/foxwizard|noface/i.test(input.name || '')) { foundInput = input; break; }
    }
    for (const output of this.access.outputs.values()) {
      if (/foxwizard|noface/i.test(output.name || '')) { foundOutput = output; break; }
    }
    if (!foundInput || !foundOutput) {
      this.emit('status', { state: 'disconnected' });
      return;
    }
    this._connecting = true;
    this.emit('status', { state: 'connecting' });
    this.input = foundInput;
    this.output = foundOutput;
    this.input.onmidimessage = (e) => this._onMessage(e);

    try {
      const identity = await this._sendAndWait(
        [CMD.IDENTITY_REQUEST], CMD.IDENTITY_REPLY, DEFAULT_TIMEOUT_MS
      );
      const nameBytes = identity.slice(5);
      this.deviceInfo = {
        protocolVersion: identity[0],
        fwMajor: identity[1],
        fwMinor: identity[2],
        maxRoutes: read16(identity, 3),
        name: String.fromCharCode(...nameBytes)
      };
      this.connected = true;
      this.emit('status', { state: 'connected', deviceInfo: this.deviceInfo });
    } catch (err) {
      this.connected = false;
      this.emit('status', { state: 'disconnected' });
    } finally {
      this._connecting = false;
    }
  }

  disconnectManually() {
    this.connected = false;
    if (this.input) this.input.onmidimessage = null;
    this.input = null;
    this.output = null;
    this.emit('status', { state: 'disconnected' });
  }

  _onMessage(e) {
    const data = e.data;
    // Notes the FoxWizard sends to the computer, on any channel, for Patchling's live displays.
    const type = data[0] & 0xF0;
    if ((type === 0x90 || type === 0x80) && data.length >= 3) {
      this.emit('note', { note: data[1], on: type === 0x90 && data[2] > 0, channel: data[0] & 0x0F });
      return;
    }
    // All Sound Off (120) and All Notes Off (123), as Panic sends: every note on that channel ends.
    if (type === 0xB0 && data.length >= 3 && (data[1] === 120 || data[1] === 123)) {
      this.emit('allNotesOff', { channel: data[0] & 0x0F });
      return;
    }
    if (data[0] !== 0xF0 || data[1] !== MFR_ID || data[2] !== DEVICE_ID) return;
    const cmd = data[3];
    const payload = Array.from(data.slice(4, data.length - 1)); // strip F0 7D 4D cmd ... F7
    if (cmd === CMD.TESTER_DATA) { // the cable tester's answers to its pings, never a reply someone waits for
      this.emit('tester', { seq: payload[0], light: payload[1], flags: payload[2], samples: payload.slice(4, 4 + payload[3]), timeStamp: e.timeStamp });
      return;
    }
    if (this._pending && (this._pending.matchCmd === cmd || (this._pending.matchCmd === CMD.ACK && cmd === CMD.ACK))) {
      const p = this._pending;
      this._pending = null;
      clearTimeout(p.timer);
      p.resolve(payload);
    }
  }

  _sendRaw(cmd, payload) {
    const bytes = [0xF0, MFR_ID, DEVICE_ID, cmd, ...payload, 0xF7];
    this.output.send(bytes);
  }

  // One request at a time. A request made while another is waiting queues behind it, so background
  // status checks never collide with Load or Save.
  async _sendAndWait(cmdAndPayload, expectCmd, timeoutMs) {
    while (this._pending) await new Promise((r) => setTimeout(r, 5));
    return new Promise((resolve, reject) => {
      const cmd = cmdAndPayload[0];
      const payload = cmdAndPayload.slice(1);
      const timer = setTimeout(() => {
        this._pending = null;
        reject(new Error('timeout'));
      }, timeoutMs);
      this._pending = { resolve, reject, matchCmd: expectCmd, timer };
      this._sendRaw(cmd, payload);
    });
  }

  /** Sends a mutating command, waits for ACK, retries on timeout/checksum mismatch (once by default). */
  async _sendMutating(cmd, payload, expectedChecksum, timeoutMs = DEFAULT_TIMEOUT_MS, attempts = 2) {
    for (let attempt = 0; attempt < attempts; attempt++) {
      try {
        const ack = await this._sendAndWait([cmd, ...payload], CMD.ACK, timeoutMs);
        const [originalCmd, status, checksum, extraLo, extraHi] = ack;
        const extra = extraLo | (extraHi << 7);
        if (status !== 0) {
          const err = new Error('device-error-' + status);
          err.status = status;
          err.extra = extra; // for a relayed module update this says why, see UPDATE_ERRORS in app.js
          throw err;
        }
        if (expectedChecksum !== undefined && checksum !== expectedChecksum) throw new Error('checksum-mismatch');
        return { status, checksum, extra };
      } catch (err) {
        if (attempt === attempts - 1) throw err;
      }
    }
  }

  // Protocol 3 adds the global clock settings after the original 6 bytes. Fields an older device
  // doesn't send are left out, so the caller's defaults stand.
  async getGlobal() {
    const reply = await this._sendAndWait([CMD.GET_GLOBAL], CMD.GLOBAL_DATA, DEFAULT_TIMEOUT_MS);
    const g = {
      mode: reply[0],
      buttonAction: reply[1],
      buttonParamA: reply[2],
      buttonParamB: reply[3],
      buttonToggleMomentary: reply[4],
      ledBrightnessStep: reply[5]
    };
    if (reply.length >= 15) {
      Object.assign(g, {
        clockSource: reply[6],
        bpm: reply[7] | (reply[8] << 7),
        beatsPerBar: reply[9],
        beatUnit: reply[10],
        clockOut: reply[11],
        tapType: reply[12],
        tapChannel: reply[13],
        tapNumber: reply[14]
      });
    }
    return g;
  }

  async setGlobal(g) {
    const payload = [g.mode, g.buttonAction, g.buttonParamA, g.buttonParamB, g.buttonToggleMomentary, g.ledBrightnessStep];
    if (this.protocolVersion >= 3) {
      payload.push(g.clockSource, g.bpm & 0x7F, (g.bpm >> 7) & 0x7F, g.beatsPerBar, g.beatUnit,
        g.clockOut, g.tapType, g.tapChannel, g.tapNumber);
    }
    return this._sendMutating(CMD.SET_GLOBAL, payload, checksum7(payload));
  }

  /** Firmware 1.34: plays a note on every port and channel, Patchling's piano. No reply. */
  playNote(on, note, velocity = 100) {
    if (!this.connected) return;
    this._sendRaw(CMD.PLAY_NOTE, [on ? 1 : 0, note & 0x7F, velocity & 0x7F]);
  }

  /** Protocol 13: the cable tester. action 0 stop, 1 start (or restart), 2 ping, 3 start only if not already on. A ping answers TESTER_DATA, see the 'tester' event. */
  tester(action, seq = 0, usbLight = 1) {
    if (!this.connected || this.protocolVersion < 13) return false;
    try { this._sendRaw(CMD.TESTER, action === 2 ? [2, seq & 0x7F, usbLight & 0x7F] : [action]); } catch { return false; }
    return true;
  }

  /** Firmware 1.59: forgets every Per-Note Parameter Lock. No reply. */
  clearParameterLocks() {
    if (!this.connected) return;
    this._sendRaw(CMD.CLEAR_PLOCKS, []);
  }

  /** Protocol 3: waits up to 10 s for the next note or CC the device hears. { type 1 note / 2 CC, channel, number, port bit }. */
  async learn() {
    const r = await this._sendAndWait([CMD.LEARN], CMD.LEARN_DATA, LEARN_TIMEOUT_MS);
    return { type: r[0], channel: r[1], number: r[2], port: r[3] };
  }

  async getRouteCount() {
    const reply = await this._sendAndWait([CMD.GET_ROUTE_COUNT], CMD.ROUTE_COUNT, DEFAULT_TIMEOUT_MS);
    return read16(reply, 0);
  }

  get protocolVersion() { return this.deviceInfo?.protocolVersion ?? 1; }

  /**
   * Sidecar state, protocol 2 only: { sidecar, hostPortMask (bit 0 = USB Host 1, up to bit 6 = USB Host 7), drops,
   * restartReason (0 none, 1 hang, 2 USB Host port stalled, 3-5 USB driver faults), restartPort,
   * restartCount, hasTrs (true when a TRS board is added on top of the bare sidecar module) }.
   */
  async getStatus() {
    if (this.protocolVersion < 2) return { sidecar: false, hostPortMask: 0, drops: 0, restartReason: 0, restartPort: 0, restartCount: 0, bpm: null, clockStatus: 0, hasTrs: true };
    const reply = await this._sendAndWait([CMD.GET_STATUS], CMD.STATUS_DATA, DEFAULT_TIMEOUT_MS);
    return {
      sidecar: reply[0] === 1, hostPortMask: reply[1], drops: reply[2],
      restartReason: reply[3] ?? 0, restartPort: reply[4] ?? 0, restartCount: reply[5] ?? 0,
      // Protocol 3: current BPM, and 0 clock unused, 1 master, 2 following, 3 following with no clock.
      bpm: reply.length >= 9 ? reply[6] | (reply[7] << 7) : null,
      clockStatus: reply[8] ?? 0,
      // Firmware before 1.44 never sends byte 9: assume TRS 2-6 exist (every deployed sidecar so far).
      hasTrs: reply[9] === undefined ? true : reply[9] === 1,
      // 1.71, host firmware 4: the hubs attached. hubKnown is false from older firmware, which shows all 4 ports.
      hubKnown: reply[10] === 1, hubJacks: reply[11] ?? 0, hubCount: reply[12] ?? 0, hostWaiting: reply[13] ?? 0,
      // 1.74: the host brain's firmware version, 6 and later have 7 USB Host slots, before that 4
      hostFwVersion: reply[14] ?? 0,
      // 1.83: how hard the main loop worked since the last status. loopUs is the longest pass round the
      // loop, the rest are counts of loops or 0-127 of a queue's size. Absent from older firmware.
      perf: reply.length >= 22 ? {
        loopUs: reply[15] | (reply[16] << 7), linkLimit: reply[17], heldBack: reply[18],
        linkPct: Math.round(reply[19] * 100 / 127), trsPct: Math.round(reply[20] * 100 / 127), usbPct: Math.round(reply[21] * 100 / 127),
        // 1.87: counts of a Note On for a key already down, a Note Off for a key not down, and the loop's own
        // orphan Note Offs and repeated Note Ons.
        repeatOn: reply[22] ?? 0, strayOff: reply[23] ?? 0, loopOrphanOff: reply[24] ?? 0, loopRepeatOn: reply[25] ?? 0
      } : null,
      // 1.103: the preset in use and how many there are, undefined from older firmware
      presetActive: reply[26], presetSlots: reply[27],
      // 1.108: the lowest the free heap has been, in bytes, and the deepest the main stack has gone, in bytes
      heapLowest: reply[28] === undefined ? undefined : reply[28] * 512, stackDeepest: reply[29] === undefined ? undefined : reply[29] * 16,
      // 1.110: the main loop's stage at the last watchdog restart, 0 for none. 1.112: the last hard fault's address, and whether
      // the last restart was that fault
      hangStage: reply[31] === undefined ? undefined : reply[30] | (reply[31] << 7),
      faultAddress: reply[36] === undefined ? undefined : ((reply[32] | (reply[33] << 7) | (reply[34] << 14) | (reply[35] << 21)) + (reply[36] & 0x0F) * 0x10000000),
      faultWasLast: reply[36] === undefined ? undefined : (reply[36] & 0x40) !== 0
    };
  }

  async getRoute(index) {
    const reply = await this._sendAndWait([CMD.GET_ROUTE, ...write16(index)], CMD.ROUTE_DATA, DEFAULT_TIMEOUT_MS);
    const packed = reply.slice(2);
    return bytesToRoute(unpack7(packed));
  }

  async addRoute(route) {
    const raw = routeToBytes(route, this.protocolVersion);
    const result = await this._sendMutating(CMD.ADD_ROUTE, pack7(raw), checksum7(raw));
    return result.extra; // assigned index
  }

  async setRoute(index, route) {
    const raw = routeToBytes(route, this.protocolVersion);
    return this._sendMutating(CMD.SET_ROUTE, [...write16(index), ...pack7(raw)], checksum7(raw));
  }

  async deleteRoute(index) {
    return this._sendMutating(CMD.DELETE_ROUTE, write16(index));
  }

  async moveRoute(from, to) {
    return this._sendMutating(CMD.MOVE_ROUTE, [...write16(from), ...write16(to)]);
  }

  async clearAllRoutes() {
    return this._sendMutating(CMD.CLEAR_ALL_ROUTES, []);
  }

  async previewBrightness(step) {
    return this._sendMutating(CMD.PREVIEW_BRIGHTNESS, [step], step);
  }

  /** 1.102 (protocol 5): { slots 1-16, active 0-15, used a bit per slot that holds a saved preset }. */
  async getPresets() {
    const r = await this._sendAndWait([CMD.GET_PRESETS], CMD.PRESET_DATA, DEFAULT_TIMEOUT_MS);
    return { slots: r[0], active: r[1], used: r[2] | (r[3] << 7) | (r[4] << 14) };
  }

  /**
   * 2.2 (protocol 8): the Bluetooth module and the host slots. { present, deviceConnected, learning, scanning, peripheral,
   * boardCheck, fw, generation, free, hosts, slots }. slots is read only when the generation differs from knownGeneration, else null.
   * slots[1-8] are the host slots and slots[9] is BLE Device: { kind (0 none, 1 USB, 2 Bluetooth, 3 BLE Device), connected,
   * bleOk (a module device may take it), module (a device on the Bluetooth module holds it, Bluetooth or USB), name }. Null before protocol 8.
   */
  async getSlots(knownGeneration = -1) {
    if (this.protocolVersion < 8) return null;
    const s = await this._sendAndWait([CMD.GET_SLOTS, 0], CMD.SLOT_DATA, DEFAULT_TIMEOUT_MS);
    const summary = {
      present: !!(s[1] & 1), deviceConnected: !!(s[1] & 2), learning: !!(s[1] & 4), scanning: !!(s[1] & 8), peripheral: !!(s[1] & 16),
      boardCheck: !!(s[1] & 32), fw: s[2] ?? 0, generation: s[3] ?? 0, free: s[4] ?? 0, hosts: s[5] ?? 0, slots: null,
      // The module's USB port: a USB MIDI host, or a USB MIDI device (only when the user chose that). radioOff: the Bluetooth radio is off (protocol 10). boardCheckCode: 1 flash size wrong.
      usbHost: !!((s[6] ?? 0) & 1), radioOff: !!((s[6] ?? 0) & 4), boardCheckCode: s[7] ?? 0
    };
    if (summary.generation !== knownGeneration) {
      const slots = [];
      for (let i = 1; i <= 9; i++) {
        const r = await this._sendAndWait([CMD.GET_SLOTS, i], CMD.SLOT_DATA, DEFAULT_TIMEOUT_MS);
        const len = r[3] ?? 0;
        slots[i] = { kind: r[1] ?? 0, connected: !!((r[2] ?? 0) & 1), bleOk: !!((r[2] ?? 0) & 2), module: !!((r[2] ?? 0) & 4), name: String.fromCharCode(...r.slice(4, 4 + len)) };
      }
      summary.slots = slots;
    }
    return summary;
  }

  /** 2.2: action 1 starts (value 1) or stops (0) adding Bluetooth devices, action 2 forgets host slot 1-8, action 3 sets the module's USB port, 0 USB MIDI host and 1 USB MIDI device (it restarts), action 4 turns the module's Bluetooth radio on (0) or off (1) (protocol 10, it restarts). */
  async bleAction(action, value) {
    return this._sendMutating(CMD.BLE_ACTION, [action, value]);
  }

  async setPresetSlots(count) {
    return this._sendMutating(CMD.SET_PRESET_SLOTS, [count], count, PRESET_SELECT_TIMEOUT_MS);
  }

  /** The unit silences everything, loads the slot and flashes its number. Answers once the slot is live. */
  async selectPreset(slot) {
    return this._sendMutating(CMD.SELECT_PRESET, [slot], undefined, PRESET_SELECT_TIMEOUT_MS);
  }

  /**
   * 2.7 (protocol 11): another slot's saved image, read without switching to it. A Uint8Array in the layout the unit keeps in flash
   * (see slotImage.js). A slot with nothing saved has no image, ask only for the slots getPresets marks as used. The slot in use
   * is not read this way, its saved image may be older than what it runs. progressCb(bytesRead, size).
   */
  async getPresetImage(slot, progressCb) {
    const out = [];
    let size = null;
    while (size === null || out.length < size) {
      let reply = null;
      for (let attempt = 0; attempt < 2 && !reply; attempt++) {
        try { reply = await this._sendAndWait([CMD.GET_PRESET_IMAGE, slot, ...write16(out.length)], CMD.PRESET_IMAGE, PRESET_SELECT_TIMEOUT_MS); }
        catch (err) { if (attempt === 1) throw err; }
      }
      if (reply[0] !== slot || read16(reply, 1) !== out.length) throw new Error('unexpected-image-reply');
      size = read16(reply, 3);
      const raw = unpack7(reply.slice(5));
      if (raw.length === 0 && out.length < size) throw new Error('short-image');
      out.push(...raw);
      if (progressCb) progressCb(Math.min(out.length, size), size);
    }
    return Uint8Array.from(out.slice(0, size));
  }

  /**
   * 2.7: writes an image into another slot without switching to it, 64 bytes at a time, each checked. The slot's file is replaced in
   * one step at the end, so a transfer that stops halfway leaves the slot as it was. Not for the slot in use, save that the usual way.
   */
  async putPresetImage(slot, image, progressCb) {
    const size = image.length;
    await this._sendMutating(CMD.PUT_PRESET_IMAGE, [slot, 0, ...write16(size)], undefined, PRESET_SELECT_TIMEOUT_MS);
    for (let offset = 0; offset < size; offset += PRESET_IMAGE_CHUNK) {
      const raw = Array.from(image.subarray(offset, offset + PRESET_IMAGE_CHUNK));
      await this._sendMutating(CMD.PUT_PRESET_IMAGE, [slot, 1, ...write16(offset), ...pack7(raw)], checksum7(raw), PRESET_SELECT_TIMEOUT_MS, FW_DATA_ATTEMPTS);
      if (progressCb) progressCb(Math.min(size, offset + PRESET_IMAGE_CHUNK), size);
    }
    await this._sendMutating(CMD.PUT_PRESET_IMAGE, [slot, 2], undefined, PRESET_SELECT_TIMEOUT_MS, 1);
  }

  /**
   * 2.8 (protocol 12): the preset names and the bundle's, 17 strings. Index 0-15 is a slot, 16 is the bundle. An empty string is no name.
   * Four names come in a page, so this is five round trips.
   */
  async getPresetNames() {
    const names = [];
    const pages = Math.ceil(PRESET_NAME_COUNT / PRESET_NAMES_PER_PAGE);
    for (let page = 0; page < pages; page++) {
      const r = await this._sendAndWait([CMD.GET_PRESET_NAMES, page], CMD.PRESET_NAMES, DEFAULT_TIMEOUT_MS);
      if (r[0] !== page) throw new Error('unexpected-names-reply');
      for (let n = 0; n < PRESET_NAMES_PER_PAGE && names.length < PRESET_NAME_COUNT; n++) {
        names.push(decodeName(r.slice(1 + n * PRESET_NAME_MAX_LEN, 1 + (n + 1) * PRESET_NAME_MAX_LEN)));
      }
    }
    return names;
  }

  /**
   * 2.8: writes names to the unit, the pages that hold the given indexes. names is all 17 strings, so a page keeps the names next to
   * the one that changed. The unit answers once its names file is written. Never switches a preset.
   */
  async setPresetNames(names, indexes) {
    const pages = [...new Set(indexes.map((i) => Math.floor(i / PRESET_NAMES_PER_PAGE)))].sort((a, b) => a - b);
    for (const page of pages) {
      const body = [];
      for (let n = 0; n < PRESET_NAMES_PER_PAGE; n++) {
        const index = page * PRESET_NAMES_PER_PAGE + n;
        body.push(...encodeName(index < PRESET_NAME_COUNT ? names[index] : '', PRESET_NAME_MAX_LEN));
      }
      await this._sendMutating(CMD.SET_PRESET_NAMES, [page, ...body], undefined, PRESET_SELECT_TIMEOUT_MS);
    }
  }

  async commit() {
    return this._sendMutating(CMD.COMMIT, []);
  }

  async factoryReset() {
    return this._sendMutating(CMD.FACTORY_RESET, []);
  }

  /**
   * Sends a firmware .bin to the device. Each 128-byte chunk is confirmed by checksum before the
   * next is sent. Nothing is installed until FW_END, where the device checks the size and MD5 of
   * the whole file, then reboots to install it. progressCb(bytesSent, totalBytes). Protocol 9: target 1 sends
   * the file through the FoxWizard to the USB host module, 2 to the Bluetooth module, which install it themselves.
   */
  async updateFirmware(bin, md5Hex, progressCb, target = 0) {
    const size = bin.length;
    const md5 = Array.from(md5Hex.toLowerCase(), (c) => c.charCodeAt(0));
    const begin = [size & 0x7F, (size >> 7) & 0x7F, (size >> 14) & 0x7F, ...md5, ...(target ? [target] : [])];
    await this._sendMutating(CMD.FW_BEGIN, begin, checksum7(begin), FW_BEGIN_TIMEOUT_MS);
    const chunks = Math.ceil(size / FW_CHUNK_BYTES);
    for (let i = 0; i < chunks; i++) {
      const raw = Array.from(bin.subarray(i * FW_CHUNK_BYTES, (i + 1) * FW_CHUNK_BYTES));
      await this._sendMutating(CMD.FW_DATA, [...write16(i), ...pack7(raw)], checksum7(raw), FW_DATA_TIMEOUT_MS, FW_DATA_ATTEMPTS);
      if (progressCb) progressCb(Math.min(size, (i + 1) * FW_CHUNK_BYTES), size);
    }
    try {
      // Never retried: if the device staged the update but its ACK was lost, a retry would be
      // refused, yet the device still reboots into the new firmware.
      await this._sendMutating(CMD.FW_END, [], undefined, FW_END_TIMEOUT_MS, 1);
    } catch (err) {
      err.fwEndUnconfirmed = true;
      throw err;
    }
  }

  /** Pulls global settings + every route from the device. progressCb(done, total). */
  /** Protocol 4: a feature block's raw bytes. */
  async getFeature(type) {
    const reply = await this._sendAndWait([CMD.GET_FEATURE, type], CMD.FEATURE_DATA, DEFAULT_TIMEOUT_MS);
    return unpack7(reply.slice(1));
  }

  /** 1.63: the host brain's report from its last restart, { complete, bytes } (240 bytes). */
  async getHostReport() {
    const bytes = [];
    let complete = true;
    for (const page of [0, 1, 2]) {
      const reply = await this._sendAndWait([CMD.GET_HOST_REPORT, page], CMD.HOST_REPORT_DATA, DEFAULT_TIMEOUT_MS);
      complete = complete && reply[1] === 1;
      bytes.push(...unpack7(reply.slice(2)).slice(0, 120));
    }
    return { complete, bytes };
  }

  async setFeature(type, bytes) {
    return this._sendMutating(CMD.SET_FEATURE, [type, ...pack7(bytes)], checksum7(bytes));
  }

  async loadAll(progressCb) {
    const global = await this.getGlobal();
    const count = await this.getRouteCount();
    const routes = [];
    for (let i = 0; i < count; i++) {
      routes.push(await this.getRoute(i));
      if (progressCb) progressCb(i + 1, count);
    }
    const features = {};
    if (this.protocolVersion >= 4) {
      // The mapper's lists arrived in 1.40. Older firmware has Note to CC and Launchpad buttons.
      features.noteMap = bytesToMap(await this.getFeature(FEATURE_TYPE.NOTE_MAP));
      features.ccMap = bytesToMap(await this.getFeature(FEATURE_TYPE.CC_MAP));
      features.lpActions = bytesToLpActions(await this.getFeature(FEATURE_TYPE.LP_ACTIONS));
      features.scale = bytesToScale(await this.getFeature(FEATURE_TYPE.SCALE));
      features.arps = [];
      for (let s = 0; s < ARP_SLOTS; s++) features.arps.push(bytesToArp(await this.getFeature(FEATURE_TYPE.ARP_1 + s)));
      features.echo = bytesToEcho(await this.getFeature(FEATURE_TYPE.ECHO));
      features.stutter = bytesToStutter(await this.getFeature(FEATURE_TYPE.STUTTER));
      features.looper = bytesToLooper(await this.getFeature(FEATURE_TYPE.LOOPER));
      features.plock = bytesToPlock(await this.getFeature(FEATURE_TYPE.PLOCK));
      if (this.protocolVersion >= 6) applyRrOrder(routes, await this.getFeature(FEATURE_TYPE.RR_ORDER));
    }
    return { global, routes, features };
  }

  /** Pushes global settings + a full route list to the device, replacing whatever is there. */
  async saveAll(global, routes, features, progressCb) {
    let rrOrderDropped = 0;
    await this.clearAllRoutes();
    for (let i = 0; i < routes.length; i++) {
      await this.addRoute(routes[i]);
      if (progressCb) progressCb(i + 1, routes.length);
    }
    if (this.protocolVersion >= 4) {
      await this.setFeature(FEATURE_TYPE.NOTE_MAP, mapToBytes(features.noteMap || []));
      await this.setFeature(FEATURE_TYPE.CC_MAP, mapToBytes(features.ccMap || []));
      await this.setFeature(FEATURE_TYPE.LP_ACTIONS, lpActionsToBytes(features.lpActions || defaultLpActions()));
      await this.setFeature(FEATURE_TYPE.SCALE, scaleToBytes(features.scale || defaultScale()));
      for (let s = 0; s < ARP_SLOTS; s++) {
        await this.setFeature(FEATURE_TYPE.ARP_1 + s, arpToBytes(features.arps?.[s] || defaultArp()));
      }
      await this.setFeature(FEATURE_TYPE.ECHO, echoToBytes(features.echo || defaultEcho()));
      await this.setFeature(FEATURE_TYPE.STUTTER, stutterToBytes(features.stutter || defaultStutter()));
      await this.setFeature(FEATURE_TYPE.LOOPER, looperToBytes(features.looper || defaultLooper()));
      await this.setFeature(FEATURE_TYPE.PLOCK, plockToBytes(features.plock || defaultPlock()));
      if (this.protocolVersion >= 6) {
        const order = rrOrderToBytes(routes);
        rrOrderDropped = order.dropped;
        await this.setFeature(FEATURE_TYPE.RR_ORDER, order.bytes); // after the routes, whose indexes it names
      }
    }
    await this.setGlobal(global);
    await this.commit();
    return { rrOrderDropped };
  }
}
