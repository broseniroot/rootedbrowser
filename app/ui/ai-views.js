// AI-CHAT-STYLES-PLAN §9–10: «Вид ИИ-чата» — own layout per view.
// Logic stays in ai.js: this layer only MOVES the existing controls (same
// nodes, ids and handlers) into a per-view skeleton and moves them back for
// «Базовый». Native geometry per view: src/ai_panel_geometry.h.
(function () {
  "use strict";
  const $ = (id) => document.getElementById(id);
  // Bind only first-party label slots. Do not rebuild the view, move focus,
  // or translate a provider, a live chat title or the user's name.
  const viewText = (key, fallback) => window.RootedI18n?.t("ai.view." + key) ?? fallback;
  const label = (key, fallback) => () => viewText(key, fallback);
  const localeUpdates = [];
  function bind(read, write) {
    if (typeof read !== "function") { write(read); return; }
    const update = () => write(read());
    localeUpdates.push(update);
    update();
  }
  addEventListener("rooted-locale", () => {
    for (const update of localeUpdates) update();
  });
  const MENU = ["newChat", "historyOpen", "chatDataOpen", "agentOptions", "tempChatToggle", "personalizeToggle", "configOpen"];
  // mode must match AIPanelLayoutFor() in src/ai_panel_geometry.h.
  const VIEWS = {
    glass: { mode: "overlay", name: "Аврора" },
    cosmos: { mode: "overlay", name: "Космос" },
    studio: { mode: "overlay", name: "Студия" },
    paper: { mode: "float", name: "Бумага" },
    graphite: { mode: "float", name: "Графит" },
    neon: { mode: "float", name: "Неон" },
    editorial: { mode: "float", name: "Журнал" },
  };
  const ICON = {
    plus: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M10 4v12M4 10h12" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" fill="none"/></svg>',
    edit: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M4 16h3l8.5-8.5-3-3L4 13v3zM11 6l3 3" stroke="currentColor" stroke-width="1.5" fill="none" stroke-linejoin="round"/></svg>',
    search: '<svg viewBox="0 0 20 20" aria-hidden="true"><circle cx="9" cy="9" r="5.2" stroke="currentColor" stroke-width="1.5" fill="none"/><path d="M13 13l3.5 3.5" stroke="currentColor" stroke-width="1.5" stroke-linecap="round"/></svg>',
    more: '<svg viewBox="0 0 20 20" aria-hidden="true"><circle cx="5" cy="10" r="1.4"/><circle cx="10" cy="10" r="1.4"/><circle cx="15" cy="10" r="1.4"/></svg>',
    kebab: '<svg viewBox="0 0 20 20" aria-hidden="true"><circle cx="10" cy="5" r="1.4"/><circle cx="10" cy="10" r="1.4"/><circle cx="10" cy="15" r="1.4"/></svg>',
    close: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M5.5 5.5l9 9M14.5 5.5l-9 9" stroke="currentColor" stroke-width="1.6" stroke-linecap="round"/></svg>',
    back: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M12.5 4.5L7 10l5.5 5.5" stroke="currentColor" stroke-width="1.7" fill="none" stroke-linecap="round" stroke-linejoin="round"/></svg>',
    menu: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M4 6h12M4 10h12M4 14h8" stroke="currentColor" stroke-width="1.6" stroke-linecap="round"/></svg>',
    chev: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M6 8l4 4 4-4" stroke="currentColor" stroke-width="1.6" fill="none" stroke-linecap="round" stroke-linejoin="round"/></svg>',
    chat: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M4 5.5A1.5 1.5 0 015.5 4h9A1.5 1.5 0 0116 5.5v6a1.5 1.5 0 01-1.5 1.5H9l-3.5 3v-3h0A1.5 1.5 0 014 11.5z" stroke="currentColor" stroke-width="1.4" fill="none" stroke-linejoin="round"/></svg>',
    folder: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M3.5 6A1.5 1.5 0 015 4.5h3l1.5 1.5H15A1.5 1.5 0 0116.5 7.5v6A1.5 1.5 0 0115 15H5a1.5 1.5 0 01-1.5-1.5z" stroke="currentColor" stroke-width="1.4" fill="none"/></svg>',
    gear: '<svg viewBox="0 0 20 20" aria-hidden="true"><circle cx="10" cy="10" r="2.6" stroke="currentColor" stroke-width="1.4" fill="none"/><path d="M10 2.8v2M10 15.2v2M2.8 10h2M15.2 10h2M4.9 4.9l1.4 1.4M13.7 13.7l1.4 1.4M4.9 15.1l1.4-1.4M13.7 6.3l1.4-1.4" stroke="currentColor" stroke-width="1.4" stroke-linecap="round"/></svg>',
    spark: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M10 3l1.5 4.5L16 9l-4.5 1.5L10 15l-1.5-4.5L4 9l4.5-1.5z" stroke="currentColor" stroke-width="1.4" stroke-linejoin="round" fill="none"/></svg>',
    plug: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M7 3v4M13 3v4M5.5 7h9v2.5a4.5 4.5 0 01-9 0zM10 14v3" stroke="currentColor" stroke-width="1.4" fill="none" stroke-linecap="round"/></svg>',
    export: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M10 3v9M6.5 6.5L10 3l3.5 3.5M4 12.5V16h12v-3.5" stroke="currentColor" stroke-width="1.5" fill="none" stroke-linecap="round" stroke-linejoin="round"/></svg>',
    shot: '<svg viewBox="0 0 20 20" aria-hidden="true"><rect x="3" y="5" width="14" height="10.5" rx="2" stroke="currentColor" stroke-width="1.4" fill="none"/><circle cx="10" cy="10.2" r="2.6" stroke="currentColor" stroke-width="1.4" fill="none"/></svg>',
    quote: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M5 5v5h4M5 10l-1 4M11 5v5h4M11 10l-1 4" stroke="currentColor" stroke-width="1.5" fill="none" stroke-linecap="round"/></svg>',
    image: '<svg viewBox="0 0 20 20" aria-hidden="true"><rect x="3" y="4" width="14" height="12" rx="2" stroke="currentColor" stroke-width="1.4" fill="none"/><path d="M4 14l4-4 3 3 2-2 3 3" stroke="currentColor" stroke-width="1.4" fill="none" stroke-linejoin="round"/></svg>',
    data: '<svg viewBox="0 0 20 20" aria-hidden="true"><ellipse cx="10" cy="5.5" rx="5.5" ry="2" stroke="currentColor" stroke-width="1.4" fill="none"/><path d="M4.5 5.5v9c0 1.1 2.5 2 5.5 2s5.5-.9 5.5-2v-9M4.5 10c0 1.1 2.5 2 5.5 2s5.5-.9 5.5-2" stroke="currentColor" stroke-width="1.4" fill="none"/></svg>',
    home: '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M4 9l6-5 6 5v6.5a.5.5 0 01-.5.5H12v-4H8v4H4.5a.5.5 0 01-.5-.5z" stroke="currentColor" stroke-width="1.4" fill="none" stroke-linejoin="round"/></svg>',
    temp: '<svg viewBox="0 0 20 20" aria-hidden="true"><circle cx="10" cy="10" r="6" stroke="currentColor" stroke-width="1.5" stroke-dasharray="2.4 2.2" fill="none"/></svg>',
    person: '<svg viewBox="0 0 20 20" aria-hidden="true"><circle cx="10" cy="7" r="3" stroke="currentColor" stroke-width="1.4" fill="none"/><path d="M4.5 16c.8-3 3-4.5 5.5-4.5s4.7 1.5 5.5 4.5" stroke="currentColor" stroke-width="1.4" fill="none" stroke-linecap="round"/></svg>',
    collapse: '<svg viewBox="0 0 20 20" aria-hidden="true"><rect x="3.5" y="4" width="13" height="12" rx="2.2" stroke="currentColor" stroke-width="1.4" fill="none"/><path d="M8 4v12" stroke="currentColor" stroke-width="1.4"/></svg>',
  };

  // ---- moving nodes and putting them back --------------------------------
  const origin = []; // Original elements and label nodes in move order
  const moved = new Set();
  function place(el, slot, attrs, html) {
    if (!el || !slot) return;
    if (!moved.has(el)) {
      const saved = {};
      for (const k of Object.keys(attrs || {})) saved[k] = el.getAttribute(k);
      let original;
      if (html !== undefined) {
        original = document.createElement("span");
        original.append(...el.childNodes);
        stash.append(original);
      }
      origin.push({ el, parent: el.parentNode, next: el.nextSibling, attrs: saved, original });
      moved.add(el);
    }
    for (const [k, v] of Object.entries(attrs || {})) v === null ? el.removeAttribute(k) : el.setAttribute(k, v);
    if (html !== undefined) el.innerHTML = html;
    slot.append(el);
  }
  function restore() {
    for (let i = origin.length - 1; i >= 0; i--) {
      const { el, parent, next, attrs, original } = origin[i];
      if (original) el.replaceChildren(...original.childNodes);
      if (!parent) continue;
      if (next && next.parentNode === parent) parent.insertBefore(el, next);
      else parent.append(el);
      for (const [k, v] of Object.entries(attrs)) v === null ? el.removeAttribute(k) : el.setAttribute(k, v);
    }
    origin.length = 0;
    moved.clear();
  }

  // ---- tiny DOM helpers ---------------------------------------------------
  function h(tag, props, ...kids) {
    const n = document.createElement(tag);
    for (const [k, v] of Object.entries(props || {})) {
      if (v === undefined || v === null || v === false) continue;
      if (k === "class") n.className = v;
      else if (k === "html") n.innerHTML = v;
      else if (k === "text") bind(v, text => { n.textContent = text; });
      else if (k === "aria-label" || k === "title") bind(v, text => n.setAttribute(k, text));
      else if (k.startsWith("on")) n.addEventListener(k.slice(2), v);
      else n.setAttribute(k, v === true ? "" : v);
    }
    for (const kid of kids.flat()) if (kid !== null && kid !== undefined && kid !== false) n.append(kid);
    return n;
  }
  const slot = (name, cls) => h("div", { class: "vw-slot " + (cls || ""), "data-slot": name });
  // Button that triggers an existing control (used where one function appears twice).
  const proxy = (id, label, icon, cls) =>
    h("button", { type: "button", class: "vw-proxy " + (cls || ""), "data-for": id, title: label, "aria-label": label, html: icon ? ICON[icon] : "",
      onclick: (e) => { e.stopPropagation(); const t = $(id); if (t && !t.disabled) t.click(); } },
      cls && cls.includes("icon-only") ? null : h("span", { text: label }));
  // Menu items keep their handlers; outside the base menu they are plain buttons.
  const ITEM = { role: null, tabindex: null };
  const SWITCH = { role: "switch", tabindex: null };
  const ITEMS = {
    newChat: ["plus", label("newChat", "Новый чат")], historyOpen: ["chat", label("list", "Список чатов")], chatDataOpen: ["data", label("memory", "Данные и память")],
    agentOptions: ["gear", label("agent", "Настройки агента")], tempChatToggle: ["temp", label("temporary", "Временный чат")], personalizeToggle: ["person", label("personal", "Персонализация")],
    configOpen: ["plug", label("connections", "Подключения ИИ")], skillsOpen: ["spark", label("skills", "Навыки")],
  };
  // Same button (same handler and id), drawn in the view: icon + label (+ switch).
  function item(id, slotEl, label, iconOnly) {
    const el = $(id);
    if (!el) return;
    const [icon, def] = ITEMS[id] || ["spark", el.textContent.trim()];
    const sw = el.getAttribute("role") === "menuitemcheckbox";
    const text = label || def;
    const ownTitle = !sw && !el.getAttribute("title");
    place(el, slotEl, sw ? SWITCH : { ...ITEM, ...(ownTitle ? {title:null} : {}),
      ...(iconOnly ? {"aria-label":el.getAttribute("aria-label")} : {}) },
      ICON[icon] + (iconOnly ? "" : "<span></span>") + (sw ? '<i class="vw-switch" aria-hidden="true"></i>' : ""));
    const caption = iconOnly ? null : el.querySelector("span");
    bind(text, value => {
      if (caption) caption.textContent = value;
      if (ownTitle) el.title = value;
      if (iconOnly) el.setAttribute("aria-label", value);
    });
    el.classList.add("vw-item");
    listeners.push(() => el.classList.remove("vw-item"));
  }

  // Popover anchored to a button (own small menu for «⋯», profile, settings).
  let pops = [];
  function popover(button, panel) {
    const close = () => { panel.hidden = true; button.setAttribute("aria-expanded", "false"); };
    button.setAttribute("aria-haspopup", "menu");
    button.setAttribute("aria-expanded", "false");
    panel.hidden = true;
    button.addEventListener("click", (e) => { e.stopPropagation(); const open = panel.hidden; pops.forEach((p) => p()); if (open) { panel.hidden = false; button.setAttribute("aria-expanded", "true"); panel.querySelector("button")?.focus({ preventScroll: true }); } });
    panel.addEventListener("click", (e) => { if (e.target.closest("button") && !e.target.closest("[role=switch]")) close(); });
    pops.push(close);
    return panel;
  }
  addEventListener("click", (e) => { if (!e.target.closest(".vw-pop")) pops.forEach((p) => p()); });
  addEventListener("keydown", (e) => { if (e.key === "Escape") pops.forEach((p) => p()); });

  // Keep the original controls (and bound text nodes) alive when the rails
  // move into dialogs. Desktop collapse preferences are not rewritten.
  function studioPanels(root, bar, side, right, collapseBtn) {
    const small = matchMedia("(max-width: 760px)");
    const triggers = h("div", { class: "vw-drawers" });
    const plus = window.RootedUI?.icon?.("plus") || ICON.plus;
    const compactIcon = (button, text) => {
      const original = h("span", { hidden: true });
      const icon = h("span", { class: "vw-inline-plus", html: plus });
      const caption = text ? h("span", { text }) : null;
      return compact => {
        if (compact) {
          original.append(...button.childNodes);
          button.append(original, icon);
          if (caption) button.append(caption);
        } else if (original.parentNode === button) {
          button.replaceChildren(...original.childNodes);
        }
      };
    };
    const attach = compactIcon($("attachMenuToggle"));
    const newChat = compactIcon($("studioNew"), label("new", "Новый"));
    const drawer = (panel, key, title, icon) => {
      const name = label(key, title), home = panel.parentNode, next = panel.nextSibling;
      const dialog = h("dialog", { class: "vw-drawer", "aria-label": name, closedby: "any" });
      const button = h("button", { type: "button", "aria-haspopup": "dialog", html: icon,
        onclick: () => dialog.showModal() }, h("span", { text: name }));
      const close = h("button", { type: "button", class: "vw-drawer-close", html: ICON.close,
        "aria-label": label("dismiss", "Закрыть") });
      triggers.append(button);
      // Chromium can tab from an iframe modal into the outer browser chrome.
      // Keep only the two boundary moves local; never intercept tab shortcuts.
      dialog.addEventListener("keydown", event => {
        if (event.key !== "Tab" || event.ctrlKey || event.metaKey || event.altKey) return;
        const buttons = [...dialog.querySelectorAll("button:enabled")].filter(b => b.tabIndex >= 0 && b.getClientRects().length);
        if (event.target !== (event.shiftKey ? buttons[0] : buttons.at(-1))) return;
        event.preventDefault();
        (event.shiftKey ? buttons.at(-1) : buttons[0]).focus();
      });
      // Close before an action opens its own panel; keep preference toggles in place.
      dialog.addEventListener("click", event => {
        const target = event.target.closest("button");
        if (target && !target.matches('[role="switch"]')) dialog.close();
      }, true);
      return compact => {
        const active = document.activeElement;
        const focus = panel.contains(active) || active === button;
        if (compact) {
          root.append(dialog);
          panel.querySelector(".vw-side-top, header").append(close);
          dialog.append(panel);
          if (focus) button.focus({ preventScroll: true });
        } else if (dialog.isConnected) {
          dialog.close();
          close.remove();
          home.insertBefore(panel, next);
          if (focus) (panel === side ? collapseBtn : $("studioNew")).focus({ preventScroll: true });
          dialog.remove();
        }
      };
    };
    const nav = drawer(side, "menu", "Меню", ICON.menu), chats = drawer(right, "chats", "Диалоги", ICON.chat);
    const sync = () => {
      const compact = small.matches;
      if (compact) bar.querySelector(".vw-bar-r").before(triggers);
      if (!compact) collapseBtn.hidden = false;
      nav(compact);
      if (compact) collapseBtn.hidden = true;
      side.querySelector(".vw-logo").hidden = compact;
      chats(compact);
      attach(compact);
      newChat(compact);
      if (!compact) triggers.remove();
    };
    const dismiss = () => root.querySelector(".vw-drawer[open]")?.close();
    const onVisibility = () => { if (document.hidden) dismiss(); };
    const onPanel = ({detail}) => { if (detail?.type === "panelMotion" && !detail.show) dismiss(); };
    sync();
    small.addEventListener("change", sync);
    document.addEventListener("visibilitychange", onVisibility);
    addEventListener("rooted-native", onPanel);
    listeners.push(() => {
      small.removeEventListener("change", sync);
      document.removeEventListener("visibilitychange", onVisibility);
      removeEventListener("rooted-native", onPanel);
      dismiss();
      attach(false);
      newChat(false);
    });
  }

  // ---- recent dialog cards (Аврора) ---------------------------------------
  function recentCards(target, count) {
    const src = $("studioChats");
    const draw = () => {
      target.replaceChildren();
      for (const b of [...(src?.querySelectorAll(".studio-chat") || [])].slice(0, count)) {
        const title = b.querySelector("span")?.textContent || viewText("chat", "Диалог");
        const meta = b.querySelector("small")?.textContent || "";
        target.append(h("button", { type: "button", class: "vw-recent", onclick: () => b.click() }, h("strong", { text: title }), h("span", { text: meta || viewText("open", "Открыть диалог") })));
      }
      target.closest(".vw-recent-wrap")?.toggleAttribute("hidden", !target.children.length);
    };
    if (src) { const mo = new MutationObserver(draw); mo.observe(src, { childList: true, subtree: true }); observers.push(mo); }
    draw();
  }

  // ---- composer: same form, own rows ---------------------------------------
  function composerRows(spec) {
    const form = $("composer");
    const rows = {};
    for (const name of spec.rows) { rows[name] = h("div", { class: "vw-row vw-row-" + name }); form.append(rows[name]); }
    const put = (row, ids) => { for (const id of ids) { const el = typeof id === "string" ? (id.startsWith(".") ? form.querySelector(id) || document.querySelector(id) : $(id)) : id; place(el, rows[row]); } };
    for (const [row, ids] of Object.entries(spec.place)) put(row, ids);
    // Old containers stay (empty) in the stash.
    for (const sel of [".composer-tools", ".composer-settings", ".composer-bottom", "#composerResize"]) { const el = form.querySelector(sel); if (el) place(el, stash); }
    return rows;
  }
  function modeWrap() { return $("mode")?.closest("label"); }

  // ---- per-view skeletons --------------------------------------------------
  function common(main, opts) {
    // status blocks that belong to the chat column (same order as «Базовый»)
    for (const id of ["subagentTasks", "taskPlan"]) place($(id), main.top);
    place($("conversation"), main.body);
    for (const id of ["activity", "clarification", "messageQueue", "recovery", "composerNotice", "skillsMenu"]) place($(id), main.status);
    place($("composer"), main.composer);
    const form = $("composer");
    // chips row inside the form: context attachments and the active skill
    const chips = h("div", { class: "vw-row vw-row-chips" });
    form.prepend(chips);
    place($("contextAttachments"), chips);
    place($("activeSkill"), chips);
    if (opts?.hero !== false) {
      const w = $("welcome");
      for (const el of [...w.children]) place(el, stash);
    }
  }
  function mainColumn(cls) {
    const top = h("div", { class: "vw-top" }), body = h("div", { class: "vw-body" }), status = h("div", { class: "vw-status" }), composer = h("div", { class: "vw-composer" }), below = h("div", { class: "vw-below" });
    const el = h("main", { class: "vw-main " + (cls || "") }, top, body, status, composer, below);
    return { el, top, body, status, composer, below };
  }
  const brand = (text) => h("div", { class: "vw-brand" }, h("span", { class: "vw-logo", "aria-hidden": "true", html: ICON.spark }), h("strong", { text: text || "ROOTED AI" }));
  const hero = () => $("welcome");

  const BUILD = {
    // R7 Aetheris: pastel glass app over an aura backdrop.
    glass(root) {
      const side = h("aside", { class: "vw-side" });
      const newRow = h("div", { class: "vw-side-new" }); const nav = h("nav", { class: "vw-nav" });
      const folders = h("div", { class: "vw-folders" }, h("header", {}, h("span", { text: label("chats", "Диалоги") }), slot("studioNew", "vw-inline")));
      const list = h("div", { class: "vw-list" });
      folders.append(list);
      const profileBtn = h("button", { type: "button", class: "vw-profile" }, h("span", { class: "vw-avatar", text: initial() }), h("span", { class: "vw-profile-name" }, h("strong", { text: displayName() || label("you", "Вы") }), h("small", { text: label("chatSettings", "Настройки чата") })), h("span", { class: "vw-chev", html: ICON.chev }));
      const profilePop = h("div", { class: "vw-pop vw-pop-up", role: "menu" });
      side.append(brand("ROOTED AI"), newRow, nav, folders, h("div", { class: "vw-profile-wrap" }, profilePop, profileBtn));
      const main = mainColumn();
      const bar = h("header", { class: "vw-bar" }, h("div", { class: "vw-bar-l" }), h("div", { class: "vw-bar-c" }), h("div", { class: "vw-bar-r" }));
      main.el.prepend(bar);
      const app = h("div", { class: "vw-app" }, side, main.el);
      root.append(h("div", { class: "vw-aura", "aria-hidden": "true" }, h("i"), h("i"), h("i")), app);
      common(main);
      item("newChat", newRow);
      item("historyOpen", nav, label("searchChat", "Поиск по чатам")); item("chatDataOpen", nav, label("memory", "Данные и память"));
      item("skillsOpen", nav);
      place($("studioChats"), list); place($("studioNew"), folders.querySelector("[data-slot=studioNew]"));
      for (const id of ["personalizeToggle", "tempChatToggle", "agentOptions", "configOpen"]) item(id, profilePop);
      popover(profileBtn, profilePop);
      const bl = bar.children[0], bc = bar.children[1], br = bar.children[2];
      place($("aiOrb"), bl); place($("tempBadge"), bl); place($("personalBadge"), bl);
      place($("modelChip"), bc); place($("effortChip"), bc);
      place($("closeAI"), br);
      // empty state: orb + greeting, composer in the middle, chips and recent chats below
      const heroBox = h("div", { class: "vw-hero" }, h("div", { class: "vw-orb", "aria-hidden": "true" }, h("i"), h("i"), h("i")));
      hero().append(heroBox); place($("aiGreeting"), heroBox); heroBox.append(h("p", { class: "vw-sub", text: label("help", "Чем помочь сегодня?") }));
      composerRows({ rows: ["input", "tools"], place: { input: ["prompt"], tools: [".attachment-menu-wrap", "voiceRecord", ".context-meter-wrap", modeWrap(), "stopAndSend", "send"] } });
      place($("quickActions"), main.below);
      const recent = h("div", { class: "vw-recent-list" });
      main.below.append(h("section", { class: "vw-recent-wrap" }, h("h3", { text: label("recent", "Недавние диалоги") }), recent));
      recentCards(recent, 3);
    },
    // R1 Zyricon: dark app over the night wallpaper, glowing orb.
    cosmos(root) {
      const side = h("aside", { class: "vw-side" });
      const top = h("div", { class: "vw-side-top" }, brand("ROOTED"));
      const newRow = h("div", { class: "vw-side-new" });
      const feat = h("nav", { class: "vw-nav" }); const ws = h("div", { class: "vw-folders" }, h("header", {}, h("span", { text: label("workspaces", "Рабочие пространства") }), slot("studioNew", "vw-inline")));
      const list = h("div", { class: "vw-list" }); ws.append(list);
      const card = h("div", { class: "vw-side-card" }, h("span", { class: "vw-card-ic", html: ICON.plug }), h("strong", { text: label("models", "Свои модели") }), h("p", { text: label("connectModel", "Подключите провайдера или локальную модель") }));
      side.append(top, newRow, h("p", { class: "vw-label", text: label("features", "Возможности") }), feat, ws, card);
      const main = mainColumn();
      const settingsBtn = h("button", { type: "button", class: "vw-pill", html: ICON.gear });
      settingsBtn.prepend(h("span", { text: label("settings", "Настройки") }));
      const settingsPop = h("div", { class: "vw-pop", role: "menu" });
      const bar = h("header", { class: "vw-bar" }, h("div", { class: "vw-bar-l" }), h("div", { class: "vw-bar-r" }, h("div", { class: "vw-pop-wrap" }, settingsBtn, settingsPop), proxy("exportChat", label("export", "Экспорт"), "export", "vw-pill")));
      main.el.prepend(bar);
      root.append(h("div", { class: "vw-aura", "aria-hidden": "true" }, h("i"), h("i")), h("div", { class: "vw-app" }, side, main.el));
      common(main);
      item("newChat", newRow);
      item("historyOpen", feat, label("chatNav", "Чаты")); item("chatDataOpen", feat, label("archive", "Архив и память")); item("skillsOpen", feat);
      place($("studioChats"), list); place($("studioNew"), ws.querySelector("[data-slot=studioNew]"));
      item("configOpen", card, label("connect", "Подключить"));
      for (const id of ["agentOptions", "tempChatToggle", "personalizeToggle"]) item(id, settingsPop);
      popover(settingsBtn, settingsPop);
      const bl = bar.children[0], br = bar.children[1];
      place($("modelChip"), bl); place($("effortChip"), bl); place($("tempBadge"), bl); place($("personalBadge"), bl);
      place($("aiOrb"), br); place($("closeAI"), br);
      const heroBox = h("div", { class: "vw-hero" }, h("div", { class: "vw-orb", "aria-hidden": "true" }, h("i"), h("i")));
      hero().append(heroBox); place($("aiGreeting"), heroBox);
      const chipsAbove = h("div", { class: "vw-above" }); main.composer.before(chipsAbove); place($("quickActions"), chipsAbove);
      composerRows({ rows: ["input", "tools"], place: { input: ["prompt"], tools: [".attachment-menu-wrap", ".context-meter-wrap", modeWrap(), "voiceRecord", "stopAndSend", "send"] } });
      const tools = h("div", { class: "vw-tools" },
        tool("attachScreenshot", label("pageShot", "Снимок страницы"), label("shotHint", "Сохранить видимую область во вложение"), "shot", label("shot", "Снимок")),
        tool("attachSelection", label("selected", "Выделенный текст"), label("selectedHint", "Добавить выделение со страницы в вопрос"), "quote", label("quote", "Цитата")),
        tool("attachImage", label("image", "Изображение"), label("imageHint", "PNG, JPEG или WebP с компьютера"), "image", label("file", "Файл")));
      main.below.append(tools);
    },
    // R5 Script: three columns as a full content view.
    studio(root) {
      const side = h("aside", { class: "vw-side" });
      // The sidebar button really folds the navigation to icons (remembered).
      const collapseBtn = h("button", { type: "button", class: "vw-collapse", html: ICON.collapse, "aria-expanded": "true" });
      const searchBtn = h("button", { type: "button", class: "vw-search", onclick: () => $("historyOpen")?.click() }, h("span", { html: ICON.search }), h("span", { text: label("search", "Поиск") }), h("kbd", { text: "Ctrl K" }));
      const nav = h("nav", { class: "vw-nav" }, h("button", { type: "button", class: "vw-nav-current", "aria-current": "page", html: ICON.chat }, h("span", { text: label("aiChat", "ИИ-чат") })));
      const nav2 = h("nav", { class: "vw-nav" });
      const user = h("div", { class: "vw-user" }, h("span", { class: "vw-avatar", text: initial() }), h("span", {}, h("strong", { text: displayName() || label("you", "Вы") }), h("small", { text: label("computer", "Этот компьютер") })));
      side.append(h("div", { class: "vw-side-top" }, brand("ROOTED"), collapseBtn), searchBtn, nav, h("p", { class: "vw-label", text: label("settingsHelp", "Настройки и помощь") }), nav2, h("div", { class: "vw-grow" }), user);
      const main = mainColumn();
      const bar = h("header", { class: "vw-bar" }, h("h1", { class: "vw-title", text: label("aiChat", "ИИ-чат") }), h("div", { class: "vw-bar-r" }));
      const right = h("aside", { class: "vw-right" }, h("header", {}, h("strong", {}, h("span", { text: label("chats", "Диалоги") }), " ", h("span", { class: "vw-count" })), slot("studioNew", "vw-inline")), h("div", { class: "vw-list" }));
      const shell = h("div", { class: "vw-app" }, side, h("div", { class: "vw-center" }, bar, h("div", { class: "vw-split" }, main.el, right)));
      root.append(shell);
      const updateFoldLabel = () => {
        const text = shell.classList.contains("vw-collapsed")
          ? viewText("expand", "Развернуть панель")
          : viewText("collapse", "Свернуть панель");
        collapseBtn.title = text; collapseBtn.setAttribute("aria-label", text);
      };
      localeUpdates.push(updateFoldLabel);
      const fold = (on, save) => {
        shell.classList.toggle("vw-collapsed", on);
        collapseBtn.setAttribute("aria-expanded", String(!on));
        updateFoldLabel();
        if (save) try { localStorage.setItem("rooted.ai.studioCollapsed", on ? "1" : "0"); } catch {}
      };
      let folded = false; try { folded = localStorage.getItem("rooted.ai.studioCollapsed") === "1"; } catch {}
      fold(folded, false);
      collapseBtn.addEventListener("click", () => fold(!shell.classList.contains("vw-collapsed"), true));
      studioPanels(root, bar, side, right, collapseBtn);
      common(main);
      item("historyOpen", nav, label("chats", "Диалоги")); item("chatDataOpen", nav, label("memory", "Данные и память")); item("newChat", nav, label("newChat", "Новый чат"));
      item("agentOptions", nav2, label("agent", "Настройки агента")); item("configOpen", nav2, label("connections", "Подключения ИИ")); item("personalizeToggle", nav2); item("tempChatToggle", nav2);
      place($("studioChats"), right.querySelector(".vw-list")); place($("studioNew"), right.querySelector("[data-slot=studioNew]"));
      const count = right.querySelector(".vw-count");
      const updateCount = () => { count.textContent = "(" + ($("studioChats")?.querySelectorAll(".studio-chat").length || 0) + ")"; };
      const mo = new MutationObserver(updateCount); mo.observe($("studioChats"), { childList: true }); observers.push(mo); updateCount();
      const br = bar.querySelector(".vw-bar-r");
      for (const id of ["tempBadge", "personalBadge", "modelChip", "effortChip", "closeAI"]) place($(id), br);
      const heroBox = h("div", { class: "vw-hero" });
      hero().append(heroBox); place($("aiGreeting"), heroBox);
      heroBox.append(h("p", { class: "vw-sub", text: label("task", "Поставьте задачу — ROOTED сделает остальное. Не знаете, с чего начать?") }));
      place($("quickActions"), heroBox);
      const counter = h("span", { class: "vw-counter", "aria-live": "off" });
      composerRows({ rows: ["input", "tools"], place: { input: ["prompt", "send"], tools: [".attachment-menu-wrap", "voiceRecord", ".context-meter-wrap", modeWrap(), "stopAndSend", counter] } });
      item("skillsOpen", root.querySelector("#composer .vw-row-tools"), label("hints", "Подсказки и навыки"));
      root.querySelector("#composer .vw-row-tools").insertBefore($("skillsOpen"), $("voiceRecord").nextSibling);
      const p = $("prompt"); const max = Number(p.getAttribute("maxlength")) || 16000;
      const upd = () => { counter.textContent = (p.value.length).toLocaleString("ru-RU") + " / " + max.toLocaleString("ru-RU"); };
      p.addEventListener("input", upd); listeners.push(() => p.removeEventListener("input", upd)); upd();
      root.append(h("div", { class: "vw-fab" }, slot("orb")));
      place($("aiOrb"), root.querySelector("[data-slot=orb]"));
    },
    // R3 Golo light: floating document card.
    paper(root) { card(root, "paper"); },
    // R6 Golo dark: same card, «Персонализация» as a switch in the bar.
    graphite(root) { card(root, "graphite"); },
    // R12 Ronas IT: tall neon card, gradient bubbles, live drop in voice mode.
    neon(root) {
      const main = mainColumn();
      const morePop = h("div", { class: "vw-pop", role: "menu" });
      const moreBtn = h("button", { type: "button", class: "vw-icon", title: label("more", "Ещё"), "aria-label": label("more", "Ещё"), html: ICON.kebab });
      const bar = h("header", { class: "vw-bar" }, proxy("historyOpen", label("chats", "Диалоги"), "back", "vw-icon icon-only"), h("div", { class: "vw-who" }, slot("orb", "vw-avatar-slot"), h("span", {}, h("strong", { text: "ROOTED AI" }), h("small", { class: "vw-who-sub", text: label("assistant", "Помощник в браузере") }))), h("div", { class: "vw-bar-r" }, h("div", { class: "vw-pop-wrap" }, moreBtn, morePop)));
      main.el.prepend(bar);
      root.append(h("div", { class: "vw-app" }, main.el), h("div", { class: "vw-voice", "aria-hidden": "true" }, h("div", { class: "vw-drop" }, h("i"), h("i"), h("i")), h("p", { text: label("listen", "Говорите — я слушаю") })));
      common(main);
      place($("aiOrb"), bar.querySelector("[data-slot=orb]"));
      for (const id of ["newChat", "chatDataOpen", "agentOptions", "tempChatToggle", "personalizeToggle", "configOpen"]) item(id, morePop);
      place($("closeAI"), bar.querySelector(".vw-bar-r")); popover(moreBtn, morePop);
      place($("tempBadge"), bar.querySelector(".vw-who span")); place($("personalBadge"), bar.querySelector(".vw-who span"));
      const heroBox = h("div", { class: "vw-hero" });
      hero().append(heroBox); place($("aiGreeting"), heroBox);
      heroBox.append(h("p", { class: "vw-big", text: label("create", "Создавайте, исследуйте, вдохновляйтесь") }));
      heroBox.append(h("button", { type: "button", class: "vw-search", onclick: () => $("historyOpen")?.click() }, h("span", { html: ICON.search }), h("span", { text: label("searchChats", "Поиск по диалогам…") })));
      place($("quickActions"), heroBox);
      const hist = h("section", { class: "vw-history" }, h("header", {}, h("strong", { text: label("history", "История") }), proxy("historyOpen", label("all", "Все"), "", "vw-link")), h("div", { class: "vw-list" }));
      heroBox.append(hist); place($("studioChats"), hist.querySelector(".vw-list"));
      composerRows({ rows: ["tools", "input"], place: { tools: [".attachment-menu-wrap", "modelChip", "effortChip", ".context-meter-wrap", modeWrap()], input: ["prompt", "voiceRecord", "stopAndSend", "send"] } });
    },
    // R13 PostGeneric: matte card, serif greeting, glass ribbon.
    editorial(root) {
      const main = mainColumn();
      const morePop = h("div", { class: "vw-pop", role: "menu" });
      const moreBtn = h("button", { type: "button", class: "vw-icon", title: label("more", "Ещё"), "aria-label": label("more", "Ещё"), html: ICON.more });
      const bar = h("header", { class: "vw-bar" }, proxy("historyOpen", label("chats", "Диалоги"), "menu", "vw-icon icon-only"), h("div", { class: "vw-bar-c" }), h("div", { class: "vw-bar-r" }, h("div", { class: "vw-pop-wrap" }, moreBtn, morePop)));
      main.el.prepend(bar);
      root.append(h("div", { class: "vw-app" }, main.el));
      common(main);
      for (const id of ["newChat", "chatDataOpen", "agentOptions", "tempChatToggle", "personalizeToggle", "configOpen"]) item(id, morePop);
      place($("closeAI"), bar.querySelector(".vw-bar-r")); popover(moreBtn, morePop);
      const bc = bar.querySelector(".vw-bar-c"); place($("aiOrb"), bc); place($("tempBadge"), bc); place($("personalBadge"), bc);
      const heroBox = h("div", { class: "vw-hero" }, h("div", { class: "vw-ribbon", "aria-hidden": "true" }, h("i"), h("i"), h("i"), h("i")));
      hero().append(heroBox); place($("aiGreeting"), heroBox);
      heroBox.append(h("p", { class: "vw-ask", text: label("helpShort", "Чем могу помочь?") }));
      place($("quickActions"), heroBox);
      composerRows({ rows: ["input", "tools"], place: { input: ["prompt", "voiceRecord", "stopAndSend", "send"], tools: [".attachment-menu-wrap", "modelChip", "effortChip", ".context-meter-wrap", modeWrap()] } });
    },
  };
  function tool(id, title, text, icon, action) {
    return h("button", { type: "button", class: "vw-tool", onclick: () => $(id)?.click() }, h("span", { class: "vw-tool-ic", html: ICON[icon] }), h("span", { class: "vw-tool-act", text: action }), h("strong", { text: title }), h("small", { text: text }));
  }
  function card(root, kind) {
    const main = mainColumn();
    const morePop = h("div", { class: "vw-pop", role: "menu" });
    const moreBtn = h("button", { type: "button", class: "vw-icon", title: label("more", "Ещё"), "aria-label": label("more", "Ещё"), html: ICON.more });
    const title = h("button", { type: "button", class: "vw-title-btn", onclick: () => $("historyOpen")?.click(), title: label("list", "Список чатов") }, h("span", {}), h("span", { class: "vw-chev", html: ICON.chev }));
    const bar = h("header", { class: "vw-bar" }, h("div", { class: "vw-bar-l" }, title), h("div", { class: "vw-bar-r" }));
    main.el.prepend(bar);
    root.append(h("div", { class: "vw-app" }, main.el));
    common(main);
    const bl = bar.querySelector(".vw-bar-l"), br = bar.querySelector(".vw-bar-r");
    place($("tempBadge"), bl); place($("personalBadge"), bl);
    if (kind === "graphite") item("personalizeToggle", br);
    item("newChat", br, label("newChat", "Новый чат"), true); $("newChat").innerHTML = ICON.edit;
    br.append(h("div", { class: "vw-pop-wrap" }, moreBtn, morePop));
    for (const id of ["historyOpen", "chatDataOpen", "agentOptions", "tempChatToggle", kind === "paper" ? "personalizeToggle" : null, "configOpen"]) if (id) item(id, morePop);
    popover(moreBtn, morePop);
    place($("closeAI"), br);
    // keep the title in sync with the open chat
    const heroBox = h("div", { class: "vw-hero" }, slot("orb", "vw-orb-slot"));
    hero().append(heroBox); place($("aiOrb"), heroBox.querySelector("[data-slot=orb]")); place($("aiGreeting"), heroBox);
    heroBox.append(h("p", { class: "vw-sub", text: label("ask", "Спросите о странице, вкладках или файлах. Ответ — документом, с источниками.") }));
    place($("quickActions"), heroBox);
    // 8.9.10.9: one tools row (the context ring and «Full access» used to sit
    // in their own row under the input and pushed the quick actions out).
    // Voice and send sit at the right of the input, so the tools row has room
    // for the model, effort, context ring and «Full access» in one line.
    composerRows({ rows: ["input", "tools"], place: { input: ["prompt", "voiceRecord", "stopAndSend", "send"], tools: [".attachment-menu-wrap", "modelChip", "effortChip", ".context-meter-wrap", modeWrap()] } });
    main.el.append(h("p", { class: "vw-foot", text: label("disclaimer", "ROOTED AI может ошибаться. Проверяйте важное.") }));
  }

  const displayName = () => String(window.RootedPreferences?.displayName || "").trim();
  const initial = () => (displayName()[0] || "R").toUpperCase();

  let current = "base", root = null, stash = null;
  const observers = [], listeners = [];
  function teardown() {
    localeUpdates.length = 0;
    pops = [];
    observers.splice(0).forEach((o) => o.disconnect());
    listeners.splice(0).forEach((f) => f());
    restore();
    root?.remove(); stash?.remove(); root = stash = null;
    for (const r of document.querySelectorAll("#composer > .vw-row")) r.remove();
    // 8.9.10.9: the view's hero (greeting box, «Чем помочь сегодня?», search
    // tile, history list…) lives inside #welcome, not in root — remove it too,
    // otherwise every view visited before leaves its hero in «Базовый».
    for (const n of document.querySelectorAll("#welcome > .vw-hero")) n.remove();
    document.body.classList.remove("vw-on", "vw-float", "vw-overlay", "vw-empty");
    delete document.body.dataset.vw;
  }
  // A few views use CSS-generated captions. Supply only localized literal
  // strings, scoped to the active view (popovers also live under body).
  function viewCaptions(style) {
    const css = (key, fallback) => {
      const name = "--vw-label-" + key;
      bind(label("css." + key, fallback), text => document.body.style.setProperty(name, JSON.stringify(text)));
      listeners.push(() => document.body.style.removeProperty(name));
    };
    if (style === "studio" || style === "cosmos") {
      css("attach", "Прикрепить");
      css("access", "Доступ");
      const button = $("attachMenuToggle"), original = button.getAttribute("aria-label");
      bind(label("css.attachLabel", "Прикрепить контекст или файл"), text => button.setAttribute("aria-label", text));
      listeners.push(() => original === null ? button.removeAttribute("aria-label") : button.setAttribute("aria-label", original));
      if (style === "studio") css("voice", "Голосовое");
      else css("reply", "Нужен ответ");
    } else if (style === "paper" || style === "graphite") {
      css("choose", "▼  выбрать · Enter — ответить");
      css("open", "▲ ▼  выбрать   ↵  открыть");
    } else if (style === "neon") css("all", " · все");
  }
  function apply(style) {
    style = VIEWS[style] ? style : "base";
    if (style === current && (style === "base" || root)) return;
    // Never rebuild under an open dialog or while the user drags something.
    teardown();
    current = style;
    if (style === "base") return;
    stash = h("div", { id: "vwStash", hidden: true, "aria-hidden": "true" });
    root = h("div", { id: "vwRoot", class: "vw vw-" + style });
    document.body.append(stash);
    document.body.prepend(root);
    document.body.classList.add("vw-on", "vw-" + VIEWS[style].mode);
    document.body.dataset.vw = style;
    BUILD[style](root);
    viewCaptions(style);
    contextPlacement();
    // leftovers of the base chrome: header shell, menu button, resize handle, studio columns
    for (const sel of [".ai-head", "#chatResize", "#studioNav", "#studioSide"]) { const el = document.querySelector(sel); if (el && el.parentNode !== stash && !root.contains(el)) place(el, stash); }
    const w = $("welcome");
    const sync = () => document.body.classList.toggle("vw-empty", !w.hidden);
    const mo = new MutationObserver(sync); mo.observe(w, { attributes: true, attributeFilter: ["hidden"] }); observers.push(mo); sync();
    // The card title follows the chat title (history drawer is the source of truth).
    const titleEl = root.querySelector(".vw-title-btn span");
    if (titleEl) {
      const syncTitle = () => { const cur = document.querySelector("#studioChats .studio-chat.current span"); titleEl.textContent = w.hidden ? (cur?.textContent || viewText("chat", "Диалог")) : viewText("newChat", "Новый чат"); };
      localeUpdates.push(syncTitle);
      const mt = new MutationObserver(syncTitle); mt.observe($("studioChats") || document.body, { childList: true, subtree: true, attributes: true, attributeFilter: ["class"] }); mt.observe(w, { attributes: true }); observers.push(mt); syncTitle();
    }
  }
  // Appear animation in the view's own style; native code moves the window.
  // Short on purpose: a long fade over a window that is already shown (overlay)
  // or already moving (card) read as lag.
  function motion(e) {
    const d = e.detail;
    if (!root || d?.type !== "panelMotion" || !d.active) return;
    const dur = Math.max(160, Math.min(420, Number(d.duration) || 300));
    root.style.setProperty("--vw-dur", dur + "ms");
    root.style.setProperty("--vw-out-dur", Math.round(Math.min(220, dur * .55)) + "ms");
    root.classList.remove("vw-in", "vw-out");
    void root.offsetWidth;
    root.classList.add(d.show ? "vw-in" : "vw-out");
  }
  // The context popover opens above its meter and stays inside the chat column.
  function placeContext() {
    const meter = $("contextMeter"), pop = $("contextPopover");
    if (!root || !meter || !pop) return;
    const wrap = meter.parentElement, area = (root.querySelector(".vw-main") || root).getBoundingClientRect(), at = wrap.getBoundingClientRect();
    const width = Math.max(220, Math.min(300, area.width - 24));
    const left = Math.max(area.left + 12, Math.min(at.left, area.right - 12 - width));
    pop.style.setProperty("--vw-cp-w", width + "px");
    pop.style.setProperty("--vw-cp-x", Math.round(left - at.left) + "px");
  }
  function contextPlacement() {
    const wrap = $("contextMeter")?.parentElement;
    if (!wrap) return;
    for (const type of ["pointerenter", "focusin", "click"]) wrap.addEventListener(type, placeContext, true);
    listeners.push(() => {
      for (const type of ["pointerenter", "focusin", "click"]) wrap.removeEventListener(type, placeContext, true);
      $("contextPopover")?.style.removeProperty("--vw-cp-w"); $("contextPopover")?.style.removeProperty("--vw-cp-x");
    });
  }
  // Base menu labels start with a text glyph («▣ Снимок»); wrap it so a view can
  // replace it with its own icon. Harmless for «Базовый»: the span looks the same.
  function wrapGlyphs() {
    for (const b of document.querySelectorAll("#attachMenu button")) {
      const t = b.firstChild;
      if (t?.nodeType !== 3) continue;
      const m = /^(\S)\s+/.exec(t.data);
      if (!m || /[\p{L}\p{N}]/u.test(m[1])) continue;
      const g = document.createElement("span");
      g.className = "vw-glyph"; g.setAttribute("aria-hidden", "true"); g.textContent = m[0];
      t.data = t.data.slice(m[0].length);
      b.insertBefore(g, t);
    }
  }
  function start() {
    wrapGlyphs();
    apply(document.documentElement.dataset.aiStyle || "base");
    addEventListener("rooted-preferences", (e) => apply(e.detail?.aiChatStyle || document.documentElement.dataset.aiStyle));
    addEventListener("rooted-native", motion);
  }
  window.RootedAiViews = { apply, views: VIEWS, current: () => current };
  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", start); else start();
})();
