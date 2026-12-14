// rooted-browse-v1
// Loaded only into the bundled --browse pages and their shared ranking worker.
// The web client never receives assets, DOM hooks or a native bridge.
(() => {
  "use strict";
  const core = globalThis.RootedOmniboxCore;
  // Apply the same capability filter to instant results and worker results.
  // A disabled action must not remain an invisible keyboard choice.
  function blocked(value) {
    const text = String(value || "").trim();
    return /^(?:javascript|data|vbscript|file|about|chrome|devtools):/i.test(text) ||
      /^rooted:/i.test(text) && !/^rooted:\/\/(?:history|bookmarks|newtab|downloads)\/?$/i.test(text) ||
      /^https?:\/\/[^/?#]*@/i.test(text) || text.startsWith("? ") ||
      (!/^https?:\/\//i.test(text) && (/^[\\\/]/.test(text) || text.includes("@")));
  }
  if (core) {
    globalThis.RootedOmniboxCore = Object.freeze({
      ...core,
      suggest(options) {
        if (blocked(options.query)) return [];
        return core.suggest(options).filter(row => row.kind !== "ai" &&
          (row.kind !== "url" || core.destination(row.text).kind !== "external"));
      }
    });
  }
  if (typeof document === "undefined" || document.documentElement.dataset.rootedBrowse !== "1") return;
  const R = window.RootedUI;
  const ru = document.documentElement.lang === "ru-RU";
  const tr = (en, russian) => ru ? russian : en;
  const byId = id => document.getElementById(id);
  const input = byId("omnibox");
  const warn = tr("Use a web address or a search phrase", "Введите адрес сайта или поисковый запрос");
  if (document.body.dataset.page === "menu") {
    const list = document.querySelector(".menu-items");
    const actions = [...list.querySelectorAll(".menu-item[data-act]")];
    const close = byId("menuClose");
    list.setAttribute("role", "menu");
    close.setAttribute("aria-keyshortcuts", "Escape");
    for (const item of actions) item.setAttribute("role", "menuitem");
    const enabled = () => actions.filter(item => !item.disabled);
    addEventListener("rooted-native", ({detail}) => {
      if (detail?.type !== "panelMotion" || !detail.show) return;
      for (const item of actions) {
        const id = item.dataset.act;
        const windowAction = id === "newwindow" || id === "newprivate";
        item.disabled = !(windowAction || detail.canCreate ||
                          (id === "downloads" && detail.downloadsOpen));
        if (id === "newwindow" && detail.privateWindow)
          item.querySelector("span:not([data-icon])").textContent =
            tr("Another private window", "Ещё одно приватное окно");
      }
      // Arrow keys, Enter, Escape and click dispatch stay in Windows pages.js.
      list.scrollTop = 0;
      (enabled()[0] || close).focus();
    });
    addEventListener("keydown", event => {
      const items = enabled();
      if (event.key === "Home" || event.key === "End") {
        event.preventDefault();
        (items[event.key === "Home" ? 0 : items.length - 1] || close).focus();
      } else if (event.key === "Tab") {
        event.preventDefault();
        const sequence = [close, ...items];
        const i = sequence.indexOf(document.activeElement);
        sequence[(i + (event.shiftKey ? -1 : 1) + sequence.length) % sequence.length].focus();
      }
    }, true);
    return;
  }
  if (!input) {
    // The shared start-page form already submits raw user input to ROOTED.
    // Route only the supported internal links; never navigate this view to a site.
    for (const a of document.querySelectorAll(".native-link")) {
      const url = a.getAttribute("href");
      if (!["rooted://history", "rooted://bookmarks", "rooted://downloads"].includes(url)) continue;
      a.addEventListener("click", event => {
        event.preventDefault();
        R.send({cmd: "navigate", url});
      });
    }
    if (["data", "downloads"].includes(document.body.dataset.page)) {
      addEventListener("keydown", event => {
        if (event.ctrlKey && event.key.toLowerCase() === "k") event.stopImmediatePropagation();
      }, true);
    }
    return;
  }
  const add = byId("newtab"), controls = byId("wincontrols");
  const limit = Number(document.documentElement.dataset.rootedTabLimit);
  // The native host selects this exact document and its request contexts.
  // The query only drives the Windows strip's private badge, never privileges.
  const isPrivate = location.search === "?private=1";
  const session = document.createElement("span");
  session.id = "browse-session";
  if (isPrivate) {
    session.textContent = tr("In memory · not anonymous", "В памяти · не анонимно");
    session.title = tr(
      "Private history, bookmarks and cookies are separate and disappear when this window closes. Sites and networks can still see your activity.",
      "История, закладки и cookies изолированы и удаляются при закрытии этого окна. Сайты и сеть по-прежнему видят ваши действия.");
    addEventListener("DOMContentLoaded", () => {
      const badge = byId("private-badge");
      if (badge) badge.title = session.title;
    }, {once:true});
  } else {
    session.textContent = tr("Session only", "До закрытия");
    session.title = tr("History and bookmarks are kept until the last window closes.",
                       "История и закладки хранятся до закрытия последнего окна.");
  }
  const menu = byId("menubtn");
  controls.insertBefore(session, menu);
  menu.setAttribute("aria-haspopup", "menu");
  menu.setAttribute("aria-expanded", "false");
  menu.setAttribute("aria-keyshortcuts", "F10");
  addEventListener("rooted-native", ({detail}) => {
    if (detail?.type !== "menuState") return;
    menu.setAttribute("aria-expanded", String(!!detail.show));
    if (detail.focus && !detail.show) menu.focus({preventScroll:true});
  });
  addEventListener("pointerdown", event => {
    if (menu.getAttribute("aria-expanded") === "true" && !menu.contains(event.target))
      R.send({cmd:"menuClose"});
  }, true);
  const engine = document.createElement("select");
  engine.id = "browse-engine";
  engine.dataset.rootedSelect = "off"; // native menu can extend beyond the CEF strip
  engine.title = tr("Search engine", "Поисковая система");
  engine.setAttribute("aria-label", engine.title);
  for (const [key, [name]] of Object.entries(core.engines)) engine.add(new Option(name, key));
  byId("url-wrap").before(engine);
  const downloads = byId("downloadsbtn");
  const downloadsLabel = tr("Downloads (Ctrl+J)", "Загрузки (Ctrl+J)");
  downloads.title = downloadsLabel;
  downloads.setAttribute("aria-label", downloadsLabel);
  const status = document.createElement("span");
  status.id = "browse-status";
  status.setAttribute("role", "status");
  byId("toolbar").append(status);
  let selected = "ddg";
  async function loadEngine() {
    try {
      const settings = await R.json({cmd:"settingsData"});
      if (Object.hasOwn(core.engines, settings.search)) selected = engine.value = settings.search;
      if (!isPrivate && settings.localProfile === true) {
        session.textContent = tr("Local profile", "Локальный профиль");
        session.title = tr("Settings, history and bookmarks are saved locally on normal exit.",
                           "Настройки, история и закладки сохраняются на диске при штатном выходе.");
      }
    } catch (_) { engine.value = selected; }
  }
  engine.addEventListener("change", async () => {
    engine.disabled = true;
    try {
      await R.json({cmd:"setSetting", k:"search", v:engine.value});
      selected = engine.value;
    } catch (_) { engine.value = selected; }
    finally { engine.disabled = false; }
  });
  loadEngine();
  add.disabled = true;
  input.maxLength = 8192;
  input.addEventListener("keydown", event => {
    if (event.key === "Enter" && !event.isComposing &&
        (blocked(input.value) || core.destination(input.value).kind === "external")) {
      event.preventDefault();
      event.stopImmediatePropagation();
      status.textContent = warn;
      status.title = warn;
      input.select();
    }
  }, true);
  addEventListener("rooted-native", ({detail}) => {
    if (["download", "downloadSummary"].includes(detail?.type) && Number.isInteger(detail.active)) {
      if (detail.active) downloads.dataset.transfers = String(detail.active);
      else delete downloads.dataset.transfers;
      downloads.title = downloadsLabel + (detail.active ?
        tr(" · Active: ", " · Активно: ") + detail.active : "");
      downloads.setAttribute("aria-label", downloads.title);
      if (detail.state === "interrupted" && detail.reason === "access") {
        status.textContent = tr("Choose a new file in Home", "Укажите новое имя в домашней папке");
        status.title = status.textContent;
      }
      return;
    }
    if (detail?.type === "windowFailed") {
      status.textContent = tr("Could not open window", "Не удалось открыть окно");
      status.title = status.textContent;
      return;
    }
    if (detail?.type === "settingsChanged") loadEngine();
    if (detail?.type !== "tabs") return;
    const tab = detail.tabs.find(t => t.id === detail.active);
    add.disabled = detail.tabs.length >= limit || !detail.canCreate;
    document.documentElement.toggleAttribute("data-hide-lock", !tab?.secure);
    document.documentElement.toggleAttribute("data-not-web", !/^https?:/.test(tab?.url || ""));
    status.textContent = tab?.failed ? tr("Could not load", "Ошибка загрузки") : "";
    status.title = status.textContent;
    const reload = byId("reload");
    const stopping = !!tab?.loading;
    if (reload.dataset.stopping !== String(stopping)) {
      if (!reload.dataset.originalTitle) reload.dataset.originalTitle = reload.title;
      reload.dataset.stopping = String(stopping);
      R.buttonIcon(reload, stopping ? "close" : "reload");
      reload.title = stopping ? tr("Stop (Esc)", "Остановить (Esc)") : reload.dataset.originalTitle;
      reload.setAttribute("aria-label", reload.title);
    }
  });
  byId("reload").addEventListener("click", event => {
    if (event.currentTarget.dataset.stopping === "true") {
      event.stopImmediatePropagation();
      R.send({cmd:"stop"});
    }
  }, true);
  // The generated strip owns pointer capture, keyboard activation, middle
  // click, right-click targeting and drag animation. CEF owns window chrome.
  for (const type of ["mousedown", "dblclick"]) addEventListener(type, event => {
    if (!event.target.closest(".tab,button,select,input")) event.stopPropagation();
  }, true);
  addEventListener("keydown", event => {
    if (event.key === "F12" || (event.ctrlKey && event.key.toLowerCase() === "t" && add.disabled)) {
      event.preventDefault();
      event.stopPropagation();
    }
  }, true);
})();
