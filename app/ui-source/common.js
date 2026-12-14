(() => {
  "use strict";
  const preview = typeof window.__ROOTED_PREVIEW_RPC__ === "function";
  const native = !preview && typeof window.cefQuery === "function";
  const KEY = "rooted.newtab.v2",
    CHANNEL = "rooted-appearance-v1";
  const THEMES = ["dark", "light", "system"],
    ACCENTS = ["mint", "ice", "sand", "lilac"];
  const media = matchMedia("(prefers-color-scheme: dark)");
  // 8.9.10.16: off-screen confirm (?osr=1) gets html[data-osr] before first paint.
  try {
    if (new URLSearchParams(location.search).get("osr") === "1" && /\/confirm\.html$/.test(location.pathname)) document.documentElement.dataset.osr = "1";
  } catch (_) {}
  function readStored() {
    // Native design.json owns appearance; per-origin web caches may be years old.
    if (native) return {};
    try {
      const legacy = JSON.parse(localStorage.getItem(KEY) || "{}");
      const design = JSON.parse(localStorage.getItem("rooted.design.cache.v1") || "null");
      const v = design?.appearance && typeof design.appearance === "object"
        ? { ...legacy, ...design.appearance }
        : legacy;
      return v && typeof v === "object" && !Array.isArray(v) ? v : {};
    } catch (_) {
      return {};
    }
  }
  function valid(v) {
    return {
      theme: THEMES.includes(v?.theme) ? v.theme : "dark",
      accent: ACCENTS.includes(v?.accent) ? v.accent : "mint",
    };
  }
  let appearance = valid(native ? document.documentElement.dataset : readStored()),
    bridge = null,
    bridgeReady = false;
  let appearanceVersion = 0;
  function applyAppearance(value, persist = false) {
    appearanceVersion++;
    appearance = valid(value);
    if (persist && !native) {
      try {
        localStorage.setItem(
          KEY,
          JSON.stringify({ ...readStored(), ...appearance }),
        );
      } catch (_) {}
    }
    document.documentElement.dataset.theme =
      appearance.theme === "system"
        ? media.matches
          ? "dark"
          : "light"
        : appearance.theme;
    document.documentElement.dataset.accent = appearance.accent;
    dispatchEvent(
      new CustomEvent("rooted-appearance", { detail: { ...appearance } }),
    );
    return { ...appearance };
  }
  function postBridge(type, value) {
    if (bridge && bridgeReady) {
      try {
        bridge.contentWindow.postMessage(
          { channel: CHANNEL, type, value },
          "rooted://app",
        );
      } catch (_) {
        bridgeReady = false;
      }
    }
  }
  function setAppearance(value) {
    const next = { ...appearance, ...value };
    if (!THEMES.includes(next.theme) || !ACCENTS.includes(next.accent))
      return false;
    applyAppearance({ theme: next.theme, accent: next.accent }, true);
    const design = window.RootedDesign;
    if (preview) send({ cmd: "__appearance", value: { ...appearance } });
    else if (native && !design) send({ cmd: "appearanceSet", ...appearance });
    else if (!native && !design) postBridge("set", { ...appearance });
    // In v1 design.json is canonical; native RootedDesignSave also updates the
    // legacy theme/accent settings, so this path deliberately avoids two writes.
    if (design) queueMicrotask(() => design.setAppearance(appearance));
    return true;
  }
  function trusted(origin) {
    try {
      const u = new URL(origin);
      return (
        u.protocol === "rooted:" &&
        ["app", "settings", "design", "history", "bookmarks", "downloads", "shields", "import", "hotkeys", "passwords"].includes(
          u.hostname,
        )
      );
    } catch (_) {
      return false;
    }
  }
  const bridgeMode =
    location.protocol === "rooted:" &&
    location.hostname === "app" &&
    new URLSearchParams(location.search).get("appearance-bridge") === "1" &&
    parent !== window;
  if (bridgeMode) {
    window.__ROOTED_APPEARANCE_BRIDGE__ = true;
    document.documentElement.style.display = "none";
    let parentOrigin = null;
    const reply = () => {
      if (parentOrigin) {
        try {
          parent.postMessage(
            {
              channel: CHANNEL,
              type: "appearance",
              value: valid(readStored()),
            },
            parentOrigin,
          );
        } catch (_) {}
      }
    };
    addEventListener("message", (e) => {
      if (
        e.source !== parent ||
        !trusted(e.origin) ||
        e.data?.channel !== CHANNEL ||
        !["get", "set"].includes(e.data.type)
      )
        return;
      parentOrigin = e.origin;
      if (
        e.data.type === "set" &&
        THEMES.includes(e.data.value?.theme) &&
        ACCENTS.includes(e.data.value?.accent)
      )
        applyAppearance(e.data.value, true);
      reply();
    });
    addEventListener("storage", (e) => {
      if (e.key === KEY) reply();
    });
    parent.postMessage({ channel: CHANNEL, type: "ready" }, "*");
  } else if (
    !native &&
    location.protocol === "rooted:" &&
    location.hostname !== "app" &&
    trusted(location.origin)
  ) {
    addEventListener("DOMContentLoaded", () => {
      bridge = document.createElement("iframe");
      bridge.hidden = true;
      bridge.tabIndex = -1;
      bridge.setAttribute("aria-hidden", "true");
      bridge.src = "rooted://app/newtab.html?appearance-bridge=1";
      bridge.addEventListener("load", () => {
        bridgeReady = true;
        postBridge("get");
      });
      document.body.appendChild(bridge);
    });
    addEventListener("message", (e) => {
      if (
        !bridge ||
        e.source !== bridge.contentWindow ||
        e.origin !== "rooted://app" ||
        e.data?.channel !== CHANNEL
      )
        return;
      if (e.data.type === "ready") {
        bridgeReady = true;
        postBridge("get");
      }
      if (
        e.data.type === "appearance" &&
        THEMES.includes(e.data.value?.theme) &&
        ACCENTS.includes(e.data.value?.accent)
      )
        applyAppearance(e.data.value, true);
    });
  }
  addEventListener("storage", (e) => {
    if (!native && e.key === KEY) applyAppearance(valid(readStored()));
  });
  media.addEventListener("change", () => applyAppearance(appearance));
  applyAppearance(appearance);
  const paths = {
    settings:
      '<path d="m9.6 3-.7 2.2-2 .9-2.1-.5-1.7 3 1.5 1.7-.2 2.2-1.5 1.6 1.7 3 2.2-.5 1.9 1 .8 2.4h3.4l.8-2.4 1.9-1 2.2.5 1.7-3-1.5-1.6-.2-2.2 1.5-1.7-1.7-3-2.1.5-2-.9L13.8 3Z"/><circle cx="11.7" cy="11.8" r="3"/>',
    palette: '<path d="M12 3a9 9 0 0 0 0 18h1.4a2 2 0 0 0 1.3-3.5c-.6-.5-.2-1.5.6-1.5H18a3 3 0 0 0 3-3c0-5.5-4-10-9-10Z"/><circle cx="7.5" cy="11" r="1"/><circle cx="9.5" cy="7" r="1"/><circle cx="14" cy="6.5" r="1"/><circle cx="17" cy="10" r="1"/>',
    history: '<path d="M3 5v5h5M3.5 10a8 8 0 1 1 1 7M12 7v5l3 2"/>',
    // r8 hotfix 7: «восстановить сессию» — стопка окон/вкладок, а не круговая стрелка.
    "session-tabs": '<rect x="7" y="8" width="14" height="11" rx="2.2"/><path d="M7 12h14M4 15.5V7a2.5 2.5 0 0 1 2.5-2.5H17"/>',
    bookmark: '<path d="M6 3h12v18l-6-4-6 4Z"/>',
    star: '<path d="m12 3 2.8 5.7 6.3.9-4.5 4.4 1 6.2-5.6-3-5.6 3 1-6.2L3 9.6l6.2-.9Z"/>',
    downloads: '<path d="M12 3v12m-4-4 4 4 4-4M4 15v6h16v-6"/>',
    search: '<circle cx="10.5" cy="10.5" r="6.5"/><path d="m16 16 5 5"/>',
    trash: '<path d="M4 6h16M9 6V3h6v3M6 6l1 15h10l1-15M10 10v7m4-7v7"/>',
    plus: '<path d="M12 5v14M5 12h14"/>',
    close: '<path d="m6 6 12 12M6 18 18 6"/>',
    chevron: '<path d="m9 5 7 7-7 7"/>',
    check: '<path d="m5 12 4 4 10-10"/>',
    file: '<path d="M5 3h9l5 5v13H5Z M14 3v6h5M8 13h8m-8 4h6"/>',
    image:
      '<rect x="3" y="3" width="18" height="18" rx="2"/><circle cx="8" cy="8" r="1.5"/><path d="m3 17 5-5 4 4 4-6 5 7"/>',
    code: '<path d="m8 6-6 6 6 6m8-12 6 6-6 6m-3-16-2 20"/>',
    archive:
      '<rect x="4" y="3" width="16" height="18" rx="2"/><path d="M10 3v9h4v4h-4v-4m2-6h2m-4 3h2"/>',
    open: '<path d="M14 3h7v7m0-7L10 14M10 5H4v15h15v-6"/>',
    menu: '<path d="M4 6h16M4 12h16M4 18h16"/>',
    minimize: '<path d="M5 12h14"/>',
    maximize: '<rect x="5" y="5" width="14" height="14" rx="1"/>',
    restore:
      '<path d="M8 8V4h12v12h-4"/><rect x="4" y="8" width="12" height="12" rx="1"/>',
    back: '<path d="m11 5-7 7 7 7M4 12h17"/>',
    forward: '<path d="m13 5 7 7-7 7M20 12H3"/>',
    lock: '<rect x="5" y="10" width="14" height="11" rx="2"/><path d="M8 10V7a4 4 0 0 1 8 0v3M12 14v3"/>',
    reload: '<path d="M20 4v6h-6M20 10a8 8 0 1 0 .4 6"/>',
    window:
      '<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M3 9h18"/>',
    warning: '<path d="m12 3 10 18H2Z M12 9v5m0 3v.1"/>',
    globe:
      '<circle cx="12" cy="12" r="9"/><ellipse cx="12" cy="12" rx="4" ry="9"/><path d="M3 12h18"/>',
    shield:
      '<path d="M12 3 4.5 6v6.2c0 4.3 3.1 7.7 7.5 8.8 4.4-1.1 7.5-4.5 7.5-8.8V6Z"/><path d="m9 12 2.2 2.2L15.5 10"/>',
    automation:
      '<path d="M4 5h16v11H4Z M8 20h8M12 16v4M7 9l2 2-2 2m4 0h5"/>',
    modules:
      '<path d="M4 4h7v7H4Zm9 0h7v7h-7ZM4 13h7v7H4Zm9 0h7v7h-7Z"/>',
    // Tab icons of rooted:// pages (app.js systemPageIcon).
    keyboard:
      '<rect x="2.5" y="6" width="19" height="12" rx="2"/><path d="M6 10h.01M9.5 10h.01M13 10h.01M16.5 10h.01M6 14h.01M18 14h.01M9 14h6"/>',
    key: '<circle cx="8" cy="15" r="4"/><path d="m11 12 9-9m-4 4 3 3m-6 0 2 2"/>',
    import: '<path d="M14 4h4a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2h-4"/><path d="m9 17 5-5-5-5M14 12H3"/>',
    newtab: '<rect x="3" y="4" width="18" height="16" rx="3"/><path d="M12 9v6M9 12h6"/>',
    sparkle: '<path d="M12 3c.6 4.6 2.4 6.4 7 7-4.6.6-6.4 2.4-7 7-.6-4.6-2.4-6.4-7-7 4.6-.6 6.4-2.4 7-7Z"/><path d="M19 15.5c.2 1.6.9 2.3 2.5 2.5-1.6.2-2.3.9-2.5 2.5-.2-1.6-.9-2.3-2.5-2.5 1.6-.2 2.3-.9 2.5-2.5Z"/>',
  };
  function icon(name) {
    return (
      '<svg class="icon" viewBox="0 0 24 24" aria-hidden="true">' +
      (paths[name] || paths.globe) +
      "</svg>"
    );
  }
  function buttonIcon(el, name) {
    el.innerHTML = icon(name);
    el.dataset.icon = name;
  }
  function hydrate(root = document) {
    root
      .querySelectorAll("[data-icon]")
      .forEach((el) => buttonIcon(el, el.dataset.icon));
  }
  function query(payload, timeout = 6500) {
    return new Promise((resolve, reject) => {
      let done = false;
      const finish = (fn, v) => {
        if (done) return;
        done = true;
        clearTimeout(timer);
        fn(v);
      };
      const timer = setTimeout(
        () =>
          finish(reject, new Error((globalThis.RootedI18n?.t('common.theBrowserDidnTRespondTryAgain') ?? "Браузер не ответил. Попробуйте ещё раз."))),
        timeout,
      );
      try {
        if (preview) {
          Promise.resolve(window.__ROOTED_PREVIEW_RPC__(payload)).then(
            (v) =>
              finish(
                resolve,
                typeof v === "string" ? v : JSON.stringify(v ?? {}),
              ),
            () => finish(reject, new Error((globalThis.RootedI18n?.t('common.couldnTCompleteTheAction') ?? "Не удалось выполнить действие."))),
          );
        } else if (native) {
          window.cefQuery({
            request: JSON.stringify(payload),
            onSuccess: (v) => finish(resolve, v),
            onFailure: (code,message) =>
              finish(
                reject,
                new Error(message || (globalThis.RootedI18n?.t('common.theBrowserCouldnTCompleteTheCommand') ?? "Браузер не выполнил команду. Перезапустите ROOTED, если ошибка повторяется. Код: ")+code+"."),
              ),
          });
        } else
          finish(reject, new Error((globalThis.RootedI18n?.t('common.openThisPageInRooted') ?? "Откройте эту страницу в браузере ROOTED.")));
      } catch (_) {
        finish(reject, new Error((globalThis.RootedI18n?.t('common.couldnTConnectToTheBrowser') ?? "Не удалось связаться с браузером.")));
      }
    });
  }
  async function json(payload, params = {}, options = {}) {
    const request = typeof payload === "string" ? { ...params, cmd: payload } : payload;
    const timeout = Number(options.timeout);
    const raw = await query(request, Number.isFinite(timeout) && timeout > 0 ? timeout : 6500);
    try {
      // Compatibility with older native navigation acknowledgements only.
      // Data-bearing APIs must still reject empty/malformed responses.
      if (raw === "" && ["navigate", "newTab", "activateTab"].includes(request?.cmd)) return {};
      const result = typeof raw === "string" ? JSON.parse(raw) : raw;
      if (!result || typeof result !== "object" || Array.isArray(result))
        throw 0;
      return result;
    } catch (_) {
      throw new Error((globalThis.RootedI18n?.t('common.theBrowserReturnedInvalidData') ?? "Браузер вернул некорректные данные."));
    }
  }
  function send(payload) {
    try {
      if (preview) {
        Promise.resolve(window.__ROOTED_PREVIEW_RPC__(payload)).catch(() =>
          toast((globalThis.RootedI18n?.t('common.couldnTCompleteTheAction') ?? "Не удалось выполнить действие.")),
        );
        return true;
      }
      if (native) {
        window.cefQuery({
          request: JSON.stringify(payload),
          onSuccess: () => {},
          onFailure: () => toast((globalThis.RootedI18n?.t('common.couldnTCompleteTheAction') ?? "Не удалось выполнить действие.")),
        });
        return true;
      }
      toast((globalThis.RootedI18n?.t('common.thisActionIsAvailableInTheRooted') ?? "Это действие доступно в браузере ROOTED."));
    } catch (_) {
      toast((globalThis.RootedI18n?.t('common.couldnTConnectToTheBrowser') ?? "Не удалось связаться с браузером."));
    }
    return false;
  }
  function hostOf(url) {
    try {
      return new URL(url).hostname.replace(/^www\./, "") || url;
    } catch (_) {
      return String(url || "");
    }
  }
  function safeFavicon(url) {
    return (
      typeof url === "string" &&
      (/^(https?:\/\/|rooted:\/\/)/i.test(url) ||
        /^data:image\/(png|jpeg|gif|webp|x-icon|vnd\.microsoft\.icon);base64,/i.test(
          url,
        ))
    );
  }
  function favicon(url, title = "R") {
    const box = document.createElement("span");
    box.className = "favicon";
    const fallback = () => {
      box.textContent = String(title || "R")
        .slice(0, 1)
        .toUpperCase();
    };
    fallback();
    if (safeFavicon(url)) {
      const img = new Image();
      img.alt = "";
      img.referrerPolicy = "no-referrer";
      img.onload = () => {
        box.replaceChildren(img);
      };
      img.onerror = fallback;
      img.src = url;
    }
    return box;
  }
  function open(url) {
    if (
      typeof url !== "string" ||
      !/^(https?:\/\/|rooted:\/\/|file:\/\/|about:)/i.test(url)
    ) {
      toast((globalThis.RootedI18n?.t('common.thisAddressCanTBeOpenedFrom') ?? "Этот адрес нельзя открыть из списка."));
      return;
    }
    if (preview || native) send({ cmd: "navigate", url });
    else window.open(url, "_blank", "noopener,noreferrer");
  }
  function go(section) {
    const nav = document.querySelector(".sidebar .nav-list");
    if (nav) {
      const scroll = Math.round(nav.scrollTop);
      // Same-origin sections share this tab's sessionStorage: the next page
      // restores synchronously (build.py SIDEBAR_SCROLL); native is the backup.
      try { sessionStorage.setItem("rooted.sidebar.scroll", String(scroll)); } catch (_) {}
      if (native) send({ cmd: "sidebarState", scroll });
    }
    const url = ["newtab", "providers"].includes(section)
      ? "rooted://app/" + section + ".html"
      : "rooted://" + section;
    if (preview || native) send({ cmd: "navigate", url });
    else
      location.href =
        section === "newtab"
          ? "newtab.html"
          : ["history", "bookmarks"].includes(section)
            ? "data.html?tab=" + section
            : section + ".html";
  }
  let toastTimer, leavingTimer, leavingRestore = null;
  function toast(text) {
    if (!document.body) return;
    let el = document.getElementById("uiToast");
    if (!el) {
      el = document.createElement("div");
      el.id = "uiToast";
      el.className = "ui-toast";
      el.setAttribute("role", "status");
      document.body.appendChild(el);
    }
    el.textContent = text;
    el.hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => (el.hidden = true), 3800);
  }
  function empty(container, title, text, which = "history", retry) {
    container.replaceChildren();
    const box = document.createElement("div");
    box.className = "empty-state";
    box.innerHTML = icon(which);
    const h = document.createElement("h3"),
      p = document.createElement("p");
    h.textContent = title;
    p.textContent = text;
    box.append(h, p);
    if (retry) {
      const b = document.createElement("button");
      b.type = "button";
      b.className = "button";
      b.textContent = (globalThis.RootedI18n?.t('common.tryAgain') ?? "Попробовать снова");
      b.onclick = retry;
      box.appendChild(b);
    }
    container.appendChild(box);
  }
  function status(container, text, retry) {
    container.replaceChildren();
    container.hidden = !text;
    if (!text) return;
    const p = document.createElement("span");
    p.textContent = text;
    container.appendChild(p);
    if (retry) {
      const b = document.createElement("button");
      b.type = "button";
      b.className = "button";
      b.textContent = (globalThis.RootedI18n?.t('common.retry') ?? "Повторить");
      b.onclick = retry;
      container.appendChild(b);
    }
  }
  let dialogOpen = false;
  function confirm({ title, text, accept = (globalThis.RootedI18n?.t('common.delete') ?? "Удалить"), danger = true }) {
    if (dialogOpen) return Promise.resolve(false);
    dialogOpen = true;
    return new Promise((resolve) => {
      const prior = document.activeElement,
        d = document.createElement("dialog");
      d.className = "ui-dialog";
      const heading = document.createElement("h2"),
        p = document.createElement("p"),
        actions = document.createElement("div"),
        no = document.createElement("button"),
        yes = document.createElement("button");
      heading.id = "uiDialogTitle";
      heading.textContent = title;
      p.id = "uiDialogText";
      p.textContent = text;
      d.setAttribute("aria-labelledby", heading.id);
      d.setAttribute("aria-describedby", p.id);
      actions.className = "dialog-actions";
      no.className = "button";
      yes.className = "button " + (danger ? "danger" : "primary");
      no.type = yes.type = "button";
      no.textContent = (globalThis.RootedI18n?.t('common.cancel') ?? "Отмена");
      yes.textContent = accept;
      no.autofocus = true;
      let done = false;
      const finish = (value) => {
        if (done) return;
        done = true;
        dialogOpen = false;
        d.close();
        d.remove();
        if (prior?.isConnected) prior.focus();
        resolve(value);
      };
      no.onclick = () => finish(false);
      yes.onclick = () => finish(true);
      d.addEventListener("cancel", (e) => {
        e.preventDefault();
        finish(false);
      });
      d.addEventListener("click", (e) => {
        if (e.target !== d) return;
        const r = d.getBoundingClientRect();
        if (
          e.clientX < r.left ||
          e.clientX > r.right ||
          e.clientY < r.top ||
          e.clientY > r.bottom
        )
          finish(false);
      });
      actions.append(no, yes);
      d.append(heading, p, actions);
      document.body.appendChild(d);
      d.showModal();
      no.focus();
    });
  }
  function date(ts) {
    const d = new Date(Number(ts) * 1000);
    return Number.isFinite(d.getTime()) ? d : null;
  }
  function time(ts) {
    return (
      date(ts)?.toLocaleTimeString(globalThis.RootedI18n?.locale || "ru-RU", {
        hour: "2-digit",
        minute: "2-digit",
      }) || "—"
    );
  }
  function day(ts) {
    const d = date(ts);
    if (!d) return (globalThis.RootedI18n?.t('common.noDate') ?? "Без даты");
    const now = new Date(),
      a = new Date(now.getFullYear(), now.getMonth(), now.getDate()),
      b = new Date(d.getFullYear(), d.getMonth(), d.getDate()),
      diff = Math.round((a - b) / 86400000);
    return (
      (diff === 0 ? (globalThis.RootedI18n?.t('common.today') ?? "Сегодня · ") : diff === 1 ? (globalThis.RootedI18n?.t('common.yesterday') ?? "Вчера · ") : "") +
      d.toLocaleDateString(globalThis.RootedI18n?.locale || "ru-RU", {
        day: "numeric",
        month: "long",
        ...(d.getFullYear() !== now.getFullYear() ? { year: "numeric" } : {}),
      })
    );
  }
  function stamp(ts) {
    const d = date(ts);
    return d
      ? d.toLocaleDateString(globalThis.RootedI18n?.locale || "ru-RU", { day: "numeric", month: "short" }) +
          " · " +
          time(ts)
      : "—";
  }
  function sectionActive(name) {
    document.querySelectorAll("[data-go]").forEach((a) => {
      if (a.dataset.go === name) a.setAttribute("aria-current", "page");
      else a.removeAttribute("aria-current");
    });
  }
  // BUGS-r8955 §7: one mapping from internal rooted://app/<page>.html URLs to
  // the clean routes users type (rooted://shields, rooted://passwords, ...).
  // Mirrors RootedCanonicalUiUrl() in src/scheme.cc (route -> page).
  const CLEAN_UI_ROUTES = {"settings.html":"settings","design.html":"design","automation.html":"automation","modules.html":"modules","import.html":"import","hotkeys.html":"hotkeys","downloads.html":"downloads","shields.html":"shields","providers.html":"providers","password-manager.html":"passwords","history.html":"history","bookmarks.html":"bookmarks"};
  function cleanUiUrl(url) {
    const text = String(url || "");
    const m = /^rooted:\/\/app\/([a-z0-9-]+\.html)(\?[^#]*)?(#.*)?$/i.exec(text);
    if (!m) return text.replace(/^rooted:\/\/(history|bookmarks|settings|downloads|shields|passwords)\/$/, "rooted://$1");
    const page = m[1].toLowerCase(), query = m[2] || "", hash = m[3] || "";
    if (page === "data.html") {
      const tab = /[?&]tab=(history|bookmarks)\b/.exec(query);
      if (tab) return "rooted://" + tab[1] + hash;
    }
    const route = CLEAN_UI_ROUTES[page];
    return route ? "rooted://" + route + query + hash : text;
  }
  window.RootedUI = {
    cleanUiUrl,
    native,
    preview,
    query,
    json,
    send,
    icon,
    hydrate,
    buttonIcon,
    hostOf,
    safeFavicon,
    favicon,
    open,
    go,
    toast,
    empty,
    status,
    confirm,
    time,
    day,
    stamp,
    setAppearance,
    getAppearance: () => ({ ...appearance }),
    applyAppearance,
    sectionActive,
  };
  addEventListener("DOMContentLoaded", () => {
    hydrate();
    const nav = document.querySelector(".sidebar .nav-list");
    if (nav) {
      const page = document.body.dataset.page;
      const section = page === "providers" ? "settings" : page === "data"
        ? window.__ROOTED_PREVIEW_TAB__ || new URLSearchParams(location.search).get("tab") || (location.hostname === "bookmarks" ? "bookmarks" : "history")
        : page;
      sectionActive(section);
      let interacted = false;
      for (const event of ["wheel", "pointerdown", "keydown"]) nav.addEventListener(event, () => { interacted = true; }, { once: true, passive: true });
      const restore = (scroll) => {
        if (interacted) return;
        nav.scrollTop = Math.max(0, Number(scroll) || 0);
        const active = nav.querySelector('[aria-current="page"]');
        if (active) {
          const a = active.getBoundingClientRect(), n = nav.getBoundingClientRect();
          if (a.top < n.top) nav.scrollTop -= n.top - a.top;
          else if (a.bottom > n.bottom) nav.scrollTop += a.bottom - n.bottom;
        }
      };
      // Hotfix 4: narrow page (AI panel open) turns the list into one
      // horizontal chip row. A vertical wheel does not scroll overflow-x in
      // Chromium, so map it to scrollLeft; a mouse drag scrolls the row too
      // (the click is swallowed only after a real drag). The active chip is
      // brought into view.
      const rowMode = () => getComputedStyle(nav).flexDirection === "row" && nav.scrollWidth > nav.clientWidth + 1;
      nav.addEventListener("wheel", (e) => {
        if (!rowMode() || e.ctrlKey) return;
        const delta = Math.abs(e.deltaX) > Math.abs(e.deltaY) ? e.deltaX : e.deltaY;
        if (!delta) return;
        const unit = e.deltaMode === 1 ? 32 : e.deltaMode === 2 ? nav.clientWidth : 1;
        const before = nav.scrollLeft;
        nav.scrollLeft += delta * unit;
        if (nav.scrollLeft !== before) e.preventDefault();
      }, { passive: false });
      let drag = null, dragged = false;
      nav.addEventListener("pointerdown", (e) => {
        if (e.button !== 0 || e.pointerType !== "mouse" || !rowMode()) return;
        drag = { x: e.clientX, left: nav.scrollLeft, id: e.pointerId };
        dragged = false;
      });
      nav.addEventListener("pointermove", (e) => {
        if (!drag || e.pointerId !== drag.id) return;
        const dx = e.clientX - drag.x;
        if (!dragged && Math.abs(dx) < 5) return;
        if (!dragged) { dragged = true; try { nav.setPointerCapture(drag.id); } catch (_) {} }
        nav.scrollLeft = drag.left - dx;
      });
      const endDrag = (e) => { if (drag && e.pointerId === drag.id) { try { nav.releasePointerCapture(drag.id); } catch (_) {} drag = null; } };
      nav.addEventListener("pointerup", endDrag);
      nav.addEventListener("pointercancel", endDrag);
      nav.addEventListener("click", (e) => { if (dragged) { dragged = false; e.preventDefault(); e.stopImmediatePropagation(); } }, true);
      const revealActive = () => {
        if (!rowMode()) return;
        const active = nav.querySelector('[aria-current="page"]');
        if (!active) return;
        const a = active.getBoundingClientRect(), n = nav.getBoundingClientRect();
        if (a.left < n.left + 12) nav.scrollLeft -= n.left + 12 - a.left;
        else if (a.right > n.right - 18) nav.scrollLeft += a.right - (n.right - 18);
      };
      requestAnimationFrame(revealActive);
      // §18: already restored before the first frame — a late async restore
      // would move the list again (the visible jump).
      // sessionStorage is same-tab and synchronous (every section lives on
      // rooted://app), so the list is in place before the first frame; the
      // async native state is only a fallback for a fresh tab.
      let saved = null;
      try { saved = sessionStorage.getItem("rooted.sidebar.scroll"); } catch (_) {}
      if (saved !== null) {
        restore(saved);
        // Late layout (fonts, icons) can clamp the first attempt: settle once more.
        requestAnimationFrame(() => { if (Math.abs(nav.scrollTop - (Number(saved) || 0)) > 1) restore(saved); });
      } else if (native) json({ cmd: "sidebarState" }).then(state => restore(state.scroll)).catch(() => restore(0));
      else restore(0);
    }
    // 8.9.9.9 C2: «Настройки» sub-menu is a real accordion (chevron button or a
    // second click on «Настройки» while on the settings page). The page starts
    // in the previous page's visible state (build.py NAV_SUB_INIT) and animates
    // to the wanted one after the first frame, so View Transition snapshots of
    // the sidebar match and nothing flashes.
    const navSub = document.getElementById("navSettingsSub");
    const navToggle = document.querySelector(".sidebar .nav-toggle");
    const setNavSub = (open, remember) => {
      if (!navSub) return;
      navSub.dataset.collapsed = String(!open);
      navSub.inert = !open;
      navToggle?.setAttribute("aria-expanded", String(open));
      try { sessionStorage.setItem("rooted.nav.settingsShown", open ? "1" : "0"); } catch (_) {}
      if (remember) try { localStorage.setItem("rooted.nav.settingsOpen", open ? "1" : "0"); } catch (_) {}
    };
    const navSubOpen = () => navSub?.dataset.collapsed === "false";
    if (navSub) {
      const want = navSub.dataset.want === undefined ? navSubOpen() : navSub.dataset.want === "true";
      if (want !== navSubOpen()) requestAnimationFrame(() => requestAnimationFrame(() => setNavSub(want, false)));
      else setNavSub(want, false);
      navToggle?.addEventListener("click", (e) => { e.preventDefault(); setNavSub(!navSubOpen(), true); });
      addEventListener("pagehide", () => { try { sessionStorage.setItem("rooted.nav.settingsShown", navSubOpen() ? "1" : "0"); } catch (_) {} });
    }
    document.querySelectorAll("[data-go]").forEach((a) =>
      a.addEventListener("click", (e) => {
        e.preventDefault();
        if (navSub && a.dataset.go === "settings" && a.closest(".nav-list")) {
          if (document.body.dataset.page === "settings") { setNavSub(!navSubOpen(), true); return; }
          // Opening settings from another page: unfold here first (animated),
          // the settings page then arrives already unfolded.
          let pref = null;
          try { pref = localStorage.getItem("rooted.nav.settingsOpen"); } catch (_) {}
          if (pref !== "0" && !navSubOpen()) setNavSub(true, false);
        }
        // r8955: immediate feedback; the page stays on screen (render-blocked
        // next document) until the new section has its first full frame.
        if (a.getAttribute("aria-current") !== "page" && document.querySelector(".page-main")) {
          const previous = document.querySelector('.nav-list [aria-current="page"]')?.dataset.go || "";
          sectionActive(a.dataset.go);
          document.body.classList.add("is-leaving");
          // A navigation that never replaces this page (refused URL, native
          // error) must not leave the wrong section highlighted.
          leavingRestore = () => { clearTimeout(leavingTimer); leavingRestore = null; document.body.classList.remove("is-leaving"); if (previous) sectionActive(previous); };
          clearTimeout(leavingTimer);
          leavingTimer = setTimeout(() => leavingRestore?.(), 1600);
        }
        go(a.dataset.go);
      }),
    );
    // Back/forward cache brings the page back exactly as it was left.
    addEventListener("pageshow", (e) => { if (e.persisted) leavingRestore?.(); });
    if (document.querySelector(".page-main")) {
      // Scroll-to-top pill for long sections.
      const up = document.createElement("button");
      up.type = "button"; up.className = "scroll-top"; up.title = (globalThis.RootedI18n?.t('common.backToTop') ?? "Наверх"); up.setAttribute("aria-label", (globalThis.RootedI18n?.t('common.backToTop') ?? "Наверх")); up.tabIndex = -1;
      up.innerHTML = '<svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M12 19V5M6 11l6-6 6 6"/></svg>';
      up.onclick = () => scrollTo({ top: 0, behavior: matchMedia("(prefers-reduced-motion: reduce)").matches || document.documentElement.dataset.motion === "none" ? "auto" : "smooth" });
      document.body.append(up);
      let ticking = false;
      addEventListener("scroll", () => {
        if (ticking) return; ticking = true;
        requestAnimationFrame(() => { ticking = false; const on = scrollY > 640; if (up.classList.contains("visible") !== on) { up.classList.toggle("visible", on); up.tabIndex = on ? 0 : -1; } });
      }, { passive: true });
      // "/" jumps to the page search, like in most web apps.
      const field = document.querySelector("#settingsSearch, .page-main #q");
      if (field) {
        const hint = document.createElement("kbd"); hint.className = "search-shortcut"; hint.textContent = "/"; hint.setAttribute("aria-hidden", "true");
        field.closest(".search-field")?.append(hint);
        addEventListener("keydown", (e) => {
          if (e.key !== "/" || e.ctrlKey || e.metaKey || e.altKey || e.defaultPrevented) return;
          const t = e.target;
          if (t && (t.isContentEditable || /^(INPUT|TEXTAREA|SELECT)$/.test(t.tagName))) return;
          if (!field.isConnected || field.offsetParent === null) return;
          e.preventDefault(); field.focus(); field.select?.();
        });
      }
    }
    const logo = document.getElementById("aboutLogo");
    if (logo) {
      let revision = 0;
      const refreshLogo = () => {
        if (native) {
          // Use the same generated icon as the window/taskbar, not a stock PNG.
          logo.src = "rooted://app/current-logo.ico?v=" + (++revision);
        } else {
          logo.src = window.__ROOTED_PREVIEW_LOGO__ || "logo-strip.png";
        }
      };
      refreshLogo();
      if (native) {
        addEventListener("rooted-native", (e) => {
          if (["settingsChanged", "download"].includes(e.detail?.type)) refreshLogo();
        });
        addEventListener("pageshow", (e) => { if (e.persisted) refreshLogo(); });
        document.addEventListener("visibilitychange", () => {
          if (document.visibilityState === "visible") refreshLogo();
        });
        // The native time-of-day palette can change while settings stay open.
        setInterval(() => { if (document.visibilityState === "visible") refreshLogo(); }, 60000);
      }
    }
  });
})();

// V4: native-backed user preferences and restartable panel transitions.
(() => {
  const R = window.RootedUI;
  const key = "rooted.preferences.v4";
  // AI-CHAT-STYLES-PLAN: «Вид ИИ-чата» and chat feature switches (storage.cc validates).
  const AI_STYLES = ["base", "glass", "cosmos", "paper", "graphite", "studio", "neon", "editorial"];
  const AI_QUICK = ["summary", "translate", "find", "compare", "look", "explain", "skills"];
  let prefs = { displayName: "", motion: "genie", aiChatStyle: "base", aiMotion: "auto", aiSmoothText: true, aiFollowups: true, aiQuickActions: ["summary", "translate", "find", "compare"], aiVoiceReview: false, aiVoiceModel: "small", aiVoiceLang: "auto" };
  try {
    Object.assign(prefs, JSON.parse(localStorage.getItem(key) || "{}"));
  } catch {}
  // Cached view first, so the panel does not flash «Базовый» before settings load.
  document.documentElement.dataset.aiStyle = AI_STYLES.includes(prefs.aiChatStyle) ? prefs.aiChatStyle : "base";
  let animation;
  function apply(v) {
    prefs = {
      displayName: String(v.displayName || "")
        .replace(/[\u0000-\u001f]/g, "")
        .slice(0, 80),
      // 8.9.10.13: genie | fade | slide | none (old macos / unknown -> genie).
      motion: ["genie", "fade", "slide", "none"].includes(v.motion)
        ? v.motion
        : "genie",
      aiChatStyle: AI_STYLES.includes(v.aiChatStyle) ? v.aiChatStyle : "base",
      aiMotion: ["auto", "curtain", "genie", "slide", "spring", "jelly", "depth", "drift", "fade"].includes(v.aiMotion) ? v.aiMotion : "auto",
      aiSmoothText: !(v.aiSmoothText === "0" || v.aiSmoothText === false),
      aiFollowups: !(v.aiFollowups === "0" || v.aiFollowups === false),
      aiQuickActions: (() => {
        const raw = Array.isArray(v.aiQuickActions) ? v.aiQuickActions : typeof v.aiQuickActions === "string" ? (v.aiQuickActions === "none" ? [] : v.aiQuickActions.split(",")) : ["summary", "translate", "find", "compare"];
        return raw.filter((x, i, a) => AI_QUICK.includes(x) && a.indexOf(x) === i);
      })(),
      aiVoiceReview: v.aiVoiceReview === "1" || v.aiVoiceReview === true,
      aiVoiceModel: v.aiVoiceModel === "base" ? "base" : "small",
      aiVoiceLang: ["ru", "en"].includes(v.aiVoiceLang) ? v.aiVoiceLang : "auto",
    };
    window.RootedPreferences = prefs;
    document.documentElement.dataset.aiStyle = prefs.aiChatStyle;
    try {
      localStorage.setItem(key, JSON.stringify(prefs));
    } catch {}
    document.documentElement.dataset.motion = prefs.motion;
    dispatchEvent(
      new CustomEvent("rooted-preferences", { detail: { ...prefs } }),
    );
  }
  async function refresh() {
    try {
      const v = await R.json({ cmd: "settingsData" });
      apply(v);
      // Do not overwrite scoped Design appearance with a late settings response.
      if (!window.RootedDesign && ["dark","light","system"].includes(v.theme) && ["mint","ice","sand","lilac"].includes(v.accent))
        R.applyAppearance({theme:v.theme,accent:v.accent}, true);
    } catch {}
    return { ...prefs };
  }
  // Page identity wins for sheets and popups: a theme label written before
  // <body> existed must not turn the session sheet into a page animation.
  function motionScope() {
    const page = document.body?.dataset.page || "";
    if (page === "session" || page === "menu" || page === "confirm") return page;
    return document.documentElement.dataset.rootedScope || (document.body?.classList.contains("ai-shell") ? "ai" : page);
  }
  function panelMotionConfig() {
    const scope = motionScope();
    let configured = null;
    if (!["menu", "ai", "session", "downloadsPopup", "shieldsPopup"].includes(scope)) return { mode: "none", duration: 0, easing: "linear", keyframes: "" };
    try { configured = window.RootedDesign?.get?.().scopes?.[scope]?.panelMotion || null; } catch {}
    const picked = configured?.mode && configured.mode !== "inherit" ? configured.mode : prefs.motion;
    const mode = picked === "genie" ? "macos" : picked;  // web fallback frames for the native genie
    const surfaceDefault = scope === "session" ? 360 : scope === "menu" ? 240 : scope.endsWith("Popup") ? 220 : null;
    const defaults = { macos: 980, spring: 900, slide: 720, fade: 620, softScale: 820, drift: 900, elastic: 1050, none: 0, custom: 980 };
    return { mode: mode || "macos", duration: Math.max(0, Math.min(3000, Number(configured?.duration ?? surfaceDefault ?? defaults[mode] ?? 560))), easing: String(configured?.easing || "cubic-bezier(.22,1,.36,1)"), keyframes: String(configured?.keyframes || "") };
  }
  function motionAllowed() {
    if(matchMedia('(prefers-reduced-motion: reduce)').matches||prefs.motion==='none')return false;
    try { const design=window.RootedDesign?.get?.();const config={...design?.motion,...design?.scopes?.[motionScope()]?.motion};if(config.enabled===false||config.reducedMotion==='reduce')return false; } catch {}
    return true;
  }
  let nativeAiSerial = -1, nativeAiDone = false;
  function motion(show, state = null) {
    // r8955: the restore bar is moved by the native window; the page only
    // staggers its contents in (CSS on body.banner-in). On close the window
    // shrinks to its top edge and body.banner-out pins the bar to the bottom,
    // so it slides up under the edge and fades.
    // 8.9.10.6: in the browser the strip is revealed natively (window region
    // from the top edge, shell.cc BeginSessionMotion) — the page stays still.
    if (document.body?.classList.contains("session-banner") && state?.owner === "native") { document.body.classList.remove("banner-in", "banner-out", "closing", "panel-boot-closed"); return Promise.resolve(); }
    if (document.body?.classList.contains("session-banner")) { document.body.classList.toggle("banner-in", !!show); document.body.classList.toggle("banner-out", !show); return Promise.resolve(); }
    const target = document.querySelector(".popup-body") || document.body;
    if (!target) return Promise.resolve();
    if (motionScope() === "ai" && typeof window.cefQuery === "function") {
      target.classList.add("panel-native-motion");
      document.body.classList.remove("closing", "panel-boot-closed");
      // aiReady resynchronizes a late-loading renderer with the current native state.
      if (state?.owner !== "native" || !Number.isInteger(state.serial)) return Promise.resolve();
      if (state.serial < nativeAiSerial || (state.serial === nativeAiSerial && nativeAiDone && state.active)) return Promise.resolve();
      if (state.serial !== nativeAiSerial) nativeAiDone = false;
      nativeAiSerial = state.serial; nativeAiDone = !state.active;
      animation?.cancel?.(); animation = null;
      target.style.willChange = "";
      target.classList.toggle("panel-moving", !!state.active);
      target.classList.toggle("panel-opening", !!state.active && show);
      target.classList.toggle("panel-closing", !!state.active && !show);
      return Promise.resolve();
    }
    if (motionScope() === "menu" && state?.owner === "native") {
      // 8.9.10.5 (owner): the menu window is revealed natively like downloads /
      // shields (shell.cc RootedRevealClip); the page itself stays still.
      animation?.cancel?.(); animation = null;
      target.style.willChange = ""; target.style.animation = "";
      document.body.classList.remove("closing", "panel-boot-closed");
      target.classList.remove("panel-moving", "panel-opening", "panel-closing");
      return Promise.resolve();
    }
    if (motionScope() === "downloadsPopup" || motionScope() === "shieldsPopup") {
      // 8.9.10.3: see common.css body.toolbar-popup-hidden.
      animation?.cancel?.(); animation = null;
      const body = document.body;
      body.classList.remove("closing", "panel-boot-closed");
      // 8.9.10.4: in the browser the native window region owns open/close
      // (panels.cc ToolbarMotion), so the content stays fully painted.
      if (state?.owner === "native") { body.classList.remove("toolbar-popup-hidden"); return Promise.resolve(); }
      if (!show) { body.classList.add("toolbar-popup-hidden"); return Promise.resolve(); }
      body.classList.remove("toolbar-popup-hidden");
      if (!motionAllowed()) return Promise.resolve();
      const parts = [...body.children].filter((n) => n.id !== "rooted-design-background" && !/^(SCRIPT|STYLE|TEMPLATE)$/.test(n.tagName));
      const runs = parts.map((n) => n.animate([{ opacity: 0, transform: "translate3d(0,-6px,0)" }, { opacity: 1, transform: "none" }], { duration: 180, easing: "cubic-bezier(.22,1,.36,1)" }));
      return Promise.all(runs.map((a) => a.finished)).then(() => {}).catch(() => {});
    }
    const markDirection = () => { target.classList.add("panel-moving"); target.classList.toggle("panel-opening", show); target.classList.toggle("panel-closing", !show); };
    const clearDirection = () => { target.classList.remove("panel-moving", "panel-opening", "panel-closing"); };
    if (animation && animation.playState !== "finished" && animation.playState !== "idle" && animation.__rootedShow !== show) {
      markDirection(); animation.__rootedShow = show; animation.reverse(); return animation.finished.then(clearDirection).catch(() => {});
    }
    animation?.cancel?.();
    document.body.classList.remove("closing", "panel-boot-closed"); markDirection();
    const reduced = !motionAllowed();
    const config = panelMotionConfig(), mode = reduced ? "none" : config.mode;
    const currentScope=motionScope();
    let duration = mode === "none" ? 0 : config.duration;
    if(currentScope==="session"&&!config.keyframes){
      // The native sheet window owns the slide, so the web layer only fades
      // its content in. Animating geometry here fought the window motion and
      // left the opaque child rect on screen after the card had gone.
      const fade=mode==="none"?0:(show?220:0);
      target.style.transformOrigin="top center";target.style.willChange=fade?"opacity":"";
      animation=target.animate(show?[{opacity:0},{opacity:1}]:[{opacity:1},{opacity:1}],{duration:fade,easing:"cubic-bezier(.32,.9,.3,1)",fill:"forwards"});
      animation.__rootedShow=show;const sheet=animation;
      sheet.finished.then(()=>{target.style.willChange="";target.style.opacity="";clearDirection();if(animation===sheet)sheet.cancel();}).catch(()=>{});
      return sheet.finished.catch(()=>{});
    }
    target.style.transformOrigin = "100% 0%";
    target.style.willChange = duration ? "transform,opacity,border-radius,clip-path" : "";
    if (mode === "custom" && config.keyframes.trim()) {
      let sheet = document.getElementById("rooted-panel-custom-motion");
      if (!sheet) { sheet = document.createElement("style"); sheet.id = "rooted-panel-custom-motion"; document.head.append(sheet); }
      sheet.textContent = `@keyframes rooted-panel-custom-collapse{${config.keyframes}}`;
      target.style.animation = "none"; void target.offsetWidth;
      target.style.animation = `rooted-panel-custom-collapse ${duration}ms ${config.easing} both ${show ? "reverse" : "normal"}`;
      animation = target.getAnimations().at(-1); if (animation) { animation.__rootedShow = show; return animation.finished.then(() => { if (show) target.style.animation = ""; target.style.willChange = ""; clearDirection(); }).catch(() => {}); }
      return Promise.resolve();
    }
    const open = { offset: 0, opacity: 1, transform: "translate3d(0,0,0) scale(1,1) rotate(0deg) skewY(0deg)", borderRadius: "0px" };
    const aiSurface = document.body?.classList.contains("ai-shell") || document.documentElement.dataset.rootedScope === "ai";
    let frames;
    const surfaceScope=motionScope();
    if((surfaceScope === "menu" || surfaceScope.endsWith("Popup")) && mode === "macos") frames=[{...open,borderRadius:"14px"},{offset:1,opacity:0,transform:"translate3d(0,-8px,0) scale(.97)",borderRadius:"14px"}];
    else if (mode === "fade") frames = [open, { offset: 1, opacity: 0, transform: "translate3d(0,0,0)", borderRadius: "10px" }];
    else if (mode === "slide") frames = [open, { offset: 1, opacity: 0, transform: `translate3d(${aiSurface ? "7%" : "100%"},0,0)`, borderRadius: "18px" }];
    else if (mode === "softScale") frames = [open, { offset: 1, opacity: 0, transform: "translate3d(0,5px,0) scale(.88,.94)", borderRadius: "22px" }];
    else if (mode === "drift") frames = [open, { offset: .55, opacity: .82, transform: "translate3d(4%,-8px,0) scale(.97)", borderRadius: "14px" }, { offset: 1, opacity: 0, transform: "translate3d(9%,-18px,0) scale(.92)", borderRadius: "24px" }];
    else if (mode === "elastic") frames = [open, { offset: .42, opacity: .96, transform: "translate3d(-1.5%,0,0) scale(1.015,.995)", borderRadius: "8px" }, { offset: .68, opacity: .76, transform: "translate3d(3%,0,0) scale(.95,.98)", borderRadius: "16px" }, { offset: 1, opacity: 0, transform: "translate3d(8%,0,0) scale(.86,.95)", borderRadius: "26px" }];
    else if (mode === "spring") frames = aiSurface ? [open, { offset: .58, opacity: .88, transform: "translate3d(2%,-3px,0) scale(.97,.99) skewY(-.45deg)", borderRadius: "12px" }, { offset: 1, opacity: 0, transform: "translate3d(7%,-9px,0) scale(.9,.96) skewY(-1.2deg)", borderRadius: "24px" }] : [open, { offset: .62, opacity: .92, transform: "translate3d(38%,-5px,0) scale(.68,.9) skewY(-1.5deg)", borderRadius: "15px" }, { offset: 1, opacity: 0, transform: "translate3d(98%,-20px,0) scale(.08,.22) skewY(-5deg)", borderRadius: "30px" }];
    else frames = aiSurface ? [open, { offset: .52, opacity: .96, transform: "translate3d(1.5%,-2px,0) scale(.985,.996) skewY(-.3deg)", borderRadius: "10px" }, { offset: .8, opacity: .72, transform: "translate3d(4%,-6px,0) scale(.95,.98) skewY(-.7deg)", borderRadius: "17px" }, { offset: 1, opacity: 0, transform: "translate3d(8%,-12px,0) scale(.9,.96) skewY(-1.4deg)", borderRadius: "26px" }] : [open, { offset: .5, opacity: .97, transform: "translate3d(22%,-3px,0) scale(.78,.94) skewY(-1deg)", borderRadius: "12px" }, { offset: .78, opacity: .76, transform: "translate3d(60%,-12px,0) scale(.42,.7) skewY(-3deg)", borderRadius: "20px" }, { offset: 1, opacity: 0, transform: "translate3d(98%,-26px,0) scale(.055,.15) skewY(-6deg)", borderRadius: "32px" }];
    const keyframes = show ? frames.slice().reverse().map((frame) => ({ ...frame, offset: 1 - frame.offset })) : frames;
    animation = target.animate(keyframes, { duration, easing: config.easing, fill: "forwards" });
    animation.__rootedShow = show;
    const instance = animation;
    instance.finished.then(() => { target.style.willChange = ""; clearDirection(); if (show && animation === instance) instance.cancel(); }).catch(() => {});
    return instance.finished.catch(() => {});
  }
  function sessionShade(show) {
    let shade=document.getElementById("rooted-session-shade");
    if(!shade&&show){shade=document.createElement("div");shade.id="rooted-session-shade";shade.setAttribute("aria-hidden","true");Object.assign(shade.style,{position:"fixed",inset:"0",zIndex:"2147483000",pointerEvents:"none",background:"#000",opacity:"0"});document.body?.append(shade);}
    if(!shade)return;shade.getAnimations().forEach(a=>a.cancel());const a=shade.animate([{opacity:Number(getComputedStyle(shade).opacity)||0},{opacity:show?.22:0}],{duration:motionAllowed()?(show?300:440):0,easing:"cubic-bezier(.2,.8,.2,1)",fill:"forwards"});if(!show)a.finished.then(()=>shade.remove()).catch(()=>{});
  }
  R.sessionShade=sessionShade;
  R.getPreferences = () => ({ ...prefs });
  R.refreshPreferences = refresh;
  R.panelMotion = motion;
  // 8.9.10.5: a view-transition-name on .page-main makes it a backdrop root, so
  // «Размывать фон под панелями» blurred only the sidebar (its own name is on
  // itself) and none of the cards inside the page. The names are now set only
  // while a section-switch transition captures/animates (common.css html.vt-capture).
  addEventListener("pageswap", (e) => { if (e.viewTransition) document.documentElement.classList.add("vt-capture"); });
  addEventListener("pagereveal", (e) => {
    const html = document.documentElement;
    if (!e.viewTransition) { html.classList.remove("vt-capture"); return; }
    html.classList.add("vt-capture");
    e.viewTransition.finished.finally(() => html.classList.remove("vt-capture"));
  });
  addEventListener("pageshow", (e) => { if (e.persisted) document.documentElement.classList.remove("vt-capture"); });
  // 8.9.10.16 (OWNER-REQUESTS 0б): OSR popup diagnostics in osr.log — every
  // press and click on the page, whether requestAnimationFrame still runs after
  // it (no rAF = Chromium gives the page no frames) and disabled targets.
  // 8.9.10.17: R.native / R.send — this block is outside the first IIFE
  // (a bare `native` here threw and killed preferences, panel motion, popupReady).
  if (R.native) addEventListener("DOMContentLoaded", () => {
    const page = document.body?.dataset.page || "";
    if (!["menu", "confirm", "downloadsPopup", "shieldsPopup", "session"].includes(page)) return;
    let budget = 80, shows = 0;
    const what = (t) => {
      const el = t?.closest?.("button,a,[role=button],[data-act],input,select,label") || t;
      if (!el?.tagName) return "?";
      return el.tagName.toLowerCase() + (el.id ? "#" + el.id : "") + (el.dataset?.act ? "[" + el.dataset.act + "]" : "") + (el.disabled ? " (disabled)" : "");
    };
    const log = (line) => { if (budget-- > 0) R.send({ cmd: "osrLog", line: "page " + page + ": " + line + " shows=" + shows }); };
    addEventListener("pointerdown", (e) => {
      const t0 = performance.now(), target = what(e.target);
      let seen = false;
      requestAnimationFrame(() => { seen = true; log("pointerdown " + target + " raf " + Math.round(performance.now() - t0) + "ms"); });
      setTimeout(() => { if (!seen) log("pointerdown " + target + " NO raf in 500ms (page gets no frames)"); }, 500);
    }, true);
    addEventListener("click", (e) => log("click " + what(e.target)), true);
    addEventListener("rooted-osr-shown", () => { shows++; });
  });
  apply(prefs);
  addEventListener("rooted-native", (e) => {
    if (e.detail?.type === "settingsChanged") refresh();
    if (e.detail?.type === "panelMotion") motion(!!e.detail.show, e.detail);
    if (e.detail?.type === "toolbarMotion") {
      const {show,serial}=e.detail;
      motion(!!show,e.detail).then(()=>{if(!show)R.send({cmd:"toolbarMotionDone",serial});});
    }
    if (e.detail?.type === "sessionShade") sessionShade(!!e.detail.show);
  });
  addEventListener("storage", (e) => {
    if (e.key === key) {
      try {
        apply(JSON.parse(e.newValue || "{}"));
      } catch {}
    }
  });
  addEventListener("DOMContentLoaded", async () => {
    await refresh();
    if(["downloadsPopup","shieldsPopup"].includes(document.body?.dataset.page)){
      if(R.native)R.send({cmd:"popupReady",page:document.body.dataset.page});
      else motion(true);
    }
    if (
      document.body.classList.contains("ai-shell") ||
      document.body.classList.contains("menu")
    )
      motion(true);
  });
})();

// V5 — единый кастомный выпадающий список. Нативный <select> остаётся
// источником истины (value, change, форма, чтение из кода страницы), а сверху
// живёт анимированный listbox с теми же клавиатурными сценариями.
(() => {
  // common.js подгружают и вне настоящего DOM (офлайн-тесты, хост модулей).
  // Без HTMLSelectElement обновлять нечего: выходим тихо, иначе исключение
  // обрывает загрузку всего файла и вместе с ним остальных помощников.
  if (typeof HTMLSelectElement !== "function" || typeof document === "undefined") return;
  const registry = new WeakMap();
  const radioOption = new WeakMap();
  const proto = HTMLSelectElement.prototype;
  const valueHook = Object.getOwnPropertyDescriptor(proto, "value");
  const indexHook = Object.getOwnPropertyDescriptor(proto, "selectedIndex");
  if (!valueHook?.set || !indexHook?.set) return;
  let current = null;

  function motionOff() {
    const mode =
      window.RootedPreferences?.motion ||
      document.documentElement.dataset.motion ||
      "macos";
    if (mode === "none") return true;
    try {
      return matchMedia("(prefers-reduced-motion: reduce)").matches;
    } catch {
      return false;
    }
  }
  function span(cls, text) {
    const node = document.createElement("span");
    node.className = cls;
    if (text != null) node.textContent = text;
    return node;
  }
  function textOf(option) {
    return String(option.label || option.textContent || option.value || "").trim();
  }
  function eligible(select) {
    return (
      select instanceof HTMLSelectElement &&
      !select.multiple &&
      select.size <= 1 &&
      !select.hidden &&
      select.dataset.rootedSelect !== "off" &&
      !select.closest("[data-rooted-select='off']")
    );
  }

  // UI v2 (§14): короткий выбор из 2–4 вариантов — сегменты, тема — карточки
  // с мини-превью. Нативный select по-прежнему источник истины (тот же класс
  // rooted-select-native, те же value/selectedIndex/change), меняется только вид.
  function choiceKind(select) {
    if (document.documentElement.dataset.ui !== "v2") return "";
    if (select.dataset.uiChoice) return select.dataset.uiChoice;
    // 8.9.9.9 A1/A2: the same choice system on every service page (settings,
    // Design rows, module settings), not only in settings rows.
    if (!select.closest(".setting-row, .notification-field, .design-row, .module-setting, .settings-module-card, .mcp-form-field, .providers-shell .field, .motion-fields") || select.closest("dialog, .rp-palette")) return "";
    const options = [...select.options];
    if (options.length < 2 || options.length > 6 || select.querySelector("optgroup")) return "";
    const lengths = options.map((o) => textOf(o).length);
    if (options.length > 4 || lengths.some((n) => n > 30) || lengths.reduce((a, b) => a + b, 0) > 44) {
      // 8.9.9.9 A1: 2–6 long labels → vertical choice list (not the old dropdown).
      // 7+ or optgroups stay a dropdown (new popover with search).
      return options.length <= 6 ? "list" : "";
    }
    return "segment";
  }
  function nameSelect(select, target) {
    let name = select.getAttribute("aria-label");
    const owner = select.labels?.[0] || select.closest("label");
    if (!name && owner) {
      // The label can wrap the control. Never use its entire textContent:
      // that would read every option, including user-defined names.
      name = owner.querySelector("strong")?.textContent || [...owner.childNodes]
        .filter(node => node.nodeType === Node.TEXT_NODE ||
          (node.nodeType === Node.ELEMENT_NODE && node.matches("span,b") && !node.contains(select)))
        .map(node => node.textContent).join(" ");
    }
    if (name?.trim()) target.setAttribute("aria-label", name.replace(/\s+/g, " ").trim());
    if (select.title) target.title = select.title;
  }
  function choice(select, kind) {
    const cards = kind === "cards", rows = kind === "list";
    const wrap = span(cards ? "rooted-choice" : rows ? "rooted-list" : "rooted-segment");
    wrap.setAttribute("role", "radiogroup");
    select.replaceWith(wrap);
    wrap.append(select);
    select.classList.add("rooted-select-native");
    select.setAttribute("aria-hidden", "true");
    select.tabIndex = -1;
    const buttons = () => [...wrap.querySelectorAll(":scope > button")];
    function render() {
      nameSelect(select, wrap);
      // Keep the native option identity; labels, values and indexes can change.
      const focused = radioOption.get(document.activeElement);
      let restore;
      buttons().forEach((b) => b.remove());
      for (const option of select.options) {
        if (cards && option.disabled && option.index !== select.selectedIndex) continue;
        const b = document.createElement("button");
        b.type = "button";
        b.setAttribute("role", "radio");
        radioOption.set(b, option);
        if (option === focused) restore = b;
        b.dataset.index = String(option.index);
        b.dataset.value = option.value;
        b.disabled = option.disabled;
        if (cards) {
          const art = span("rooted-choice-art");
          // data-art-prefix: one card set per setting («Вид ИИ-чата» → ai-<id>).
          art.dataset.art = (select.dataset.artPrefix || "") + option.value;
          art.innerHTML = '<i></i><i></i><i></i><i></i>';
          b.append(art, span("rooted-choice-label", textOf(option)));
        } else if (rows) {
          const note = option.dataset.description || option.title || "";
          const copy = span("rooted-list-copy");
          copy.append(span("rooted-list-text", textOf(option)));
          if (note) copy.append(span("rooted-list-note", note));
          b.append(span("rooted-list-radio"), copy);
        } else b.textContent = textOf(option);
        b.addEventListener("click", () => pick(option.index, false));
        wrap.append(b);
      }
      sync();
      if (restore && document.activeElement === document.body && document.hasFocus())
        restore.focus({ preventScroll: true });
    }
    function sync() {
      for (const b of buttons()) {
        const on = Number(b.dataset.index) === select.selectedIndex;
        b.setAttribute("aria-checked", String(on));
        b.tabIndex = on ? 0 : -1;
        b.disabled = !!select.disabled || !!select.options[Number(b.dataset.index)]?.disabled;
      }
      if (!buttons().some((b) => b.tabIndex === 0)) { const first = buttons().find((b) => !b.disabled); if (first) first.tabIndex = 0; }
      wrap.dataset.disabled = String(!!select.disabled);
    }
    function pick(index, focus) {
      const option = select.options[index];
      if (!option || option.disabled || select.disabled) return;
      if (select.selectedIndex !== index) {
        indexHook.set.call(select, index);
        sync();
        select.dispatchEvent(new Event("input", { bubbles: true }));
        select.dispatchEvent(new Event("change", { bubbles: true }));
      }
      if (focus) wrap.querySelector('button[data-index="' + index + '"]')?.focus();
    }
    wrap.addEventListener("keydown", (event) => {
      const keys = { ArrowRight: 1, ArrowDown: 1, ArrowLeft: -1, ArrowUp: -1 };
      if (!(event.key in keys) && event.key !== "Home" && event.key !== "End") return;
      const live = buttons().filter((b) => !b.disabled);
      if (!live.length) return;
      event.preventDefault();
      const at = live.findIndex((b) => b === document.activeElement);
      const next = event.key === "Home" ? live[0] : event.key === "End" ? live[live.length - 1] : live[(Math.max(0, at) + keys[event.key] + live.length) % live.length];
      pick(Number(next.dataset.index), true);
    });
    select.addEventListener("focus", () => wrap.querySelector('button[tabindex="0"]')?.focus({ preventScroll: true }));
    select.addEventListener("change", sync);
    new MutationObserver(render).observe(select, { childList: true, subtree: true, characterData: true, attributes: true, attributeFilter: ["disabled", "label", "selected"] });
    Object.defineProperty(select, "value", { configurable: true, get() { return valueHook.get.call(this); }, set(next) { valueHook.set.call(this, next); sync(); } });
    Object.defineProperty(select, "selectedIndex", { configurable: true, get() { return indexHook.get.call(this); }, set(next) { indexHook.set.call(this, next); sync(); } });
    const instance = { select, wrap, trigger: null, pop: null, open() {}, close() {}, refresh: render };
    registry.set(select, instance);
    render();
    return instance;
  }

  function upgrade(select) {
    if (registry.has(select)) return registry.get(select);
    if (!eligible(select)) return null;
    const kind = choiceKind(select);
    if (kind) return choice(select, kind);

    // Ширину снимаем до замены: если нативный список тянулся на всю строку,
    // кнопка-триггер должна вести себя так же.
    let stretched = false;
    const host = select.parentElement;
    const before = select.getBoundingClientRect();
    if (before.width > 0 && host) {
      const cs = getComputedStyle(host);
      const inner =
        host.getBoundingClientRect().width -
        (parseFloat(cs.paddingLeft) || 0) -
        (parseFloat(cs.paddingRight) || 0);
      stretched = inner > 0 && before.width >= inner - 2;
    }

    const wrap = span("rooted-select");
    wrap.dataset.open = "false";
    const trigger = document.createElement("button");
    trigger.type = "button";
    trigger.className = ("rooted-select-trigger " + select.className).trim();
    trigger.setAttribute("aria-haspopup", "listbox");
    trigger.setAttribute("aria-expanded", "false");
    const label = span("rooted-select-label");
    const caret = span("rooted-select-caret");
    caret.setAttribute("aria-hidden", "true");
    trigger.append(label, caret);

    const pop = document.createElement("div");
    pop.className = "rooted-select-pop";
    pop.hidden = true;
    const list = document.createElement("div");
    list.className = "rooted-select-list";
    list.setAttribute("role", "listbox");
    // 8.9.9.9 A1/A3: big lists get a search field in the popover.
    const finder = document.createElement("input");
    finder.type = "search";
    finder.className = "rooted-select-search";
    finder.autocomplete = "off";
    finder.spellcheck = false;
    finder.hidden = true;
    const nothing = span("rooted-select-empty");
    function updateNames() {
      nameSelect(select, trigger);
      finder.placeholder = globalThis.RootedI18n?.t("common.search") ?? "Поиск";
      finder.setAttribute("aria-label", globalThis.RootedI18n?.t("common.searchList") ?? "Поиск по списку");
      nothing.textContent = globalThis.RootedI18n?.t("common.noResults") ?? "Ничего не найдено";
    }
    nothing.hidden = true;
    pop.append(finder, list, nothing);
    const searchable = () => select.dataset.search !== "off" && (select.options.length >= 8 || select.dataset.search === "on");
    function filter() {
      const want = finder.value.toLocaleLowerCase("ru-RU").replace(/ё/g, "е").trim();
      let shown = 0, header = null, headerHas = false;
      for (const node of list.children) {
        if (node.classList.contains("rooted-select-group")) {
          if (header) header.hidden = !headerHas;
          header = node; headerHas = false; continue;
        }
        const hit = !want || node.textContent.toLocaleLowerCase("ru-RU").replace(/ё/g, "е").includes(want);
        node.hidden = !hit;
        if (hit) { shown++; headerHas = true; }
      }
      if (header) header.hidden = !headerHas;
      nothing.hidden = shown > 0;
    }
    finder.addEventListener("input", filter);
    finder.addEventListener("keydown", (event) => {
      if (event.key === "ArrowDown") { event.preventDefault(); items()[0]?.focus({ preventScroll: true }); }
      else if (event.key === "Enter") { event.preventDefault(); const first = items()[0]; if (first) choose(Number(first.dataset.index)); }
      else if (event.key === "Escape") { event.preventDefault(); event.stopPropagation(); close(true); }
      else if (event.key === "Tab") close(false);
    });

    select.replaceWith(wrap);
    wrap.append(select, trigger);
    select.classList.add("rooted-select-native");
    select.setAttribute("aria-hidden", "true");
    select.tabIndex = -1;

    let timer = 0,
      typed = "",
      typedAt = 0;

    function ms() {
      const raw = getComputedStyle(pop)
        .getPropertyValue("--rooted-motion-duration")
        .trim();
      const value = raw.endsWith("ms")
        ? parseFloat(raw)
        : raw.endsWith("s")
          ? parseFloat(raw) * 1000
          : NaN;
      return Number.isFinite(value) && value > 0 ? Math.min(420, value) : 160;
    }
    function items() {
      return [...list.querySelectorAll(".rooted-select-option:not([disabled]):not([hidden])")];
    }
    function render() {
      list.replaceChildren();
      let group = null;
      for (const option of select.options) {
        const owner = option.parentElement;
        if (owner instanceof HTMLOptGroupElement) {
          if (owner !== group) {
            group = owner;
            list.append(span("rooted-select-group", owner.label || ""));
          }
        } else group = null;
        const item = document.createElement("button");
        item.type = "button";
        item.className = "rooted-select-option";
        item.setAttribute("role", "option");
        item.dataset.index = String(option.index);
        item.disabled =
          option.disabled ||
          (owner instanceof HTMLOptGroupElement && owner.disabled);
        if (option.title) item.title = option.title;
        const note = option.dataset.description || "";
        const text = span("rooted-select-text", textOf(option));
        if (note) text.append(span("rooted-select-note", note));
        item.append(text, span("rooted-select-check"));
        item.addEventListener("click", (event) => {
          event.preventDefault();
          choose(Number(item.dataset.index));
        });
        list.append(item);
      }
    }
    function sync() {
      const option = select.options[select.selectedIndex] || null;
      label.textContent = option
        ? textOf(option)
        : select.dataset.placeholder || "—";
      wrap.dataset.empty = String(!option);
      trigger.disabled = !!select.disabled;
      wrap.dataset.disabled = String(!!select.disabled);
      for (const item of list.children) {
        if (item.dataset.index == null) continue;
        const on = Number(item.dataset.index) === select.selectedIndex;
        item.setAttribute("aria-selected", String(on));
        item.classList.toggle("selected", on);
      }
    }
    function measure() {
      if (!select.options.length) return;
      const parent = select.closest("dialog") || document.body;
      pop.dataset.measure = "1";
      pop.hidden = false;
      parent.append(pop);
      let widest = 0;
      for (const node of list.querySelectorAll(".rooted-select-text"))
        widest = Math.max(widest, Math.ceil(node.scrollWidth));
      pop.remove();
      pop.hidden = true;
      delete pop.dataset.measure;
      if (widest > 0) trigger.style.minWidth = Math.min(360, widest + 62) + "px";
    }
    function place() {
      if (!select.isConnected) {
        close(false);
        return;
      }
      const box = trigger.getBoundingClientRect();
      const width = Math.min(Math.max(box.width, 168), Math.max(0, innerWidth - 16));
      pop.dataset.measure = "1";
      pop.style.left = "0px";
      pop.style.top = "0px";
      pop.style.minWidth = width + "px";
      pop.style.maxHeight = "";
      // Фиксированное позиционирование считаем от реального начала координат:
      // внутри transform-анцестора viewport-координаты смещены.
      const origin = pop.getBoundingClientRect();
      const below = innerHeight - box.bottom - 12,
        above = box.top - 12;
      const wanted = Math.min(pop.scrollHeight + 2, 340);
      const up = below < wanted && above > below;
      const room = Math.max(140, Math.min(340, up ? above : below));
      pop.style.maxHeight = room + "px";
      const height = Math.min(wanted, room);
      const top = up
        ? Math.max(8, box.top - height - 6)
        : Math.min(box.bottom + 6, Math.max(8, innerHeight - height - 8));
      const left = Math.min(
        Math.max(8, box.left),
        Math.max(8, innerWidth - origin.width - 8),
      );
      pop.dataset.dir = up ? "up" : "down";
      pop.style.left = left - origin.left + "px";
      pop.style.top = top - origin.top + "px";
      delete pop.dataset.measure;
    }
    function onScroll(event) {
      if (event.target && pop.contains(event.target)) return;
      close(false);
    }
    function onResize() {
      close(false);
    }
    function onOutside(event) {
      if (pop.contains(event.target) || wrap.contains(event.target)) return;
      close(false);
    }
    function open() {
      if (select.disabled || current === instance) return;
      if (current) current.close(false);
      render();
      sync();
      finder.hidden = !searchable();
      finder.value = "";
      nothing.hidden = true;
      (select.closest("dialog[open]") || document.body).append(pop);
      pop.hidden = false;
      pop.classList.remove("closing");
      // Expanded styles can add a heading and option icons. Measure them too.
      current = instance;
      wrap.dataset.open = "true";
      trigger.setAttribute("aria-expanded", "true");
      place();
      if (motionOff()) pop.classList.add("open");
      else
        requestAnimationFrame(() => {
          if (current === instance) pop.classList.add("open");
        });
      const active =
        list.querySelector(".rooted-select-option.selected:not([disabled])") ||
        items()[0];
      if (active) {
        active.focus({ preventScroll: true });
        active.scrollIntoView({ block: "nearest" });
      }
      if (!finder.hidden) finder.focus({ preventScroll: true });
      addEventListener("scroll", onScroll, true);
      addEventListener("resize", onResize);
      document.addEventListener("pointerdown", onOutside, true);
    }
    function finish() {
      pop.classList.remove("closing");
      pop.hidden = true;
      pop.remove();
    }
    function close(focus) {
      if (current !== instance) return;
      current = null;
      removeEventListener("scroll", onScroll, true);
      removeEventListener("resize", onResize);
      document.removeEventListener("pointerdown", onOutside, true);
      wrap.dataset.open = "false";
      trigger.setAttribute("aria-expanded", "false");
      pop.classList.remove("open");
      if (focus && trigger.isConnected) trigger.focus({ preventScroll: true });
      clearTimeout(timer);
      if (motionOff()) {
        finish();
        return;
      }
      const wait = ms() + 60;
      pop.classList.add("closing");
      timer = setTimeout(finish, wait);
    }
    function choose(index) {
      const option = select.options[index];
      if (!option || option.disabled) return;
      if (select.selectedIndex !== index) {
        indexHook.set.call(select, index);
        sync();
        select.dispatchEvent(new Event("input", { bubbles: true }));
        select.dispatchEvent(new Event("change", { bubbles: true }));
      }
      close(true);
    }
    function typeahead(key) {
      const now = Date.now();
      typed = now - typedAt > 900 ? key : typed + key;
      typedAt = now;
      const want = typed.toLowerCase();
      const hit = items().find((item) =>
        item.textContent.trim().toLowerCase().startsWith(want),
      );
      if (hit) {
        hit.focus({ preventScroll: true });
        hit.scrollIntoView({ block: "nearest" });
      }
    }

    trigger.addEventListener("click", (event) => {
      event.preventDefault();
      event.stopPropagation();
      if (current === instance) close(true);
      else open();
    });
    trigger.addEventListener("keydown", (event) => {
      if (["ArrowDown", "ArrowUp", "Enter", " ", "Spacebar"].includes(event.key)) {
        event.preventDefault();
        open();
      } else if (
        event.key.length === 1 &&
        !event.metaKey &&
        !event.ctrlKey &&
        !event.altKey
      ) {
        open();
        typeahead(event.key);
      }
    });
    list.addEventListener("keydown", (event) => {
      const all = items(),
        at = all.indexOf(document.activeElement);
      if (event.key === "ArrowDown") {
        event.preventDefault();
        (all[at + 1] || all[0])?.focus({ preventScroll: true });
      } else if (event.key === "ArrowUp") {
        event.preventDefault();
        if (at <= 0 && !finder.hidden) { finder.focus({ preventScroll: true }); return; }
        (all[at - 1] || all[all.length - 1])?.focus({ preventScroll: true });
      } else if (event.key === "Home") {
        event.preventDefault();
        all[0]?.focus({ preventScroll: true });
      } else if (event.key === "End") {
        event.preventDefault();
        all[all.length - 1]?.focus({ preventScroll: true });
      } else if (event.key === "Escape") {
        event.preventDefault();
        event.stopPropagation();
        close(true);
        return;
      } else if (event.key === "Tab") {
        close(false);
        return;
      } else if (
        event.key.length === 1 &&
        !event.metaKey &&
        !event.ctrlKey &&
        !event.altKey
      )
        typeahead(event.key);
      const focused = document.activeElement;
      if (focused && list.contains(focused))
        focused.scrollIntoView({ block: "nearest" });
    });
    // Фокус из кода страницы на скрытом select переводим на видимый триггер.
    select.addEventListener("focus", () => {
      if (current !== instance) trigger.focus({ preventScroll: true });
    });
    select.addEventListener("change", sync);
    select.form?.addEventListener("reset", () => setTimeout(sync, 0));

    const watcher = new MutationObserver(() => {
      render();
      sync();
      measure();
      if (current === instance) place();
    });
    watcher.observe(select, {
      childList: true,
      subtree: true,
      characterData: true,
      attributes: true,
      attributeFilter: ["disabled", "value", "label", "title", "selected", "aria-label"],
    });

    Object.defineProperty(select, "value", {
      configurable: true,
      get() {
        return valueHook.get.call(this);
      },
      set(next) {
        valueHook.set.call(this, next);
        sync();
      },
    });
    Object.defineProperty(select, "selectedIndex", {
      configurable: true,
      get() {
        return indexHook.get.call(this);
      },
      set(next) {
        indexHook.set.call(this, next);
        sync();
      },
    });

    const instance = {
      select,
      wrap,
      trigger,
      pop,
      open,
      close,
      refresh() {
        updateNames();
        render();
        sync();
        measure();
      },
    };
    registry.set(select, instance);
    updateNames();
    render();
    sync();
    measure();
    if (stretched) {
      wrap.dataset.stretch = "true";
      trigger.dataset.stretch = "true";
    }
    return instance;
  }

  function upgradeAll(root) {
    const scope = root || document;
    if (scope instanceof HTMLSelectElement) {
      upgrade(scope);
      return;
    }
    if (!scope.querySelectorAll) return;
    for (const select of scope.querySelectorAll("select")) upgrade(select);
  }
  const pageWatcher = new MutationObserver((records) => {
    for (const record of records)
      for (const node of record.addedNodes) {
        if (node.nodeType !== 1) continue;
        if (node instanceof HTMLSelectElement) upgrade(node);
        else upgradeAll(node);
      }
  });
  function start() {
    upgradeAll(document);
    pageWatcher.observe(document.documentElement, {
      childList: true,
      subtree: true,
    });
  }
  const api = {
    upgrade,
    upgradeAll,
    refresh(select) {
      registry.get(select)?.refresh();
    },
    closeAll() {
      if (current) current.close(false);
    },
  };
  if (window.RootedUI) window.RootedUI.select = api;
  window.RootedSelect = api;
  addEventListener("rooted-locale", () => {
    if (current) current.close(current.pop.contains(document.activeElement) && document.hasFocus());
    document.querySelectorAll("select").forEach(api.refresh);
  });
  if (document.readyState === "loading")
    addEventListener("DOMContentLoaded", start);
  else start();
})();
// 8.9.9.9 A2: date field in the new style instead of the native mm/dd/yyyy box.
// The native <input type="date"> stays the source of truth (value, input/change).
(() => {
  if (typeof document === "undefined" || typeof HTMLInputElement === "undefined" || window.RootedDate) return;
  const proto = HTMLInputElement.prototype;
  const hook = Object.getOwnPropertyDescriptor(proto, "value");
  if (!hook?.set) return;
  // Date controls live on only a few pages. Build their labels on demand.
  let calendar;
  function calendarForLocale() {
    const locale = globalThis.RootedI18n?.locale || "ru-RU";
    if (calendar?.locale === locale) return calendar;
    const month = new Intl.DateTimeFormat(locale, {month:"long"});
    const weekday = new Intl.DateTimeFormat(locale, {weekday:"short"});
    return calendar = {
      locale,
      MONTHS: Array.from({length:12}, (_,m)=>month.format(new Date(2024,m,1))),
      DAYS: Array.from({length:7}, (_,i)=>weekday.format(new Date(2024,0,1+i))),
      fullDate: new Intl.DateTimeFormat(locale,{day:"numeric",month:"long",year:"numeric"})
    };
  }
  const pad = (n) => String(n).padStart(2, "0");
  const iso = (d) => d.getFullYear() + "-" + pad(d.getMonth() + 1) + "-" + pad(d.getDate());
  const parse = (v) => { const m = /^(\d{4})-(\d{2})-(\d{2})$/.exec(String(v || "")); return m ? new Date(+m[1], +m[2] - 1, +m[3]) : null; };
  const done = new WeakMap();
  let current = null;
  function upgrade(input) {
    if (done.has(input) || !(input instanceof HTMLInputElement) || input.type !== "date" || input.dataset.rootedDate === "off") return;
    done.set(input, sync);
    const wrap = document.createElement("span");
    wrap.className = "rooted-date";
    const trigger = document.createElement("button");
    trigger.type = "button";
    trigger.className = "rooted-date-trigger";
    trigger.setAttribute("aria-haspopup", "dialog");
    trigger.setAttribute("aria-expanded", "false");
    const owner = input.closest("label")?.querySelector("span");
    const text = document.createElement("span");
    text.className = "rooted-date-text";
    trigger.innerHTML = '<svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" aria-hidden="true"><rect x="3.5" y="5" width="17" height="15" rx="2.5"/><path d="M3.5 10h17M8 3v4M16 3v4"/></svg>';
    trigger.append(text);
    input.replaceWith(wrap);
    wrap.append(input, trigger);
    input.classList.add("rooted-select-native");
    input.tabIndex = -1;
    input.setAttribute("aria-hidden", "true");
    const pop = document.createElement("div");
    pop.className = "rooted-date-pop";
    pop.setAttribute("role", "dialog");
    pop.hidden = true;
    let view = null;
    function sync() {
      const name = input.getAttribute("aria-label") || owner?.textContent.trim() || (globalThis.RootedI18n?.t("common.date") ?? "Дата");
      trigger.setAttribute("aria-label", name);
      pop.setAttribute("aria-label", name);
      if (input.title) trigger.title = input.title;
      const d = parse(hook.get.call(input));
      text.textContent = d ? calendarForLocale().fullDate.format(d) : (globalThis.RootedI18n?.t('common.anyDay') ?? "Любой день");
      wrap.dataset.empty = String(!d);
    }
    function set(value) {
      if (hook.get.call(input) === value) return;
      hook.set.call(input, value);
      sync();
      input.dispatchEvent(new Event("input", { bubbles: true }));
      input.dispatchEvent(new Event("change", { bubbles: true }));
    }
    function draw(focusIso) {
      const {fullDate, MONTHS, DAYS} = calendarForLocale();
      const sel = hook.get.call(input), today = iso(new Date());
      const first = new Date(view.getFullYear(), view.getMonth(), 1);
      const start = new Date(first); start.setDate(1 - ((first.getDay() + 6) % 7));
      let grid = "";
      for (let i = 0; i < 42; i++) {
        const d = new Date(start); d.setDate(start.getDate() + i);
        const v = iso(d);
        grid += '<button type="button" class="rooted-date-day' + (d.getMonth() !== view.getMonth() ? " is-out" : "") + (v === today ? " is-today" : "") + '" data-date="' + v + '" aria-pressed="' + (v === sel) + '" tabindex="-1" aria-label="' + fullDate.format(d) + '">' + d.getDate() + "</button>";
      }
      pop.innerHTML = '<div class="rooted-date-head"><button type="button" class="rooted-date-nav" data-step="-1" aria-label="' + (globalThis.RootedI18n?.t('common.previousMonthButton') ?? "Предыдущий месяц") + '">‹</button><strong>' + MONTHS[view.getMonth()].replace(/^./, (c) => c.toUpperCase()) + " " + view.getFullYear() + '</strong><button type="button" class="rooted-date-nav" data-step="1" aria-label="' + (globalThis.RootedI18n?.t('common.nextMonthButton') ?? "Следующий месяц") + '">›</button></div><div class="rooted-date-week">' + DAYS.map((x) => "<span>" + x + "</span>").join("") + '</div><div class="rooted-date-grid" role="grid">' + grid + '</div><div class="rooted-date-foot"><button type="button" class="quiet-button" data-act="today">' + (globalThis.RootedI18n?.t('common.todayButton') ?? "Сегодня") + '</button><button type="button" class="quiet-button" data-act="clear">' + (globalThis.RootedI18n?.t('common.anyDayButton') ?? "Любой день") + '</button></div>';
      const target = pop.querySelector('[data-date="' + (focusIso || sel || today) + '"]') || pop.querySelector(".rooted-date-day:not(.is-out)");
      if (target) { target.tabIndex = 0; target.focus({ preventScroll: true }); }
    }
    function place() {
      const box = trigger.getBoundingClientRect();
      pop.style.left = "0px"; pop.style.top = "0px";
      const origin = pop.getBoundingClientRect(), h = pop.offsetHeight, w = pop.offsetWidth;
      const up = innerHeight - box.bottom < h + 12 && box.top > h + 12;
      const top = up ? box.top - h - 6 : box.bottom + 6;
      const left = Math.min(Math.max(8, box.left), Math.max(8, innerWidth - w - 8));
      pop.style.left = left - origin.left + "px";
      pop.style.top = top - origin.top + "px";
    }
    const outside = (e) => { if (!pop.contains(e.target) && !wrap.contains(e.target)) close(false); };
    const onScroll = (e) => { if (!pop.contains(e.target)) close(false); };
    function open() {
      if (input.disabled) return;
      if (current && current !== close) current(false);
      current = close;
      view = parse(hook.get.call(input)) || new Date();
      view = new Date(view.getFullYear(), view.getMonth(), 1);
      document.body.append(pop);
      pop.hidden = false;
      draw();
      place();
      requestAnimationFrame(() => pop.classList.add("open"));
      trigger.setAttribute("aria-expanded", "true");
      wrap.dataset.open = "true";
      document.addEventListener("pointerdown", outside, true);
      addEventListener("scroll", onScroll, true);
      addEventListener("resize", () => close(false), { once: true });
    }
    function close(focus) {
      if (pop.hidden) return;
      if (current === close) current = null;
      pop.classList.remove("open");
      pop.hidden = true;
      pop.remove();
      trigger.setAttribute("aria-expanded", "false");
      wrap.dataset.open = "false";
      document.removeEventListener("pointerdown", outside, true);
      removeEventListener("scroll", onScroll, true);
      if (focus) trigger.focus({ preventScroll: true });
    }
    trigger.addEventListener("click", () => (pop.hidden ? open() : close(true)));
    trigger.addEventListener("keydown", (e) => { if (e.key === "ArrowDown") { e.preventDefault(); open(); } });
    pop.addEventListener("click", (e) => {
      const nav = e.target.closest("[data-step]");
      if (nav) { view = new Date(view.getFullYear(), view.getMonth() + Number(nav.dataset.step), 1); draw(); place(); return; }
      const day = e.target.closest("[data-date]");
      if (day) { set(day.dataset.date); close(true); return; }
      const act = e.target.closest("[data-act]")?.dataset.act;
      if (act === "today") { set(iso(new Date())); close(true); }
      else if (act === "clear") { set(""); close(true); }
    });
    pop.addEventListener("keydown", (e) => {
      if (e.key === "Escape") { e.preventDefault(); e.stopPropagation(); close(true); return; }
      const day = e.target.closest?.("[data-date]");
      if (!day) return;
      const moves = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -7, ArrowDown: 7 };
      if (e.key in moves) {
        e.preventDefault();
        const d = parse(day.dataset.date); d.setDate(d.getDate() + moves[e.key]);
        if (d.getMonth() !== view.getMonth()) view = new Date(d.getFullYear(), d.getMonth(), 1);
        draw(iso(d)); place();
      } else if (e.key === "PageUp" || e.key === "PageDown") {
        e.preventDefault();
        view = new Date(view.getFullYear(), view.getMonth() + (e.key === "PageDown" ? 1 : -1), 1); draw(); place();
      }
    });
    Object.defineProperty(input, "value", { configurable: true, get() { return hook.get.call(this); }, set(v) { hook.set.call(this, v); sync(); } });
    sync();
  }
  const all = (root) => root.querySelectorAll && root.querySelectorAll('.page-main input[type="date"]').forEach(upgrade);
  window.RootedDate = { upgrade };
  addEventListener("rooted-locale", () => {
    current?.(false);
    document.querySelectorAll('input[type="date"]').forEach(input => done.get(input)?.());
  });
  if (document.readyState === "loading") addEventListener("DOMContentLoaded", () => all(document));
  else all(document);
})();
// Round 8: pressing a link/button on internal pages must not start a native
// drag (Chromium paints a white drag image the size of the element).
addEventListener("dragstart",e=>{if(document.body?.classList.contains("chrome")||location.pathname.endsWith("omnibox-popup.html"))return;const t=e.target instanceof Element?e.target:null;if(t&&!t.closest('[draggable="true"]')&&(t.closest("a,button,[role=tab],[role=menuitem],.nav-link")||t.tagName==="IMG"))e.preventDefault();},true);

// Focus ring only after keyboard navigation. Dialogs focus their safe button
// programmatically (e.g. «Отмена» in «Закрыть браузер?»); Chromium treats a
// script focus without prior pointer input as :focus-visible, so the ring
// showed up although the user never touched the keyboard.
(()=>{const root=document.documentElement,keys=new Set(["Tab","ArrowUp","ArrowDown","ArrowLeft","ArrowRight","Home","End","PageUp","PageDown"," ","Enter"]);
addEventListener("keydown",e=>{if(keys.has(e.key)&&!e.ctrlKey&&!e.metaKey&&!e.altKey)root.dataset.keyboardFocus="1";},true);
addEventListener("pointerdown",()=>{delete root.dataset.keyboardFocus;},true);})();
