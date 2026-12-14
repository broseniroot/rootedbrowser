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

/* Ephemeral module presentation. Never mutates the user theme or localStorage. */
(function(root) {
  "use strict";
  const STYLE_ID = "rooted-module-scoped-overlays";
  function safeValue(value) {
    return typeof value === "string" && value.length <= 2048 &&
      !/[{};<>@\\!\r\n]/.test(value) &&
      !/url\s*\(|expression\s*\(|\/\*|image-set\s*\(/i.test(value);
  }
  function declarations(values, variables) {
    const result = [];
    for (const [key, value] of Object.entries(values || {})) {
      // camelCase and kebab-case are both accepted; CSS output is kebab-case.
      const raw = typeof key === "string" ? key.trim() : "";
      const kebab = raw.startsWith("--") ? raw : raw.replace(/([a-z0-9])([A-Z])/g, "$1-$2").toLowerCase();
      const name = variables && !kebab.startsWith("--") ? "--" + kebab : kebab;
      if (!/^(--)?[a-z_][a-z0-9_-]*$/.test(name) || !safeValue(value)) continue;
      result.push(name + ":" + value + " !important");
    }
    return result.join(";");
  }
  function compile(overlays, scope, elements) {
    if (!/^[A-Za-z][A-Za-z0-9]*$/.test(scope)) return "";
    const prefix = 'html[data-rooted-scope="' + scope + '"]';
    const rules = [];
    for (const entry of Array.isArray(overlays) ? overlays : []) {
      if (!entry || entry.scope !== scope) continue;
      const target = entry.elementId ? elements[entry.elementId] : (entry.selector || ":root");
      if (typeof target !== "string" || /[{}<>@\\\r\n]/.test(target)) continue;
      // :where keeps comma-separated selectors scoped with equal specificity,
      // so the last registry entry wins even for different matching selectors.
      const selector = target === ":root" || target === "html" ? prefix : prefix + " :where(" + target + ")";
      const css = [declarations(entry.css, false)];
      if (typeof entry.hidden === "boolean") css.push("display:" + (entry.hidden ? "none" : "revert") + " !important");
      if (Number.isInteger(entry.order)) css.push("order:" + entry.order + " !important");
      if (css.some(Boolean)) rules.push(selector + "{" + css.filter(Boolean).join(";") + "}");
      const vars = declarations(entry.vars, true);
      if (vars) rules.push(prefix + "{" + vars + "}");
    }
    // Important declarations in this layer take precedence over the unlayered
    // user Design sheet. Within the layer, the last registry entry wins.
    return rules.length ? "@layer rooted-module-scoped {\n" + rules.join("\n") + "\n}" : "";
  }
  // A selector that matches nothing is the most common scoped-design mistake.
  // The page says so in the module debug log instead of failing silently.
  function reportSelectors(document, overlays, scope, elements) {
    if (typeof window === "undefined" || typeof window.cefQuery !== "function") return;
    for (const entry of Array.isArray(overlays) ? overlays : []) {
      if (!entry || entry.scope !== scope) continue;
      const target = entry.elementId ? elements[entry.elementId] : (entry.selector || "");
      if (!target || target === ":root" || target === "html") continue;
      let matched = -1;
      try { matched = document.querySelectorAll(target).length; } catch (error) { matched = -1; }
      if (matched > 0) continue;
      const text = matched === 0
        ? "selector matched no elements in scope " + scope + ": " + target
        : "selector is not valid CSS in scope " + scope + ": " + target;
      try {
        window.cefQuery({
          request: JSON.stringify({ cmd: "debugPush", level: "warn", err: "[rooted-design] " + text }),
          onSuccess() {}, onFailure() {},
        });
      } catch (error) { /* logging must never break a page */ }
    }
  }

  function render(document, overlays, scope, elements) {
    let style = document.getElementById(STYLE_ID);
    const css = compile(overlays, scope, elements);
    if (!css) { if (style) style.remove(); return; }
    if (!style) {
      style = document.createElement("style"); style.id = STYLE_ID;
      const parent = document.head || document.documentElement;
      parent.insertBefore(style, parent.firstChild);
    }
    style.textContent = css;
    reportSelectors(document, overlays, scope, elements || {});
  }
  const api = Object.freeze({compile, render, declarations});
  if (typeof module !== "undefined") module.exports = api;
  root.RootedScopedDesign = api;
})(typeof globalThis !== "undefined" ? globalThis : this);

/* ROOTED Design API v1
 * Runs only in ROOTED internal pages. It changes presentation and placement;
 * it deliberately has no API for changing browser behaviour or web content.
 */
(() => {
  "use strict";
  const R = window.RootedUI;
  if (!R || window.RootedDesign) return;

  const API = "rooted.design/v1";
  const CACHE_KEY = "rooted.design.cache.v1";
  const STYLE_ID = "rooted-design-api-style";
  const BG_ID = "rooted-design-background";
  const MAX_CSS = 256 * 1024;
  const MAX_IMAGE = 3 * 1024 * 1024;
  const MAX_VIDEO = 6 * 1024 * 1024;
  const MAX_FONT = 3 * 1024 * 1024;
  const PROFILE_CACHE_KEY = "rooted.design.profiles.cache.v1";
  const REDUCED_MOTION = ["respect", "reduce", "allow"];
  const GRADIENT_TYPES = ["linear", "radial", "conic"];
  const THEMES = ["dark", "light", "system"];
  const ACCENTS = ["mint", "ice", "sand", "lilac"];
  const POSITIONS = ["top", "bottom", "left", "right"];
  const DENSITIES = ["compact", "comfortable", "spacious"];
  // 8.9.10.16: names of the «Панели поверх фона» groups (surfaces.<group>, blurGroups)
  // and the windows the popup outline (shape.popupBorder) can apply to.
  const SURFACE_GROUP_NAMES = ["sidebar", "cards", "search", "chrome", "ai", "popups", "session"];
  const POPUP_BORDER_TARGETS = ["menu", "downloadsPopup", "shieldsPopup", "confirm"];
  const SCOPES = ["chrome", "newtab", "internal", "settings", "design", "data", "downloads", "shields", "ai", "popup", "providers", "import", "hotkeys", "passwords", "automation", "modules", "history", "bookmarks", "menu", "downloadsPopup", "shieldsPopup", "confirm", "session", "omnibox", "error", "errorOffline", "errorDns", "errorTimeout", "errorTls", "errorConnection", "errorBlocked", "errorHttp", "errorOther"];

  // Public, stable element IDs. A theme should use these instead of depending
  // on private classes. Registry changes are versioned with the API.
  const ELEMENTS = Object.freeze({
    "chrome.root": "body.chrome",
    "chrome.tabstrip": "body.chrome #tabstrip",
    "chrome.tabs": "body.chrome #tabs",
    "chrome.tab": "body.chrome .tab",
    "chrome.tab.active": "body.chrome .tab.active",
    "chrome.tab.favicon": "body.chrome .tab .fav",
    "chrome.tab.title": "body.chrome .tab .title",
    "chrome.tab.audio": "body.chrome .tab .tab-audio",
    "chrome.tab.close": "body.chrome .tab .x",
    "chrome.newTab": "body.chrome #newtab",
    "chrome.windowControls": "body.chrome #wincontrols",
    "chrome.menu": "body.chrome #menubtn",
    "chrome.minimize": "body.chrome #minbtn",
    "chrome.maximize": "body.chrome #maxbtn",
    "chrome.close": "body.chrome #closebtn",
    "chrome.toolbar": "body.chrome #toolbar",
    "chrome.navigation": "body.chrome #back,body.chrome #forward,body.chrome #reload",
    "chrome.back": "body.chrome #back",
    "chrome.forward": "body.chrome #forward",
    "chrome.reload": "body.chrome #reload",
    "chrome.omnibox": "body.chrome #url-wrap",
    "chrome.omnibox.input": "body.chrome #omnibox",
    "chrome.omnibox.suggestions": "body.omnibox-popup #suggestion-card",
    "chrome.omnibox.suggestion": "body.omnibox-popup .suggestion-row",
    "chrome.omnibox.suggestion.selected": "body.omnibox-popup .suggestion-row[aria-selected=true]",
    "chrome.omnibox.suggestion.title": "body.omnibox-popup .suggestion-title",
    "chrome.omnibox.suggestion.detail": "body.omnibox-popup .suggestion-detail",
    "chrome.omnibox.suggestion.icon": "body.omnibox-popup .suggestion-icon",
    "chrome.omnibox.ai": "body.omnibox-popup .suggestion-row[data-kind=ai]",
    "chrome.omnibox.footer": "body.omnibox-popup #suggestion-footer",
    "chrome.audioViz": "body.chrome .audio-viz",
    "chrome.audioViz.left": "body.chrome .audio-viz-left",
    "chrome.audioViz.right": "body.chrome .audio-viz-right",
    "chrome.audioViz.single": "body.chrome .audio-viz-single",
    "chrome.security": "body.chrome #security-icon",
    "chrome.bookmark": "body.chrome #star",
    "chrome.shields": "body.chrome #shieldsbtn",
    "chrome.downloads": "body.chrome #downloadsbtn",
    "chrome.ai": "body.chrome #aibtn",
    "chrome.bookmarksBar": "body.chrome #bookmarksbar",
    "chrome.bookmarkItem": "body.chrome #bookmarksbar .bm",
    "internal.root": "body:not(.chrome):not(.ai-shell)",
    "internal.sidebar": "body:not(.chrome) .sidebar",
    "internal.brand": "body:not(.chrome) .brand",
    "internal.navigation": "body:not(.chrome) .nav-list",
    "internal.navigation.item": "body:not(.chrome) .nav-link",
    "internal.page": "body:not(.chrome) .page-main",
    "internal.page.content": "body:not(.chrome) .page-inner",
    "internal.page.header": "body:not(.chrome) .page-header",
    "internal.panel": "body:not(.chrome) .panel",
    "internal.button": "body:not(.chrome) .button",
    "internal.input": "body:not(.chrome) input,body:not(.chrome) select,body:not(.chrome) textarea",
    "internal.card": "body:not(.chrome) .bookmark-card,body:not(.chrome) .download-item,body:not(.chrome) .history-item",
    "newtab.root": "body:has(#greetingTitle)",
    "newtab.topbar": ".topbar",
    "newtab.hero": ".hero",
    "newtab.greeting": "#greetingTitle",
    "newtab.search": ".search",
    "newtab.search.input": "#searchInput",
    "newtab.favorites": ".favorites",
    "newtab.tile": ".tile",
    "newtab.stats": ".mini",
    "newtab.footer": ".foot",
    "ai.root": "body.ai-shell",
    "ai.header": "body.ai-shell .ai-head",
    "ai.history": "body.ai-shell #history",
    "ai.conversation": "body.ai-shell #messages",
    "ai.userMessage": "body.ai-shell .message.user",
    "ai.assistantMessage": "body.ai-shell .message.assistant,body.ai-shell .reply",
    "ai.tool": "body.ai-shell .tool-row",
    "ai.composer": "body.ai-shell #composer",
    "ai.prompt": "body.ai-shell #prompt",
    "ai.send": "body.ai-shell #send",
    "popup.root": "body.popup,body.menu",
    "popup.card": "body.popup .popup-body,body.menu .popup-body",
    "error.root": "body.error-page #pageError",
    "error.card": "body.error-page .error-card",
    "error.icon": "body.error-page #errorIcon",
    "error.title": "body.error-page #errorTitle",
    "error.description": "body.error-page #errorDescription",
    "error.url": "body.error-page #errorUrl",
    "error.details": "body.error-page #errorDetails",
    "error.actions": "body.error-page #errorActions",
    "error.retry": "body.error-page #errorRetry",
  });
  const ALL_ELEMENTS = Object.values(ELEMENTS).join(",");

  const TOKEN_VARS = Object.freeze({
    bg: "--bg", surface: "--surface", raised: "--raised", dialog: "--dialog",
    text: "--text", muted: "--muted", subtle: "--subtle", line: "--line",
    controlLine: "--control-line", accent: "--accent", accentInk: "--accent-ink",
    accentSoft: "--accent-soft", glow: "--glow", danger: "--danger",
    dangerFill: "--danger-fill", dangerSoft: "--danger-soft", textSoft: "--text-soft",
    accentChip: "--accent-chip",
  });

  const TOOLBAR_PARTS = Object.freeze({
    navigation: "chrome.navigation", omnibox: "chrome.omnibox", shields: "chrome.shields",
    downloads: "chrome.downloads", ai: "chrome.ai", back: "chrome.back",
    forward: "chrome.forward", reload: "chrome.reload", security: "chrome.security",
    bookmark: "chrome.bookmark",
  });
  const TAB_PARTS = Object.freeze({
    favicon: "chrome.tab.favicon", title: "chrome.tab.title",
    audio: "chrome.tab.audio", close: "chrome.tab.close",
  });

  const DEFAULT = Object.freeze({
    api: API,
    revision: 0,
    meta: { name: "Rooted Default", author: "ROOTED", description: "Базовая тема браузера" },
    appearance: { theme: "dark", accent: "mint" },
    tokens: {},
    background: {
      type: "default", color: "", gradient: "", gradientMode: "css",
      gradientSpec: { type: "linear", angle: 135, position: "center", stops: [{ color: "#101915", position: 0 }, { color: "#274536", position: 100 }] },
      image: "", video: "", fit: "cover", position: "center", repeat: "no-repeat", blur: 0, brightness: 100, overlay: 0,
    },
    typography: { family: "system", customFamily: "", fontUrl: "", fontFormat: "auto", fontDisplay: "swap", scale: 100, weight: 400, lineHeight: 1.5 },
    motion: { enabled: true, defaultDuration: 180, defaultEasing: "cubic-bezier(.2,.8,.2,1)", reducedMotion: "respect", keyframes: {} },
    shape: { radius: 10, controlRadius: 7, tabRadius: 8, borderWidth: 1, shadow: "soft" },
    density: "comfortable",
    metrics: { tabHeight: 34, toolbarHeight: 30, bookmarksHeight: 26, chromeWidth: 264, tabMinWidth: 64, tabMaxWidth: 196, iconSize: 16, controlHeight: 36, sidebarWidth: 248, pageWidth: 1120 },
    layout: { tabsPosition: "top", toolbarOrder: ["navigation", "omnibox", "shields", "downloads", "ai"], tabOrder: ["favicon", "title", "audio", "close"], compactLabels: false },
    // 8.9.9.9 E1: how see-through panels are over a photo/video/gradient
    // background. null = inherit `opacity`; blur = backdrop-filter under panels.
    // 8.9.10.16: blurGroups — which groups the blur applies to (null = every
    // group when blur is true, the 8.9.10.15 meaning); blurRadius in px.
    surfaces: { opacity: 100, sidebar: null, cards: null, search: null, chrome: null, ai: null, popups: null, session: null, blur: false, blurGroups: null, blurRadius: 14 },
    elements: {}, customCSS: "", scopes: {},
  });

  const isObject = (v) => !!v && typeof v === "object" && !Array.isArray(v);
  const clone = (v) => JSON.parse(JSON.stringify(v));
  const clamp = (v, lo, hi, fallback) => {
    v = Number(v); return Number.isFinite(v) ? Math.max(lo, Math.min(hi, v)) : fallback;
  };
  function merge(base, extra) {
    const out = isObject(base) ? clone(base) : {};
    if (!isObject(extra)) return out;
    for (const [key, value] of Object.entries(extra))
      out[key] = isObject(value) && isObject(out[key]) ? merge(out[key], value) : clone(value);
    return out;
  }
  function ownObject(value) { return isObject(value) ? value : {}; }
  function cleanString(value, max = 4096) { return String(value ?? "").replace(/[\u0000-\u0008\u000b\u000c\u000e-\u001f]/g, "").slice(0, max); }
  function cssUnsafe(value) {
    const s = String(value || "").toLowerCase();
    return ["@import", "javascript:", "vbscript:", "expression(", "behavior:", "-moz-binding", "file://", "ftp://", "http://", "https://"].find((x) => s.includes(x));
  }
  function fontSourceKind(value) {
    const raw = String(value || "").trim();
    if (!raw) return "none";
    if (/^data:font\/(woff2?|ttf|otf|truetype|opentype);base64,[a-z0-9+/=]+$/i.test(raw)) return "font";
    if (/^rooted:\/\/app\/[^\s"'(){}]+\.(woff2?|ttf|otf)(?:[?#].*)?$/i.test(raw)) return "font";
    try {
      const url = new URL(raw);
      if (url.protocol !== "https:" || url.username || url.password) return "";
      if (url.hostname === "fonts.googleapis.com" && /^\/css2?(?:$|[?/])/i.test(url.pathname + url.search)) return "stylesheet";
      if (/\.(woff2?|ttf|otf)(?:$|[?#])/i.test(url.pathname + url.search + url.hash)) return "font";
    } catch (_) {}
    return "";
  }
  function primaryFamily(value) {
    return String(value || "Rooted Custom").split(",", 1)[0].trim().replace(/^['"]|['"]$/g, "").replace(/[\"'\r\n{};]/g, "").slice(0, 120) || "Rooted Custom";
  }
  // Ссылка на удалённый файл должна доехать до CSS без изменений: percent-encode
  // круглых скобок ломал адреса CDN (tenor/giphy/googleusercontent/discord), и
  // фон по ссылке, GIF и видео молча не открывались. Внутри url("…") опасны
  // только кавычка, обратный слэш и перевод строки — их и экранируем.
  function safeCssUrl(value) {
    const raw = String(value || "").trim();
    if (!raw) return "";
    if (/^(https?:|rooted:|data:|blob:)/i.test(raw)) return raw.replace(/["'\\\r\n]/g, (x) => encodeURIComponent(x));
    return raw.replace(/["'\\\r\n()]/g, (x) => encodeURIComponent(x));
  }
  function safeMediaUrl(value) { const raw=String(value||"").trim();if(!raw)return "";if(/^data:video\/(mp4|webm);base64,[a-z0-9+/=]+$/i.test(raw))return raw;try{const u=new URL(raw);if(!["http:","https:","rooted:"].includes(u.protocol)||u.username||u.password)return "";return raw;}catch(_){return "";} }
  function gradientCss(background) {
    if (background.gradientMode !== "stops") return background.gradient || "";
    const spec = background.gradientSpec || {}, stops = Array.isArray(spec.stops) ? spec.stops : [];
    if (stops.length < 2) return background.gradient || "";
    const list = stops.map((stop) => `${stop.color} ${stop.position}%`).join(",");
    if (spec.type === "radial") return `radial-gradient(circle at ${spec.position || "center"},${list})`;
    if (spec.type === "conic") return `conic-gradient(from ${spec.angle}deg at ${spec.position || "center"},${list})`;
    return `linear-gradient(${spec.angle}deg,${list})`;
  }

  function normalize(input) {
    const source = isObject(input) ? input : {};
    const value = merge(DEFAULT, source);
    value.api = API;
    value.revision = Math.max(0, Math.trunc(Number(source.revision) || 0));
    value.meta = {
      name: cleanString(value.meta?.name || "Без названия", 120),
      author: cleanString(value.meta?.author || "", 120),
      description: cleanString(value.meta?.description || "", 600),
    };
    value.appearance = {
      theme: THEMES.includes(value.appearance?.theme) ? value.appearance.theme : "dark",
      accent: ACCENTS.includes(value.appearance?.accent) ? value.appearance.accent : "mint",
    };
    value.tokens = {};
    for (const [key, raw] of Object.entries(ownObject(source.tokens))) {
      if (/^[a-z][a-zA-Z0-9]{0,47}$/.test(key)) value.tokens[key] = cleanString(raw, 512);
    }
    const bg = ownObject(value.background), rawSpec = ownObject(bg.gradientSpec);
    const rawStops = Array.isArray(rawSpec.stops) ? rawSpec.stops : DEFAULT.background.gradientSpec.stops;
    const stops = rawStops.slice(0, 16).map((stop, index) => ({
      color: cleanString(stop?.color || (index ? "#274536" : "#101915"), 128),
      position: clamp(stop?.position, 0, 100, rawStops.length > 1 ? index * 100 / (rawStops.length - 1) : 0),
    }));
    value.background = {
      type: ["default", "color", "gradient", "image", "video"].includes(bg.type) ? bg.type : "default",
      color: cleanString(bg.color, 128), gradient: cleanString(bg.gradient, 8192),
      gradientMode: ["css", "stops"].includes(bg.gradientMode) ? bg.gradientMode : (source.background?.gradientSpec ? "stops" : "css"),
      gradientSpec: {
        type: GRADIENT_TYPES.includes(rawSpec.type) ? rawSpec.type : "linear",
        angle: clamp(rawSpec.angle, -360, 360, 135),
        position: cleanString(rawSpec.position || "center", 80),
        stops: stops.length >= 2 ? stops : clone(DEFAULT.background.gradientSpec.stops),
      },
      image: cleanString(bg.image, MAX_IMAGE), video: cleanString(bg.video, MAX_VIDEO), fit: ["cover", "contain", "auto", "100% 100%"].includes(bg.fit) ? bg.fit : "cover",
      position: cleanString(bg.position || "center", 80), repeat: ["no-repeat", "repeat", "repeat-x", "repeat-y"].includes(bg.repeat) ? bg.repeat : "no-repeat",
      blur: clamp(bg.blur, 0, 40, 0), brightness: clamp(bg.brightness, 20, 180, 100), overlay: clamp(bg.overlay, 0, 90, 0), opacity: clamp(bg.opacity, 0, 100, 100),
      ...chromeBackgroundFields(bg),
    };
    const type = ownObject(value.typography);
    value.typography = {
      family: ["system", "serif", "mono", "custom"].includes(type.family) ? type.family : "system",
      customFamily: cleanString(type.customFamily, 200), fontUrl: cleanString(type.fontUrl, MAX_FONT),
      fontFormat: ["auto", "woff2", "woff", "truetype", "opentype"].includes(type.fontFormat) ? type.fontFormat : "auto",
      fontDisplay: ["auto", "block", "swap", "fallback", "optional"].includes(type.fontDisplay) ? type.fontDisplay : "swap",
      scale: clamp(type.scale, 75, 150, 100), weight: clamp(type.weight, 100, 900, 400), lineHeight: clamp(type.lineHeight, 1, 2.2, 1.5),
    };
    const motion = ownObject(value.motion);
    value.motion = {
      enabled: motion.enabled !== false,
      defaultDuration: clamp(motion.defaultDuration, 0, 5000, 180),
      defaultEasing: cleanString(motion.defaultEasing || DEFAULT.motion.defaultEasing, 160),
      reducedMotion: REDUCED_MOTION.includes(motion.reducedMotion) ? motion.reducedMotion : "respect",
      keyframes: {},
    };
    for (const [name, body] of Object.entries(ownObject(motion.keyframes)))
      if (/^[a-zA-Z_][a-zA-Z0-9_-]{0,63}$/.test(name)) value.motion.keyframes[name] = cleanString(body, 32 * 1024);
    const shape = ownObject(value.shape);
    value.shape = {
      radius: clamp(shape.radius, 0, 32, 10), controlRadius: clamp(shape.controlRadius, 0, 24, 7),
      tabRadius: clamp(shape.tabRadius, 0, 24, 8), borderWidth: clamp(shape.borderWidth, 0, 4, 1),
      shadow: ["none", "soft", "strong", "custom"].includes(shape.shadow) ? shape.shadow : "soft",
      // 8.9.10.16 (owner: «слабая обводка у меню ☰ — убрать, все попапы к одному виду»):
      // popups have no outline by default; "line" / "accent" brings one back on the chosen windows.
      popupBorder: ["none", "line", "accent"].includes(shape.popupBorder) ? shape.popupBorder : "none",
      popupBorderTargets: Array.isArray(shape.popupBorderTargets) ? [...new Set(shape.popupBorderTargets.filter((t) => POPUP_BORDER_TARGETS.includes(t)))] : [...POPUP_BORDER_TARGETS],
    };
    value.density = DENSITIES.includes(value.density) ? value.density : "comfortable";
    const surf = ownObject(value.surfaces), part = (v) => (v === null || v === undefined || v === "" ? null : clamp(v, 0, 100, null));
    value.surfaces = {
      opacity: clamp(surf.opacity, 0, 100, 100), sidebar: part(surf.sidebar), cards: part(surf.cards),
      search: part(surf.search), chrome: part(surf.chrome), ai: part(surf.ai), popups: part(surf.popups), session: part(surf.session), blur: surf.blur === true,
      blurGroups: Array.isArray(surf.blurGroups) ? [...new Set(surf.blurGroups.filter((g) => SURFACE_GROUP_NAMES.includes(g)))] : null,
      blurRadius: clamp(surf.blurRadius, 0, 40, 14),
    };
    const m = ownObject(value.metrics);
    value.metrics = {
      tabHeight: clamp(m.tabHeight, 26, 64, 34), toolbarHeight: clamp(m.toolbarHeight, 28, 72, 30),
      bookmarksHeight: clamp(m.bookmarksHeight, 20, 64, 26), chromeWidth: clamp(m.chromeWidth, 180, 520, 264),
      tabMinWidth: clamp(m.tabMinWidth, 40, 220, 64), tabMaxWidth: clamp(m.tabMaxWidth, 80, 480, 196),
      iconSize: clamp(m.iconSize, 12, 32, 16), controlHeight: clamp(m.controlHeight, 26, 64, 36),
      sidebarWidth: clamp(m.sidebarWidth, 180, 420, 248), pageWidth: clamp(m.pageWidth, 560, 1800, 1120),
    };
    const layout = ownObject(value.layout);
    value.layout = {
      tabsPosition: POSITIONS.includes(layout.tabsPosition) ? layout.tabsPosition : "top",
      toolbarOrder: Array.isArray(layout.toolbarOrder) ? layout.toolbarOrder.filter((x) => TOOLBAR_PARTS[x]) : clone(DEFAULT.layout.toolbarOrder),
      tabOrder: Array.isArray(layout.tabOrder) ? layout.tabOrder.filter((x) => TAB_PARTS[x]) : clone(DEFAULT.layout.tabOrder),
      compactLabels: !!layout.compactLabels,
    };
    for (const key of DEFAULT.layout.toolbarOrder) if (!value.layout.toolbarOrder.includes(key)) value.layout.toolbarOrder.push(key);
    for (const key of DEFAULT.layout.tabOrder) if (!value.layout.tabOrder.includes(key)) value.layout.tabOrder.push(key);
    value.elements = {};
    for (const [id, raw] of Object.entries(ownObject(source.elements))) {
      if (!ELEMENTS[id] || !isObject(raw)) continue;
      const item = { style: {} };
      for (const [property, cssValue] of Object.entries(ownObject(raw.style))) {
        const name = cssPropertyName(property);
        if (name) item.style[name] = cleanString(cssValue, 2048);
      }
      if (raw.hidden === true) item.hidden = true;
      if (raw.motion === "none") item.motion = "none";
      if (Number.isFinite(Number(raw.order))) item.order = Math.trunc(Number(raw.order));
      // §9: per-element DPI/size — percent, applied as CSS zoom (layout-aware).
      if (raw.scale != null && Number.isFinite(Number(raw.scale)) && Number(raw.scale) !== 100) item.scale = clamp(raw.scale, 50, 300, 100);
      const transition = cleanString(raw.transition, 2048), animation = cleanString(raw.animation, 2048);
      if (transition) item.transition = transition;
      if (animation) item.animation = animation;
      value.elements[id] = item;
    }
    value.customCSS = cleanString(source.customCSS, MAX_CSS);
    value.scopes = {};
    for (const [scope, raw] of Object.entries(ownObject(source.scopes))) {
      if (!SCOPES.includes(scope) || !isObject(raw)) continue;
      const scoped = clone(raw);
      delete scoped.api; delete scoped.revision; delete scoped.scopes; delete scoped.meta;
      value.scopes[scope] = scoped;
    }
    return value;
  }

  // One convention for every surface. elements.style, scopedApply.css and the
  // scopes sections accept camelCase (outlineOffset) or kebab-case
  // (outline-offset); both are stored kebab-cased so CSS output is valid.
  function cssPropertyName(input) {
    const raw = typeof input === "string" ? input.trim() : "";
    if (!raw) return "";
    if (raw.startsWith("--")) return /^--[\w-]{1,64}$/.test(raw) ? raw : "";
    const name = raw.replace(/([a-z0-9])([A-Z])/g, "$1-$2").toLowerCase();
    return /^[a-z][\w-]{0,63}$/.test(name) ? name : "";
  }

  function validate(input) {
    const errors = [], warnings = [];
    if (!isObject(input)) return { valid: false, errors: ["Theme must be an object"], warnings, value: normalize({}) };
    if (input.api !== API) errors.push(`api must equal ${API}`);
    const normalized = normalize(input);
    if (String(input.customCSS || "").length > MAX_CSS) errors.push("customCSS exceeds 256 KiB");
    if (String(input.background?.image || "").length > MAX_IMAGE) errors.push("background.image exceeds 3 MiB");
    if (String(input.background?.video || "").length > MAX_VIDEO) errors.push("background.video exceeds 6 MiB");
    if (String(input.typography?.fontUrl || "").length > MAX_FONT) errors.push("typography.fontUrl exceeds 3 MiB");
    if (input.typography?.fontUrl && !fontSourceKind(input.typography.fontUrl)) errors.push("typography.fontUrl must be Google Fonts CSS, HTTPS WOFF/WOFF2/TTF/OTF, rooted://app font or a font data URL");
    const scanCss = (css, where) => { const bad = cssUnsafe(css); if (bad) errors.push(`${where} contains forbidden token ${bad}`); };
    const scanLayer = (layer, where) => {
      if (!isObject(layer)) return;
      scanCss(layer.customCSS, `${where}.customCSS`);
      for (const [token, raw] of Object.entries(ownObject(layer.tokens))) scanCss(raw, `${where}.tokens.${token}`);
      for (const key of ["color", "gradient", "fit", "position", "repeat"])
        scanCss(layer.background?.[key], `${where}.background.${key}`);
      if(String(layer.background?.image||"").length>MAX_IMAGE)errors.push(`${where}.background.image exceeds 3 MiB`);
      if(String(layer.background?.video||"").length>MAX_VIDEO)errors.push(`${where}.background.video exceeds 6 MiB`);
      if(layer.background?.video&&!safeMediaUrl(layer.background.video))errors.push(`${where}.background.video must be MP4/WebM data or http(s)/rooted URL`);
      const gradient = layer.background?.gradientSpec;
      if (gradient) {
        if (!GRADIENT_TYPES.includes(gradient.type)) errors.push(`${where}.background.gradientSpec.type is invalid`);
        if (!Array.isArray(gradient.stops) || gradient.stops.length < 2 || gradient.stops.length > 16) errors.push(`${where}.background.gradientSpec requires 2 to 16 stops`);
        scanCss(gradient.position, `${where}.background.gradientSpec.position`);
        for (const [index, stop] of (Array.isArray(gradient.stops) ? gradient.stops : []).entries()) {
          scanCss(stop?.color, `${where}.background.gradientSpec.stops.${index}.color`);
          if (!Number.isFinite(Number(stop?.position)) || Number(stop.position) < 0 || Number(stop.position) > 100) errors.push(`${where}.background.gradientSpec.stops.${index}.position must be 0 to 100`);
        }
      }
      scanCss(layer.typography?.customFamily, `${where}.typography.customFamily`);
      if (layer.typography?.fontUrl && !fontSourceKind(layer.typography.fontUrl)) errors.push(`${where}.typography.fontUrl is not an allowed font source`);
      scanCss(layer.motion?.defaultEasing, `${where}.motion.defaultEasing`);
      scanCss(layer.panelMotion?.easing, `${where}.panelMotion.easing`); scanCss(layer.panelMotion?.keyframes, `${where}.panelMotion.keyframes`);
      // 8.9.10.16: panelMotion.shader (RSL, docs/CUSTOM-EFFECTS-PLAN.md) is compiled
      // natively; here only its type / size, and performance warnings (never a ban).
      if (layer.panelMotion?.shader !== undefined) {
        if (typeof layer.panelMotion.shader !== "string") errors.push(`${where}.panelMotion.shader must be a string`);
        else if (layer.panelMotion.shader.length > 16 * 1024) errors.push(`${where}.panelMotion.shader is longer than 16 KiB`);
        else if (layer.panelMotion.shader.trim() && layer.panelMotion.mode !== "custom") warnings.push(`${where}.panelMotion.shader is used only with mode "custom"`);
        const mesh = Number(layer.panelMotion.mesh ?? 8);
        if (layer.panelMotion.shader && Number.isFinite(mesh) && mesh <= 1) warnings.push(`${where}.panelMotion.mesh ${mesh}: the shader runs per pixel — smooth on small windows, may drop frames on big ones (mesh 4-8 is cheaper)`);
        if (Number(layer.panelMotion.overflow) > 600) warnings.push(`${where}.panelMotion.overflow ${layer.panelMotion.overflow}px: a large output area costs memory and time every frame`);
      }
      for (const [name, body] of Object.entries(ownObject(layer.motion?.keyframes))) {
        if (!/^[a-zA-Z_][a-zA-Z0-9_-]{0,63}$/.test(name)) errors.push(`Invalid keyframe name ${name} in ${where}`);
        scanCss(body, `${where}.motion.keyframes.${name}`);
      }
      for (const [id, item] of Object.entries(ownObject(layer.elements))) {
        if (!ELEMENTS[id]) {
          errors.push(`Unknown element ID ${id} in ${where}.elements. RootedDesign.elements() and the module API design.elements({}) list every valid id`);
          continue;
        }
        for (const [property, raw] of Object.entries(ownObject(item?.style))) {
          if (!cssPropertyName(property)) errors.push(`Invalid CSS property ${property} in ${where}.${id}. Use kebab-case (outline-offset), camelCase (outlineOffset) or a custom property (--my-token)`);
          scanCss(raw, `${where}.${id}.${property}`);
        }
        scanCss(item?.transition, `${where}.${id}.transition`);
        scanCss(item?.animation, `${where}.${id}.animation`);
      }
    };
    scanLayer(input, "theme");
    for (const [scope, value] of Object.entries(ownObject(input.scopes))) {
      if (!SCOPES.includes(scope)) errors.push(`Unknown scope ${scope}. RootedDesign.scopes() and the module API design.scopes({}) list every valid scope name`);
      scanLayer(value, `scopes.${scope}`);
    }
    if (normalized.background.type === "image" && !normalized.background.image) warnings.push("Image background selected without an image");
    if (normalized.background.type === "video" && !normalized.background.video) warnings.push("Video background selected without a video");
    if (normalized.typography.family === "custom" && !normalized.typography.customFamily) warnings.push("Custom font selected without a family");
    return { valid: errors.length === 0, errors, warnings, value: normalized };
  }

  // OWNER-REQUESTS-8.9.10.6 §2: «Фон в области вкладок» — background.chrome
  // "always" (default) | "service" | "never" and background.chromeService
  // {rooted, error, pdf, viewSource} (false = no background for that kind).
  // Defaults are omitted so existing themes and exports stay byte-identical.
  const CHROME_BG_MODES = ["always", "service", "never"], CHROME_BG_KINDS = ["rooted", "error", "pdf", "viewSource"];
  function chromeBackgroundFields(bg) {
    const out = {}, mode = CHROME_BG_MODES.includes(bg.chrome) ? bg.chrome : "always", kinds = ownObject(bg.chromeService);
    if (mode !== "always") out.chrome = mode;
    const off = CHROME_BG_KINDS.filter((kind) => kinds[kind] === false);
    if (off.length) out.chromeService = Object.fromEntries(CHROME_BG_KINDS.map((kind) => [kind, !off.includes(kind)]));
    return out;
  }
  // The top strip and what opens from it (menu, downloads / shields popups,
  // omnibox suggestions, session strip) follow the active tab: the shell writes
  // its kind to <html data-rooted-page-kind="web|rooted|error|pdf|viewSource">.
  const CHROME_BG_SCOPES = ["chrome", "menu", "session", "downloadsPopup", "shieldsPopup"];
  function chromeBackgroundOff(scope) {
    if (!CHROME_BG_SCOPES.includes(scope)) return false;
    const bg = state.background || {}, mode = bg.chrome || "always";
    if (mode === "never") return true;
    if (mode !== "service") return false;
    const kind = document.documentElement.dataset.rootedPageKind || "";
    if (!kind) return false;  // not reported yet: keep today's look
    return !CHROME_BG_KINDS.includes(kind) || bg.chromeService?.[kind] === false;
  }
  let chromeKindObserver = null;
  function syncChromeBackground(scope) {
    const root = document.documentElement;
    if (chromeBackgroundOff(scope)) root.dataset.rootedChromeBg = "off"; else delete root.dataset.rootedChromeBg;
    if (!chromeKindObserver && CHROME_BG_SCOPES.includes(scope) && typeof MutationObserver === "function") {
      chromeKindObserver = new MutationObserver(() => syncChromeBackground(writtenScope));
      chromeKindObserver.observe(root, { attributes: true, attributeFilter: ["data-rooted-page-kind"] });
    }
  }
  let writtenScope = "", bodyRetryScheduled = false;
  function detectScope() {
    const body = document.body, path = location.pathname;
    const marked = document.documentElement.dataset.rootedScope || "";
    // An explicit label from the shell or the error overlay wins. A label this
    // module wrote itself must not: the first apply can run from cache before
    // <body> exists, which used to pin popups to "internal" and cost them
    // their own background and their own motion.
    if (marked && marked !== writtenScope) return marked;
    if (!body) return marked || "internal";
    if (body?.classList.contains("chrome") || body?.classList.contains("omnibox-popup")) return "chrome";
    if (body?.classList.contains("ai-shell")) return "ai";
    const page = body?.dataset.page || "";
    if (page === "menu") return "menu";
    if (page === "confirm") return "confirm";
    if (page === "session") return "session";
    // The error overlay labels itself errorOffline/errorDns/...; a later
    // re-apply (theme change while it is shown) keeps that kind.
    if (page === "error") return /^error[A-Z]/.test(marked) ? marked : "error";
    if (/downloads-popup/.test(path)) return "downloadsPopup";
    if (/shields-popup/.test(path)) return "shieldsPopup";
    if (body?.classList.contains("popup") || /popup/.test(path)) return "popup";
    if (page === "passwords" || location.hostname === "passwords" || /password-manager\.html$/.test(path)) return "passwords";
    if (page === "import" || location.hostname === "import") return "import";
    if (page === "hotkeys" || location.hostname === "hotkeys") return "hotkeys";
    if (page === "automation" || location.hostname === "automation") return "automation";
    if (page === "modules" || location.hostname === "modules") return "modules";
    if (page === "data") { const tab=new URLSearchParams(location.search).get("tab"); return tab === "bookmarks" ? "bookmarks" : "history"; }
    if (body?.dataset.page === "design" || location.hostname === "design") return "design";
    if (body?.dataset.page === "settings" || location.hostname === "settings") return "settings";
    if (body?.dataset.page === "shields" || location.hostname === "shields") return "shields";
    if (body?.dataset.page === "downloads" || location.hostname === "downloads") return "downloads";
    if (body?.dataset.page === "data") return "data";
    if (body?.dataset.page === "providers") return "providers";
    if (/newtab/.test(path) || document.getElementById("greetingTitle")) return "newtab";
    return "internal";
  }
  // BUGS-r8955 §15: a document keeps the concrete scope it first resolved with
  // a <body>. A transient re-detect (body class churn during heavy chat
  // re-renders) fell back to "internal" and flashed the default palette.
  let stickyScope = "";
  function stableScope() {
    const scope = detectScope();
    if (!document.body) return scope;
    if (scope !== "internal" || !stickyScope) { if (scope !== "internal") stickyScope = scope; return scope; }
    return stickyScope;
  }
  function effective(value, forcedScope = "") {
    const scope = forcedScope || stableScope();
    const base = clone(value); base.scopes = {};
    let out = base;
    const errorSurface = scope.startsWith("error");
    const internalSurface = !errorSurface && scope !== "chrome" && scope !== "newtab" && scope !== "ai" && scope !== "popup";
    if (internalSurface && value.scopes?.newtab?.background && !value.scopes?.internal?.background)
      out = merge(out, { background: value.scopes.newtab.background });
    if (internalSurface) out = merge(out, value.scopes?.internal);
    if (scope.startsWith("error") && scope !== "error") out = merge(out, value.scopes?.error);
    // A page-level choice is also the intuitive default for its compact
    // toolbar popup. A popup can still override it explicitly.
    if (scope === "shieldsPopup" && !value.scopes?.shieldsPopup?.background)
      out = merge(out, value.scopes?.shields);
    if (scope === "downloadsPopup" && !value.scopes?.downloadsPopup?.background)
      out = merge(out, value.scopes?.downloads);
    out = merge(out, value.scopes?.[scope]);
    out.scopes = {};
    return { value: normalize(out), scope };
  }

  function family(value) {
    if (value.family === "serif") return 'Georgia,"Times New Roman",serif';
    if (value.family === "mono") return '"Cascadia Code","SFMono-Regular",Consolas,monospace';
    if (value.family === "custom" && value.customFamily) return value.customFamily;
    return 'Inter,"Segoe UI",Arial,sans-serif';
  }
  function fontCss(value) {
    const source = value.fontUrl, kind = fontSourceKind(source);
    if (!source || !kind) return "";
    if (kind === "stylesheet") return `@import url("${safeCssUrl(source)}");`;
    const format = value.fontFormat === "auto" ? (/\.woff2(?:$|[?#])/i.test(source) || /^data:font\/woff2/i.test(source) ? "woff2" : /\.woff(?:$|[?#])/i.test(source) || /^data:font\/woff/i.test(source) ? "woff" : /\.(?:ttf)(?:$|[?#])/i.test(source) || /^data:font\/(?:ttf|truetype)/i.test(source) ? "truetype" : "opentype") : value.fontFormat;
    return `@font-face{font-family:"${primaryFamily(value.customFamily)}";src:url("${safeCssUrl(source)}") format("${format}");font-display:${value.fontDisplay};font-style:normal;font-weight:100 900}`;
  }
  function declaration(style) {
    const out = [];
    for (const [property, value] of Object.entries(ownObject(style))) {
      if (cssUnsafe(value)) continue;
      out.push(`${property}:${String(value).replace(/[;}]/g, "")}`);
    }
    return out.join(";");
  }
  function preprocess(css) {
    if (!css || cssUnsafe(css)) return "";
    return String(css).replace(/@rooted\s+([a-zA-Z0-9._-]+)\s*\{/g, (_, id) => ELEMENTS[id] ? `${ELEMENTS[id]}{` : `:not(*){`);
  }
  // 8.9.9.9 E1: panels over a background. Only active when the page really has
  // a non-default background; 100 % and no blur keep today's look exactly.
  const SURFACE_GROUPS = Object.freeze({
    sidebar: [["body:not(.chrome) .sidebar", "--surface"], ["body:not(.chrome) .sidebar-card", "--bg"]],
    cards: [
      ["body:not(.chrome):not(.ai-shell) :is(.module-card,.settings-module-card,.p6-stat,.p6-hero-card,.p6-modules-toolbar,.design-card,.import-card,.bookmark-card,.download-item,.history-list,.hotkey-row,.mcp-preset,.tile,.panel.raised,.shields-hero,.p6-note,.import-result,.import-setup-note,.design-hero,.design-profile-bar,.hotkey-table,.pm-card,.password-manager button:not(.pm-primary),.password-manager input)", "--surface"],
      ["body:not(.chrome):not(.ai-shell) :is(.rooted-segment,.rooted-list,.rooted-select-trigger,.rooted-date-trigger,.select,.p6-field,.shields-counts>div,.import-counts div,.button:not(.primary):not(.danger),.hotkey-capture,.preset,.design-navigation,.pm-site-icon,.page-main :is(input:not([type=checkbox]):not([type=radio]):not([type=range]):not([type=color]):not(.pm-search):not(.search-field input),textarea))", "--bg"],
    ],
    // 8.9.10.15 (owner: «отдельной настройки прозрачности у восстановления
    // сессии нету»): the ☰ menu, downloads, shields and the close dialog.
    // 8.9.10.16 (owner: «на блокировщик и загрузки не действуют»): downloads,
    // shields and the confirm ARE their <body>. With a background the body is
    // the isolated stacking context and #rooted-design-background (z-index -1)
    // paints above the body's own background, so a body tint never showed.
    // "layer" = a body::after sheet at z-index -1 after the wallpaper in tree
    // order: above the wallpaper, below the content.
    popups: [["body[data-page=\"menu\"] .popup-body", "--dialog"], ["body:is([data-page=\"downloadsPopup\"],[data-page=\"shieldsPopup\"],[data-page=\"confirm\"])", "--dialog", "layer"]],
    // Restore-session strip. Its own value (null = 100 %, NOT surfaces.opacity):
    // in OSR mode the strip lies over the live page, not over the wallpaper.
    // 8.9.10.14: the OSR body is the whole transparent output (gap + glow), so
    // there the bar itself is tinted (its gradient, see session-osr.js).
    session: [["body[data-page=\"session\"]:not(:is(html[data-osr] body))", "--surface"], ["body[data-page=\"session\"] .session-bar:is(html[data-osr] *)", "--surface", "bar"]],
    search: [["body:not(.chrome) .search", "--surface"], ["body:not(.chrome) .search-field", "--bg"], ["body.chrome #url-wrap", "--surface"]],
    chrome: [["body.chrome .tab", "--raised"]],
    ai: [["body.ai-shell #composer", "--surface"], ["body.ai-shell .message.user", "--surface"]],
  });
  // 8.9.10.16: blur per group — surfaces.blurGroups (array) wins; otherwise the
  // old boolean surfaces.blur means every group.
  function surfaceBlurs(s, group) { return Array.isArray(s.blurGroups) ? s.blurGroups.includes(group) : s.blur === true; }
  function surfacesCss(value) {
    const s = value.surfaces || {}, base = Number.isFinite(s.opacity) ? s.opacity : 100, out = [];
    const on = 'html[data-rooted-background]:not([data-rooted-background="default"]):not([data-rooted-chrome-bg="off"])';
    const radius = Number.isFinite(s.blurRadius) ? s.blurRadius : 14;
    for (const [group, rules] of Object.entries(SURFACE_GROUPS)) {
      const alpha = Number.isFinite(s[group]) ? s[group] : group === "session" ? 100 : base, blurs = surfaceBlurs(s, group) && radius > 0;
      // Popups are transparent over the wallpaper by default (8.9.9.9 E2). Once
      // «Всплывающие окна» has its own value (or the common one is below 100 %)
      // the slider is monotonic: 100 % = a solid card, 0 % = the wallpaper.
      const solidAt100 = group === "popups" && Number.isFinite(s[group]);
      if (alpha >= 100 && !blurs && !solidAt100) continue;
      for (const [selector, token, kind] of rules) {
        const parts = selector.split(/,(?![^(]*\))/).map((x) => `${on} ${x.trim()}`);
        const sel = parts.join(",");
        const blur = blurs ? `-webkit-backdrop-filter:blur(${radius}px) saturate(1.15);backdrop-filter:blur(${radius}px) saturate(1.15);` : "";
        const fill = `color-mix(in srgb,var(${token}) ${alpha}%,transparent)`;
        if (kind === "bar") { out.push(`${sel}{background:linear-gradient(90deg,color-mix(in srgb,var(--accent) 8%,${fill}),${fill} 46%)!important}`); continue; }
        if (kind === "layer") {
          const after = parts.map((x) => `${x}::after`).join(",");
          out.push(`${after}{content:"";position:fixed;inset:0;z-index:-1;pointer-events:none;border-radius:inherit;background-color:${fill};${blur}}`);
          if (blurs && alpha < 70) out.push(`@supports not ((backdrop-filter:blur(1px)) or (-webkit-backdrop-filter:blur(1px))){${after}{background-color:color-mix(in srgb,var(${token}) 70%,transparent)}}`);
          continue;
        }
        out.push(`${sel}{background-color:${fill}!important;${blur}}`);
        // Without backdrop-filter support a see-through panel stays readable.
        if (blurs && alpha < 70) out.push(`@supports not ((backdrop-filter:blur(1px)) or (-webkit-backdrop-filter:blur(1px))){${sel}{background-color:color-mix(in srgb,var(${token}) 70%,transparent)!important}}`);
      }
    }
    return out.join("");
  }
  // 8.9.10.16 (owner request 1): one clean look for every popup — no outline by
  // default (common.css / workspace.css drop theirs); shape.popupBorder brings
  // a 1 px (shape.borderWidth) line or accent outline back on the chosen windows.
  function popupBorderCss(value) {
    const shape = value.shape || {}, style = shape.popupBorder || "none";
    if (style === "none") return "";
    const targets = Array.isArray(shape.popupBorderTargets) ? shape.popupBorderTargets : POPUP_BORDER_TARGETS;
    const color = style === "accent" ? "color-mix(in srgb,var(--accent) 55%,var(--line))" : "var(--line)";
    const width = `max(1px,var(--rooted-border-width,1px))`, out = [];
    for (const target of targets) {
      if (target === "menu") out.push(`body[data-page="menu"] .popup-body{box-shadow:inset 0 0 0 ${width} ${color}!important}`);
      // Body-level popups: a top sheet, so neither the wallpaper nor the
      // surfaces layer can cover the line.
      else out.push(`html:has(>body[data-page="${target}"])::after{content:"";position:fixed;inset:0;z-index:2147483647;pointer-events:none;border-radius:0;box-shadow:inset 0 0 0 ${width} ${color}}html[data-osr]:has(>body[data-page="${target}"])::after{border-radius:12px}`);
    }
    return out.join("");
  }
  function cssFor(value) {
    const css = [], t = value.typography, m = value.metrics, s = value.shape, motion = value.motion;
    // Negative isolated layer keeps the backdrop behind surfaces without changing fixed/sticky/absolute controls.
    css.push('#rooted-design-background{position:fixed;inset:-42px;z-index:-1;pointer-events:none}html[data-rooted-background]:not([data-rooted-background="default"]) body{background:transparent!important;isolation:isolate}');
    // §2 «Фон в области вкладок»: the layer fades out (180 ms), the theme colour stays under it.
    css.push('#rooted-design-background{transition:opacity .18s ease}html[data-rooted-chrome-bg="off"] #rooted-design-background{opacity:0!important}html[data-rooted-design="v1"][data-rooted-chrome-bg="off"]{background-color:var(--bg)!important}html[data-motion=none] #rooted-design-background{transition:none}@media(prefers-reduced-motion:reduce){#rooted-design-background{transition:none}}');
    const fontRule = fontCss(t); if (fontRule) css.unshift(fontRule);
    if (motion.enabled) for (const [name, body] of Object.entries(motion.keyframes)) css.push(`@keyframes ${name}{${body}}`);
    const vars = {
      "--rooted-font": family(t), "--rooted-font-scale": `${t.scale / 100}`,
      "--rooted-font-weight": t.weight, "--rooted-line-height": t.lineHeight,
      "--rooted-radius": `${s.radius}px`, "--rooted-control-radius": `${s.controlRadius}px`,
      "--rooted-tab-radius": `${s.tabRadius}px`, "--rooted-border-width": `${s.borderWidth}px`,
      "--rooted-tabs-height": `${m.tabHeight}px`, "--rooted-toolbar-height": `${m.toolbarHeight}px`,
      "--rooted-bookmarks-height": `${m.bookmarksHeight}px`, "--rooted-chrome-width": `${m.chromeWidth}px`,
      "--rooted-tab-min": `${m.tabMinWidth}px`, "--rooted-tab-max": `${m.tabMaxWidth}px`,
      "--rooted-icon-size": `${m.iconSize}px`, "--rooted-control-height": `${m.controlHeight}px`,
      "--rooted-sidebar-width": `${m.sidebarWidth}px`, "--rooted-page-width": `${m.pageWidth}px`,
      "--rooted-motion-duration": `${motion.defaultDuration}ms`, "--rooted-motion-easing": motion.defaultEasing,
      "--rooted-shadow": s.shadow === "none" ? "none" : s.shadow === "strong" ? "0 20px 60px #0008" : "0 12px 36px #0004",
    };
    for (const [token, raw] of Object.entries(value.tokens)) {
      const variable = TOKEN_VARS[token] || `--rooted-${token.replace(/[A-Z]/g, (x) => "-" + x.toLowerCase())}`;
      vars[variable] = raw;
    }
    // Borders follow a custom accent unless the theme explicitly pins controlLine.
    if (!Object.prototype.hasOwnProperty.call(value.tokens, "controlLine"))
      vars["--control-line"] = "color-mix(in srgb,var(--accent) 52%,var(--line))";
    css.push(`:root[data-rooted-design="v1"][data-theme][data-accent]{${Object.entries(vars).map(([k, v]) => `${k}:${v}`).join(";")}}`);
    // Keep the canvas themed after rooted-boot is removed, including while a
    // remote image/video decodes or the background has partial opacity.
    css.push(`html[data-rooted-design="v1"]{background-color:${value.background.type !== "default" ? value.background.color || "var(--bg)" : "var(--bg)"}}`);
    css.push(`body{font-family:var(--rooted-font)!important;font-size:calc(100% * var(--rooted-font-scale));line-height:var(--rooted-line-height)}`);
    css.push(`.panel,.popup-body,dialog{border-radius:var(--rooted-radius)}button,input,select,textarea,.button{border-radius:var(--rooted-control-radius)}`);
    css.push(`body.chrome .tab{border-radius:var(--rooted-tab-radius);min-width:var(--rooted-tab-min);max-width:var(--rooted-tab-max)}`);
    // BUGS-r8955 §3 (screenshot s03): the fixed Design width also hit the narrow
    // (<=700px) chip-row layout, clipping it to 248px next to a wide AI panel.
    css.push(`@media (min-width:701px){.sidebar{width:var(--rooted-sidebar-width);flex-basis:var(--rooted-sidebar-width)}}@media (max-width:700px){.sidebar{width:auto;flex-basis:auto}}.page-inner{max-width:var(--rooted-page-width)}`);
    css.push(`html[data-rooted-density="compact"]{--rooted-density-space:.78}html[data-rooted-density="comfortable"]{--rooted-density-space:1}html[data-rooted-density="spacious"]{--rooted-density-space:1.22}`);
    css.push(surfacesCss(value));
    css.push(popupBorderCss(value));
    for (const [id, item] of Object.entries(value.elements)) {
      const rules = declaration(item.style);
      const motionRules = item.motion === "none" ? "transition:none!important;animation:none!important;" : motion.enabled ? `${item.transition ? `transition:${String(item.transition).replace(/[;}]/g, "")};` : ""}${item.animation ? `animation:${String(item.animation).replace(/[;}]/g, "")};` : ""}` : "";
      const extra = `${item.hidden ? "display:none!important;" : ""}${Number.isFinite(item.order) ? `order:${item.order};` : ""}${Number.isFinite(item.scale) && item.scale !== 100 ? `zoom:${item.scale}%;` : ""}${motionRules}`;
      if (rules || extra) css.push(`${ELEMENTS[id]}{${rules}${rules && extra ? ";" : ""}${extra}}`);
    }
    value.layout.toolbarOrder.forEach((part, order) => {
      const id = TOOLBAR_PARTS[part]; if (id) css.push(`${ELEMENTS[id]}{order:${order}!important}`);
    });
    value.layout.tabOrder.forEach((part, order) => {
      const id = TAB_PARTS[part]; if (id) css.push(`${ELEMENTS[id]}{order:${order}!important}`);
    });
    if (value.layout.compactLabels) css.push("body.chrome .tab .title{display:none}body.chrome .tab{max-width:52px}");
    const reduced = 'html[data-rooted-design="v1"] *,html[data-rooted-design="v1"] *::before,html[data-rooted-design="v1"] *::after{animation-duration:.001ms!important;animation-iteration-count:1!important;transition-duration:0s!important;scroll-behavior:auto!important}';
    if (!motion.enabled || motion.reducedMotion === "reduce") css.push(reduced);
    else if (motion.reducedMotion === "respect") css.push(`@media(prefers-reduced-motion:reduce){${reduced}}`);
    css.push(preprocess(value.customCSS));
    return css.join("\n");
  }

  function safeImageUrl(url) { return safeCssUrl(url); }
  const backgroundRasterCache = new Map();
  let backgroundGeneration = 0;
  function rasterBackground(source, blur, brightness) {
    if (!/^data:image\//i.test(source) || /^data:image\/gif/i.test(source) || (!blur && brightness === 100)) return Promise.resolve("");
    // Equal lengths/headers do not identify an image: two themes can share them.
    const key = `${blur}:${brightness}:${source}`;
    // The job itself is cached: the head apply and the <body> re-apply ask for
    // the same raster within milliseconds and must not decode/blur it twice.
    if (backgroundRasterCache.has(key)) return backgroundRasterCache.get(key);
    const job = new Promise((resolve) => {
      const image = new Image();
      image.onload = () => {
        try {
          const scale = Math.min(1, 2048 / Math.max(image.naturalWidth || 1, image.naturalHeight || 1));
          const width = Math.max(1, Math.round(image.naturalWidth * scale));
          const height = Math.max(1, Math.round(image.naturalHeight * scale));
          const canvas = document.createElement("canvas"); canvas.width = width; canvas.height = height;
          const context = canvas.getContext("2d", { alpha: false });
          if (!context) return resolve("");
          const overscan = Math.ceil(Math.max(0, blur) * scale * 3);
          context.filter = `blur(${Math.max(0, blur) * scale}px) brightness(${brightness}%)`;
          context.drawImage(image, -overscan, -overscan, width + overscan * 2, height + overscan * 2);
          // toBlob encodes off the main thread; toDataURL blocked it for
          // ~100 ms per page on a 2048 px background.
          if (typeof canvas.toBlob === "function" && typeof URL.createObjectURL === "function")
            canvas.toBlob((blob) => { try { resolve(blob ? URL.createObjectURL(blob) : canvas.toDataURL("image/jpeg", .9)); } catch (_) { resolve(""); } }, "image/jpeg", .9);
          else resolve(canvas.toDataURL("image/jpeg", .9));
        } catch (_) { resolve(""); }
      };
      image.onerror = () => resolve(""); image.src = source;
    });
    backgroundRasterCache.set(key, job);
    if (backgroundRasterCache.size > 2) {
      const oldest = backgroundRasterCache.keys().next().value;
      backgroundRasterCache.get(oldest)?.then((url) => { if (/^blob:/.test(url)) try { URL.revokeObjectURL(url); } catch (_) {} });
      backgroundRasterCache.delete(oldest);
    }
    return job;
  }
  function remoteMedia(source){return /^https?:/i.test(String(source||""));}
  let onlineHookInstalled=false;
  function installOnlineHook(){
    if(onlineHookInstalled)return;onlineHookInstalled=true;
    addEventListener("online",()=>{try{apply(state,{source:"online",cache:false});}catch(_){}});
  }
  function updateBackground(value, geometry = {}) {
    const run = () => {
      let bg = document.getElementById(BG_ID);
      if (!bg) {
        bg = document.createElement("div"); bg.id = BG_ID; bg.setAttribute("aria-hidden", "true");
        if (document.body) document.body.prepend(bg);
        else {
          // r8955: the head apply builds the layer before <body> exists, so the
          // first committed frame already has the background. It moves into
          // <body> as soon as the parser inserts it (popup/session rules
          // address it as a body descendant).
          document.documentElement.append(bg);
          const move = () => { if (document.body && bg.parentNode !== document.body) document.body.prepend(bg); };
          const adopt = typeof MutationObserver === "function" ? new MutationObserver(() => { if (!document.body) return; adopt.disconnect?.(); move(); }) : null;
          if (adopt?.observe) adopt.observe(document.documentElement, { childList: true });
          else addEventListener("DOMContentLoaded", move, { once: true });
        }
      }
      if (!bg) return;
      let video=bg.querySelector(":scope > video");
      if(!video){video=document.createElement("video");video.id="rooted-design-background-video";video.muted=true;video.loop=true;video.autoplay=true;video.playsInline=true;video.setAttribute("aria-hidden","true");bg.prepend(video);}
      const b=value.background,generation=++backgroundGeneration;
      bg.hidden=b.type==="default";
      bg.style.backgroundColor=b.color||"var(--bg)";bg.style.opacity=String((Number.isFinite(Number(b.opacity))?Number(b.opacity):100)/100);
      bg.style.backgroundImage="none";bg.style.filter="none";bg.style.transform="translateZ(0)";
      const hideVideo=()=>{if(!video.hidden){video.pause();video.removeAttribute("src");video.load();}video.hidden=true;video.style.filter="none";};
      if(b.type!=="video")hideVideo();
      if(b.type==="gradient"){
        bg.style.backgroundImage=gradientCss(b)||"none";
        if(b.blur||b.brightness!==100)bg.style.filter=`blur(${b.blur}px) brightness(${b.brightness}%)`;
      }
      // navigator.onLine на внутренних страницах CEF почти всегда false, поэтому
      // раньше любой удалённый фон (фото, GIF, видео по ссылке) пря��ался ещё до
      // попытки загрузки. Теперь ссылку всегда отдаём движку, а реальную ошибку
      // помечаем в data-media-error и повторяем попытку по событию online.
      if(remoteMedia(b.image)||remoteMedia(b.video))installOnlineHook();
      if(b.type==="image"&&b.image){
        const source=safeImageUrl(b.image),overlay=`linear-gradient(rgb(0 0 0 / ${b.overlay}%),rgb(0 0 0 / ${b.overlay}%))`;
        const remote=remoteMedia(source);
        // Удалённую картинку не перерисовываем через canvas: cross-origin canvas
        // всё равно недоступен, а GIF потерял бы анимацию.
        const animated=remote||/^data:image\/gif/i.test(source)||/\.gif(?:$|[?#])/i.test(source);
        bg.style.backgroundImage=`${overlay},url("${source}")`;
        bg.dataset.mediaError="";
        if(remote){const probe=new Image();probe.onerror=()=>{if(generation===backgroundGeneration)bg.dataset.mediaError="image";};probe.onload=()=>{if(generation===backgroundGeneration)bg.dataset.mediaError="";};probe.src=source;}
        if(!animated)rasterBackground(source,b.blur,b.brightness).then(prepared=>{if(generation!==backgroundGeneration||!prepared)return;bg.style.backgroundImage=`${overlay},url("${prepared}")`;bg.style.filter="none";bg.style.transform="translateZ(0)";});
        // r8955: the CSS filter covers the frames before the prepared raster
        // exists; a sharp, undimmed photo used to flash on every navigation.
        if(b.blur||b.brightness!==100)bg.style.filter=`blur(${b.blur}px) brightness(${b.brightness}%)`;
      }
      if(b.type==="video"&&b.video){
        const source=safeMediaUrl(b.video),overlay=`linear-gradient(rgb(0 0 0 / ${b.overlay}%),rgb(0 0 0 / ${b.overlay}%))`;
        bg.style.backgroundImage=overlay;
        if(source){
          video.hidden=false;video.preload="auto";video.muted=true;video.loop=true;video.autoplay=true;
          video.onerror=()=>{if(generation===backgroundGeneration)bg.dataset.mediaError="video";};
          video.onplaying=()=>{if(generation===backgroundGeneration)bg.dataset.mediaError="";};
          if(video.src!==source){video.src=source;try{video.load();}catch(_){}}
          video.style.objectFit=b.fit==="100% 100%"?"fill":b.fit==="auto"?"none":b.fit;video.style.objectPosition=b.position||"center";video.style.filter=`blur(${b.blur}px) brightness(${b.brightness}%)`;video.play().catch(()=>{});
        }else hideVideo();
      }
      const continuous=geometry.shared&&(b.type==="image"||b.type==="video")&&geometry.scope!=="ai"&&geometry.scope!=="popup";
      bg.dataset.continuous=continuous?"true":"false";
      if(continuous){bg.style.inset="auto";bg.style.left="calc(-1 * var(--rooted-surface-x, 0px))";bg.style.top="calc(-1 * var(--rooted-surface-y, 0px))";bg.style.width="var(--rooted-window-width, 100vw)";bg.style.height="var(--rooted-window-height, 100vh)";}
      else{const overscan=(b.type==="image"||b.type==="video")&&b.blur?Math.max(12,Math.ceil(b.blur*3)):0;bg.style.inset=overscan?`-${overscan}px`:"0";bg.style.left=bg.style.top=bg.style.width=bg.style.height="";}
      bg.style.backgroundSize=b.fit;bg.style.backgroundPosition=b.position;bg.style.backgroundRepeat=b.repeat;
    };
    if(document.body||document.documentElement)run();else addEventListener("DOMContentLoaded",run,{once:true});
  }

  function tagElements(scope = document) {
    if (!document.body || !scope) return;
    // Fast path for streaming UIs (chat replies, lists): most inserted nodes
    // contain no designable element, so one combined query skips the
    // per-selector loop. An invalid combined selector falls back to it.
    if (scope !== document && scope.nodeType === 1) {
      try {
        if (!scope.matches(ALL_ELEMENTS) && !scope.querySelector(ALL_ELEMENTS)) return;
      } catch (_) {}
    }
    for (const [id, selector] of Object.entries(ELEMENTS)) {
      try {
        const nodes = [];
        if (scope.nodeType === 1 && scope.matches(selector)) nodes.push(scope);
        if (scope.querySelectorAll) nodes.push(...scope.querySelectorAll(selector));
        for (const node of nodes) {
          const ids = new Set((node.dataset.rootedElement || "").split(/\s+/).filter(Boolean));
          ids.add(id); node.dataset.rootedElement = [...ids].join(" ");
        }
      } catch (_) {}
    }
  }

  let state = normalize(DEFAULT), loaded = false, applying = false, observer = null;
  const listeners = new Set();
  // Separate ephemeral channel: never merge module overlays into `state`,
  // cached design, profile exports, save() or optimistic revisions.
  let moduleOverlays = [];
  function renderModuleDesign() {
    if (window.RootedScopedDesign) window.RootedScopedDesign.render(
      document, moduleOverlays, document.documentElement.dataset.rootedScope || "", ELEMENTS);
  }
  window.__rootedApplyModuleDesign = function(overlays) {
    moduleOverlays = Array.isArray(overlays) ? overlays : [];
    renderModuleDesign();
  };
  function cache(value) { try { localStorage.setItem(CACHE_KEY, JSON.stringify(value)); } catch (_) {} }
  function readCache() { try { return JSON.parse(localStorage.getItem(CACHE_KEY) || "null"); } catch (_) { return null; } }
  let nativeRevision = -1;
  let loadPending = null;
  // §15 diagnostics: the last applies (source, revision, scope, theme) stay
  // inspectable as window.__rootedDesignLog without spamming the console.
  const applyLog = [];
  Object.defineProperty(window, "__rootedDesignLog", { value: applyLog, configurable: true });
  function apply(input, options = {}) {
    const report = validate(input);
    if (!report.valid) throw new Error(report.errors.join("\n"));
    const authority = R.native && ['native','native-event','save','reset','profile-save','profile-activate'].includes(options.source);
    // Once the native design is known, a cached/default copy must never win
    // mid-session (the "random default theme" flash in the AI panel).
    if (R.native && nativeRevision >= 0 && ['startup-cache','fallback','cache','storage'].includes(options.source)) return clone(state);
    applyLog.push({ at: Date.now(), source: options.source || "apply", revision: report.value.revision, theme: report.value.appearance?.theme, accent: report.value.appearance?.accent });
    if (applyLog.length > 40) applyLog.shift();
    if (authority && report.value.revision < nativeRevision) return clone(state);
    if (authority && ['native','native-event'].includes(options.source) && report.value.revision === nativeRevision) return clone(state);
    // 8.9.9.8: the first native design lands after the first frame; without this
    // every token-coloured border/background faded in from the default theme
    // (a visible 180 ms flash on each internal page and the AI panel).
    const boot = authority && nativeRevision < 0;
    if (boot) {
      const html = document.documentElement;
      html.classList.add("rooted-design-boot");
      requestAnimationFrame(() => requestAnimationFrame(() => html.classList.remove("rooted-design-boot")));
    }
    if (authority) nativeRevision = report.value.revision;
    state = report.value;
    const resolved = effective(state), value = resolved.value;
    applying = true;
    R.applyAppearance(value.appearance, options.cache !== false);
    applying = false;
    const root = document.documentElement;
    root.dataset.rootedDesign = "v1";
    writtenScope = resolved.scope;
    root.dataset.rootedScope = resolved.scope;
    if (!document.body && !bodyRetryScheduled) {
      bodyRetryScheduled = true;
      addEventListener("DOMContentLoaded", () => { bodyRetryScheduled = false; try { apply(state, { source: "body", cache: false }); } catch (_) {} }, { once: true });
    }
    root.dataset.rootedTabs = value.layout.tabsPosition;
    root.dataset.rootedDensity = value.density;
    root.dataset.rootedBackground = value.background.type;
    syncChromeBackground(resolved.scope);
    let style = document.getElementById(STYLE_ID);
    if (!style) { style = document.createElement("style"); style.id = STYLE_ID; (document.head || root).append(style); }
    // The <body> re-apply usually compiles the same sheet as the head apply;
    // rewriting identical text would still force a full style recalc.
    const sheet = cssFor(value) + `
/* Tab viewport scrolls, but never paints a scrollbar (including hover/animation). */
html:has(body.chrome){overflow:hidden!important}
body.chrome #tabs,body.chrome #tabs:hover{scrollbar-width:none!important}
body.chrome #tabs::-webkit-scrollbar,body.chrome #tabs:hover::-webkit-scrollbar{display:none!important;width:0!important;height:0!important}
`;
    if (style.textContent !== sheet) style.textContent = sheet;
    // The native pre-paint copy must not outlive the compiled theme: its
    // !important tokens would freeze live theme switches until a reload.
    document.getElementById("rooted-boot")?.remove();
    renderModuleDesign();
    const sharedBackground = !state.scopes?.chrome?.background && !state.scopes?.newtab?.background;
    updateBackground(value, { scope: resolved.scope, shared: sharedBackground });
    tagElements();
    // Observe only once <body> exists: a head-time observer would queue every
    // node the parser inserts, although the <body> re-apply tags them anyway.
    if (!observer && document.body) {
      let pending = false; const added = new Set();
      observer = new MutationObserver((records) => {
        for (const record of records) for (const node of record.addedNodes) if (node.nodeType === 1 || node.nodeType === 11) added.add(node);
        if (!pending && added.size) { pending = true; requestAnimationFrame(() => { pending = false; const batch = new Set(added); added.clear(); for (const node of batch) { let nested = false; for (let up = node.parentNode; up && !nested; up = up.parentNode) nested = batch.has(up); if (!nested && node.isConnected !== false) tagElements(node); } }); }
      });
      observer.observe(document.documentElement, { childList: true, subtree: true });
    }
    if (!R.native && options.cache !== false) cache(state);
    if (authority || options.source === 'fallback') document.documentElement.style.removeProperty('visibility');
    const detail = { design: clone(state), scope: resolved.scope, warnings: report.warnings, source: options.source || "apply" };
    dispatchEvent(new CustomEvent("rooted-design", { detail }));
    listeners.forEach((fn) => { try { fn(detail); } catch (_) {} });
    return clone(state);
  }

  function load() {
    if (loadPending) return loadPending;
    loadPending = (async () => {
      try {
        if (R.native) apply(await R.json({ cmd: "designGet" }), { source: "native" });
        else { const cached = readCache(); if (cached) apply(cached, { source: "cache" }); }
      } catch (error) {
        console.warn("ROOTED Design load:", error);
        if (nativeRevision < 0) apply(R.native ? DEFAULT : readCache() || DEFAULT, { source: "fallback" });
      }
      loaded = true;
      return clone(state);
    })().finally(() => { loadPending = null; });
    return loadPending;
  }

  async function save(input = state, options = {}) {
    const report = validate(input);
    if (!report.valid) throw new Error(report.errors.join("\n"));
    let next = report.value;
    if (R.native) {
      try {
        next = await R.json({ cmd: "designSet", design: next, expectedRevision: state.revision });
      } catch (error) {
        if (/revision/i.test(error.message || "")) await load();
        throw error;
      }
    } else {
      next.revision = state.revision + 1;
    }
    return apply(next, { source: R.native ? "save" : (options.source || "save") });
  }

  async function reset() {
    if (R.native) return apply(await R.json({ cmd: "designReset", expectedRevision: state.revision }), { source: "reset" });
    const next = clone(DEFAULT); next.revision = state.revision + 1; return apply(next, { source: "reset" });
  }
  let profileState = null;
  function fallbackProfiles() {
    try { return JSON.parse(localStorage.getItem(PROFILE_CACHE_KEY) || "null") || { revision: 0, active: "", profiles: [] }; }
    catch (_) { return { revision: 0, active: "", profiles: [] }; }
  }
  function writeFallbackProfiles(value) { try { localStorage.setItem(PROFILE_CACHE_KEY, JSON.stringify(value)); } catch (_) {} return value; }
  async function profiles() {
    profileState = R.native ? await R.json({ cmd: "designProfilesGet" }) : fallbackProfiles();
    return clone(profileState);
  }
  async function saveProfile(name, id = "") {
    if (R.native) { const response=await R.json({cmd:"designProfileSave",id,name:cleanString(name||state.meta.name,120),design:state,expectedRevision:state.revision});profileState=response.profiles;apply(response.design,{source:"profile-save"}); }
    else {
      const store = fallbackProfiles(), profileId = id || crypto.randomUUID(), now = Math.floor(Date.now() / 1000);
      const entry = { id: profileId, name: cleanString(name || state.meta.name, 120), updatedAt: now, design: clone(state) };
      const index = store.profiles.findIndex((x) => x.id === profileId); if (index < 0) store.profiles.push(entry); else store.profiles[index] = entry;
      store.active = profileId; store.revision++; profileState = writeFallbackProfiles(store);
    }
    return clone(profileState);
  }
  async function activateProfile(id) {
    if (R.native) {
      const result = await R.json({ cmd: "designProfileActivate", id, expectedRevision: state.revision });
      profileState = result.profiles; apply(result.design, { source: "profile-activate" });
    } else {
      const store = fallbackProfiles(), entry = store.profiles.find((x) => x.id === id); if (!entry) throw new Error("Профиль не найден");
      const next = clone(entry.design); next.revision = state.revision + 1; apply(next, { source: "profile-activate" }); store.active = id; store.revision++; profileState = writeFallbackProfiles(store);
    }
    return { design: clone(state), profiles: clone(profileState) };
  }
  async function renameProfile(id, name) {
    if (R.native) profileState = await R.json({ cmd: "designProfileRename", id, name: cleanString(name, 120) });
    else { const store = fallbackProfiles(), entry = store.profiles.find((x) => x.id === id); if (!entry) throw new Error("Профиль не найден"); entry.name = cleanString(name, 120); entry.updatedAt = Math.floor(Date.now() / 1000); store.revision++; profileState = writeFallbackProfiles(store); }
    return clone(profileState);
  }
  async function deleteProfile(id) {
    if (R.native) profileState = await R.json({ cmd: "designProfileDelete", id });
    else { const store = fallbackProfiles(); store.profiles = store.profiles.filter((x) => x.id !== id); if (store.active === id) store.active = ""; store.revision++; profileState = writeFallbackProfiles(store); }
    return clone(profileState);
  }
  function patch(partial, options = {}) {
    const next = merge(state, partial); return options.save ? save(next, options) : apply(next, { source: options.source || "patch" });
  }
  function replace(input, options = {}) { return options.save ? save(input, options) : apply(input, { source: options.source || "replace" }); }
  function preview(input) { return apply(input, { source: "preview", cache: false }); }
  function exportTheme(options = {}) {
    const out = clone(state); delete out.revision;
    if (options.withoutImage && out.background) { out.background.image = ""; out.background.video = ""; }
    return JSON.stringify(out, null, 2);
  }
  function downloadTheme(filename) {
    const safe = (filename || state.meta.name || "rooted-theme").replace(/[^\p{L}\p{N}._-]+/gu, "-").replace(/^-+|-+$/g, "") || "rooted-theme";
    const blob = new Blob([exportTheme()], { type: "application/json" });
    const url = URL.createObjectURL(blob), a = document.createElement("a");
    a.href = url; a.download = safe.endsWith(".rooted-theme.json") ? safe : safe + ".rooted-theme.json";
    a.click(); setTimeout(() => URL.revokeObjectURL(url), 1000);
  }
  function importTheme(text) {
    let parsed; try { parsed = JSON.parse(String(text)); } catch (e) { throw new Error("Theme JSON: " + e.message); }
    const report = validate(parsed); if (!report.valid) throw new Error(report.errors.join("\n")); return report;
  }
  function selector(id) { if (!ELEMENTS[id]) throw new Error("Unknown Rooted element: " + id); return ELEMENTS[id]; }
  function compile(input = state, scope = "") { const normalized=normalize(input);return cssFor(effective(normalized,scope).value); }

  function inspect(target) {
    const node = target instanceof Element ? target : document.elementFromPoint(Number(target?.x) || 0, Number(target?.y) || 0);
    if (!node) return null;
    const ids = [];
    for (const [id, sel] of Object.entries(ELEMENTS)) { try { if (node.matches(sel) || node.closest(sel)) ids.push(id); } catch (_) {} }
    return { tag: node.tagName.toLowerCase(), id: node.id || "", classes: [...node.classList], rooted: ids, box: node.getBoundingClientRect().toJSON() };
  }
  function subscribe(callback) { if (typeof callback !== "function") throw new TypeError("callback must be a function"); listeners.add(callback); return () => listeners.delete(callback); }
  let appearanceSync = Promise.resolve();
  function setAppearance(appearance) {
    if (applying) return appearanceSync;
    const desired = clone(appearance), next = merge(state, { appearance: desired });
    apply(next, { source: "appearance" });
    // Serialize rapid clicks so two controls never write the same revision.
    appearanceSync = appearanceSync.catch(() => {}).then(() =>
      save(merge(state, { appearance: desired }), { source: "appearance" })
    ).catch((e) => console.warn("Design appearance sync:", e));
    return appearanceSync;
  }

  window.RootedDesign = Object.freeze({
    api: API, version: 1, defaults: () => clone(DEFAULT), get: () => clone(state),
    loaded: () => loaded, load, validate, normalize, apply, preview, patch, replace,
    save, commit: save, reset, import: importTheme, export: exportTheme,
    download: downloadTheme, selector, elements: () => clone(ELEMENTS), inspect,
    subscribe, setAppearance, scopes: () => clone(SCOPES), gradientCss, compile, effective,
    profiles, saveProfile, activateProfile, renameProfile, deleteProfile,
  });

  const cached = R.native ? null : readCache();
  if (cached) { try { apply(cached, { source: "startup-cache" }); } catch (_) {} }
  // r8955: the scheme handler inlines the current design (the designGet
  // payload). Applying it here, before the first frame, removes the hidden
  // wait for the IPC round-trip; without it the old path stays as fallback.
  let booted = false;
  if (R.native) {
    try {
      const boot = document.getElementById("rooted-design-boot");
      if (boot) { const value = JSON.parse(boot.textContent || "null"); boot.remove(); if (value && typeof value === "object") { apply(value, { source: "native" }); booted = loaded = true; } }
    } catch (_) { booted = false; }
  }
  if (R.native && !booted) document.documentElement.style.visibility = 'hidden';
  addEventListener("rooted-native", (e) => {
    if (e.detail?.type !== "settingsChanged") return;
    window.__rootedApplyModuleDesign(e.detail.moduleDesignOverrides);
    if (e.detail.design && typeof e.detail.design === "object") {
      try { apply(e.detail.design, { source: "native-event" }); loaded = true; return; } catch (_) {}
    }
    load();
  });
  addEventListener("storage", (e) => { if (!R.native && e.key === CACHE_KEY && e.newValue) { try { apply(JSON.parse(e.newValue), { source: "storage", cache: false }); } catch (_) {} } });
  // A fresh load is already current (inline boot or the load() below); only a
  // back/forward-cache restore can carry a stale design.
  addEventListener('pageshow', (e) => { if (R.native && (!booted || e.persisted)) load(); });
  document.addEventListener('visibilitychange', () => { if (R.native && document.visibilityState === 'visible') load(); });
  // 8.9.10.16: OSR pages are no longer marked hidden between shows (osr_surface.h
  // SetHidden), so the native side announces each show instead.
  addEventListener('rooted-osr-shown', () => { if (R.native) load(); });
  // Begin in <head>, before the first body paint, rather than after DOMContentLoaded.
  if (!booted) load();
})();
