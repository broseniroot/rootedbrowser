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
