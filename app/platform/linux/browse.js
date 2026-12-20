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
      /^rooted:/i.test(text) && !/^rooted:\/\/(?:history|bookmarks|newtab|downloads|settings|design|shields)\/?$/i.test(text) ||
      /^https?:\/\/[^/?#]*@/i.test(text) || text.startsWith("? ") ||
      (!/^https?:\/\//i.test(text) && (/^[\\\/]/.test(text) || text.includes("@")));
  }
  if (core) {
    globalThis.RootedOmniboxCore = Object.freeze({
      ...core,
      suggest(options) {
        if (blocked(options.query) || (!Object.hasOwn(core.engines, options.engine) &&
            core.destination(options.query).kind === "search")) return [];
        return core.suggest(options).filter(row => row.kind !== "ai" &&
          (row.kind !== "url" || core.destination(row.text).kind !== "external"));
      }
    });
  }
  if (typeof document === "undefined" || document.documentElement.dataset.rootedBrowse !== "1") return;
  const R = window.RootedUI;
  const tr = (en, russian) => document.documentElement.lang === "ru-RU" ? russian : en;
  const byId = id => document.getElementById(id);
  const input = byId("omnibox");
  const warn = () => tr("Use a web address or a search phrase", "Введите адрес сайта или поисковый запрос");
  if (document.body.dataset.rootedSession === "1") {
    const no = byId("no"), yes = byId("yes"), title = byId("sessionTitle");
    const count = byId("count"), word = byId("countWord"), hosts = byId("sessionHosts");
    const hint = byId("sessionHint"), sites = byId("sessionSites");
    let state, revision = 0, busy = false;
    function render(data) {
      const limit = Number(document.documentElement.dataset.rootedTabLimit);
      if (!Number.isSafeInteger(limit) || limit < 1 || !Number.isSafeInteger(data?.ticket) ||
          data.ticket <= 0 || data.ticket > 2147483647 || Object.keys(data).length !== 5 ||
          !Number.isInteger(data.count) || data.count < 1 ||
          data.count > limit || (!data.placeholder && !data.available) ||
          typeof data.placeholder !== "boolean" || typeof data.available !== "boolean" ||
          !Array.isArray(data.sites) || data.sites.length > Math.min(data.count, 4) ||
          data.sites.some(s => typeof s?.host !== "string" || Object.keys(s).length !== 1 || !/^[A-Za-z0-9._:\[\]-]{1,253}$/.test(s.host)) ||
          (data.placeholder && (data.count !== 1 || data.available !== (data.sites.length === 1))) ||
          (state && (state.ticket !== data.ticket || state.placeholder !== data.placeholder)))
        throw new Error("Invalid saved-tab state");
      const names = data.sites.map(s => s.host);
      const one = data.placeholder;
      document.body.toggleAttribute("data-saved-tab", one);
      count.hidden = word.hidden = sites.hidden = one;
      if (one) {
        title.textContent = data.available ? names[0] : tr("No longer in history", "Адрес удалён из истории");
        hosts.textContent = "";
        hint.textContent = data.available ?
          tr("This site hasn’t loaded yet.", "Сайт ещё не загружен.") :
          tr("This saved address was removed.", "Сохранённый адрес больше недоступен.");
        no.textContent = tr("Close tab", "Закрыть вкладку");
        yes.textContent = tr("Open site", "Открыть сайт");
      } else {
        const n = data.count;
        count.textContent = String(n);
        word.textContent = tr(n === 1 ? "tab" : "tabs", n === 1 ? "вкладка" : n < 5 ? "вкладки" : "вкладок");
        hosts.textContent = names.length ? " · " + names.slice(0,2).join(", ") : "";
        hint.textContent = tr("Sites load only when selected.", "Сайты загрузятся только при выборе.");
        sites.replaceChildren();
        for (const name of names) {
          const dot = document.createElement("span");
          dot.className = "session-site";
          dot.title = name;
          dot.textContent = name[0].toUpperCase();
          sites.append(dot);
        }
      }
      const initial = !state;
      state = data;
      no.disabled = false;
      yes.disabled = !data.available;
      if (initial && !one) no.focus();
    }
    async function read() {
      if (busy) return;
      const serial = ++revision;
      try {
        const info = await R.json({cmd:"sessionInfo"});
        if (revision === serial && !busy) render(info);
      } catch {
        if (revision !== serial || busy) return;
        yes.disabled = no.disabled = true;
        hint.textContent = tr("Unavailable. Press Esc to return.", "Недоступно. Нажмите Esc для возврата.");
      }
    }
    async function choose(event, accept) {
      if (!event.isTrusted || busy || !state || (accept ? yes : no).disabled) return;
      const cmd = state.placeholder ? accept ? "openSavedTab" : "closeSavedTab" :
                                      accept ? "restoreSession" : "discardSession";
      ++revision;
      busy = yes.disabled = no.disabled = true;
      try {
        await R.json({cmd, ticket:state.ticket});
        if (!state.placeholder || accept) return;
        // A last-tab close can be cancelled in the independent close prompt.
      } catch {}
      busy = false;
      read();
    }
    no.onclick = e => choose(e, false);
    yes.onclick = e => choose(e, true);
    addEventListener("keydown", event => {
      if (!event.isTrusted || !state || event.isComposing) return;
      if (event.key === "Tab" && !state.placeholder) {
        event.preventDefault();
        if (!busy) (document.activeElement === no && !yes.disabled ? yes : no).focus();
      } else if (event.key === "Escape" && !state.placeholder) {
        event.preventDefault();
        if (!event.repeat) choose(event, false);
      } else if (event.key === "Enter" || event.key === " ") {
        event.preventDefault();
        if (!event.repeat && !event.altKey && !event.ctrlKey && !event.metaKey &&
            (document.activeElement === yes || document.activeElement === no))
          choose(event, document.activeElement === yes);
      }
    });
    addEventListener("rooted-native", ({detail}) => { if (detail?.type === "settingsChanged") read(); });
    addEventListener("rooted-locale", read);
    read();
    return;
  }
  if (document.body.dataset.rootedFirstRun === "1") {
    // This is a startup-only client. Do not run the regular tab controller or
    // save individual settings during a preview. Reuse the two Windows steps,
    // design engine, sample UI and catalogue without offering an import.
    const root = byId("welcomeWizard"), form = byId("welcomeForm");
    const choices = byId("welcomeChoices"), themes = byId("welcomeThemes");
    const progress = byId("welcomeProgress"), error = byId("welcomeError");
    const back = byId("welcomeBack"), cancel = byId("welcomeCancel");
    const next = byId("welcomeNext"), retry = byId("welcomeRetry");
    const i18n = window.RootedI18n, design = window.RootedDesign;
    const t = key => i18n.t("welcome." + key);
    let state, original, busy = false;
    function sample() {
      const preview = byId("welcomePreview");
      const locale = form.elements.locale.value;
      preview.lang = locale;
      for (const node of preview.querySelectorAll("[data-sample]"))
        node.textContent = i18n.tFor(locale, "welcome.sample." + node.dataset.sample);
      const now = new Date(), hour = now.getHours();
      const period = hour >= 5 && hour < 12 ? "Morning" : hour >= 12 && hour < 18
        ? "Afternoon" : hour >= 18 && hour < 23 ? "Evening" : "Night";
      byId("welcomeGreeting").textContent = i18n.tFor(locale, "common.good" + period) + ".";
      byId("welcomeDate").textContent = now.toLocaleDateString(locale,
        {weekday: "long", month: "long", day: "numeric"}) + "  ·  " +
        now.toLocaleTimeString(locale, {hour: "2-digit", minute: "2-digit"});
    }
    function show(result) {
      if (!Number.isSafeInteger(result?.revision) || result.revision < 1 ||
          !["language", "theme"].includes(result.step) ||
          !["en-US", "ru-RU"].includes(result.locale) ||
          !["dark", "light", "system"].includes(result.theme) ||
          typeof result.localProfile !== "boolean" || typeof result.localAppearance !== "boolean")
        throw new Error("Welcome is unavailable");
      const language = result.step === "language";
      if (i18n.locale !== result.locale) i18n.setLocale(result.locale);
      design.preview(original);
      root.dataset.step = result.step;
      document.title = t("title");
      progress.setAttribute("aria-label", t("progress"));
      for (const item of root.querySelectorAll("[data-stage]")) {
        item.setAttribute("aria-label", t(item.dataset.stage));
        if (item.dataset.stage === result.step) item.setAttribute("aria-current", "step");
        else item.removeAttribute("aria-current");
      }
      for (const item of root.querySelectorAll("[data-w]")) item.textContent = t(item.dataset.w);
      byId("welcomeTitle").textContent = t(result.step);
      const saved = language ? result.localProfile : result.localAppearance;
      byId("welcomeHint").textContent = t((saved ? "" : "session.") + result.step + "Hint") +
        (!saved && !language ? tr(" This theme is for this session only.", " Тема действует только в этом сеансе.") : "");
      cancel.textContent = i18n.t("common.cancel");
      next.querySelector("[data-w]").textContent = t(language ? "next" : "start");
      form.elements.locale.value = result.locale;
      form.elements.theme.value = result.theme;
      sample();
      choices.hidden = !language;
      back.hidden = themes.hidden = language;
      next.hidden = progress.hidden = cancel.hidden = false;
      error.hidden = retry.hidden = true;
      state = result;
    }
    async function run(cmd, fields = {}) {
      if (busy || (!state && cmd !== "welcomeStatus")) return;
      busy = true;
      root.setAttribute("aria-busy", "true");
      error.hidden = true;
      for (const control of form.elements) control.disabled = true;
      let focus;
      try {
        const request = cmd === "welcomeStatus" ? {cmd} : {cmd, revision: state.revision, ...fields};
        const result = await R.json(request);
        // Finish in native code, after the IPC acknowledgement. Never issue
        // a second command from this renderer, even if the key is held down.
        if (cmd === "welcomeDone" || cmd === "welcomeCancel") return;
        if (!design.loaded()) await design.load();
        original ||= design.get();
        show(result);
        focus = (choices.hidden ? themes : choices).querySelector("input:checked");
      } catch {
        // The reply could have been lost *after* a draft step committed.
        // Resynchronise on retry instead of replaying a stale action.
        error.textContent = t(state ? "error" : "loadError");
        retry.textContent = t("retry");
        if (!state) byId("welcomeTitle").textContent = t("title");
        next.hidden = back.hidden = true;
        retry.hidden = error.hidden = false;
        focus = retry;
      }
      for (const control of form.elements) control.disabled = false;
      root.removeAttribute("aria-busy");
      busy = false;
      focus?.focus();
    }
    choices.onchange = () => { if (!busy && state?.step === "language") sample(); };
    themes.onchange = () => {
      if (busy || state?.step !== "theme") return;
      design.preview({...original, appearance: {...original.appearance, theme: form.elements.theme.value}});
    };
    function advance(event) {
      if (!event.isTrusted || busy || next.hidden) return;
      if (state?.step === "language") run("welcomeNext", {locale: form.elements.locale.value});
      else if (state?.step === "theme") run("welcomeDone", {theme: form.elements.theme.value});
    }
    // A double click on Continue must not also submit the next step.
    form.addEventListener("click", event => {
      if (event.detail > 1 && event.target.closest("button")) {
        event.preventDefault();
        event.stopPropagation();
      }
    }, true);
    form.addEventListener("keydown", event => {
      if (event.repeat && (event.key === "Enter" || event.key === " ")) {
        event.preventDefault();
      } else if (event.key === "Enter" && event.target.type === "radio" && !event.isComposing) {
        event.preventDefault();
        advance(event);
      }
    });
    form.onsubmit = event => {
      event.preventDefault();
      if (event.submitter === next) advance(event);
    };
    retry.onclick = e => { if (e.isTrusted && !retry.hidden) run("welcomeStatus"); };
    cancel.onclick = e => { if (e.isTrusted && !cancel.hidden) run("welcomeCancel"); };
    back.onclick = e => { if (e.isTrusted && !back.hidden) run("welcomeBack"); };
    run("welcomeStatus");
    return;
  }
  if (document.body.dataset.rootedConfirm === "1") {
    const card = document.querySelector(".popup-body");
    const title = document.querySelector(".popup-copy h1");
    const copy = document.querySelector(".popup-copy p");
    const no = byId("no"), yes = byId("yes");
    let ticket = 0;
    card.setAttribute("role", "alertdialog");
    card.setAttribute("aria-modal", "true");
    card.setAttribute("aria-labelledby", title.id = "closeTitle");
    card.setAttribute("aria-describedby", copy.id = "closeDescription");
    function heading() {
      // This question only affects the current window, not its siblings.
      title.textContent = tr("Close this window?", "Закрыть это окно?");
    }
    heading();
    addEventListener("rooted-locale", heading);
    function enable() {
      yes.disabled = no.disabled = false;
      no.focus();
    }
    addEventListener("focus", () => {
      if (!no.disabled && document.activeElement === document.body) no.focus();
    });
    addEventListener("rooted-native", async ({detail}) => {
      if (detail?.type !== "confirmClose" ||
          !Number.isInteger(detail.ticket) || detail.ticket <= ticket ||
          !Number.isInteger(detail.count) || detail.count < 1 ||
          detail.count > Number(document.documentElement.dataset.rootedTabLimit) ||
          !Number.isInteger(detail.downloads) || detail.downloads < 0 ||
          (detail.lastTab === true && detail.count !== 1) ||
          (detail.count < 2 && !detail.downloads && detail.lastTab !== true)) return;
      const serial = ticket = detail.ticket;
      yes.disabled = no.disabled = true;
      byId("count").textContent = String(detail.count);
      byId("downloads").textContent = String(detail.downloads);
      byId("downloadsNote").hidden = !detail.downloads;
      card.scrollTop = 0;
      try {
        await R.query({cmd: "confirmPresented", ticket: serial});
        if (ticket === serial) enable();
      } catch {}  // the request was withdrawn or superseded
    });
    async function choose(event, accept) {
      if (!event.isTrusted || !ticket || no.disabled || yes.disabled) return;
      const serial = ticket;
      yes.disabled = no.disabled = true;
      try {
        await R.query({cmd: accept ? "closeYes" : "closeNo", ticket: serial});
      } catch {
        if (ticket === serial) enable();
      }
    }
    no.addEventListener("click", e => choose(e, false));
    yes.addEventListener("click", e => choose(e, true));
    addEventListener("keydown", e => {
      if (!e.isTrusted) return;
      if (e.key === "Tab") {
        e.preventDefault();
        if (!no.disabled) (document.activeElement === no ? yes : no).focus();
      } else if (["Enter", " ", "Escape"].includes(e.key)) {
        e.preventDefault();
        if (!e.repeat && !e.ctrlKey && !e.altKey && !e.metaKey)
          choose(e, e.key !== "Escape" && document.activeElement === yes);
      }
    });
    return;
  }
  if (document.body.dataset.rootedError === "1") {
    // This role only receives a fixed category, numeric error and revocable
    // ticket. Never use the page title, request URL, headers or network text.
    const root = byId("pageError"), retry = byId("errorRetry");
    let current = null;
    function render() {
      if (!current) return;
      const copy = {
        offline: ["↯", tr("You’re offline", "Нет подключения к интернету"),
          tr("Check your internet connection and try again.",
             "ROOTED не видит сеть. Проверьте подключение и повторите попытку.")],
        dns: ["?", tr("Site not found", "Не удалось найти сайт"),
          tr("Check the address. The DNS server may be temporarily unavailable.",
             "Проверьте адрес. Возможно, DNS-сервер временно недоступен.")],
        timeout: ["◷", tr("The site took too long to respond", "Сайт отвечает слишком долго"),
          tr("The server didn’t respond in time. Try again in a few seconds.",
             "Сервер не успел ответить. Попробуйте ещё раз через несколько секунд.")],
        connection: ["↻", tr("Couldn’t connect", "Не удалось подключиться"),
          tr("The site refused the connection or is temporarily unavailable.",
             "Сайт отклонил соединение или временно недоступен.")]
      }[current.kind];
      root.dataset.errorKind = current.kind;
      root.dataset.errorCode = String(current.code);
      byId("errorIcon").textContent = copy[0];
      byId("errorTitle").textContent = copy[1];
      byId("errorDescription").textContent = copy[2];
      byId("errorCode").textContent = tr("CEF code ", "Код CEF ") + current.code;
    }
    // When CEF restores this view the disabled button is skipped and the
    // next focusable element can be the technical details summary. Select
    // Retry exactly once for a fresh presentation, then respect Tab/Shift+Tab.
    let focusPending = false;
    function focusAction() {
      if (retry.disabled || (!focusPending && document.activeElement !== document.body)) return;
      focusPending = false;
      retry.focus();
    }
    addEventListener("focus", focusAction);
    addEventListener("rooted-locale", render);
    addEventListener("rooted-native", async ({detail}) => {
      if (detail?.type !== "pageError" ||
          !["offline", "dns", "timeout", "connection"].includes(detail.kind) ||
          !Number.isInteger(detail.code) || detail.code >= 0 ||
          !Number.isInteger(detail.ticket) || detail.ticket <= (current?.ticket || 0)) return;
      const next = current = {kind: detail.kind, code: detail.code, ticket: detail.ticket};
      retry.disabled = true;
      byId("errorDetails").open = false;
      render();
      root.scrollTop = 0;
      try {
        await R.query({cmd: "errorPresented", ticket: next.ticket});
        if (current !== next) return;
        retry.disabled = false;
        focusPending = true;
        if (document.hasFocus()) focusAction();
      } catch {}  // tab changed or a newer navigation already won
    });
    retry.addEventListener("click", async event => {
      if (!event.isTrusted || retry.disabled || !current) return;
      retry.disabled = true;
      const active = current;
      try {
        await R.query({cmd: "errorRetry", ticket: active.ticket});
      } catch {
        if (current === active) retry.disabled = false;
      }
    });
    return;
  }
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
                          (id === "downloads" && detail.downloadsOpen) ||
                          (id === "design" && detail.designOpen) ||
                          (id === "settings" && detail.settingsOpen));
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
  const designPage = document.body.dataset.rootedDesignPage === "1";
  const picker = byId("appearanceDialog");
  if (designPage || picker) {
    const design = window.RootedDesign;
    const theme = byId("baseTheme"), accent = byId("baseAccent"), dock = byId("tabsPosition");
    const note = byId("designNote"), status = byId("designStatus");
    const recipe = byId("designRecipe"), recipeRead = byId("recipeRead"), recipeApply = byId("recipeApply");
    const recipeNote = byId("recipeNote");
    let applyingRecipe = false;
    const recipeLabels = () => {
      if (!recipeNote) return;
      recipeNote.textContent = tr("Copy or paste the Linux design subset: theme, accent and tab position. No CSS, URLs or full Windows themes.",
                                  "Скопируйте или вставьте настройки Linux: тему, акцент и положение вкладок. Без CSS, URL и полных тем Windows.");
      recipeRead.textContent = tr("Load current design", "Загрузить текущие настройки");
    };
    recipeLabels();
    addEventListener("rooted-locale", recipeLabels);
    let saveLocally = false, unavailable = false, dockLocal = false, dockUnavailable = false;
    const annotate = () => {
      const duration = saveLocally
        ? tr("Saved locally on normal exit.", "Сохраняется на диске при штатном выходе.")
        : unavailable
          ? tr("Saved appearance unavailable. This session only.",
               "Сохранённое оформление недоступно. Только для этого сеанса.")
          : tr("This session only.", "Только для этого сеанса.");
      note.textContent = duration + (designPage
        ? tr(" Websites keep their own appearance.", " Оформление сайтов не меняется.") : "");
      if (dock && (dockLocal !== saveLocally || dockUnavailable !== unavailable)) {
        note.textContent += dockLocal
          ? tr(" Tab position is saved separately.", " Положение вкладок сохраняется отдельно.")
          : tr(" Tab position changes for this session only.", " Положение вкладок меняется только на этот сеанс.");
      }
    };
    annotate();
    addEventListener("rooted-locale", annotate);
    // OnLoadEnd synchronizes both newly opened and already active pages.
    // Never infer appearance storage from the main profile alone.
    addEventListener("rooted-native", ({detail}) => {
      if (detail?.type !== "settingsChanged") return;
      const normal = detail.localProfile === true && detail.privateWindow === false;
      saveLocally = normal && detail.localAppearance === true;
      unavailable = normal && detail.localAppearance === false;
      dockLocal = normal && detail.localTabDock === true;
      dockUnavailable = normal && detail.localTabDock === false;
      annotate();
    });
    function reflect() {
      if (!designPage) return;
      const current = design.get();
      recipeRead.disabled = current.revision < 1;
      recipeApply.disabled = current.revision < 1 || applyingRecipe || !recipe.value.trim();
      // A local choice has already moved the radio and its focus. Only a
      // different value (e.g. from another window) needs a group refresh.
      for (const [field, value] of [[theme, current.appearance.theme], [accent, current.appearance.accent],
                                    [dock, current.layout.tabsPosition]]) {
        if (field.value === value) continue;
        const option = [...field.options].find(o => o.value === value);
        if (!option) continue;
        option.selected = true;
        window.RootedSelect.refresh(field);
      }
    }
    let attempt = 0;
    async function choose(k, v) {
      const id = ++attempt;
      if (status) status.hidden = true;
      try {
        // One field per click. A concurrent change to the other field in
        // another window is retained. The shared Design API ignores stale
        // native revisions, including replies overtaken by a broadcast.
        const reply = await R.json(k === "tabsPosition"
          ? {cmd:"tabDockSet", position:v} : {cmd:"appearanceSet", k, v});
        design.apply(reply, {source:"native"});
        reflect();
      } catch (_) {
        if (id !== attempt) return;
        reflect();
        if (picker) R.applyAppearance(design.get().appearance);
        const message = tr("Could not change the appearance.", "Не удалось изменить оформление.");
        if (status) {
          status.textContent = message;
          status.hidden = false;
        } else R.toast(message);
      }
    }
    if (designPage) {
      const currentRecipe = () => {
        const {appearance:{theme, accent}, layout:{tabsPosition}} = design.get();
        return JSON.stringify({api:"rooted.design/v1", appearance:{theme, accent},
                               layout:{tabsPosition}}, null, 2);
      };
      recipeRead.addEventListener("click", () => {
        recipe.value = currentRecipe();
        status.hidden = true;
        reflect();
      });
      recipe.addEventListener("input", reflect);
      recipeApply.addEventListener("click", async () => {
        if (recipeApply.disabled || applyingRecipe) return;
        const submitted = recipe.value, id = ++attempt;
        applyingRecipe = true;
        status.hidden = true;
        reflect();
        try {
          const result = await R.json({cmd:"designRecipeApply", document:submitted});
          design.apply(result, {source:"native"});
          if (id === attempt) {
            if (recipe.value === submitted) recipe.value = currentRecipe();
            status.textContent = tr("Design applied.", "Дизайн применён.");
            status.hidden = false;
          }
        } catch (_) {
          if (id === attempt) {
            status.textContent = tr("Not applied. Use the supported Linux format from Load current design.",
                                    "Не применено. Загрузите текущие настройки, чтобы увидеть формат Linux.");
            status.hidden = false;
          }
        } finally {
          applyingRecipe = false;
          reflect();
        }
      });
      theme.addEventListener("change", () => choose("theme", theme.value));
      accent.addEventListener("change", () => choose("accent", accent.value));
      dock.addEventListener("change", () => choose("tabsPosition", dock.value));
      design.subscribe(reflect);
      reflect();
      // Windows RootedSelect upgrades these rows to keyboard-accessible
      // radio groups at DOMContentLoaded. Keep that implementation intact.
      addEventListener("DOMContentLoaded", () => {
        if (document.activeElement === document.body) theme.focus({preventScroll:true});
      }, {once:true});
      return;
    }
    for (const b of picker.querySelectorAll("[data-theme-choice]"))
      b.addEventListener("click", () => choose("theme", b.dataset.themeChoice));
    for (const b of picker.querySelectorAll("[data-accent-choice]"))
      b.addEventListener("click", () => choose("accent", b.dataset.accentChoice));
    byId("resetAppearance").addEventListener("click", () => choose("reset", "default"));
  }
  if (document.body.dataset.rootedImport === "1") {
    const pick = byId("importHtml"), apply = byId("importStart"), cancel = byId("importCancel");
    const hint = byId("pageSubtitle"), note = byId("importNotice"), state = byId("importSummary");
    const preview = byId("importBrowsers"), result = byId("importResult");
    let view, serial = 0, pending = false, changed = false;
    const validNumber = n => Number.isInteger(n) && n >= 0 && n <= 1000;
    const validSite = value => {
      if (typeof value?.title !== "string" || value.title.length > 1024 ||
          typeof value.url !== "string" || value.url.length > 8192 ||
          !/^https?:\/\/[^/\\\s?#@]+(?:\/|$)/.test(value.url) ||
          /[\x00-\x1f\x7f-\x9f\u2028-\u202e\u2066-\u2069]/.test(value.title + value.url))
        return false;
      try {
        const url = new URL(value.url);
        return !!url.hostname && !url.username && !url.password;
      } catch { return false; }
    };
    function valid(data) {
      const phase = data?.phase;
      if (["idle", "failed", "busy"].includes(phase)) return true;
      if (!Number.isInteger(data?.ticket) || data.ticket <= 0 || data.ticket > 2147483647) return false;
      if (phase === "reading" || phase === "choosing") return true;
      return phase === "preview" && Array.isArray(data.rows) && data.rows.length <= 200 &&
        data.rows.every(validSite) && [data.skipped, data.duplicates, data.excess].every(validNumber) &&
        data.rows.length + data.skipped + data.duplicates + data.excess <= 1000;
    }
    function draw(data) {
      const first = data.phase === "preview" && (view?.phase !== "preview" || view.ticket !== data.ticket);
      view = data;
      const review = data.phase === "preview", read = data.phase === "reading";
      const ready = review && data.rows.length > 0;
      hint.textContent = tr(
        "Choose a Netscape bookmarks file (.html or .htm, UTF-8, up to 4 MiB and 1,000 links) in your home folder. Review links before adding them.",
        "Выберите в домашней папке HTML-файл закладок Netscape (.html или .htm, UTF-8, до 4 МиБ и 1000 ссылок). Проверьте адреса перед добавлением.");
      state.textContent = tr("Only bookmarks. No sites are opened.", "Только закладки. Сайты не открываются.");
      preview.replaceChildren();
      note.hidden = result.hidden = true;
      pick.disabled = read || review || data.phase === "choosing";
      cancel.disabled = cancel.hidden = !(read || review);
      apply.disabled = apply.hidden = !ready;
      if (changed || data.phase === "failed" || data.phase === "busy") {
        note.textContent = changed ? tr("Bookmarks changed. Choose the file again.",
          "Закладки изменились. Выберите файл заново.") : data.phase === "busy" ?
          tr("Finish the import in the other window first.", "Сначала завершите импорт в другом окне.") :
          tr("Couldn’t read this export. Select a supported file in a regular, non-hidden folder.",
             "Не удалось прочитать экспорт. Выберите подходящий файл в обычной нескрытой папке.");
        note.hidden = false;
      } else if (data.phase === "choosing") {
        state.textContent = tr("Choose one file or cancel.", "Выберите один файл или отмените действие.");
      } else if (read) {
        state.textContent = tr("Reading bookmarks…", "Чтение закладок…");
      } else if (review) {
        const n = data.rows.length;
        state.textContent = tr("To add: ", "К добавлению: ") + n +
          tr(" · duplicates: ", " · повторы: ") + data.duplicates +
          tr(" · skipped: ", " · пропущено: ") + data.skipped +
          tr(" · over the 200-bookmark limit: ", " · сверх лимита в 200 закладок: ") + data.excess;
        note.hidden = false;
        note.textContent = ready ? tr(
          "Only the links below will be appended. Existing bookmarks stay unchanged. Save by closing the browser normally.",
          "Добавятся только указанные ниже ссылки. Текущие закладки останутся на месте. Для сохранения штатно закройте браузер.") :
          tr("No new bookmarks to add.", "Нет новых закладок для добавления.");
        if (ready) {
          const list = document.createElement("ol");
          for (const row of data.rows) {
            // Never render source HTML, clickable URLs, icons or favicons.
            const item = document.createElement("li"), title = document.createElement("bdi");
            const address = document.createElement("code");
            title.textContent = row.title || row.url;
            address.dir = "ltr";
            address.textContent = row.url;
            item.append(title, address);
            list.append(item);
          }
          preview.append(list);
        }
        if (first) cancel.focus({preventScroll:true});
      } else if (data.phase === "done") {
        result.hidden = false;
        result.textContent = tr("Bookmarks added: ", "Добавлено закладок: ") + data.added +
          tr(". Saved on normal exit.", ". Сохранятся при штатном выходе.");
      }
    }
    async function read() {
      if (pending || document.hidden) return;
      const current = ++serial;
      try {
        const status = await R.json({cmd:"importStatus"});
        if (current !== serial || document.hidden) return;
        draw(valid(status) ? status : {phase:"failed"});
      } catch {
        if (current === serial && !document.hidden) draw({phase:"failed"});
      }
    }
    async function act(event, cmd, button) {
      if (!event.isTrusted || document.hidden || pending || !view || button.disabled || button.hidden) return;
      const request = {cmd};
      if (button !== pick) request.ticket = view.ticket;
      const expected = view.rows?.length;
      changed = false;
      const current = ++serial;
      pending = pick.disabled = apply.disabled = cancel.disabled = true;
      try {
        const reply = await R.json(request);
        if (current !== serial || document.hidden) return;
        pending = false;
        if (button === apply) {
          if (reply.added !== expected) throw new Error("wrong count");
          draw({phase:"done",added:reply.added});
        } else if (button === cancel) draw({phase:"idle"});
        else read();  // retrieves even an immediate chooser dismissal
      } catch {
        if (current !== serial || document.hidden) return;
        pending = false;
        changed = button === apply;
        read();
      }
    }
    pick.onclick = event => act(event, "importBookmarksHtml", pick);
    cancel.onclick = event => act(event, "importCancel", cancel);
    apply.onclick = event => act(event, "importConfirm", apply);
    addEventListener("keydown", event => {
      if (!event.isTrusted || event.isComposing) return;
      if (event.key === "Escape" && !cancel.disabled) {
        event.preventDefault();
        if (!event.repeat) cancel.onclick(event);
      } else if (event.repeat && (event.key === "Enter" || event.key === " ")) event.preventDefault();
    });
    document.addEventListener("visibilitychange", () => {
      if (!document.hidden) { read(); return; }
      ++serial;
      pending = changed = false;
      view = undefined;
      pick.disabled = apply.disabled = cancel.disabled = true;
      preview.replaceChildren();
    });
    addEventListener("rooted-native", ({detail}) => {
      if (detail?.type === "bookmarkImportInvalid") {
        ++serial;
        pending = false;
        changed = true;
        draw({phase:"idle"});
      } else if (detail?.type === "bookmarkImportChanged") read();
    });
    addEventListener("rooted-locale", () => { if (view && !pending) draw(view); });
    read();
    return;
  }
  if (document.body.dataset.rootedSettings === "1") {
    const locale = byId("uiLocale"), search = byId("search"), bar = byId("showBar");
    const status = byId("settingsStatus"), scale = byId("uiScale"), hint = byId("uiScaleHint");
    const last = byId("lastTabClose"), lastHint = byId("lastTabCloseHint");
    const importer = byId("bookmarkImport"), importHint = byId("bookmarkImportHint");
    importer.addEventListener("click", event => {
      if (!event.isTrusted || importer.hidden) {
        event.preventDefault();
        event.stopImmediatePropagation();
      }
    }, true);
    const controls = byId("browserDataControls"), dataHint = byId("browserDataHint");
    const history = byId("clearHistory"), bookmarks = byId("clearBookmarks");
    const dataStatus = byId("browserDataStatus");
    let clearing, collection;
    const message = text => {
      dataStatus.textContent = text;
      dataStatus.hidden = !text;
    };
    const blocked = (event, button) => !event.isTrusted || event.repeat || button.disabled ||
      document.hidden || controls.hidden || !!clearing;
    history.onclick = async event => {
      if (blocked(event, history)) return;
      // The existing History page, not Settings, owns this confirmation.
      history.disabled = true;
      message("");
      try { await R.json({cmd:"navigate",url:"rooted://history"}); }
      catch { message(tr("Couldn’t open History.", "Не удалось открыть историю.")); }
      finally { history.disabled = false; }
    };
    function expire() {
      if (!clearing || clearing.submitted) return;
      clearing.invalid = true;
      clearing.no?.click();  // only cancellation may be synthetic
    }
    bookmarks.onclick = async event => {
      if (blocked(event, bookmarks) || document.querySelector("dialog[open]")) return;
      const tx = clearing = {};
      message("");
      try {
        const data = await R.json({cmd:"bookmarksClearPreview"});
        if (!Number.isInteger(data?.count) || data.count < 0 || data.count > 200)
          throw Error("count");
        if (data.count === 0 && Object.keys(data).length === 1) {
          message(tr("There are no bookmarks to remove.", "Нет закладок для удаления."));
          return;
        }
        if (!data.count || !Number.isInteger(data.ticket) || data.ticket < 1 ||
            data.ticket > 2147483647 || Object.keys(data).length !== 2) throw Error("receipt");
        tx.ticket = data.ticket;
        if (tx.invalid || tx.revoked === tx.ticket || document.hidden ||
            document.querySelector("dialog[open]")) throw Error("expired");

        // The common Windows dialog defaults to Cancel. Keep acceptance
        // disabled until native code has acknowledged this exact presentation.
        const t = key => window.RootedI18n.t(key);
        const answer = R.confirm({
          title:t("settings.deleteAllBookmarks"),
          text:collection + " " + tr("Bookmarks: ", "Закладок: ") + data.count + ". " +
               t("settings.allSavedBookmarksWillBePermanentlyDeleted"),
          accept:t("settings.deleteAll")
        });
        const dialog = document.querySelector("dialog.ui-dialog[open]");
        if (!dialog) throw Error("dialog");
        const [no, yes] = dialog.querySelectorAll(".dialog-actions button");
        tx.no = no;
        if (!no?.autofocus || document.activeElement !== no || !yes?.classList.contains("danger"))
          throw Error("focus");
        yes.disabled = true;
        yes.addEventListener("click", e => {
          if (!e.isTrusted || yes.disabled || document.hidden || tx.invalid || tx !== clearing) {
            e.preventDefault();
            e.stopImmediatePropagation();
          } else tx.accepted = true;
        }, true);
        tx.timer = setTimeout(() => { if (clearing === tx) expire(); }, 60000);
        const shown = await Promise.race([
          R.json({cmd:"bookmarksClearShown",ticket:tx.ticket}).then(() => true),
          answer.then(() => false)
        ]);
        if (shown && dialog.open && !tx.invalid && !document.hidden) yes.disabled = false;
        const approved = await answer;
        if (tx.invalid || document.hidden) throw Error("expired");
        if (!approved || !shown || !tx.accepted) return;
        tx.submitted = true;
        const receipt = await R.json({cmd:"bookmarksClearConfirm",ticket:tx.ticket});
        if (receipt?.removed !== data.count) throw Error("count");
        message(t("settings.bookmarksDeleted") + " (" + data.count + ")");
      } catch {
        message(tx.submitted ?
          tr("No confirmation received. Check your bookmarks before trying again.",
             "Нет ответа. Перед повторной попыткой проверьте закладки.") :
          tr("Confirmation is no longer valid. Check your bookmarks and try again.",
             "Подтверждение недействительно. Проверьте закладки и повторите попытку."));
      } finally {
        clearTimeout(tx.timer);
        if (tx.no?.isConnected) tx.no.click();
        if (tx.ticket && !tx.submitted)
          R.json({cmd:"bookmarksClearCancel",ticket:tx.ticket}).catch(() => {});
        clearing = undefined;
      }
    };
    addEventListener("keydown", event => {
      if (event.repeat && (event.key === "Enter" || event.key === " ") &&
          (clearing || event.target === history || event.target === bookmarks)) {
        event.preventDefault();
        event.stopImmediatePropagation();
      }
    }, true);
    addEventListener("blur", event => { if (event.target === window) expire(); });
    document.addEventListener("visibilitychange", () => { if (document.hidden) expire(); });
    addEventListener("rooted-native", ({detail}) => {
      if (detail?.type !== "bookmarkClearExpired" || !clearing) return;
      if (!clearing.ticket) clearing.revoked = detail.ticket;
      else if (clearing.ticket === detail.ticket) expire();
    });
    const closing = new Set(["confirm", "close", "keep"]);
    const scales = new Set(["auto", "80", "90", "110", "125", "150", "175", "200"]);
    let latest, revision = 0;
    const fail = () => {
      status.hidden = false;
      status.textContent = tr("Could not apply this setting.", "Не удалось применить настройку.");
    };
    function apply(data) {
      if (!["en-US", "ru-RU"].includes(data?.locale) ||
          !["ddg", "google", "bing", "brave"].includes(data.search) ||
          !["0", "1"].includes(data.showBar) || !scales.has(data.uiScale) ||
          !closing.has(data.lastTabClose)) return fail();
      const first = !latest;
      latest = data;
      ++revision;
      if (window.RootedI18n.locale !== data.locale) window.RootedI18n.setLocale(data.locale);
      search.value = data.search;
      scale.value = data.uiScale;
      last.value = data.lastTabClose;
      importer.hidden = data.localProfile !== true || data.privateWindow !== false;
      const scopeKnown = typeof data.localProfile === "boolean" && typeof data.privateWindow === "boolean";
      if (first || controls.hidden || !scopeKnown) history.disabled = bookmarks.disabled = !scopeKnown;
      controls.hidden = !scopeKnown;
      collection = data.privateWindow ? tr("Only this private window.", "Только это приватное окно.") :
        data.localProfile ? tr("This profile. Saved on normal exit.", "Этот профиль. Сохранение при штатном выходе.") :
                            tr("This session only.", "Только этот сеанс.");
      const storage = data.keepSiteData === true && data.localProfile && !data.privateWindow
        ? tr(" Cookies with an expiry date and website storage are kept between launches.",
             " Cookie со сроком действия и данные сайтов сохраняются между запусками.")
        : tr(" Website data is temporary.", " Данные сайтов хранятся только до закрытия.");
      dataHint.textContent = collection + storage + tr(
        " History opens separately. Use the trash button there to review deletion. Deleting all bookmarks requires confirmation.",
        " История откроется отдельно. Для очистки нажмите значок корзины на её странице. Удаление всех закладок требует подтверждения.");
      importHint.textContent = tr("Review bookmarks from an HTML file",
                                  "Предпросмотр закладок из HTML-файла");
      let scope = tr("This session only.", "Только до закрытия браузера.");
      if (data.localProfile === true && data.privateWindow === false) {
        if (data.localUiPrefs === true)
          scope = tr("Saved in this profile on exit.", "Сохранится в профиле при выходе.");
        else if (data.localUiPrefs === false)
          scope = tr("Saved preferences unavailable. This session only.",
                     "Сохранённые настройки недоступны. Только до закрытия браузера.");
      }
      lastHint.textContent = scope + tr(
        " With a download in progress, closing the window requires confirmation. Keep leaves the source tab open.",
        " При активной загрузке ROOTED спросит перед закрытием окна. В режиме «Оставить» сохранится исходная вкладка.");
      hint.textContent = scope + tr(" Website zoom stays separate.", " Масштаб сайтов не меняется.");
      bar.setAttribute("aria-checked", String(data.showBar === "1"));
      status.hidden = true;
      if (first) {
        locale.disabled = search.disabled = bar.disabled = scale.disabled = last.disabled = false;
        if (document.activeElement === document.body) locale.focus({preventScroll:true});
      }
    }
    // The generated settings-locale.js owns language persistence. Chromium
    // blurs disabled selects; keep normal Tab order after a keyboard change.
    let restoreLocale = false;
    locale.addEventListener("change", () => {
      restoreLocale = document.activeElement === locale;
    }, true);
    new MutationObserver(() => {
      if (!restoreLocale || locale.disabled) return;
      restoreLocale = false;
      if (document.activeElement === document.body) locale.focus({preventScroll:true});
    }).observe(locale, {attributes:true, attributeFilter:["disabled"]});
    async function save(k, v) {
      const before = revision;
      try {
        const data = await R.json({cmd:"setSetting", k, v});
        // A native broadcast can precede this reply, including a change
        // made from a second window. Never restore an older response.
        if (before === revision) apply(data);
      } catch (_) {
        if (before !== revision) return;
        if (latest) apply(latest);
        fail();
      }
    }
    locale.disabled = search.disabled = bar.disabled = scale.disabled = last.disabled = true;
    last.addEventListener("change", () => {
      if (closing.has(last.value)) save("lastTabClose", last.value);
      else if (latest) { apply(latest); fail(); }
    });
    scale.addEventListener("change", () => {
      if (scales.has(scale.value)) save("uiScale", scale.value);
      else if (latest) { apply(latest); fail(); }
    });
    search.addEventListener("change", () => save("search", search.value));
    bar.addEventListener("click", () => save("showBar",
      bar.getAttribute("aria-checked") === "true" ? "0" : "1"));
    addEventListener("rooted-native", ({detail}) => {
      if (detail?.type === "settingsChanged") apply(detail);
    });
    R.json({cmd:"settingsData"}).then(data => { if (!latest) apply(data); })
      .catch(() => { if (!latest) fail(); });
    return;
  }
  if (!input) {
    // The shared start-page form already submits raw user input to ROOTED.
    // Route only the supported internal links; never navigate this view to a site.
    for (const a of document.querySelectorAll(".native-link")) {
      const url = a.getAttribute("href");
      if (!["rooted://history", "rooted://bookmarks", "rooted://downloads", "rooted://settings", "rooted://design", "rooted://shields"].includes(url)) continue;
      a.addEventListener("click", event => {
        event.preventDefault();
        if (picker?.open && url === "rooted://design") picker.close();
        R.send({cmd: "navigate", url});
      });
    }
    if (["data", "downloads", "shields"].includes(document.body.dataset.page)) {
      // Keep the link, not the full Windows accordion with unsupported routes.
      const group = document.querySelector(".sidebar .nav-group");
      const link = group?.querySelector('a[data-go="settings"][href="rooted://settings"]');
      if (link) {
        link.classList.remove("has-toggle");
        group.replaceWith(link);
      }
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
  let savedProfile = false, savedUiPrefs = false, savedSites = false;
  function labelSession() {
    if (isPrivate) {
      session.textContent = tr("In memory · not anonymous", "В памяти · не анонимно");
      session.title = tr(
        "Private history, bookmarks and cookies are separate and disappear when this window closes. Sites and networks can still see your activity.",
        "История, закладки и cookies изолированы и удаляются при закрытии этого окна. Сайты и сеть по-прежнему видят ваши действия.");
      const badge = byId("private-badge");
      if (badge) badge.title = session.title;
    } else if (savedProfile) {
      session.textContent = savedSites ? tr("Profile + sites", "Профиль и сайты") :
        tr("Local profile", "Локальный профиль");
      session.title = savedUiPrefs
        ? tr("History, bookmarks, UI scale and the last-tab action are saved locally on normal exit.",
             "История, закладки, масштаб интерфейса и действие для последней вкладки сохраняются при штатном выходе.")
        : tr("History and bookmarks are saved on normal exit. UI scale and the last-tab action apply only to this session.",
             "История и закладки сохраняются при штатном выходе. Масштаб интерфейса и действие для последней вкладки действуют только в этом сеансе.");
    } else {
      session.textContent = tr("Session only", "До закрытия");
      session.title = tr("History and bookmarks are kept until the last window closes.",
                         "История и закладки хранятся до закрытия последнего окна.");
    }
  }
  addEventListener("DOMContentLoaded", labelSession, {once:true});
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
  for (const [key, [name]] of Object.entries(core.engines)) engine.add(new Option(name, key));
  byId("url-wrap").before(engine);
  const downloads = byId("downloadsbtn");
  const reload = byId("reload"), back = byId("back");
  let backFromHome = false;
  function labelBack() {
    back.title = backFromHome
      ? tr("Back (Alt+←): reload the previous page once. Earlier steps, forms and scroll position aren’t restored.",
           "Назад (Alt+←): загрузить предыдущую страницу заново. Более ранние переходы, формы и прокрутка не восстановятся.")
      : window.RootedI18n.t("labels.index.backAlt");
    back.setAttribute("aria-label", back.title);
  }
  function labelDownloads() {
    const active = downloads.dataset.transfers;
    downloads.title = tr("Downloads (Ctrl+J)", "Загрузки (Ctrl+J)") +
      (active ? tr(" · Active: ", " · Активно: ") + active : "");
    downloads.setAttribute("aria-label", downloads.title);
  }
  function labelReload() {
    reload.title = reload.dataset.stopping === "true" ?
      tr("Stop (Esc)", "Остановить (Esc)") : window.RootedI18n.t("labels.index.reloadF5");
    reload.setAttribute("aria-label", reload.title);
  }
  function labels() {
    labelSession();
    labelDownloads();
    labelBack();
    labelReload();
    engine.title = tr("Search engine", "Поисковая система");
    engine.setAttribute("aria-label", engine.title);
  }
  labels();
  addEventListener("rooted-locale", labels);
  const status = document.createElement("span");
  status.id = "browse-status";
  status.setAttribute("role", "status");
  byId("toolbar").append(status);
  let selected = "", revision = 0, savingEngine = false;
  function publishEngine() {
    engine.disabled = savingEngine || !selected;
    if (!savingEngine) engine.value = selected;
    engine.dispatchEvent(new Event("rooted-provider"));
  }
  publishEngine();
  function syncEngine(settings) {
    ++revision;
    selected = Object.hasOwn(core.engines, settings.search) ? settings.search : "";
    publishEngine();
    savedProfile = settings.localProfile === true;
    savedSites = settings.keepSiteData === true && settings.privateWindow === false;
    savedUiPrefs = settings.localUiPrefs === true && settings.privateWindow === false;
    labelSession();
  }
  async function loadEngine() {
    const before = revision;
    try {
      const settings = await R.json({cmd:"settingsData"});
      if (before === revision) syncEngine(settings);
    } catch (_) { engine.value = selected; }
  }
  engine.addEventListener("change", async () => {
    if (engine.disabled) return;
    savingEngine = true;
    publishEngine();
    const before = revision;
    try {
      const settings = await R.json({cmd:"setSetting", k:"search", v:engine.value});
      if (before === revision) syncEngine(settings);
    } catch (_) {
      if (before === revision) selected = "";
    } finally {
      savingEngine = false;
      publishEngine();
      if (!selected) loadEngine();
    }
  });
  loadEngine();
  add.disabled = true;
  input.maxLength = 8192;
  input.addEventListener("keydown", event => {
    if (event.key !== "Enter" || event.isComposing || event.keyCode === 229) return;
    const kind = core.destination(input.value).kind;
    const waiting = engine.disabled && kind === "search" && !blocked(input.value);
    if (waiting || blocked(input.value) || kind === "external") {
      event.preventDefault();
      event.stopImmediatePropagation();
      if (waiting && !savingEngine) loadEngine();
      status.textContent = waiting ?
        tr("Confirming search engine. Try again.", "Поисковик ещё не подтверждён. Повторите ввод.") : warn();
      status.title = status.textContent;
      input.select();
    }
  }, true);
  addEventListener("rooted-native", ({detail}) => {
    if (["download", "downloadSummary"].includes(detail?.type) && Number.isInteger(detail.active)) {
      if (detail.active) downloads.dataset.transfers = String(detail.active);
      else delete downloads.dataset.transfers;
      labelDownloads();
      if (detail.state === "interrupted" && detail.reason === "access") {
        status.textContent = tr("Choose a new file in Home", "Укажите новое имя в домашней папке");
        status.title = status.textContent;
      }
      return;
    }
    if (detail?.type === "homeUnavailable") {
      const message = tr("This page stayed open to avoid replaying a request. Use Ctrl+T for a new tab.",
                         "Страница осталась открытой, чтобы не повторять запрос. Ctrl+T откроет новую вкладку.");
      status.title = status.textContent = message;
      R.toast(message);
      return;
    }
    if (detail?.type === "chatFixture" && !isPrivate && !savedProfile) {
      const button = byId("aibtn");
      button.removeAttribute("data-rl"); // no "AI assistant" label in the demo
      document.documentElement.dataset.chatFixture = "1";
      button.setAttribute("aria-expanded", String(!!detail.open));
      button.setAttribute("aria-keyshortcuts", "Control+Shift+A");
      button.disabled = !detail.room && !detail.open;
      if (detail.manual === true) {
        button.title = button.disabled
          ? tr("Widen the window to open OpenAI", "Расширьте окно для работы с OpenAI")
          : tr("OpenAI · Review before sending (Ctrl+Shift+A)", "OpenAI · Проверка до отправки (Ctrl+Shift+A)");
      } else {
        button.title = button.disabled
          ? tr("Widen the window to try the local chat demo", "Расширьте окно для проверки чата")
          : tr("Local chat demo, no AI (Ctrl+Shift+A)", "Проверка чата без ИИ (Ctrl+Shift+A)");
      }
      button.setAttribute("aria-label", button.title);
      return;
    }
    if (detail?.type === "chatNarrow" && !isPrivate && !savedProfile) {
      const message = tr("Chat needs a wider window outside full screen.",
                         "Для чата выйдите из полноэкранного режима и расширьте окно.");
      status.title = status.textContent = message;
      R.toast(message);
      return;
    }
    if (detail?.type === "keepDownload") {
      const message = tr("Wait for the download or cancel it in Downloads (Ctrl+J).",
                         "Дождитесь окончания загрузки или отмените её в разделе «Загрузки» (Ctrl+J).");
      status.title = status.textContent = message;
      R.toast(message);
      return;
    }
    if (detail?.type === "closeUnavailable") {
      status.textContent = tr("Close extra tabs and stop any transfers first.",
                              "Сначала закройте лишние вкладки и остановите загрузки.");
      status.title = status.textContent;
      return;
    }
    if (detail?.type === "windowFailed") {
      status.textContent = tr("Could not open window", "Не удалось открыть окно");
      status.title = status.textContent;
      return;
    }
    if (detail?.type === "settingsChanged") syncEngine(detail);
    if (detail?.type !== "tabs") return;
    document.documentElement.toggleAttribute("data-no-bookmarks-bar", detail.showBar === false);
    const tab = detail.tabs.find(t => t.id === detail.active);
    backFromHome = tab?.canBack === true && tab.url === "rooted://app/newtab.html";
    labelBack();
    add.disabled = detail.tabs.length >= limit || !detail.canCreate;
    document.documentElement.toggleAttribute("data-hide-lock", !tab?.secure);
    document.documentElement.toggleAttribute("data-not-web", !/^https?:/.test(tab?.url || ""));
    status.textContent = tab?.failed ? tr("Could not load", "Ошибка загрузки") : "";
    status.title = status.textContent;
    const stopping = !!tab?.loading;
    if (reload.dataset.stopping !== String(stopping)) {
      reload.dataset.stopping = String(stopping);
      R.buttonIcon(reload, stopping ? "close" : "reload");
      labelReload();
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
