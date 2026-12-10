// Route-card reorder drag-and-drop, ported from Regime Radar's useDragAndDropSimple.js "lift and
// drag" feel: a floating clone follows the cursor while the original card fades to 30% opacity,
// dropping bounces the card. Touch starts dragging immediately on touchdown, no long-press delay —
// that delay used to exist to disambiguate "scroll" from "drag" back when more of the card itself
// was the drag surface, but now that dragging is confined to the small dedicated .route-drag-handle
// icon, touching it is already unambiguous (scrolling still works fine from touching literally
// anywhere else on the card), so there's nothing left to disambiguate. Listeners are delegated onto
// `container` once so this survives the container's innerHTML being rebuilt on every route-list
// re-render.
const transparentImage = new Image();
transparentImage.src = 'data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7';

// Options: indexAttr is the item's data attribute holding its index (routeIndex by default), handleSelector is what a touch starts a
// drag on, holdMs makes a touch wait that long before dragging, so a tap still clicks and a moved finger still scrolls, and
// canDrag(index) and canDrop(index) say which items may be dragged and dropped on.
export function attachDragReorder(container, { itemSelector, onReorder, indexAttr = 'routeIndex', handleSelector = '.route-drag-handle', holdMs = 0, canDrag = () => true, canDrop = () => true }) {
  const attrName = 'data-' + indexAttr.replace(/[A-Z]/g, (c) => '-' + c.toLowerCase());
  const state = {
    draggedIndex: null,
    dragOverIndex: null,
    isDragging: false,
    startX: 0,
    startY: 0,
    dragElement: null,
    clone: null,
    lastOverIndex: null,
    scrollY: 0
  };

  function indexOf(el) {
    const item = el.closest(itemSelector);
    if (!item || !container.contains(item)) return null;
    const n = parseInt(item.dataset[indexAttr], 10);
    return Number.isNaN(n) ? null : n;
  }

  function elementFor(index) {
    return container.querySelector(`${itemSelector}[${attrName}="${index}"]`);
  }

  function cleanup() {
    if (state.clone) { state.clone.remove(); state.clone = null; }
    if (state.dragElement) {
      state.dragElement.classList.remove('drag-fading');
    }
    container.querySelectorAll(itemSelector).forEach((el) => el.classList.remove('drag-over'));
    // Mirrors Regime Radar's touch drag lock: plain `overflow:hidden` on body alone doesn't
    // reliably stop scrolling on mobile Safari/Chrome (rubber-band/overscroll still gets through
    // and fights the drag gesture) — pinning body to fixed position at the negative scroll offset
    // is what actually holds it still. Has to be undone in the same order it was applied, then the
    // scroll position restored, or the page jumps to the top on every drag.
    document.body.classList.remove('dragging-active');
    document.body.style.overflow = '';
    document.body.style.position = '';
    document.body.style.top = '';
    document.body.style.width = '';
    if (state.scrollY) window.scrollTo(0, state.scrollY);
    state.draggedIndex = null;
    state.dragOverIndex = null;
    state.isDragging = false;
    state.dragElement = null;
    state.lastOverIndex = null;
    state.scrollY = 0;
  }

  function bounce(index) {
    const el = elementFor(index);
    if (!el) return;
    el.classList.add('dropping');
    setTimeout(() => el.classList.remove('dropping'), 400);
  }

  function makeClone(rect) {
    const clone = state.dragElement.cloneNode(true);
    clone.classList.add('route-drag-clone');
    clone.style.position = 'fixed';
    clone.style.top = rect.top + 'px';
    clone.style.left = rect.left + 'px';
    clone.style.width = rect.width + 'px';
    clone.removeAttribute(attrName);
    document.body.appendChild(clone);
    return clone;
  }

  // --- Desktop (HTML5 DnD) ---------------------------------------------------------------------
  container.addEventListener('dragstart', (e) => {
    const idx = indexOf(e.target);
    if (idx === null || !canDrag(idx) || !elementFor(idx)) return;
    if (e.dataTransfer) {
      e.dataTransfer.setDragImage(transparentImage, 0, 0);
      e.dataTransfer.effectAllowed = 'move';
      e.dataTransfer.setData('text/plain', 'reorder');
    }
    state.draggedIndex = idx;
    state.isDragging = true;
    const card = elementFor(idx);
    state.dragElement = card;
    const rect = card.getBoundingClientRect();
    state.startX = e.clientX - rect.left;
    state.startY = e.clientY - rect.top;
    setTimeout(() => card.classList.add('drag-fading'), 0);
    state.clone = makeClone(rect);
  });

  container.addEventListener('dragover', (e) => {
    if (state.draggedIndex === null) return; // not one of ours
    e.preventDefault();
    const idx = indexOf(e.target);
    if (idx !== null && canDrop(idx)) {
      state.dragOverIndex = idx;
      container.querySelectorAll(itemSelector).forEach((el) => el.classList.remove('drag-over'));
      elementFor(idx)?.classList.add('drag-over');
    }
    if (state.clone) {
      state.clone.style.left = (e.clientX - state.startX) + 'px';
      state.clone.style.top = (e.clientY - state.startY) + 'px';
    }
  });

  container.addEventListener('drop', (e) => {
    if (state.draggedIndex === null) return;
    e.preventDefault();
    const idx = indexOf(e.target);
    if (idx !== null && idx !== state.draggedIndex && canDrop(idx)) {
      onReorder(state.draggedIndex, idx);
      setTimeout(() => bounce(idx), 50);
    } else if (state.draggedIndex !== null) {
      setTimeout(() => bounce(state.draggedIndex), 50);
    }
    cleanup();
  });

  container.addEventListener('dragend', () => cleanup());

  // --- Touch -------------------------------------------------------------------------------------
  // -webkit-touch-callout:none (CSS) doesn't reliably stop this on every mobile browser (Android
  // Chrome in particular still fires a real contextmenu event on long-press) — blocking the event
  // itself is what actually keeps the native menu from popping up mid-drag.
  let holdTimer = null;
  let holdStart = null;
  let suppressClick = false;
  container.addEventListener('contextmenu', (e) => {
    if (e.target.closest(handleSelector) && (holdMs === 0 || holdStart || state.isDragging)) { e.preventDefault(); e.stopImmediatePropagation(); }
  }, true);
  // A drag that ended on a touch must not also click what it was dropped on
  container.addEventListener('click', (e) => {
    if (suppressClick) { suppressClick = false; e.preventDefault(); e.stopImmediatePropagation(); }
  }, true);

  container.addEventListener('touchstart', (e) => {
    const handle = e.target.closest(handleSelector);
    if (!handle) return;
    const idx = indexOf(handle);
    if (idx === null || !canDrag(idx)) return;
    const touch = e.touches[0];
    if (holdMs > 0) {
      clearTimeout(holdTimer);
      holdStart = { x: touch.clientX, y: touch.clientY };
      holdTimer = setTimeout(() => { holdTimer = null; startTouchDrag(idx, holdStart.x, holdStart.y); }, holdMs);
      return;
    }
    startTouchDrag(idx, touch.clientX, touch.clientY);
  }, { passive: true });

  // Before the hold ends, a finger that moves is a scroll, not a drag
  document.addEventListener('touchmove', (e) => {
    if (!holdTimer || !holdStart) return;
    const t = e.touches[0];
    if (Math.abs(t.clientX - holdStart.x) > 8 || Math.abs(t.clientY - holdStart.y) > 8) { clearTimeout(holdTimer); holdTimer = null; holdStart = null; }
  }, { passive: true });

  function startTouchDrag(idx, x, y) {
    if (!elementFor(idx)) return; // redrawn while the finger was held
    state.startX = x;
    state.startY = y;

    state.isDragging = true;
    state.draggedIndex = idx;
    state.dragElement = elementFor(idx);
    if (navigator.vibrate) { try { navigator.vibrate(50); } catch (err) {} }
    state.scrollY = window.scrollY;
    document.body.classList.add('dragging-active');
    document.body.style.overflow = 'hidden';
    document.body.style.position = 'fixed';
    document.body.style.top = `-${state.scrollY}px`;
    document.body.style.width = '100%';
    const rect = state.dragElement.getBoundingClientRect();
    state.clone = makeClone(rect);
    state.dragElement.classList.add('drag-fading');
  }

  document.addEventListener('touchmove', (e) => {
    if (!state.isDragging || !state.clone) return;
    e.preventDefault();
    const touch = e.touches[0];
    const deltaX = touch.clientX - state.startX;
    const deltaY = touch.clientY - state.startY;
    const rect = state.dragElement.getBoundingClientRect();
    state.clone.style.left = rect.left + deltaX + 'px';
    state.clone.style.top = rect.top + deltaY + 'px';

    state.clone.style.display = 'none';
    const below = document.elementFromPoint(touch.clientX, touch.clientY);
    state.clone.style.display = '';
    if (below) {
      const idx = indexOf(below);
      if (idx !== null && idx !== state.lastOverIndex && canDrop(idx)) {
        state.lastOverIndex = idx;
        state.dragOverIndex = idx;
        container.querySelectorAll(itemSelector).forEach((el) => el.classList.remove('drag-over'));
        elementFor(idx)?.classList.add('drag-over');
      }
    }
  }, { passive: false });

  function endTouchDrag() {
    clearTimeout(holdTimer);
    holdTimer = null;
    holdStart = null;
    if (!state.isDragging) return;
    if (holdMs > 0) suppressClick = true;
    if (state.draggedIndex !== null && state.dragOverIndex !== null && state.draggedIndex !== state.dragOverIndex) {
      onReorder(state.draggedIndex, state.dragOverIndex);
      setTimeout(() => bounce(state.dragOverIndex), 50);
    } else if (state.draggedIndex !== null) {
      setTimeout(() => bounce(state.draggedIndex), 50);
    }
    cleanup();
  }
  document.addEventListener('touchend', endTouchDrag);
  document.addEventListener('touchcancel', endTouchDrag);
}
