(() => {
  "use strict";
  const i18n = window.RootedI18n;
  const select = document.getElementById("uiLocale");
  const error = document.getElementById("uiLocaleError");
  function sync() {
    document.getElementById("uiLocaleLabel").textContent = i18n.t("settings.locale.label");
    document.getElementById("uiLocaleHint").textContent = i18n.t("settings.locale.hint");
    error.textContent = error.hidden ? "" : i18n.t("settings.locale.error");
    select.value = i18n.locale;
    window.RootedSelect?.refresh(select);
  }
  sync();
  addEventListener("rooted-locale", sync);
  select.addEventListener("change", async () => {
    if (select.disabled) return;
    const locale = select.value;
    error.hidden = true;
    select.disabled = true;
    window.RootedSelect?.refresh(select);
    try {
      const saved = await RootedUI.json({ cmd: "setSetting", k: "locale", v: locale });
      if (saved.locale !== locale) throw new Error("locale not saved");
      if (i18n.locale !== locale) i18n.setLocale(locale);
    } catch (_) {
      error.hidden = false;
    } finally {
      select.disabled = false;
      sync();
    }
  });
})();
