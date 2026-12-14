// Linux --tabs only. Keep app.js responsible for rendering, activation,
// closing and shortcuts. The CEF host independently validates every query.
(() => {
  "use strict";
  const root = document.documentElement;
  if (root.dataset.rootedLocalTabs !== "1") return;
  const tabs = document.getElementById("tabs");
  const add = document.getElementById("newtab");
  const limit = Number(root.dataset.rootedTabLimit);
  // Only confirmed host snapshots free a slot. app.js can temporarily hide
  // a tab while waiting for a close that will ultimately be rejected.
  let snapshot, focused, displacedAdd = false;
  add.disabled = true;
  addEventListener("rooted-native", ({ detail }) => {
    if (detail?.type !== "tabs") return;
    const rows = detail.tabs;
    const valid = Array.isArray(rows) && rows.every(t => Number.isInteger(t?.id) && t.id > 0)
      && new Set(rows.map(t => t.id)).size === rows.length
      && (rows.length ? rows.some(t => t.id === detail.active) : detail.active === 0);
    snapshot = valid ? detail : null;
    const allowed = valid && Number.isSafeInteger(limit) && rows.length < limit;
    if (!allowed && document.activeElement === add) displacedAdd = true;
    add.disabled = !allowed;
    // PushEventTo may publish either event first. Queue after the current
    // synchronous delivery pair so the shared render has already been queued.
    queueMicrotask(() => {
      if (snapshot === detail) requestAnimationFrame(() => {
        if (snapshot === detail) restoreFocus();
      });
    });
  });

  // A focused + can disappear at the cap, as can a tab pending a close.
  // Restore focus after app.js paints the new selection, or rolls back a
  // failed close. Never take focus from the content view or another control.
  document.addEventListener("focusin", event => { focused = event.target; displacedAdd = false; });
  addEventListener("blur", () => { focused = null; displacedAdd = false; });
  function restoreFocus() {
    if (!focused || !document.hasFocus()) return;
    if (document.activeElement !== document.body && document.activeElement !== focused) return;
    if (focused.isConnected && !focused.disabled && !displacedAdd) return;
    if (!snapshot || snapshot.tabs.length !== tabs.childElementCount) return;
    const active = tabs.querySelector(".active");
    if (Number(active?.dataset.id || 0) !== snapshot.active) return;
    const target = displacedAdd && !add.disabled ? add : active || add;
    if (target && !target.disabled) target.focus({ preventScroll: true });
  }
  new MutationObserver(restoreFocus).observe(tabs, { childList: true });

  // Bypass the Win32 drag gesture (including optimistic activation).
  // Invoke the same click path as an accessibility action on the real tab.
  tabs.addEventListener("pointerdown", event => {
    if (event.button === 0 && !event.target.closest("button")) event.stopPropagation();
  }, true);
  tabs.addEventListener("click", event => {
    if (event.detail && !event.target.closest("button")) event.target.closest(".tab")?.click();
  });
  for (const type of ["mousedown", "dblclick"]) {
    addEventListener(type, event => {
      if (!event.target.closest(".tab, button")) event.stopPropagation();
    }, true);
  }
  addEventListener("pointerdown", event => {
    if (event.button === 2) event.stopPropagation();
  }, true);
  function block(event) {
    event.preventDefault();
    event.stopPropagation();
  }
  addEventListener("contextmenu", block, true);
  addEventListener("keydown", event => {
    if (event.key === "F12") return block(event);
    if (!event.ctrlKey || event.altKey || event.shiftKey) return;
    const key = event.key.toLowerCase();
    if (key === "l" || (key === "t" && add.disabled)) block(event);
  }, true);
})();
