/* ROOTED UI v2 — общий поиск по служебным страницам (Ctrl K), §14 плана редизайна.
   Индекс всех страниц собирает build.py (window.ROOTED_PALETTE); строки текущей
   страницы читаются из живого DOM, поэтому у них есть настоящие переключатели и
   сегменты: прокси только кликает/меняет исходный контрол, источник истины — страница.
   Раздел другой страницы открывается переходом с #rooted-palette=…, строка — #rooted-find=…. */
(() => {
  if (typeof document === "undefined" || window.__rootedPalette) return;
  window.__rootedPalette = true;
  const DATA = window.ROOTED_PALETTE || { pages: [], items: [] };
  const R = () => window.RootedUI || {};
  const ROWS = ".setting-row, .notify-toggle-row, .notification-field, .p6-settings-link, .design-row, .hotkey-row, .module-setting, .danger-row";
  const HEADS = "h2.section-title, h3.notify-section-heading, .design-card > h2, .design-card > header h2, .settings-module-card > header strong";
  const norm = (s) => String(s || "").toLocaleLowerCase("ru-RU").replace(/ё/g, "е").replace(/\s+/g, " ").trim();
  const esc = (s) => String(s == null ? "" : s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
  const icon = (n) => (R().icon ? R().icon(n) : "");
  const pageByKey = Object.fromEntries((DATA.pages || []).map((p) => [p.k, p]));
  function currentKey() {
    const b = document.body;
    if (!b) return "";
    if (b.dataset.page === "data") return document.querySelector('.nav-list [aria-current="page"]')?.dataset.go === "bookmarks" ? "bookmarks" : "history";
    return b.dataset.page || "";
  }
  // Текст строки без вложенных подсказок: <label>Название<small>…</small></label>.
  function ownText(node) {
    if (!node) return "";
    let out = "";
    for (const c of node.childNodes) {
      if (c.nodeType === 3) out += c.textContent;
      else if (c.nodeType === 1 && !/^(SMALL|INPUT|SELECT|TEXTAREA|BUTTON|SVG)$/i.test(c.tagName) && !c.matches(".rooted-select,[data-icon],.icon,.switch,.notify-switch")) out += c.textContent;
    }
    return out.replace(/\s+/g, " ").trim();
  }
  function rowTitle(row) {
    const strong = row.querySelector(".setting-label strong, strong");
    if (strong) return strong.textContent.replace(/\s+/g, " ").trim();
    const label = row.querySelector(":scope > label, :scope > .design-label, label > span, :scope > span");
    return ownText(label || row);
  }
  function rowDesc(row) {
    const d = row.querySelector(".setting-label p, small, p");
    return d ? d.textContent.replace(/\s+/g, " ").trim() : "";
  }
  function groupOf(row) {
    // Ближайший заголовок выше строки в порядке документа и ближайший h2-раздел
    // над ним («Уведомления ИИ › Что отправлять»).
    let best = "", top = "";
    for (const h of heads) {
      if (!(h.compareDocumentPosition(row) & Node.DOCUMENT_POSITION_FOLLOWING)) break;
      best = h.textContent.replace(/\s+/g, " ").trim();
      if (h.matches("h2")) top = best;
    }
    return [best, top !== best ? top : ""];
  }
  let heads = [];
  function liveItems() {
    const key = currentKey();
    heads = [...document.querySelectorAll(HEADS)];
    const out = [];
    for (const row of document.querySelectorAll(ROWS)) {
      if (row.closest(".rp-palette")) continue;
      if (row.hidden || row.closest("[hidden]:not(.settings-group):not([data-category]):not(.notify-panel)")) continue;
      const t = rowTitle(row);
      if (!t) continue;
      const cat = row.closest(".settings-group")?.id || "";
      const [g, s] = groupOf(row);
      out.push({ k: key, c: cat, g, s, t, d: rowDesc(row), row });
    }
    return out;
  }
  function sections() {
    const list = [];
    for (const p of DATA.pages || []) {
      list.push({ id: p.k, k: p.k, t: p.t, d: p.d, i: p.i });
      for (const s of p.sub || []) list.push({ id: p.k + "/" + s.id, k: p.k, c: s.id, t: s.t, d: p.t, i: p.i, child: true });
    }
    return list;
  }
  function items() {
    const key = currentKey();
    const live = liveItems();
    const seen = new Set(live.map((x) => norm(x.t)));
    // Строки текущей страницы берутся из живого DOM; статические — только
    // как запасной вариант (страница ещё не дорисовала список) и «x»-ссылки.
    const rest = (DATA.items || []).filter((x) => x.k !== key || !live.length || (x.x && !seen.has(norm(x.t))));
    return live.concat(rest);
  }
  function crumbOf(it) {
    const p = pageByKey[it.k];
    const parts = [p ? p.t : it.k];
    const sub = p && it.c ? (p.sub || []).find((s) => s.id === it.c) : null;
    if (sub) parts.push(sub.t);
    for (const g of [it.s, it.g]) if (g && g !== (sub && sub.t) && g !== it.t && !parts.includes(g)) parts.push(g);
    return parts;
  }
  // ---------- Прокси живых контролов ----------
  function controlOf(row) {
    if (!row) return null;
    const sw = row.querySelector('[role="switch"]');
    if (sw) return { type: "switch", el: sw };
    const box = row.querySelector('input[type="checkbox"]');
    if (box) return { type: "check", el: box };
    const sel = row.querySelector("select");
    if (sel && !sel.multiple) {
      // Тот же вид, что и на странице: сегменты там, где их нарисовал common.js.
      return { type: sel.closest(".rooted-segment") ? "segment" : "select", el: sel };
    }
    return null;
  }
  function proxyHtml(ctl) {
    if (!ctl) return "";
    if (ctl.type === "switch" || ctl.type === "check") {
      const on = ctl.type === "switch" ? ctl.el.getAttribute("aria-checked") === "true" : ctl.el.checked;
      return '<span class="rp-switch" data-on="' + on + '"' + (ctl.el.disabled ? ' data-disabled="true"' : "") + ' aria-hidden="true"></span>';
    }
    if (ctl.type === "segment") {
      return '<span class="rp-seg" role="radiogroup">' + [...ctl.el.options].filter((o) => !o.disabled).map((o) => '<button type="button" tabindex="-1" role="radio" data-value="' + esc(o.value) + '" aria-checked="' + (o.value === ctl.el.value) + '">' + esc(o.textContent.trim()) + "</button>").join("") + "</span>";
    }
    const o = ctl.el.options[ctl.el.selectedIndex];
    return '<span class="rp-value">' + esc(o ? o.textContent.trim() : "") + icon("chevron") + "</span>";
  }
  function flip(ctl) {
    if (!ctl || ctl.el.disabled) return;
    ctl.el.click();
  }
  function choose(ctl, value) {
    const sel = ctl.el;
    if (sel.disabled || sel.value === value) return;
    sel.value = value;
    sel.dispatchEvent(new Event("input", { bubbles: true }));
    sel.dispatchEvent(new Event("change", { bubbles: true }));
  }
  // ---------- Переход к строке ----------
  function reveal(row) {
    // Строка может лежать в скрытой вкладке/категории: открываем её штатной кнопкой.
    for (let n = row.closest("[hidden]"), guard = 0; n && guard < 4; n = row.closest("[hidden]"), guard++) {
      const trigger = (n.id && document.querySelector('[data-snav="' + n.id + '"], [aria-controls="' + n.id + '"]')) || (n.dataset.category && document.querySelector('.design-navigation [data-category="' + n.dataset.category + '"]'));
      if (!trigger) break;
      trigger.click();
    }
    const details = row.closest("details:not([open])");
    if (details) details.open = true;
    const smooth = !(matchMedia("(prefers-reduced-motion: reduce)").matches || document.documentElement.dataset.motion === "none");
    setTimeout(() => {
      row.scrollIntoView({ block: "center", behavior: smooth ? "smooth" : "auto" });
      row.classList.remove("rp-flash");
      void row.offsetWidth;
      row.classList.add("rp-flash");
      setTimeout(() => row.classList.remove("rp-flash"), 1700);
      const focusable = row.querySelector('[role="switch"], .rooted-select-trigger, input:not([type=hidden]):not(.rooted-select-native), button, a[href], textarea');
      focusable?.focus({ preventScroll: true });
    }, 60);
  }
  function findRow(title, group) {
    const want = norm(title), g = norm(group);
    const all = liveItems();
    const hit = (all.find((x) => norm(x.t) === want && (!g || norm(x.g) === g)) || all.find((x) => norm(x.t) === want))?.row;
    if (hit) return hit;
    // Ссылки на кнопки и заголовки страниц без строк настроек (импорт, модули…).
    const loose = [...document.querySelectorAll(".page-main h2, .page-main h3, .page-main strong, .page-main button, .page-main a, .page-main label, .page-main summary")].filter((n) => !n.closest(".rp-palette") && n.offsetParent !== null);
    const n = loose.find((x) => norm(x.textContent) === want) || loose.find((x) => norm(x.textContent).includes(want));
    return n ? n.closest("section, .panel, .setting-row, header, div") || n : null;
  }
  function urlFor(key) {
    const p = pageByKey[key];
    return p ? p.u : "rooted://" + key;
  }
  function goTo(key, hash) {
    const r = R();
    if (r.native || r.preview) r.send({ cmd: "navigate", url: urlFor(key) + hash });
    else location.href = urlFor(key) + hash;
  }
  // ---------- Палитра ----------
  let root = null, input, list, crumb, back, scope = null, active = 0, rows = [], lastFocus = null;
  function build() {
    root = document.createElement("div");
    root.className = "rp-palette";
    root.hidden = true;
    root.innerHTML =
      '<div class="rp-backdrop" data-close></div>' +
      '<div class="rp-panel" role="dialog" aria-modal="true" aria-label="Поиск по разделам">' +
      '<div class="rp-crumb">' + icon("search") + '<span class="rp-crumb-text"></span></div>' +
      '<div class="rp-search"><input type="search" class="rp-input" autocomplete="off" spellcheck="false" aria-controls="rpList" aria-autocomplete="list"><button type="button" class="rp-back" hidden>' + icon("back") + "<span>Все разделы</span></button></div>" +
      '<div class="rp-list" id="rpList" role="listbox" aria-label="Результаты"></div>' +
      '<div class="rp-foot"><span>Навигация <kbd>↑</kbd><kbd>↓</kbd></span><span>Открыть <kbd>↵</kbd></span><span class="rp-foot-right">Закрыть <kbd>Esc</kbd></span><span><kbd>Ctrl</kbd><kbd>K</kbd></span></div>' +
      "</div>";
    document.body.append(root);
    input = root.querySelector(".rp-input");
    list = root.querySelector(".rp-list");
    crumb = root.querySelector(".rp-crumb-text");
    back = root.querySelector(".rp-back");
    root.addEventListener("pointerdown", (e) => { if (e.target.closest("[data-close]")) close(); });
    back.addEventListener("click", () => { scope = null; input.value = ""; render(); input.focus(); });
    input.addEventListener("input", () => { active = 0; render(); });
    input.addEventListener("keydown", onKey);
    list.addEventListener("click", onClick);
    list.addEventListener("pointermove", (e) => { const n = e.target.closest(".rp-item"); if (n) setActive(+n.dataset.i, false); });
  }
  function open(withScope, query) {
    if (!root) build();
    if (!root.hidden) { input.focus(); input.select(); return; }
    lastFocus = document.activeElement;
    scope = withScope || null;
    input.value = query || "";
    active = 0;
    root.hidden = false;
    document.documentElement.classList.add("rp-open");
    render();
    requestAnimationFrame(() => root.classList.add("is-open"));
    input.focus();
  }
  function close() {
    if (!root || root.hidden) return;
    root.classList.remove("is-open");
    root.hidden = true;
    document.documentElement.classList.remove("rp-open");
    if (lastFocus && lastFocus.isConnected) lastFocus.focus({ preventScroll: true });
  }
  function score(it, terms) {
    const t = norm(it.t), all = norm([it.t, it.d, crumbOf(it).join(" ")].join(" "));
    if (!terms.every((x) => all.includes(x))) return 0;
    const q = terms.join(" ");
    return t === q ? 100 : t.startsWith(q) ? 80 : t.includes(q) ? 60 : terms.every((x) => t.includes(x)) ? 40 : 10;
  }
  function render() {
    const q = norm(input.value), terms = q ? q.split(" ") : [];
    const key = currentKey();
    const all = items();
    let html = "", n = 0;
    rows = [];
    const add = (entry, inner, cls) => {
      rows.push(entry);
      html += '<div class="rp-item' + (cls ? " " + cls : "") + '" role="option" id="rp-' + n + '" data-i="' + n + '">' + inner + "</div>";
      n++;
    };
    const itemRow = (it, withCrumb) => {
      const here = it.row && it.k === key;
      const ctl = here ? controlOf(it.row) : null;
      const sw = ctl && (ctl.type === "switch" || ctl.type === "check");
      const sub = withCrumb ? crumbOf(it).join(" › ") : it.d;
      const tail = ctl && !sw ? proxyHtml(ctl) : here ? "" : '<span class="rp-go">' + (withCrumb ? "" : esc(pageByKey[it.k]?.t || "")) + icon("chevron") + "</span>";
      add({ kind: "item", it, ctl }, (sw ? proxyHtml(ctl) : "") + '<span class="rp-text"><span class="rp-title">' + esc(it.t) + "</span>" + (sub ? '<span class="rp-sub">' + esc(sub) + "</span>" : "") + "</span>" + tail, sw ? "has-switch" : "");
    };
    if (scope) {
      const p = pageByKey[scope.k], sub = scope.c && p ? (p.sub || []).find((s) => s.id === scope.c) : null;
      crumb.innerHTML = '<span>' + esc(p ? p.t : scope.k) + "</span>" + (sub ? icon("chevron") + "<span>" + esc(sub.t) + "</span>" : "");
      input.placeholder = "Поиск в разделе «" + (sub ? sub.t : p ? p.t : "") + "»";
      back.hidden = false;
      const inScope = all.filter((x) => x.k === scope.k && (!scope.c || x.c === scope.c));
      const hits = terms.length ? inScope.map((x) => [x, score(x, terms)]).filter((x) => x[1]).sort((a, b) => b[1] - a[1]).map((x) => x[0]) : inScope;
      if (terms.length) html += '<p class="rp-group">Результаты поиска (' + hits.length + ")</p>";
      let g = null;
      for (const it of hits.slice(0, 200)) {
        if (!terms.length && it.g !== g) { g = it.g; if (g) html += '<p class="rp-group">' + esc(g) + "</p>"; }
        itemRow(it, false);
      }
      if (!inScope.length) html += '<p class="rp-empty">' + (scope.k === key ? "В этом разделе нет настроек — только список." : "Откройте раздел, чтобы управлять им.") + "</p>";
      if (scope.k !== key) add({ kind: "open", s: scope }, '<span class="rp-icon">' + icon("open") + '</span><span class="rp-text"><span class="rp-title">Открыть «' + esc(sub ? sub.t : p ? p.t : "") + '»</span><span class="rp-sub">Переключатели этого раздела станут живыми прямо здесь</span></span>', "is-action");
    } else {
      crumb.innerHTML = "<span>Все разделы</span>";
      input.placeholder = "Поиск настроек, разделов и действий";
      back.hidden = true;
      const secs = sections();
      if (!terms.length) {
        html += '<p class="rp-group">Разделы</p>';
        for (const s of secs) {
          const count = all.filter((x) => x.k === s.k && (!s.c || x.c === s.c)).length;
          add({ kind: "section", s }, (s.child ? "" : '<span class="rp-icon">' + icon(s.i || "settings") + "</span>") + '<span class="rp-text"><span class="rp-title">' + esc(s.t) + "</span>" + (!s.child && s.d ? '<span class="rp-sub">' + esc(s.d) + "</span>" : "") + "</span>" + (count ? '<span class="rp-count">' + count + "</span>" : "") + icon("chevron"), s.child ? "is-child" : "");
        }
      } else {
        const secHits = secs.map((s) => [s, score({ t: s.t, d: s.d, k: s.k }, terms)]).filter((x) => x[1]).sort((a, b) => b[1] - a[1]);
        const hits = all.map((x) => [x, score(x, terms)]).filter((x) => x[1]).sort((a, b) => b[1] - a[1] || (a[0].k === key ? -1 : 0));
        if (secHits.length) {
          html += '<p class="rp-group">Разделы</p>';
          for (const [s] of secHits.slice(0, 6)) add({ kind: "section", s }, '<span class="rp-icon">' + icon(s.i || "settings") + '</span><span class="rp-text"><span class="rp-title">' + esc(s.t) + "</span>" + (s.child ? '<span class="rp-sub">' + esc(s.d) + "</span>" : "") + "</span>" + icon("chevron"));
        }
        html += '<p class="rp-group">Результаты поиска (' + hits.length + ")</p>";
        for (const [it] of hits.slice(0, 80)) itemRow(it, true);
        if (!hits.length && !secHits.length) html += '<p class="rp-empty">Ничего не найдено. Попробуйте другое слово.</p>';
      }
    }
    list.innerHTML = html;
    setActive(Math.min(active, rows.length - 1), true);
  }
  function setActive(i, scroll) {
    active = Math.max(0, i);
    list.querySelectorAll(".rp-item").forEach((n) => n.classList.toggle("is-active", +n.dataset.i === active));
    const cur = list.querySelector('.rp-item[data-i="' + active + '"]');
    if (cur) {
      input.setAttribute("aria-activedescendant", cur.id);
      if (scroll) cur.scrollIntoView({ block: "nearest" });
    }
  }
  function refreshSoon() {
    setTimeout(() => { if (root && !root.hidden) render(); }, 30);
  }
  function activate(entry, how) {
    if (!entry) return;
    if (entry.kind === "section") {
      scope = { k: entry.s.k, c: entry.s.c || "" }; input.value = ""; active = 0; render(); input.focus(); return;
    }
    if (entry.kind === "open") { close(); goTo(entry.s.k, "#rooted-palette=" + encodeURIComponent(entry.s.k + (entry.s.c ? "/" + entry.s.c : ""))); return; }
    if (entry.kind === "item") {
      const it = entry.it, ctl = entry.ctl;
      if (ctl && (ctl.type === "switch" || ctl.type === "check") && how !== "go") { flip(ctl); refreshSoon(); return; }
      if (it.k === currentKey()) { const row = it.row || findRow(it.t, it.g); close(); if (row) reveal(row); return; }
      close();
      goTo(it.k, "#rooted-find=" + encodeURIComponent(it.t) + (it.g ? "&g=" + encodeURIComponent(it.g) : ""));
    }
  }
  function onClick(e) {
    const n = e.target.closest(".rp-item");
    if (!n) return;
    const entry = rows[+n.dataset.i];
    const seg = e.target.closest(".rp-seg button");
    if (seg && entry?.ctl) { choose(entry.ctl, seg.dataset.value); refreshSoon(); return; }
    if (e.target.closest(".rp-text, .rp-go, .rp-value") && entry?.kind === "item") { activate(entry, "go"); return; }
    activate(entry, "click");
  }
  function onKey(e) {
    if (e.key === "ArrowDown" || e.key === "ArrowUp") {
      e.preventDefault();
      if (!rows.length) return;
      setActive((active + (e.key === "ArrowDown" ? 1 : -1) + rows.length) % rows.length, true);
    } else if (e.key === "Enter") {
      e.preventDefault();
      activate(rows[active], e.shiftKey ? "go" : "enter");
    } else if (e.key === "Escape") {
      e.preventDefault();
      if (scope && !input.value) { scope = null; render(); } else close();
    } else if (e.key === "Backspace" && !input.value && scope) {
      e.preventDefault();
      scope = null;
      render();
    } else if ((e.key === "ArrowLeft" || e.key === "ArrowRight") && rows[active]?.ctl?.type === "segment" && !input.value) {
      e.preventDefault();
      const sel = rows[active].ctl.el, opts = [...sel.options].filter((o) => !o.disabled);
      const at = opts.findIndex((o) => o.value === sel.value);
      const next = opts[(at + (e.key === "ArrowRight" ? 1 : -1) + opts.length) % opts.length];
      if (next) { choose(rows[active].ctl, next.value); refreshSoon(); }
    } else if (e.key === "Tab") {
      e.preventDefault();
    }
  }
  addEventListener("keydown", (e) => {
    if ((e.ctrlKey || e.metaKey) && !e.altKey && !e.shiftKey && (e.key === "k" || e.key === "K" || e.key === "л" || e.key === "Л" || e.code === "KeyK")) {
      if (!document.querySelector(".page-main")) return;
      e.preventDefault();
      if (root && !root.hidden) close();
      else open();
    }
  });
  document.addEventListener("click", (e) => {
    const t = e.target.closest?.("[data-palette-open]");
    if (!t) return;
    e.preventDefault();
    open();
  });
  // Переход с другой страницы: открыть раздел палитры или подсветить строку.
  function arrive() {
    const raw = String(location.hash || "").replace(/^#/, "") || String(window.__ROOTED_PREVIEW_HASH__ || "");
    const params = new URLSearchParams(raw);
    const pal = params.get("rooted-palette"), find = params.get("rooted-find");
    if (!pal && !find) return;
    try { if (location.hash) history.replaceState(null, "", location.pathname + location.search); } catch (_) {}
    window.__ROOTED_PREVIEW_HASH__ = "";
    if (pal) {
      const [k, c] = pal.split("/");
      setTimeout(() => open({ k, c: c || "" }), 120);
      return;
    }
    let tries = 0;
    const attempt = () => {
      const row = findRow(find, params.get("g") || "");
      if (row) reveal(row);
      else if (++tries < 25) setTimeout(attempt, 120);
    };
    setTimeout(attempt, 80);
  }
  window.RootedPalette = { open, close, items: () => items().map(({ row, ...x }) => x) };
  if (document.readyState === "loading") addEventListener("DOMContentLoaded", arrive);
  else arrive();
})();
