// The build passes only this document's catalog. No network or late translation scan.
((messages) => {
  "use strict";
  const root = document.documentElement;
  const storageKey = "rooted.locale.v1";
  const native = typeof window.cefQuery === "function" && !window.__ROOTED_PREVIEW_RPC__;
  const supported = value => value === "en-US" || value === "ru-RU";
  function initial() {
    if (supported(root.dataset.locale)) return root.dataset.locale;
    if (supported(window.__ROOTED_LOCALE__)) return window.__ROOTED_LOCALE__;
    if (!native) {
      try {
        const saved = localStorage.getItem(storageKey);
        if (supported(saved)) return saved;
      } catch (_) {}
    }
    return "en-US";
  }
  let locale = initial(), plural;
  root.lang = root.dataset.locale = locale;
  const bindings = [];
  const token = /\{([A-Za-z][\w]*)\}/g;
  // Read a different catalog without committing a preference or signalling
  // a locale change (setup previews). Keep the common t() path unchanged.
  function tFor(lang, key, params = {}) {
    if (!supported(lang)) throw new RangeError("Unsupported locale");
    return translate(lang, key, params);
  }
  function t(key, params = {}) {
    return translate(locale, key, params);
  }
  function translate(lang, key, params) {
    const entry = messages[lang][key];
    if (entry === undefined) return '[' + key + ']';
    let value = entry;
    if (typeof entry !== "string") {
      const rules = lang === locale ? (plural ??= new Intl.PluralRules(locale)) : new Intl.PluralRules(lang);
      value = entry[rules.select(params.count)] ?? entry.other;
    }
    return value.replace(token, (placeholder, name) =>
      Object.hasOwn(params, name) ? String(params[name]) : placeholder);
  }
  function refresh() {
    for (const binding of bindings) {
      const {node, attr, key} = binding;
      if (!node.isConnected) continue;
      const current = attr ? node.getAttribute(attr) : node.data;
      // A component that replaced a static label now owns it. Never translate
      // user input, page titles, third-party text or other mutable content.
      if (current !== binding.last) continue;
      const next = binding.before + t(key) + binding.after;
      if (current === next) continue;
      if (attr) node.setAttribute(attr, next);
      else node.data = next;
      binding.last = next;
    }
  }
  function mount() {
    // Called once, by the parser, before the page's interactive scripts.
    for (const el of document.querySelectorAll("[data-rl]")) {
      for (const slot of el.dataset.rl.split(" ")) {
        const [part,key] = slot.split(":");
        const attr = part.startsWith("@") ? part.slice(1) : "";
        const node = attr ? el : el.childNodes[Number(part)];
        if (!node || (!attr && node.nodeType !== Node.TEXT_NODE)) continue;
        const last = attr ? node.getAttribute(attr) : node.data;
        const value = last?.trim();
        if (!value || (value !== messages["ru-RU"][key] && value !== messages["en-US"][key])) continue;
        if (el.tagName === "OPTION" && !el.hasAttribute("value")) el.setAttribute("value", el.value);
        bindings.push({attr,node,key,last,before:last.slice(0,last.indexOf(value)),after:last.slice(last.indexOf(value)+value.length)});
      }
    }
    refresh();
  }
  function setLocale(next) {
    if (!supported(next)) throw new RangeError("Unsupported locale");
    if (!native) {
      try {localStorage.setItem(storageKey,next);} catch (_) {}
    }
    if (next === locale) return;
    locale = next;
    plural = null;
    root.lang = root.dataset.locale = locale;
    refresh();
    dispatchEvent(new CustomEvent("rooted-locale",{detail:{locale}}));
  }
  window.RootedI18n = Object.freeze({get locale(){return locale;},t,tFor,setLocale,mount,
    sourceMatches(key,value){return Object.hasOwn(messages["ru-RU"],key) && messages["ru-RU"][key] === value;}});
  addEventListener("rooted-native",({detail})=>{
    if (detail?.type === "settingsChanged" && supported(detail.locale)) setLocale(detail.locale);
  });
  if (!native) addEventListener("storage", e=>{
    if (e.key === storageKey && supported(e.newValue)) setLocale(e.newValue);
  });
})(/*ROOTED_MESSAGES*/{});
