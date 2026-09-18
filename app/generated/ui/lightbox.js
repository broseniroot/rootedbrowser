/* v6.6 — chat image lightbox: click to enlarge, wheel/pinch zoom, drag to pan.
   Pure UI: no network, no chat state, no provider data leaves the panel. */
(function (root) {
  "use strict";
  const MIN = 1,
    MAX = 8;
  const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
  const reduced = () =>
    matchMedia("(prefers-reduced-motion: reduce)").matches ||
    document.documentElement.dataset.motion === "none";

  let ui = null;
  function build() {
    if (ui) return ui;
    const overlay = document.createElement("div");
    overlay.className = "lightbox";
    overlay.hidden = true;
    overlay.setAttribute("role", "dialog");
    overlay.setAttribute("aria-modal", "true");
    overlay.setAttribute("aria-label", "Просмотр изображения");

    const barTop = document.createElement("div");
    barTop.className = "lightbox-bar";
    const caption = document.createElement("span");
    caption.className = "lightbox-caption";
    const counter = document.createElement("span");
    counter.className = "lightbox-counter";
    const close = document.createElement("button");
    close.type = "button";
    close.className = "lightbox-close";
    close.textContent = "×";
    close.title = "Закрыть (Esc)";
    close.setAttribute("aria-label", "Закрыть просмотр");
    barTop.append(caption, counter, close);

    const stage = document.createElement("div");
    stage.className = "lightbox-stage";
    const img = document.createElement("img");
    img.className = "lightbox-image";
    img.alt = "";
    img.draggable = false;
    stage.append(img);

    const prev = document.createElement("button");
    prev.type = "button";
    prev.className = "lightbox-nav prev";
    prev.textContent = "‹";
    prev.title = "Предыдущее (←)";
    prev.setAttribute("aria-label", "Предыдущее изображение");
    const next = document.createElement("button");
    next.type = "button";
    next.className = "lightbox-nav next";
    next.textContent = "›";
    next.title = "Следующее (→)";
    next.setAttribute("aria-label", "Следующее изображение");

    const tools = document.createElement("div");
    tools.className = "lightbox-tools";
    const out = document.createElement("button");
    out.type = "button";
    out.textContent = "−";
    out.title = "Меньше (−)";
    out.setAttribute("aria-label", "Уменьшить");
    const level = document.createElement("button");
    level.type = "button";
    level.className = "lightbox-level";
    level.title = "Сбросить масштаб (0)";
    const into = document.createElement("button");
    into.type = "button";
    into.textContent = "+";
    into.title = "Больше (+)";
    into.setAttribute("aria-label", "Увеличить");
    const hint = document.createElement("span");
    hint.className = "lightbox-hint";
    hint.textContent = "Колесо или щипок — масштаб, перетаскивание — сдвиг";
    tools.append(out, level, into, hint);

    overlay.append(barTop, stage, prev, next, tools);
    document.body.append(overlay);
    ui = { overlay, img, stage, caption, counter, close, prev, next, out, into, level };
    wire();
    return ui;
  }

  const state = {
    items: [],
    index: 0,
    scale: 1,
    x: 0,
    y: 0,
    opener: null,
    pointers: new Map(),
    pinch: null,
    drag: null,
  };

  function bounds() {
    const { img, stage } = ui;
    const rect = stage.getBoundingClientRect();
    // Base size is the fitted size at scale 1 (object-fit: contain).
    const baseW = img.dataset.baseW ? Number(img.dataset.baseW) : img.clientWidth;
    const baseH = img.dataset.baseH ? Number(img.dataset.baseH) : img.clientHeight;
    return {
      maxX: Math.max(0, (baseW * state.scale - rect.width) / 2),
      maxY: Math.max(0, (baseH * state.scale - rect.height) / 2),
    };
  }
  function apply(animate) {
    const { img, level, overlay } = ui;
    const b = bounds();
    state.x = clamp(state.x, -b.maxX, b.maxX);
    state.y = clamp(state.y, -b.maxY, b.maxY);
    img.style.transition = animate && !reduced() ? "transform .18s ease-out" : "none";
    img.style.transform =
      "translate(" + Math.round(state.x) + "px," + Math.round(state.y) + "px) scale(" + state.scale + ")";
    level.textContent = Math.round(state.scale * 100) + "%";
    overlay.classList.toggle("zoomed", state.scale > 1.001);
    ui.out.disabled = state.scale <= MIN + 0.001;
    ui.into.disabled = state.scale >= MAX - 0.001;
  }
  function zoomTo(scale, cx, cy, animate) {
    const previous = state.scale;
    const nextScale = clamp(scale, MIN, MAX);
    if (Math.abs(nextScale - previous) < 0.0005) return;
    if (Number.isFinite(cx) && Number.isFinite(cy)) {
      const rect = ui.stage.getBoundingClientRect();
      // Keep the point under the cursor stable while the scale changes.
      const px = cx - rect.left - rect.width / 2 - state.x;
      const py = cy - rect.top - rect.height / 2 - state.y;
      const ratio = nextScale / previous;
      state.x -= px * (ratio - 1);
      state.y -= py * (ratio - 1);
    }
    state.scale = nextScale;
    if (nextScale === MIN) {
      state.x = 0;
      state.y = 0;
    }
    apply(animate);
  }
  function reset(animate) {
    state.scale = MIN;
    state.x = 0;
    state.y = 0;
    apply(animate);
  }
  function show(index, animate) {
    const item = state.items[index];
    if (!item) return;
    state.index = index;
    const { img, caption, counter, prev, next } = ui;
    img.src = item.src;
    img.alt = item.alt || "Изображение в диалоге";
    caption.textContent = item.alt || "Изображение";
    counter.textContent = state.items.length > 1 ? state.index + 1 + " / " + state.items.length : "";
    prev.hidden = next.hidden = state.items.length < 2;
    delete img.dataset.baseW;
    delete img.dataset.baseH;
    reset(animate);
    const measure = () => {
      img.dataset.baseW = String(img.clientWidth);
      img.dataset.baseH = String(img.clientHeight);
      apply(false);
    };
    if (img.complete && img.naturalWidth) measure();
    else img.onload = measure;
  }
  function step(delta) {
    if (state.items.length < 2) return;
    show((state.index + delta + state.items.length) % state.items.length, false);
  }
  function close() {
    if (!ui || ui.overlay.hidden) return;
    ui.overlay.hidden = true;
    ui.img.removeAttribute("src");
    document.documentElement.classList.remove("lightbox-open");
    state.pointers.clear();
    state.pinch = state.drag = null;
    const opener = state.opener;
    state.opener = null;
    if (opener?.isConnected) opener.focus({ preventScroll: true });
  }
  function wire() {
    const { overlay, stage, img, close: closeBtn, prev, next, out, into, level } = ui;
    closeBtn.onclick = close;
    prev.onclick = () => step(-1);
    next.onclick = () => step(1);
    out.onclick = () => zoomTo(state.scale / 1.5, undefined, undefined, true);
    into.onclick = () => zoomTo(state.scale * 1.5, undefined, undefined, true);
    level.onclick = () => reset(true);
    overlay.addEventListener("pointerdown", (e) => {
      // Backdrop click closes; the image, bars and buttons keep it open.
      if (e.target === overlay || e.target === stage) close();
    });
    img.addEventListener("dblclick", (e) => {
      e.preventDefault();
      state.scale > 1.001 ? reset(true) : zoomTo(2.5, e.clientX, e.clientY, true);
    });
    stage.addEventListener(
      "wheel",
      (e) => {
        e.preventDefault();
        const factor = Math.exp(-e.deltaY * (e.deltaMode === 1 ? 0.05 : 0.0016));
        zoomTo(state.scale * factor, e.clientX, e.clientY, false);
      },
      { passive: false },
    );
    img.addEventListener("pointerdown", (e) => {
      img.setPointerCapture?.(e.pointerId);
      state.pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });
      if (state.pointers.size === 2) {
        const [a, b] = [...state.pointers.values()];
        state.pinch = {
          distance: Math.hypot(a.x - b.x, a.y - b.y) || 1,
          scale: state.scale,
        };
        state.drag = null;
      } else if (state.pointers.size === 1) {
        state.drag = { x: e.clientX, y: e.clientY, ox: state.x, oy: state.y };
      }
    });
    img.addEventListener("pointermove", (e) => {
      if (!state.pointers.has(e.pointerId)) return;
      state.pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });
      if (state.pinch && state.pointers.size === 2) {
        const [a, b] = [...state.pointers.values()];
        const distance = Math.hypot(a.x - b.x, a.y - b.y) || 1;
        zoomTo(
          state.pinch.scale * (distance / state.pinch.distance),
          (a.x + b.x) / 2,
          (a.y + b.y) / 2,
          false,
        );
        return;
      }
      if (state.drag && state.scale > 1.001) {
        state.x = state.drag.ox + (e.clientX - state.drag.x);
        state.y = state.drag.oy + (e.clientY - state.drag.y);
        apply(false);
      }
    });
    const release = (e) => {
      state.pointers.delete(e.pointerId);
      if (state.pointers.size < 2) state.pinch = null;
      if (!state.pointers.size) state.drag = null;
    };
    img.addEventListener("pointerup", release);
    img.addEventListener("pointercancel", release);
    overlay.addEventListener("keydown", (e) => {
      const keys = {
        Escape: () => close(),
        "+": () => zoomTo(state.scale * 1.5, undefined, undefined, true),
        "=": () => zoomTo(state.scale * 1.5, undefined, undefined, true),
        "-": () => zoomTo(state.scale / 1.5, undefined, undefined, true),
        "0": () => reset(true),
      };
      if (keys[e.key]) {
        e.preventDefault();
        keys[e.key]();
        return;
      }
      if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
        e.preventDefault();
        const delta = e.key === "ArrowLeft" ? -1 : 1;
        if (state.scale > 1.001) {
          state.x -= delta * 60;
          apply(false);
        } else step(delta);
        return;
      }
      if ((e.key === "ArrowUp" || e.key === "ArrowDown") && state.scale > 1.001) {
        e.preventDefault();
        state.y -= (e.key === "ArrowUp" ? -1 : 1) * 60;
        apply(false);
        return;
      }
      if (e.key === "Tab") {
        // Simple focus trap: the overlay owns the tab ring while open.
        const focusable = [...overlay.querySelectorAll("button:not([hidden]):not(:disabled)")];
        if (!focusable.length) return;
        const first = focusable[0],
          last = focusable.at(-1);
        if (e.shiftKey && document.activeElement === first) {
          e.preventDefault();
          last.focus();
        } else if (!e.shiftKey && document.activeElement === last) {
          e.preventDefault();
          first.focus();
        }
      }
    });
  }

  function open(items, index, opener) {
    const list = (Array.isArray(items) ? items : [items])
      .map((x) => (typeof x === "string" ? { src: x } : x))
      .filter((x) => x && x.src);
    if (!list.length) return;
    build();
    state.items = list;
    state.opener = opener || null;
    ui.overlay.hidden = false;
    document.documentElement.classList.add("lightbox-open");
    show(clamp(index || 0, 0, list.length - 1), false);
    ui.close.focus({ preventScroll: true });
  }

  // Any chat image opts in through the shared selector; groups come from the
  // nearest gallery so arrows can walk one message's attachments.
  const SELECTOR = ".message-images img, .tool-friendly img.shot, .image-attachment img, img[data-zoomable]";
  function install(container) {
    if (!container || container.dataset.lightbox === "on") return;
    container.dataset.lightbox = "on";
    const reveal = (target, event) => {
      const img = target instanceof Element ? target.closest(SELECTOR) : null;
      if (!img || !img.getAttribute("src")) return;
      event.preventDefault();
      const gallery = img.closest(".message-images, .tool-friendly, .context-attachments");
      const group = gallery ? [...gallery.querySelectorAll(SELECTOR)] : [img];
      const items = group.map((n) => ({ src: n.src, alt: n.alt || n.title || "" }));
      open(items, Math.max(0, group.indexOf(img)), img);
    };
    container.addEventListener("click", (e) => reveal(e.target, e));
    container.addEventListener("keydown", (e) => {
      if (e.key === "Enter" || e.key === " ") reveal(e.target, e);
    });
  }
  root.RootedLightbox = { install, open, close, SELECTOR };
})(globalThis);
