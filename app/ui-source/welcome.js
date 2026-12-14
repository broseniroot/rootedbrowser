(() => {
  "use strict";
  const $ = (id) => document.getElementById(id);
  const root = $("welcomeWizard"), form = $("welcomeForm"), error = $("welcomeError");
  const R = window.RootedUI, design = window.RootedDesign, i18n = window.RootedI18n;
  const t = (key) => i18n.t("welcome." + key);
  const importControls = [$("welcomeLater"), $("welcomeSkip"), $("welcomeImport")];
  let step = "loading", busy = false, original, sessionOnly = false;
  function sample() {
    // Preview the choice without changing this document, sibling pages or
    // the profile. The actual preference is saved only on Continue.
    const locale = step === "language" ? form.elements.locale.value : i18n.locale;
    const preview = $("welcomePreview");
    preview.lang = locale;
    for (const el of preview.querySelectorAll("[data-sample]"))
      el.textContent = i18n.tFor(locale, "welcome.sample." + el.dataset.sample);
    const now = new Date(), hour = now.getHours();
    const period = hour >= 5 && hour < 12 ? "Morning" : hour >= 12 && hour < 18
      ? "Afternoon" : hour >= 18 && hour < 23 ? "Evening" : "Night";
    $("welcomeGreeting").textContent = i18n.tFor(locale, "common.good" + period) + ".";
    $("welcomeDate").textContent = now.toLocaleDateString(locale,
      { weekday:"long", month:"long", day:"numeric" }) + "  ·  " +
      now.toLocaleTimeString(locale, { hour:"2-digit", minute:"2-digit" });
  }
  $("welcomeChoices").onchange = sample;
  function labels() {
    sample();
    document.title = t("title");
    $("welcomeProgress").setAttribute("aria-label", t("progress"));
    for (const item of root.querySelectorAll("[data-stage]")) {
      item.setAttribute("aria-label", t(item.dataset.stage));
      if (item.dataset.stage === step) item.setAttribute("aria-current", "step");
      else item.removeAttribute("aria-current");
    }
    for (const item of root.querySelectorAll("[data-w]")) item.textContent = t(item.dataset.w);
    const loading = step === "loading";
    $("welcomeTitle").textContent = t(loading ? "title" : step);
    $("welcomeHint").textContent = loading ? "" : t((sessionOnly ? "session." : "") + step + "Hint");
    if (sessionOnly && step === "theme") $("welcomeNext").querySelector("[data-w]").textContent = t("start");
    if (!error.hidden) error.textContent = t(loading ? "loadError" : "error");
  }
  function show(next) {
    root.toggleAttribute("data-back", step === "import" && next === "theme");
    step = root.dataset.step = next;
    error.hidden = $("welcomeRetry").hidden = true;
    $("welcomeProgress").hidden = next === "done" || next === "loading";
    $("welcomeChoices").hidden = next !== "language";
    $("welcomeThemes").hidden = next !== "theme";
    $("welcomeNext").hidden = next !== "language" && next !== "theme";
    $("welcomeBack").hidden = next !== "theme" && next !== "import";
    for (const control of importControls) control.hidden = next !== "import";
    $("welcomeStart").hidden = next !== "done";
    if (next === "language") form.elements.locale.value = i18n.locale;
    if (next === "theme") {
      original = design.get();
      form.elements.theme.value = original.appearance.theme;
    }
    labels();
    if (next !== "loading") $("welcomeTitle").focus();
  }
  async function run(action) {
    if (busy) return;
    busy = true;
    const focus = document.activeElement;
    root.setAttribute("aria-busy", "true");
    error.hidden = true;
    for (const control of form.elements) control.disabled = true;
    try {
      await action();
    } catch (_) {
      $("welcomeRetry").hidden = step !== "loading";
      error.textContent = t(step === "loading" ? "loadError" : "error");
      error.hidden = false;
    } finally {
      root.removeAttribute("aria-busy");
      for (const control of form.elements) control.disabled = false;
      busy = false;
      if (!error.hidden) (step === "loading" ? $("welcomeRetry") : focus)?.focus();
    }
  }
  function load() {
    show("loading");
    return run(async () => {
      const status = await R.json({ cmd: "welcomeStatus" });
      if (typeof status.pending !== "boolean" || !["en-US", "ru-RU"].includes(status.locale))
        throw new Error("invalid welcome status");
      if (status.locale !== i18n.locale) i18n.setLocale(status.locale);
      if (status.pending && !design.loaded()) await design.load();
      // The capability declaration alone never selects this mode. Only a
      // pending first-party session can omit the optional import step.
      sessionOnly = status.pending && status.sessionOnly === true;
      if (sessionOnly) {
        root.toggleAttribute("data-session-only", true);
        root.querySelector('[data-stage="import"]').remove();
        for (const control of importControls) control.remove();
      }
      show(status.pending ? "language" : "done");
    });
  }
  addEventListener("rooted-locale", () => {
    if (step === "language") form.elements.locale.value = i18n.locale;
    labels();
  });
  // A theme edit in another window invalidates the old preview revision.
  // Show its choice rather than silently overwriting it on Continue or Back.
  addEventListener("rooted-native", ({detail}) => {
    if (step !== "theme" || detail?.type !== "settingsChanged" ||
        !(detail.design?.revision > original.revision)) return;
    original = design.get();
    form.elements.theme.value = original.appearance.theme;
  });
  $("welcomeRetry").onclick = load;
  $("welcomeThemes").onchange = () => {
    if (busy || step !== "theme") return;
    // Only the current document previews this selection. No settings write,
    // cross-window change or profile update until Continue succeeds.
    design.preview({ ...original, appearance: { ...original.appearance, theme: form.elements.theme.value } });
  };
  $("welcomeBack").onclick = () => {
    if (busy) return;
    if (step === "theme") {
      design.preview(original);
      show("language");
    } else if (step === "import") show("theme");
  };
  // A fast save can finish between clicks of one double-click. The next
  // action occupies the same spot; a repeated click must not confirm it.
  form.addEventListener("click", event => {
    if (event.detail > 1 && event.target.closest("button")) {
      event.preventDefault();
      event.stopPropagation();
    }
  }, true);
  form.addEventListener("keydown", event => {
    if (event.repeat && (event.key === "Enter" || event.key === " ")) event.preventDefault();
  });
  form.onsubmit = (event) => {
    event.preventDefault();
    if (step === "language") {
      const locale = form.elements.locale.value;
      run(async () => {
        const saved = await R.json({ cmd: "setSetting", k: "locale", v: locale });
        if (saved.locale !== locale) throw new Error("locale not saved");
        if (i18n.locale !== locale) i18n.setLocale(locale);
        show("theme");
      });
    } else if (step === "theme") {
      const theme = form.elements.theme.value;
      run(async () => {
        const saved = await R.json({ cmd: "welcomeTheme", theme, expectedRevision: original.revision });
        if (saved.appearance?.theme !== theme) throw new Error("theme not saved");
        design.apply(saved, { source: "save" });
        if (sessionOnly) {
          // A failed final acknowledgement must leave the committed revision
          // available to retry, even after going back to the language step.
          original = design.get();
          await complete("skip");
        } else show("import");
      });
    }
  };
  function go(openImport) {
    const url = "rooted://app/" + (openImport ? "import.html" : "newtab.html");
    // CEF: replace this document, never a different tab that gained focus
    // while the commit was in flight. Preview uses an isolated srcdoc router.
    if (R.preview) return R.json({ cmd: "navigate", url });
    location.replace(url);
  }
  async function complete(action) {
    const result = await R.json({ cmd: "welcomeDone", action });
    if (result.done !== true) throw new Error("setup not saved");
    await go(action === "import");
  }
  function finish(action) {
    if (step !== "import" || sessionOnly) return;
    run(() => complete(action));
  }
  $("welcomeImport").onclick = () => finish("import");
  $("welcomeSkip").onclick = () => finish("skip");
  $("welcomeStart").onclick = () => { if (step === "done") run(() => go(false)); };
  load();
})();
