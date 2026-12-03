// Cable tester (protocol 13). The Tester pill opens a box with the unit's three lights and two running graphs.
// The unit sends a steady test signal out of TRS/DIN and reports, every 10 ms, how much of it came back in
// whole (top graph). Patchling pings the unit over USB every 20 ms and graphs how each answer came back
// (bottom graph). The light is the unit's own: it judges TRS/DIN, Patchling tells it how USB is doing, and the
// unit's LEDs show the same light. A red stays until Restart. Closing the box, or a power cycle, ends the test.

const PING_MS = 20;
const TRS_SAMPLE_MS = 10;
const GRAPH_SECONDS = 10;
const USB_SLOW_MS = 60;     // an answer slower than this is a yellow
const USB_LOST_MS = 200;    // an answer that has not come by now is lost, a yellow
const USB_SILENT_MS = 300;  // no answer at all for this long is a red
const LIGHT = { OFF: 0, GREEN: 1, YELLOW: 2, RED: 3 };

export function setupTester(device) {
  const pill = document.getElementById('testerBtn');
  const modal = document.getElementById('testerModal');
  const closeBtn = document.getElementById('testerClose');
  const restartBtn = document.getElementById('testerRestart');
  const noCable = document.getElementById('testerNoCable');
  const lights = {
    [LIGHT.RED]: modal.querySelector('.tester-light.red'),
    [LIGHT.GREEN]: modal.querySelector('.tester-light.green'),
    [LIGHT.YELLOW]: modal.querySelector('.tester-light.yellow')
  };
  const graphs = {
    trs: { canvas: document.getElementById('testerTrsGraph'), samples: [], max: (GRAPH_SECONDS * 1000) / TRS_SAMPLE_MS },
    usb: { canvas: document.getElementById('testerUsbGraph'), samples: [], max: (GRAPH_SECONDS * 1000) / PING_MS }
  };

  let open = false;
  let timer = null;
  let frame = 0;
  let seq = 0;
  let pending = new Map(); // ping number -> sent time
  let lastAnswerAt = 0;
  let usbWorst = LIGHT.GREEN; // the worst USB moment since the last ping, sent with the next one
  let usbRedLatched = false; // Patchling lost the unit for 300 ms: a red that stays until the test starts over, even if the unit lost power.
  // The unit keeps its own red. Patchling never sends the unit's red back to it, or neither could ever clear.
  let unitLight = LIGHT.OFF;
  let waitingForCable = false;

  function supported() { return device.connected && device.protocolVersion >= 13; }
  function renderPill() { pill.hidden = !open && !supported(); }

  function push(graph, v) {
    graph.samples.push(v);
    if (graph.samples.length > graph.max) graph.samples.splice(0, graph.samples.length - graph.max);
  }

  function usbEvent(level) { if (level > usbWorst) usbWorst = level; }

  function restart() {
    graphs.trs.samples = [];
    graphs.usb.samples = [];
    pending = new Map();
    usbWorst = LIGHT.GREEN;
    usbRedLatched = false;
    unitLight = LIGHT.OFF;
    noCable.hidden = true;
    waitingForCable = false;
    lastAnswerAt = performance.now();
    device.tester(1);
  }

  function tick() {
    const now = performance.now();
    for (const [n, sentAt] of pending) { // answers that never came
      if (now - sentAt < USB_LOST_MS) continue;
      pending.delete(n);
      push(graphs.usb, 0);
      usbEvent(LIGHT.YELLOW);
    }
    if (now - lastAnswerAt >= USB_SILENT_MS) usbEvent(LIGHT.RED);
    seq = (seq + 1) & 0x7F;
    if (device.tester(2, seq, usbRedLatched ? LIGHT.RED : usbWorst)) {
      pending.set(seq, now);
      usbWorst = LIGHT.GREEN;
    } else {
      push(graphs.usb, 0); // no unit to ping
    }
  }

  device.addEventListener('tester', (e) => {
    if (!open) return;
    const d = e.detail;
    const sentAt = pending.get(d.seq);
    if (sentAt === undefined) return; // an answer to a ping from before Restart, its light is old
    {
      for (const n of pending.keys()) { // older pings this one overtook were lost
        if (n === d.seq) break;
        pending.delete(n);
        push(graphs.usb, 0);
        usbEvent(LIGHT.YELLOW);
      }
      pending.delete(d.seq);
      const rtt = Math.max(0, (d.timeStamp || performance.now()) - sentAt);
      if (rtt > USB_SLOW_MS) usbEvent(LIGHT.YELLOW);
      push(graphs.usb, rtt <= USB_SLOW_MS ? 100 : Math.max(5, Math.round(100 - ((rtt - USB_SLOW_MS) * 95) / (USB_LOST_MS - USB_SLOW_MS))));
    }
    lastAnswerAt = performance.now();
    unitLight = d.light;
    const waiting = !!(d.flags & 2);
    if ((d.flags & 4) || (waitingForCable && !waiting)) { // the unit started over: Restart, its button, or the cable going in
      graphs.trs.samples = [];
      graphs.usb.samples = [];
      usbRedLatched = false;
    }
    waitingForCable = waiting;
    noCable.hidden = !waiting;
    for (const v of d.samples) push(graphs.trs, v);
  });

  function shownLight() {
    if (performance.now() - lastAnswerAt >= USB_SILENT_MS) usbRedLatched = true; // the unit can't be heard
    return usbRedLatched ? LIGHT.RED : unitLight;
  }

  function sizeCanvas(c) {
    const dpr = window.devicePixelRatio || 1;
    const w = Math.round(c.clientWidth * dpr), h = Math.round(c.clientHeight * dpr);
    if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
  }

  function draw(graph) {
    const c = graph.canvas;
    sizeCanvas(c);
    const ctx = c.getContext('2d');
    const w = c.width, h = c.height;
    ctx.clearRect(0, 0, w, h);
    ctx.strokeStyle = 'rgba(148, 163, 184, 0.12)';
    ctx.lineWidth = 1;
    for (const f of [0.25, 0.5, 0.75]) { ctx.beginPath(); ctx.moveTo(0, Math.round(h * f) + 0.5); ctx.lineTo(w, Math.round(h * f) + 0.5); ctx.stroke(); }
    const s = graph.samples;
    const barW = w / graph.max;
    const x0 = w - s.length * barW; // newest on the right
    for (let i = 0; i < s.length; i++) {
      const v = s[i];
      ctx.fillStyle = v >= 95 ? '#22c55e' : v >= 50 ? '#f59e0b' : '#ef4444';
      const bh = v > 0 ? Math.max(1, (v / 100) * h) : h; // nothing at all shows as a full red bar
      if (v === 0) ctx.fillStyle = 'rgba(239, 68, 68, 0.55)';
      ctx.fillRect(x0 + i * barW, h - bh, Math.ceil(barW), bh);
    }
  }

  function render() {
    if (!open) return;
    const light = shownLight();
    for (const [k, el] of Object.entries(lights)) el.classList.toggle('on', Number(k) === light);
    draw(graphs.trs);
    draw(graphs.usb);
    frame = requestAnimationFrame(render);
  }

  function show() {
    if (open || !supported()) return;
    open = true;
    modal.hidden = false;
    restart();
    timer = setInterval(tick, PING_MS);
    frame = requestAnimationFrame(render);
    renderPill();
  }

  function close() {
    if (!open) return;
    open = false;
    modal.hidden = true;
    clearInterval(timer);
    cancelAnimationFrame(frame);
    device.tester(0);
    renderPill();
  }

  pill.addEventListener('click', show);
  closeBtn.addEventListener('click', close);
  restartBtn.addEventListener('click', restart);
  modal.addEventListener('click', (e) => { if (e.target === modal) close(); });
  document.addEventListener('keydown', (e) => { if (e.key === 'Escape' && open) close(); });

  device.addEventListener('status', (e) => {
    if (e.detail.state === 'connected') {
      // A unit coming back while the box is open carries on testing. Otherwise any test a closed or reloaded
      // page left running is ended.
      if (open) device.tester(3); // carries on: a unit still testing keeps its state, one that lost power starts
      else device.tester(0);
    }
    renderPill();
  });
  renderPill();
}
