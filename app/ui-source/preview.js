(() => {
  "use strict";
  const tr = (key, fallback, params) => window.RootedI18n?.t(key, params) ?? fallback;
  const $ = (id) => document.getElementById(id),
    modal = $("previewModal"),
    now = Math.floor(Date.now() / 1000),
    titles = {
      welcome: "ROOTED",
      newtab: "Новая вкладка",
      settings: "Настройки",
      design: "Дизайн",
      automation: "Automation API",
      modules: "Модули",
      history: "История",
      bookmarks: "Закладки",
      downloads: "Загрузки",
      hotkeys: "Горячие клавиши",
      import: "Импорт данных",
      passwords: "Пароли",
      shields: "Блокировщик",
      providers: "Провайдеры ИИ",
    };
  const tabTitle = (section) => section === "welcome" || !Object.hasOwn(titles, section)
    ? titles[section] : tr("preview.tab." + section, titles[section]);
  addEventListener("rooted-locale", () => {
    // Never replace a website's title or any sample/user content.
    for (const tab of tabs || []) {
      const section = routeFor(tab.url);
      if (section !== "external" && tabTitle(section)) tab.title = tabTitle(section);
    }
    if (tabs) renderChrome();
  });
  const notionUrl = "https:" + "//www.notion.so/";
  const firstBookmarks = [
    { u: "https://github.com/", t: "GitHub" },
    { u: "https://www.figma.com/", t: "Figma — проекты" },
    { u: "https://developer.mozilla.org/", t: "MDN Web Docs" },
    { u: notionUrl, t: "Notion — идеи и заметки" },
    { u: "https://wikipedia.org/", t: "Wikipedia" },
  ];
  const firstHistory = [
    { u: "https://www.figma.com/", t: "Figma — рабочий файл", at: now - 180 },
    { u: "https://github.com/", t: "GitHub — избранные репозитории", at: now - 1200 },
    {
      u: "https://developer.mozilla.org/en-US/docs/Web/CSS/CSS_grid_layout",
      t: "CSS Grid Layout — MDN",
      at: now - 3600,
    },
    { u: notionUrl, t: "Notion — идеи и заметки", at: now - 8000 },
    { u: "https://wikipedia.org/", t: "Typography — Wikipedia", at: now - 86400 },
    {
      u: "https://github.com/chromiumembedded/cef",
      t: "Chromium Embedded Framework",
      at: now - 90000,
    },
  ];
  const PREVIEW_HOTKEYS = [["new_tab","Новая вкладка","Ctrl+T"],["close_tab","Закрыть вкладку","Ctrl+W"],["reopen_closed_tab","Вернуть закрытую вкладку","Ctrl+Shift+T"],["new_window","Новое окно","Ctrl+N"],["new_private_window","Новое приватное окно","Ctrl+Shift+N"],["cycle_tabs","Следующая вкладка","Ctrl+Tab"],["focus_omnibox","Фокус на адресной строке","Ctrl+L"],["bookmark_page","Добавить страницу в закладки","Ctrl+D"],["open_history","Открыть историю","Ctrl+H"],["open_downloads","Открыть загрузки","Ctrl+J"],["toggle_ai","Показать или скрыть ИИ","Ctrl+Shift+A"],["focus_search","Поиск на странице","Ctrl+F"],["zoom_in","Увеличить масштаб","Ctrl+Plus"],["zoom_out","Уменьшить масштаб","Ctrl+Minus"],["print_page","Печать страницы","Ctrl+P"]];
  const downloads = [
    {
      id: 1,
      name: "ROOTED — interface-kit.zip",
      path: "C:\\Users\\You\\Downloads\\RootedBrowser\\interface-kit.zip",
      at: now - 900,
    },
    {
      id: 2,
      name: "Логотип — версия 04.png",
      path: "C:\\Users\\You\\Downloads\\RootedBrowser\\logo-v04.png",
      at: now - 3600,
    },
    {
      id: 3,
      name: "Заметки по интерфейсу.pdf",
      path: "C:\\Users\\You\\Downloads\\RootedBrowser\\interface-notes.pdf",
      at: now - 86400,
    },
    {
      id: 4,
      name: "design-tokens.json",
      path: "C:\\Users\\You\\Downloads\\RootedBrowser\\design-tokens.json",
      at: now - 172800,
    },
  ];
  let bookmarks,
    history,
    settings,
    tabs,
    active,
    nextId,
    route,
    renderCount = 0,
    maximized = false,
    noteTimer;
  function notice(text) {
    $("previewNote").textContent = text;
    $("previewNote").hidden = false;
    clearTimeout(noteTimer);
    noteTimer = setTimeout(() => ($("previewNote").hidden = true), 4400);
  }
  let previewHash = "", welcomePending = true;
  function previewLocale() {
    const requested = window.__ROOTED_LOCALE__;
    if (["ru-RU", "en-US"].includes(requested)) return requested;
    try {
      return localStorage.getItem("rooted.locale.v1") === "ru-RU" ? "ru-RU" : "en-US";
    } catch (_) { return "en-US"; }
  }
  function prelude(section) {
    return (
      "<script>window.__ROOTED_LOCALE__=" + JSON.stringify(settings.locale) +
      ";window.__ROOTED_AI_TEST__=o=>parent.RootedPreview.aiRequest(o);window.__ROOTED_PREVIEW_RPC__=o=>parent.RootedPreview.request(o,window);window.__ROOTED_PREVIEW_TAB__=" +
      JSON.stringify(section) +
      ";window.__ROOTED_PREVIEW_COUNT__=" +
      JSON.stringify(tabs.length) +
      ";window.__ROOTED_PREVIEW_HOSTS__=" +
      JSON.stringify(tabs.map((t) => { try { return new URL(t.url).hostname.replace(/^www\./, ""); } catch (_) { return ""; } }).filter(Boolean).slice(0, 4).join(",")) +
      ";window.__ROOTED_PREVIEW_HASH__=" +
      JSON.stringify(previewHash) +
      ";window.__ROOTED_PREVIEW_LOGO__=" +
      JSON.stringify(ROOTED_LOGO) +
      ";<\/script>"
    );
  }
  function doc(name, section) {
    return ROOTED_PAGES[name].replace("<head>", "<head>" + prelude(section));
  }
  function renderChrome() {
    const w = $("chromeFrame").contentWindow;
    if (!w?.__rootedEvent) return;
    w.__rootedEvent({
      type: "tabs",
      active,
      tabs: tabs.map((t) => ({
        ...t,
        canBack: false,
        canForward: false,
        loading: false,
        star: bookmarks.some((b) => b.u === t.url),
      })),
      bookmarks,
      showBar: settings.showBar === "1",
    });
    w.__rootedEvent({ type: "winstate", maximized });
    const h = settings.showBar === "1" ? 90 : 64;
    $("chromeFrame").style.height = h + "px";
    $("chromeFrame").style.flexBasis = h + "px";
  }
  function routeFor(url) {
    try {
      const u = new URL(url);
      if (u.protocol !== "rooted:") return "external";
      if (["history", "bookmarks", "downloads", "settings", "design", "automation", "modules", "hotkeys", "import", "passwords", "shields", "providers"].includes(u.hostname)) return u.hostname;
      const f = u.pathname.split("/").pop();
      if (f === "data.html")
        return u.searchParams.get("tab") === "bookmarks" ? "bookmarks" : "history";
      return (
        { "import.html": "import", "welcome.html": "welcome", "settings.html": "settings", "design.html": "design", "automation.html": "automation", "modules.html": "modules", "downloads.html": "downloads", "newtab.html": "newtab", "providers.html":"providers" }[
          f
        ] || "newtab"
      );
    } catch (_) {
      return "external";
    }
  }
  function renderContent(section) {
    route = section;
    renderCount++;
    const file = {
      welcome: "welcome.html",
      newtab: "newtab.html",
      history: "data.html",
      bookmarks: "data.html",
      settings: "settings.html",
      design: "design.html",
      automation: "automation.html",
      modules: "modules.html",
      providers: "providers.html",
      downloads: "downloads.html",
      hotkeys: "hotkeys.html",
      import: "import.html",
      passwords: "password-manager.html",
      shields: "shields.html",
    }[section];
    if (file) {
      $("contentFrame").srcdoc = doc(file, section);
      return;
    }
    const hint = tr("preview.externalDescription", "В настоящем ROOTED здесь откроется сайт или результаты поиска. В предпросмотре внешние страницы не загружаются.");
    const button = tr("preview.goNew", "На новую вкладку");
    const text = String(tabs.find((t) => t.id === active)?.url || tr("preview.external", "Внешняя страница")).replace(
      /[&<>"']/g,
      (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c],
    );
    $("contentFrame").srcdoc =
      '<!doctype html><html lang="' + settings.locale + '"><head><meta charset="utf-8"><style>body{margin:0;min-height:100vh;background:#131916;color:#edf1ec;font:16px/1.5 system-ui;display:grid;place-items:center}main{padding:32px;max-width:620px;overflow-wrap:anywhere}h1{font-size:28px;font-weight:500}p{color:#a2ada5}button{min-height:44px;padding:10px 16px;border:0;border-radius:8px;background:#b6e9c7;color:#172d1f;font:14px system-ui;cursor:pointer}</style></head><body><main><p>Внешняя страница · предпросмотр</p><h1>' +
      text +
      "</h1><p>" + hint + "</p><button onclick=\"parent.RootedPreview.navigate('rooted://app/newtab.html')\">" + button + "</button></main></body></html>";
  }
  function navigate(url) {
    const t = tabs.find((x) => x.id === active);
    if (!t) return;
    const section = routeFor(url);
    // Ctrl K palette hand-off (#rooted-palette / #rooted-find): srcdoc has no hash of its own.
    previewHash = String(url).includes("#") ? String(url).split("#").slice(1).join("#") : "";
    t.url = String(url).split("#")[0];
    let host;
    try {
      host = new URL(url).hostname;
    } catch (_) {
      host = url;
    }
    t.title = tabTitle(section) || host;
    renderChrome();
    renderContent(section);
  }
  function popup(name) {
    if (modal.open) modal.close();
    modal.classList.toggle("menu", name === "menu");
    modal.classList.toggle("downloads-popup", name === "downloads-popup");
    modal.classList.toggle("session", name === "session");
    modal.style.width = name === "downloads-popup" ? "380px" : name === "menu" ? "320px" : name === "session" ? "100vw" : "460px";
    modal.style.height = name === "downloads-popup" ? "430px" : name === "menu" ? "404px" : name === "session" ? "68px" : "260px";
    $("popupFrame").srcdoc = doc(name + ".html", name);
    modal.showModal();
    $("popupFrame").focus();
  }
  function updateAppearance(value) {
    const theme = ["dark", "light", "system"].includes(value.theme) ? value.theme : "dark",
      accent = ["mint", "ice", "sand", "lilac"].includes(value.accent) ? value.accent : "mint";
    document.documentElement.dataset.theme =
      theme === "system"
        ? matchMedia("(prefers-color-scheme: dark)").matches
          ? "dark"
          : "light"
        : theme;
    document.documentElement.dataset.accent = accent;
    for (const id of ["chromeFrame", "contentFrame", "popupFrame"]) {
      try {
        $(id).contentWindow.RootedUI?.applyAppearance({ theme, accent }, true);
      } catch (_) {}
    }
  }
  function reset() {
    bookmarks = firstBookmarks.map((x) => ({ ...x }));
    history = firstHistory.map((x) => ({ ...x }));
    settings = { search: "ddg", showBar: "1", locale: previewLocale() };
    welcomePending = true;
    tabs = [
      { id: 1, title: tabTitle("newtab"), url: "rooted://app/newtab.html" },
      { id: 2, title: "GitHub", url: "https://github.com/" },
      { id: 3, title: "MDN Web Docs", url: "https://developer.mozilla.org/" },
    ];
    active = 1;
    nextId = 4;
    route =
      window.ROOTED_PREVIEW_ROUTE ||
      new URL(location.href).searchParams.get("page") ||
      "newtab";
    if (!ROOTED_PAGES[({ welcome: "welcome.html", automation: "automation.html", modules: "modules.html", settings: "settings.html", design: "design.html", history: "data.html", bookmarks: "data.html", downloads: "downloads.html", newtab: "newtab.html", hotkeys: "hotkeys.html", import: "import.html", passwords: "password-manager.html", shields: "shields.html", providers: "providers.html" })[route]])
      route = "newtab";
    if (route !== "newtab") {
      tabs[0].url = route === "welcome" ? "rooted://app/welcome.html" : "rooted://" + route;
      tabs[0].title = tabTitle(route);
    }
    if (modal.open) modal.close();
    renderChrome();
    renderContent(route);
  }
  let previewNotifications={revision:0,desktop:true,always:false,includeTitle:false,includeSummary:false,telegram:{enabled:false,hasToken:false},discord:{enabled:false,hasToken:false,targetType:'channel'}};
  let previewAutomation={revision:1,enabled:true,preferredPort:19377,port:19377,endpoint:"ws://127.0.0.1:19377",clients:1,cdpEnabled:false,cdpPreferredPort:9222,cdpPort:0,restartRequired:false};
  let previewModules={apiVersion:1,folder:"%LOCALAPPDATA%\\Rooted\\modules",log:"%LOCALAPPDATA%\\Rooted\\modules.log",hostRunning:true,logTail:"18:01:12 [info] example.settings-counter: running\n18:01:12 [info] example.privacy-headers: disabled\n18:01:11 [info] host: module host connected",modules:[
    {id:"example.settings-counter",name:"Settings Counter",version:"1.0.0",status:"enabled",enabled:true,trusted:true,crashed:false,valid:true,compatible:true,badge:"12",manifest:{description:"Считает завершённые переходы и показывает все типы безопасных настроек.",permissions:["events","dom","storage","settings","ui"],settings:[{key:"enabled",type:"bool",label:"Считать переходы",description:"Обновлять счётчик после загрузки страницы",default:true},{key:"mode",type:"select",label:"Режим",description:"Какие страницы учитывать",options:["all","web","secure"],default:"web"},{key:"limit",type:"number",label:"Лимит",description:"Максимальное значение badge",min:1,max:999,default:99},{key:"accent",type:"color",label:"Цвет",description:"Цвет уведомлений",default:"#B6E9C7"},{key:"prefix",type:"string",label:"Префикс",description:"Короткая подпись перед числом",default:"Навигации"}]},values:{enabled:true,mode:"web",limit:99,accent:"#B6E9C7",prefix:"Навигации"}},
    {id:"example.privacy-headers",name:"Privacy Headers",version:"1.0.0",status:"disabled",enabled:false,trusted:true,crashed:false,valid:true,compatible:true,badge:"",manifest:{description:"Добавляет разрешённые privacy-заголовки к web-запросам.",permissions:["interceptor"],settings:[]},values:{}},
    {id:"broken.demo",name:"Broken demo",version:"0.0.0",status:"manifest-error",enabled:false,trusted:false,crashed:false,valid:false,compatible:false,badge:"",error:"manifest.json: поле id имеет недопустимый формат",values:{}}
  ]};
  async function request(o, source) {
    if(o.cmd==='notificationsGet')return structuredClone(previewNotifications);
    if(o.cmd==='notificationsSave'){for(const k of ['desktop','always','includeTitle','includeSummary'])previewNotifications[k]=!!o.config?.[k];previewNotifications.revision++;return {};}
    if(o.cmd==='notificationsTest')return {ok:false,message:tr("preview.notifications", "Демо: сообщение не отправлялось. Подключение бота и настоящий тест доступны только в Windows-сборке.")};
    switch (o.cmd) {
      case "aiToggle": $("aiFrame").hidden=!$("aiFrame").hidden;return {};
      case "downloadsToggle": popup("downloads-popup");return {};
      case "downloadsClose": if(modal.open)modal.close();return {};
      case "ready":
        renderChrome();
        return {};
      case "automationGet":
        return structuredClone(previewAutomation);
      case "automationCatalog":
        return structuredClone(ROOTED_PHASE6_CATALOG);
      case "automationReveal":
        return {token:"PREVIEW_TOKEN_NOT_REAL"};
      case "automationSave": {
        const next=o.config||{};
        previewAutomation={...previewAutomation,enabled:!!next.enabled,preferredPort:Number(next.preferredPort||19377),cdpEnabled:!!next.cdpEnabled,cdpPreferredPort:Number(next.cdpPreferredPort||9222),revision:previewAutomation.revision+1};
        previewAutomation.restartRequired=previewAutomation.preferredPort!==previewAutomation.port||previewAutomation.cdpEnabled!==!!previewAutomation.cdpPort||previewAutomation.cdpPreferredPort!==(previewAutomation.cdpPort||previewAutomation.cdpPreferredPort);
        return structuredClone(previewAutomation);
      }
      case "automationRotateToken":
        previewAutomation.revision++;
        return {...structuredClone(previewAutomation),token:"PREVIEW_TOKEN_ROTATED_NOT_REAL"};
      case "automationRestart":
        notice(tr("preview.restart", "Демо: в Windows-сборке ROOTED перезапустится с сохранёнными портами."));
        return {};
      case "modulesList":
      case "modulesRescan":
        return structuredClone(previewModules);
      case "moduleEnable":
      case "moduleDisable": {
        const module=previewModules.modules.find((item)=>item.id===o.id);
        if(!module)throw new Error("Module not found");
        module.enabled=o.cmd==="moduleEnable";module.trusted=module.trusted||module.enabled;module.status=module.enabled?"enabled":"disabled";
        return structuredClone(previewModules);
      }
      case "moduleDelete":
        previewModules.modules=previewModules.modules.filter((item)=>item.id!==o.id);
        return structuredClone(previewModules);
      case "moduleSettingSet": {
        const module=previewModules.modules.find((item)=>item.id===o.id);
        if(!module)throw new Error("Module not found");
        module.values=module.values||{};module.values[o.key]=o.value;
        return {};
      }
      case "modulesOpenFolder":
      case "modulesOpenLog":
        notice(tr("preview.path", "Демо: путь откроется только в Windows-сборке ROOTED."));
        return {};
      case "newtabData":
        return {
          top: bookmarks,
          stats: { trackers: 1248, sites: 36, bookmarks: bookmarks.length },
        };
      case "historyList":
        return {
          v: history.filter((x) =>
            (x.u + " " + x.t).toLowerCase().includes(String(o.q || "").toLowerCase()),
          ),
        };
      case "bookmarksList":
        return {
          b: bookmarks.filter((x) =>
            (x.u + " " + x.t).toLowerCase().includes(String(o.q || "").toLowerCase()),
          ),
        };
      case "hotkeysList":
        return { bindings: PREVIEW_HOTKEYS.map(([action, label, keys]) => ({ id: action, action, label, keys, enabled: true, custom: false })) };
      case "downloadsList":
        return { d: downloads };
      case "defaultBrowserState":
        return { state: "unregistered", current: "", version: "preview" };
      case "defaultBrowserOpen":
        return { opened: false };
      case "welcomeStatus":
        return { pending: welcomePending, locale: settings.locale };
      case "welcomeTheme": {
        if (!welcomePending || !["dark", "light", "system"].includes(o.theme)) throw new Error("Invalid theme");
        const current = source.RootedDesign.get();
        if (current.revision !== o.expectedRevision) throw new Error("revision-conflict");
        const appearance = { ...current.appearance, theme: o.theme };
        updateAppearance(appearance);
        return { ...current, revision: current.revision + 1, appearance };
      }
      case "welcomeDone":
        if (!welcomePending || !["import", "skip"].includes(o.action)) throw new Error("Invalid choice");
        welcomePending = false;
        return { done: true };
      case "setupHandoff":
        return { present: false };
      case "setupHandoffDone":
        return {};
      case "aiVoiceStatus":
        return { helper: false, models: { small: { present: false, size: 0 }, base: { present: false, size: 0 } } };
      case "aiVoiceDownload": case "aiVoiceCancel": case "aiVoiceRemove":
        notice(tr("preview.model", "Загрузка модели распознавания доступна в настоящем ROOTED."));
        return {};
      case "mcpList":
        // Settings loads the list in the background. Preview has no servers
        // or presets and cannot determine native runtime availability.
        return { servers: [], presets: [] };
      case "settingsData":
        return { ...settings };
      case "setSetting":
        if (o.k === "locale") {
          if (!["en-US","ru-RU"].includes(o.v)) throw new RangeError("Unsupported locale");
          settings.locale = o.v;
          try { localStorage.setItem("rooted.locale.v1", o.v); } catch (_) {}
          window.RootedI18n?.setLocale(o.v);
          for (const frame of document.querySelectorAll("iframe")) {
            const w = frame.contentWindow;
            if (w?.RootedI18n) w.dispatchEvent(new w.CustomEvent("rooted-native", {
              detail: { type: "settingsChanged", locale: o.v, design: w.RootedDesign?.get() },
            }));
          }
          return {locale:o.v};
        }
        settings[o.k] = o.v;
        renderChrome();
        if (o.k === "aiChatStyle") previewAiLayout();
        return {};
      case "bookmarkRemove": {
        const before=bookmarks.length;bookmarks=bookmarks.filter(b=>b.u!==o.url);renderChrome();return {removed:bookmarks.length!==before,starred:false};
      }
      case "bookmarkToggle": {
        const i = bookmarks.findIndex((x) => x.u === o.url);
        if (i < 0) bookmarks.push({ u: o.url, t: o.title || o.url, f: o.fav || "" });
        else bookmarks.splice(i, 1);
        renderChrome();
        return {};
      }
      case "historyRemove":
        history = history.filter((x) => x.u !== o.url);
        return {};
      case "historyClear":
        history = [];
        return {};
      case "navigate":
        navigate(o.url);
        return {};
      case "activateTab":
        if (tabs.some((t) => t.id === o.id)) {
          active = o.id;
          renderChrome();
          renderContent(routeFor(tabs.find((t) => t.id === active).url));
        }
        return {};
      case "newTab": {
        const t = {
          id: nextId++,
          title: tabTitle("newtab"),
          url: o.url || "rooted://app/newtab.html",
        };
        tabs.push(t);
        active = t.id;
        renderChrome();
        renderContent(routeFor(t.url));
        return {};
      }
      case "closeTab": {
        tabs = tabs.filter((x) => x.id !== o.id);
        if (!tabs.length)
          tabs = [{ id: nextId++, title: tabTitle("newtab"), url: "rooted://app/newtab.html" }];
        if (!tabs.some((x) => x.id === active)) active = tabs[tabs.length - 1].id;
        renderChrome();
        renderContent(routeFor(tabs.find((t) => t.id === active).url));
        return {};
      }
      case "reorderTabs": {
        const order = Array.isArray(o.order) ? o.order : [];
        tabs = [
          ...order.map((id) => tabs.find((t) => t.id === id)).filter(Boolean),
          ...tabs.filter((t) => !order.includes(t.id)),
        ];
        renderChrome();
        return {};
      }
      case "popupReady":
        requestAnimationFrame(()=>$("popupFrame").contentWindow?.RootedUI?.panelMotion?.(true));
        return {};
      case "menuToggle":
        popup("menu");
        return {};
      case "menuClose":
        if (modal.open) modal.close();
        return {};
      case "closeWindow":
        popup("confirm");
        return {};
      case "closeNo":
        if (modal.open) modal.close();
        return {};
      case "closeYes":
        if (modal.open) modal.close();
        notice(tr("preview.close", "В настоящем ROOTED браузер закроется. Предпросмотр оставлен открытым."));
        return {};
      case "sessionInfo":
        return { sites: [{ host: "example.com", fav: "" }, { host: "wikipedia.org", fav: "" }] };
      case "restoreSession":
      case "discardSession":
        if (modal.open) modal.close();
        notice(
          o.cmd === "restoreSession"
            ? tr("preview.restoreSession", "Восстановление сессии: демонстрация действия.")
            : tr("preview.newSession", "Новая сессия: демонстрация действия."),
        );
        return {};
      case "maxOrRestore":
        maximized = !maximized;
        renderChrome();
        return {};
      case "__appearance":
        updateAppearance(o.value);
        return {};
      case "dragWindow":
        return {};
      case "debugPush":
        console.warn(o.err);
        return {};
      case "openDownload":
        notice(tr("preview.exampleFile", "Это пример файла. В настоящем ROOTED откроется ваш файл."));
        return {};
      default:
        notice(tr("preview.localOnly", "Действие «" + o.cmd + "» доступно в настоящем ROOTED.", { command: o.cmd }));
        return {};
    }
  }
  // AI-CHAT-STYLES-PLAN screenshots: demo chats (dialog, task, clarification,
  // error) and a demo provider. Only active after RootedPreview.aiDemo is set.
  function aiDemoImage(a, b, label) {
    const c = document.createElement("canvas"); c.width = 480; c.height = 300;
    const g = c.getContext("2d"), grad = g.createLinearGradient(0, 0, 480, 300);
    grad.addColorStop(0, a); grad.addColorStop(1, b); g.fillStyle = grad; g.fillRect(0, 0, 480, 300);
    g.fillStyle = "#ffffffcc"; g.beginPath(); g.arc(360, 90, 46, 0, 7); g.fill();
    g.fillStyle = "#0003"; g.beginPath(); g.moveTo(0, 300); g.lineTo(170, 150); g.lineTo(300, 260); g.lineTo(380, 190); g.lineTo(480, 300); g.fill();
    g.fillStyle = "#fff"; g.font = "600 28px sans-serif"; g.fillText(label, 24, 48);
    return c.toDataURL("image/png");
  }
  function aiDemoChat(kind) {
    const now = Date.now(), at = new Date(now - 60000).toISOString();
    const base = { id: "demo-" + kind, revision: 1, title: "", updatedAt: at, events: [], queue: [], plan: [], preferences: { mode: "full", reasoning: "default", display: "instant" }, draft: "", draftPageContext: true, messages: [] };
    const u = (text, extra) => ({ role: "user", text, turnStart: true, requestId: "r-" + Math.random().toString(36).slice(2), startedAt: now - 50000, completedAt: now - 20000, ...extra });
    const call = (id, name, args) => ({ role: "assistant", text: "", calls: [{ id, name, args }], kind: "openai", providerId: "demo", model: "gpt-4.1" });
    const tool = (id, name, args, data) => ({ role: "tool", callId: id, name, args, data });
    const a = (text) => ({ role: "assistant", text, kind: "openai", providerId: "demo", model: "gpt-4.1" });
    if (kind === "dialog") {
      base.title = "Сравнение ноутбуков";
      base.messages = [
        u("Сравни эти два ноутбука и покажи пример кода для расчёта цены за ГБ", { images: [{ dataUrl: aiDemoImage("#6b5cff", "#ff7ac8", "Фото"), name: "laptop.png", width: 480, height: 300, mime: "image/png" }] }),
        call("c1", "navigate", { url: "https://www.dns-shop.ru/product/laptop-1" }),
        tool("c1", "navigate", { url: "https://www.dns-shop.ru/product/laptop-1" }, { url: "https://www.dns-shop.ru/product/laptop-1", title: "Ноутбук A" }),
        call("c2", "snapshot", { url: "https://market.yandex.ru/product/laptop-2" }),
        tool("c2", "snapshot", { url: "https://market.yandex.ru/product/laptop-2" }, { url: "https://market.yandex.ru/product/laptop-2", title: "Ноутбук B" }),
        { ...a("## Итог\nОба ноутбука подходят для работы, но **B** выгоднее по цене за гигабайт памяти.\n\n| Модель | ОЗУ | SSD | Цена |\n|---|---|---|---|\n| A | 16 ГБ | 512 ГБ | 89 990 ₽ |\n| B | 32 ГБ | 1 ТБ | 104 990 ₽ |\n\n```rooted-card\n{\"type\":\"metrics\",\"title\":\"Цена за ГБ SSD\",\"items\":[{\"label\":\"Ноутбук A\",\"value\":\"176 ₽\"},{\"label\":\"Ноутбук B\",\"value\":\"103 ₽\",\"delta\":\"−41 %\"}]}\n```\n\n```python\ndef price_per_gb(price, ssd_gb):\n    return round(price / ssd_gb, 1)\n\nprint(price_per_gb(104990, 1024))\n```\n\n```followups\nКакой из них тише под нагрузкой?\nНайди скидки на ноутбук B\nСравни автономность\n```"), media: [{ kind: "image", dataUrl: aiDemoImage("#1f8f6a", "#3d7bff", "A"), name: "a.png", source: "https://www.dns-shop.ru" }, { kind: "image", dataUrl: aiDemoImage("#c97a16", "#c04bd8", "B"), name: "b.png", source: "https://market.yandex.ru" }] },
      ];
    } else if (kind === "task") {
      base.title = "Подбор билетов";
      base.plan = [{ text: "Открыть сайт перевозчика", status: "done" }, { text: "Найти рейсы на 12 ноября", status: "done" }, { text: "Сравнить цены и время", status: "running" }, { text: "Предложить лучший вариант", status: "pending" }];
      base.messages = [
        u("Найди билеты Москва — Казань на 12 ноября, утром"),
        call("t1", "navigate", { url: "https://www.rzd.ru" }),
        tool("t1", "navigate", { url: "https://www.rzd.ru" }, { url: "https://www.rzd.ru", title: "РЖД" }),
        call("t2", "askUser", { question: "Какой класс подойдёт?", options: ["Плацкарт", "Купе", "Сидячий"] }),
        { role: "tool", callId: "t2", name: "askUser", args: { question: "Какой класс подойдёт?" }, pending: true },
      ];
      base.waiting = { question: "Нашёл 6 утренних поездов. Какой класс подойдёт?", options: ["Купе", "Плацкарт", "Сидячий"], feedbackId: "f1", callId: "t2", item: { id: "q1", text: "Найди билеты", providerId: "demo", model: "gpt-4.1", mode: "full" }, createdAt: now };
    } else if (kind === "tools") {
      // Steps between tool calls with thinking — how a real agent turn looks.
      base.title = "Факты обо мне";
      const think = (text, reasoning, calls) => ({ role: "assistant", text, reasoningText: reasoning, calls, kind: "openai", providerId: "demo", model: "gpt-4.1" });
      base.messages = [
        u("расскажи обо мне факты"),
        think("Посмотрю, что есть в памяти чата о тебе.", "Нужно проверить память чата.", [{ id: "m1", name: "snapshot", args: { task: "Просмотр памяти чата", url: "rooted://memory" } }]),
        tool("m1", "snapshot", { task: "Просмотр памяти чата", url: "rooted://memory" }, { title: "Файлы памяти" }),
        think("", "Памяти мало, прочитаю траекторию.", [{ id: "m2", name: "snapshot", args: { task: "Чтение траектории чата", url: "rooted://memory/log" } }]),
        tool("m2", "snapshot", { task: "Чтение траектории чата", url: "rooted://memory/log" }, { title: "Читаю память" }),
        { ...a("В памяти чата никаких фактов о тебе не хранится — только лог инструментальных вызовов. Проверю, что можно узнать из текущего окружения."), reasoningText: "Фактов нет." },
      ];
    } else if (kind === "error") {
      base.title = "Перевод статьи";
      base.messages = [u("Переведи эту статью на русский"), { role: "error", text: "Провайдер вернул 429: превышен лимит запросов. История сохранена — можно повторить или переключиться на запасную модель." }];
      base.recovery = { id: "q2", text: "Переведи эту статью на русский", providerId: "demo", model: "gpt-4.1", mode: "full" };
    } else if (kind === "voice") {
      base.title = "Голосовое";
      base.messages = [u("Напомни, что я хотел купить к выходным", { voice: { dataUrl: "data:audio/webm;base64,GkXfo0AgQoaBAUL3gQFC8oEEQvOBCEKCQAR3ZWJtQoeBAkKFgQIYU4BnQI0VSalmQCgq17FAAw9CQE2AQAZ3aGFtbXlXQUAGd2hhbW15RIlACECPQAAAAAAAFlSua0AxrkAu14EBY8WBAZyBACK1nEADdW5khkAFVl9WUDglhohAA1ZQOIOBAeBABrCBCLqBCB9DtnVAIueBAKNAHIEAAIAwAQCdASoIAAgAAUAmJaQAA3AA/vz0AAA=", duration: 4.2, peaks: [0.2, 0.5, 0.8, 0.4, 0.9, 0.6, 0.3, 0.7, 1, 0.5, 0.4, 0.6, 0.8, 0.3, 0.2, 0.5, 0.7, 0.9, 0.4, 0.3, 0.6, 0.5, 0.2, 0.4] } }), a("Вы собирались купить **кофе**, **батарейки** и подарок для Ани.")];
    }
    return base;
  }
  function aiDemoRequest(o) {
    const demo = window.RootedPreview?.aiDemo;
    if (!demo) return undefined;
    if (o.cmd === "aiConfigGet") return { providers: [{ id: "demo", name: "OpenAI", kind: "openai", baseURL: "https://api.openai.com/v1", models: ["gpt-4.1", "gpt-4.1-mini"], enabled: true }] };
    if (o.cmd === "aiChatGet" && /^demo-/.test(o.id || "")) { const d = aiDemoChat(o.id.slice(5)); return { revision: 1, document: d }; }
    if (o.cmd === "aiChatsList") return { chats: ["dialog", "tools", "task", "error", "voice"].map((k, i) => ({ id: "demo-" + k, revision: 1, title: aiDemoChat(k).title, updatedAt: new Date(Date.now() - i * 86400000).toISOString(), agents: k === "task" ? 2 : 0 })) };
    if (o.cmd === "aiChatPut" || o.cmd === "aiChatDraft") return { revision: (o.revision || 0) + 1 };
    if (o.cmd === "aiTool" && o.op === "tabs") return { active: 1, tabs: [{ id: 1, title: "ROOTED — браузер", url: "https://rooted.example/" }, { id: 2, title: "Ноутбук B — Яндекс Маркет", url: "https://market.yandex.ru/product/laptop-2" }] };
    if (o.cmd === "aiTool" && o.op === "snapshot") return { url: "https://rooted.example/", title: "ROOTED — браузер", text: "Демо-страница" };
    return undefined;
  }
  window.RootedPreview = {
    request,
    aiDemo: '',
    aiRequest: async o=>{const demo=aiDemoRequest(o);if(demo!==undefined)return demo;if(o.cmd==='aiConfigGet')return {providers:[]};if(o.cmd==='skillsList')return {skills:[{id:'audit-module',name:'Аудит модуля',icon:'⌕',prompt:'Проверь код выбранного модуля и его permissions.',tools:['modulesReadCode','modulesAnalyzeCode']},{id:'page-brief',name:'Кратко о странице',icon:'✦',prompt:'Сделай краткое резюме активной страницы.',tools:['read','inspect']} ]};if(o.cmd==='aiResize'){const f=$('aiFrame');const w=Math.min(innerWidth,Math.max(320,Math.min(1000,Number(o.width)||410)));f.style.flex='0 0 '+w+'px';f.style.width=w+'px';return {width:w};}if(['aiReady','aiRead','aiMemoryAccess','aiBindChat','aiCheckpoint'].includes(o.cmd))return {};if(o.cmd==='aiUsageGet')return {today:{},session:{}};if(o.cmd==='aiCancel'||o.cmd==='aiMode'||o.cmd==='aiInteraction')return {};if(o.cmd==='aiToggle')return request(o);throw Error('Предпросмотр не подключён к модели. Реальные вызовы доступны после сборки ROOTED.');},
    navigate,
    popup,
    getState: () => ({ bookmarks, history, settings, tabs, active, route, renderCount }),
  };
  $("chromeFrame").addEventListener("load", renderChrome);
  $("popupFrame").addEventListener("load", () => {
    if (modal.open) $("popupFrame").contentWindow.focus();
  });
  modal.addEventListener("click", (e) => {
    if (e.target !== modal) return;
    const r = modal.getBoundingClientRect();
    if (e.clientX < r.left || e.clientX > r.right || e.clientY < r.top || e.clientY > r.bottom)
      modal.close();
  });
  $("demoMenu").onclick = () => popup("menu");
  $("demoSession").onclick = () => popup("session");
  $("demoReset").onclick = () => {
    reset();
    notice(tr("preview.reset", "Демонстрационные данные восстановлены."));
  };
  function restoreAppearance() {
    let value = {};
    try {
      value = JSON.parse(localStorage.getItem("rooted.newtab.v2") || "{}") || {};
    } catch (_) {}
    updateAppearance(value);
  }
  // Window shape of the AI panel per view (native: src/ai_panel_geometry.h).
  function previewAiLayout() {
    const style = String(settings.aiChatStyle || "base");
    const mode = ["glass", "cosmos", "studio"].includes(style) ? "overlay" : ["paper", "graphite", "neon", "editorial"].includes(style) ? style : "dock";
    $("aiFrame").dataset.layout = mode;
  }
  restoreAppearance();
  matchMedia("(prefers-color-scheme: dark)").addEventListener("change", restoreAppearance);
  reset();
  // Setup owns the full content area. An explicit aiToggle still opens the
  // sample panel; subsequent navigation keeps the user's choice.
  if (route === "welcome") $("aiFrame").hidden = true;
  $("chromeFrame").srcdoc = doc("index.html", "chrome");
  $("aiFrame").srcdoc=doc("ai.html","ai");
  previewAiLayout();
})();
