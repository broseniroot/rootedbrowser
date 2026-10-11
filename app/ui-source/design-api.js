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
