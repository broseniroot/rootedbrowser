(() => {
  "use strict";
  const t = (key, fallback, params) => window.RootedI18n?.t(key, params) ?? fallback;
  const D = window.RootedDesign, R = window.RootedUI, $ = (id) => document.getElementById(id);
  if (!D) return;

  const TOKEN_LABELS = () => [
    ["bg", t("design.token.bg", "Главный фон"), "#131916"], ["surface", t("design.token.surface", "Поверхность"), "#1d2521"],
    ["raised", t("design.token.raised", "Поднятая поверхность"), "#29332d"], ["dialog", t("design.token.dialog", "Диалоги"), "#1c241f"],
    ["text", t("design.token.text", "Основной текст"), "#edf1ec"], ["muted", t("design.token.muted", "Вторичный текст"), "#a2ada5"],
    ["subtle", t("design.token.subtle", "Тихий текст"), "#99a59c"], ["line", t("design.token.line", "Разделители"), "#38433c"],
    ["controlLine", t("design.token.controls", "Границы контролов"), "#697b6e"], ["accent", t("design.token.accent", "Акцент"), "#b6e9c7"],
    ["accentInk", t("design.token.accentInk", "Текст на акценте"), "#172d1f"], ["danger", t("design.token.danger", "Опасное действие"), "#f4ab9c"],
    ["dangerFill", t("design.token.dangerFill", "Заливка опасного"), "#963b33"], ["glow", t("design.token.glow", "Свечение"), "#7baf8715"],
  ];
  // AI-CHAT-STYLES-PLAN §10.4: colours of the «Вид ИИ-чата» views (not «Базовый»).
  // ai-style-<view>.css reads --rooted-ai-<view>-<name>, then --rooted-ai-view-<name>,
  // then the view's own colour, so an empty field keeps the view as designed.
  const AI_VIEW_TOKENS = () => [
    ["aiViewBg", t("design.token.viewBackground", "Фон вида"), "#ffffff"], ["aiViewPanel", t("design.token.viewPanel", "Панели и поле ввода"), "#ffffff"],
    ["aiViewText", t("design.token.viewText", "Текст"), "#111216"], ["aiViewMuted", t("design.token.muted", "Вторичный текст"), "#6b6e78"],
    ["aiViewLine", t("design.token.line", "Разделители"), "#e3e4ea"], ["aiViewAccent", t("design.token.accent", "Акцент"), "#7b6cf0"],
    ["aiViewAccent2", t("design.token.gradientEnd", "Второй цвет градиента"), "#5ab8ff"], ["aiViewAccentInk", t("design.token.accentInk", "Текст на акценте"), "#ffffff"],
  ];
  // «Акцент из темы»: the views take the browser theme accent (Design API --accent).
  const AI_VIEW_THEME_ACCENT = Object.freeze({
    aiViewAccent: "var(--accent)", aiViewAccent2: "color-mix(in srgb,var(--accent) 72%,#ffffff)",
    aiViewAccentInk: "var(--accent-ink)", aiViewFocus: "color-mix(in srgb,var(--accent) 45%,transparent)",
    aiViewOrbA: "var(--accent)", aiViewOrbB: "color-mix(in srgb,var(--accent) 40%,#ffffff)",
    aiViewOrbC: "color-mix(in srgb,var(--accent) 62%,#000000)",
  });
  const AI_VIEW_ACCENT_KEYS = new Set(Object.keys(AI_VIEW_THEME_ACCENT));
  const METRICS = () => [
    ["tabHeight", t("design.metric.tabHeight", "Высота вкладки"), 26, 64, " px"],
    ["toolbarHeight", t("design.metric.toolbarHeight", "Высота адресной панели"), 28, 72, " px"],
    ["bookmarksHeight", t("design.metric.bookmarksHeight", "Высота закладок"), 20, 64, " px"],
    ["chromeWidth", t("design.metric.chromeWidth", "Ширина боковой оболочки"), 180, 520, " px"],
    ["tabMinWidth", t("design.metric.tabMin", "Минимальная ширина вкладки"), 40, 220, " px"],
    ["tabMaxWidth", t("design.metric.tabMax", "Максимальная ширина вкладки"), 80, 480, " px"],
    ["iconSize", t("design.metric.iconSize", "Размер иконок"), 12, 32, " px"],
    ["controlHeight", t("design.metric.controlHeight", "Высота контролов"), 26, 64, " px"],
    ["sidebarWidth", t("design.metric.sidebarWidth", "Ширина внутреннего меню"), 180, 420, " px"],
    ["pageWidth", t("design.metric.pageWidth", "Максимальная ширина страниц"), 560, 1800, " px"],
  ];
  const PRESETS = () => [
    { id: "rooted", name: "ROOTED", swatch: "linear-gradient(135deg,#131916,#29332d 65%,#b6e9c7)", patch: {} },
    // UI v2 (SYSTEM-PAGES-REDESIGN-PLAN §11.2): neutral «Графит» palettes matching the
    // redesign reference; service pages follow any theme, these just look 1:1.
    { id: "graphite", name: "Графит",label: t("design.preset.graphite", "Графит"), tags: [t("design.tag.dark", "Тёмная"), t("design.tag.new", "Новый дизайн")], swatch: "linear-gradient(135deg,#0c0c0d,#232325 65%,#ececed)", patch: { appearance: { theme: "dark", accent: "mint" }, tokens: { bg: "#0c0c0d", surface: "#161617", raised: "#232325", dialog: "#161617", text: "#f5f5f6", muted: "#94969c", subtle: "#85888e", line: "#26272b", controlLine: "#333438", accent: "#ececed", accentInk: "#0c0c0d", accentSoft: "#ffffff12", glow: "#00000000" }, shape: { radius: 12, controlRadius: 8, tabRadius: 8, shadow: "none" } } },
    { id: "graphite-light", name: "Графит светлая",label: t("design.preset.graphiteLight", "Графит светлая"), tags: [t("design.tag.light", "Светлая"), t("design.tag.new", "Новый дизайн")], swatch: "linear-gradient(135deg,#ffffff,#f2f4f7 65%,#101828)", patch: { appearance: { theme: "light", accent: "mint" }, tokens: { bg: "#ffffff", surface: "#f9fafb", raised: "#f2f4f7", dialog: "#ffffff", text: "#101828", muted: "#475467", subtle: "#667085", line: "#eaecf0", controlLine: "#d0d5dd", accent: "#101828", accentInk: "#ffffff", accentSoft: "#1018280d", glow: "#00000000" }, shape: { radius: 12, controlRadius: 8, tabRadius: 8, shadow: "none" } } },
    { id: "graphite-oled", name: "Графит OLED",label: t("design.preset.graphiteOLED", "Графит OLED"), tags: [t("design.tag.dark", "Тёмная"), t("design.tag.new", "Новый дизайн")], swatch: "linear-gradient(135deg,#000,#161617 65%,#ececed)", patch: { appearance: { theme: "dark", accent: "mint" }, tokens: { bg: "#000000", surface: "#0c0c0d", raised: "#1a1a1c", dialog: "#0c0c0d", text: "#f5f5f6", muted: "#94969c", subtle: "#85888e", line: "#1f2023", controlLine: "#2c2d31", accent: "#ececed", accentInk: "#000000", accentSoft: "#ffffff10", glow: "#00000000" }, shape: { radius: 12, controlRadius: 8, tabRadius: 8, shadow: "none" } } },
    { id: "oled", name: "OLED", swatch: "linear-gradient(135deg,#000,#171717 70%,#7df5ae)", patch: { appearance: { theme: "dark", accent: "mint" }, tokens: { bg: "#000000", surface: "#0b0b0b", raised: "#171717", dialog: "#0d0d0d", line: "#2b2b2b", accent: "#7df5ae", accentInk: "#07140c" }, shape: { radius: 6, controlRadius: 5, tabRadius: 5, shadow: "none" } } },
    { id: "forest", name: "Forest", swatch: "linear-gradient(135deg,#0a1712,#163c2c 65%,#d8b56a)", patch: { tokens: { bg: "#0a1712", surface: "#11231b", raised: "#193529", dialog: "#0d1e17", text: "#edf6ef", muted: "#a5bdad", line: "#2e5141", accent: "#d8b56a", accentInk: "#2b210c", glow: "#d8b56a18" }, background: { type: "gradient", gradient: "radial-gradient(circle at 70% 10%,#244c38 0,transparent 45%),linear-gradient(150deg,#07110d,#14291f)", overlay: 0 } } },
    { id: "nord", name: "Nord", swatch: "linear-gradient(135deg,#242933,#3b4252 65%,#88c0d0)", patch: { appearance: { theme: "dark", accent: "ice" }, tokens: { bg: "#242933", surface: "#2e3440", raised: "#3b4252", dialog: "#2b303b", text: "#eceff4", muted: "#b7c2d0", line: "#4c566a", accent: "#88c0d0", accentInk: "#172027", danger: "#bf616a" } } },
    { id: "sunset", name: "Sunset", swatch: "linear-gradient(135deg,#241a22,#573143 60%,#ffc07a)", patch: { appearance: { theme: "dark", accent: "sand" }, tokens: { bg: "#1d151b", surface: "#2b1d27", raised: "#422b38", dialog: "#271a22", text: "#fff2eb", muted: "#c7aab3", line: "#604050", accent: "#ffc07a", accentInk: "#3b210b", glow: "#ff8a5b1f" }, background: { type: "gradient", gradient: "radial-gradient(circle at 80% 0,#7b3f54 0,transparent 42%),linear-gradient(150deg,#171017,#3a222e)", overlay: 0 }, shape: { radius: 16, controlRadius: 11, tabRadius: 14, shadow: "strong" } } },
    { id: "paper", name: "Paper", swatch: "linear-gradient(135deg,#f4f0e7,#fffdf7 65%,#84613a)", patch: { appearance: { theme: "light", accent: "sand" }, tokens: { bg: "#f4f0e7", surface: "#fffdf7", raised: "#e9e1d4", dialog: "#fffaf1", text: "#332b23", muted: "#75695d", line: "#cfc4b4", accent: "#84613a", accentInk: "#ffffff" }, typography: { family: "serif", scale: 103, weight: 400, lineHeight: 1.58 }, shape: { radius: 4, controlRadius: 3, tabRadius: 3, shadow: "soft" } } },
    {id:"glass",name:"Glass",swatch:"linear-gradient(135deg,#17232d,#8ed8f8)",patch:{tokens:{bg:"#101820",surface:"#1b2b37cc",raised:"#294657cc",dialog:"#152630ee",text:"#f4fbff",muted:"#b8cbd5",line:"#6f96aa",accent:"#8ed8f8",accentInk:"#08202c"}}},
    {id:"amber",name:"Amber",swatch:"linear-gradient(135deg,#181209,#f4b942)",patch:{tokens:{bg:"#181209",surface:"#271c0d",raised:"#3b2912",dialog:"#21170b",text:"#fff4dc",muted:"#cdbb98",line:"#61451e",accent:"#f4b942",accentInk:"#261600"}}},
    {id:"crimson",name:"Crimson",swatch:"linear-gradient(135deg,#160a0f,#ef5b78)",patch:{tokens:{bg:"#160a0f",surface:"#271017",raised:"#3b1723",dialog:"#210d14",text:"#fff0f3",muted:"#c9a8b1",line:"#63263a",accent:"#ef5b78",accentInk:"#31040d"}}},
    {id:"mono",name:"Mono",swatch:"linear-gradient(135deg,#101010,#eee)",patch:{tokens:{bg:"#101010",surface:"#1b1b1b",raised:"#292929",dialog:"#171717",text:"#f2f2f2",muted:"#b0b0b0",line:"#484848",accent:"#e6e6e6",accentInk:"#111"},shape:{radius:2,controlRadius:2,tabRadius:2,shadow:"none"}}},
    {id:"teal",name:"Teal",swatch:"linear-gradient(135deg,#071717,#64d8cb)",patch:{tokens:{bg:"#071717",surface:"#0d2726",raised:"#143b39",dialog:"#0a211f",text:"#ecfffc",muted:"#a6c9c5",line:"#285d59",accent:"#64d8cb",accentInk:"#052523"}}},
    {id:"solarized",name:"Solarized",swatch:"linear-gradient(135deg,#002b36,#b58900)",patch:{tokens:{bg:"#002b36",surface:"#073642",raised:"#174b56",dialog:"#06323d",text:"#fdf6e3",muted:"#93a1a1",line:"#315a63",accent:"#b58900",accentInk:"#fff7d7"}}},
    {id:"macos",name:"macOS",swatch:"linear-gradient(135deg,#eef1f6,#ffffff 60%,#0a84ff)",patch:{appearance:{theme:"light",accent:"ice"},tokens:{bg:"#eef1f6",surface:"#ffffffcc",raised:"#ffffff",dialog:"#f8f9fbeb",text:"#1d1d1f",muted:"#6e6e73",line:"#c7c7cc",accent:"#0a84ff",accentInk:"#ffffff"},shape:{radius:12,controlRadius:9,tabRadius:10,shadow:"soft"},typography:{family:"system",scale:100,weight:400,lineHeight:1.45}}},
    {id:"liquid-glass",name:"Liquid Glass",swatch:"linear-gradient(135deg,#101728,#65d9ff 55%,#be8cff)",patch:{appearance:{theme:"dark",accent:"ice"},tokens:{bg:"#08101f",surface:"#ffffff18",raised:"#ffffff24",dialog:"#111b31d9",text:"#f7fbff",muted:"#b8c7dc",line:"#ffffff35",accent:"#70ddff",accentInk:"#04141d",glow:"#76dfff38"},background:{type:"gradient",gradient:"radial-gradient(circle at 15% 0,#3169a8 0,transparent 42%),radial-gradient(circle at 90% 15%,#744ca8 0,transparent 38%),linear-gradient(145deg,#07101f,#16243d)",overlay:0},shape:{radius:20,controlRadius:14,tabRadius:16,shadow:"strong"}}},
    // Hotfix 5: «живые» основы — используют раскладки (сверху/снизу/слева/справа),
    // метрики, порядок частей, движение, scopes, elements, @rooted и встроенные
    // медиа rooted://app/bg-* (SVG-картинки и зацикленные WebM-видео).
    {id:"studio-left",name:"Studio · слева",label: t("design.preset.studioLeft", "Studio · слева"),tags:[t("design.tag.left", "Слева"),t("design.tag.photo", "Фото")],swatch:"url(rooted://app/bg-bloom.svg) center/cover,linear-gradient(135deg,#0a0b1e,#7c5cff 55%,#2ad1ff)",patch:{appearance:{theme:"dark",accent:"ice"},tokens:{bg:"#0b0c1f",surface:"#141634cc",raised:"#ffffff1c",dialog:"#121430ee",text:"#f4f3ff",muted:"#b9b6d8",line:"#ffffff26",accent:"#9d8cff",accentInk:"#100a2e",glow:"#9d8cff33"},background:{type:"image",image:"rooted://app/bg-bloom.svg",fit:"cover",position:"center",blur:0,brightness:90,overlay:30},layout:{tabsPosition:"left",toolbarOrder:["navigation","omnibox","ai","shields","downloads"],tabOrder:["favicon","title","audio","close"]},metrics:{chromeWidth:288,tabHeight:38,toolbarHeight:34,controlHeight:38},shape:{radius:16,controlRadius:12,tabRadius:12,shadow:"strong"},density:"comfortable",motion:{defaultDuration:220,keyframes:{"studio-in":"from{opacity:0;transform:translateX(-6px)}to{opacity:1;transform:none}"}},elements:{"chrome.tab":{animation:"studio-in 260ms var(--rooted-motion-easing) both"},"chrome.tab.active":{style:{"box-shadow":"0 6px 22px var(--glow)","background":"#ffffff22"}}},customCSS:"@rooted chrome.omnibox {\n  border-radius: 14px;\n  background: #00000033;\n}\n"}},
    {id:"topograph-right",name:"Topograph · справа",label: t("design.preset.topographRight", "Topograph · справа"),tags:[t("design.tag.right", "Справа"),t("design.tag.photo", "Фото")],swatch:"url(rooted://app/bg-topo.svg) center/cover,linear-gradient(135deg,#050c09,#173a2b 60%,#9fe0b8)",patch:{appearance:{theme:"dark",accent:"mint"},tokens:{bg:"#07110d",surface:"#0d1d16dd",raised:"#173327",dialog:"#0b1a13f0",text:"#e8f6ee",muted:"#9dbcab",line:"#2b4b3c",accent:"#9fe0b8",accentInk:"#06170e",glow:"#9fe0b826"},background:{type:"image",image:"rooted://app/bg-topo.svg",fit:"cover",position:"center",brightness:100,overlay:10},typography:{family:"mono",scale:96,weight:400,lineHeight:1.5},layout:{tabsPosition:"right",toolbarOrder:["ai","navigation","omnibox","downloads","shields"],tabOrder:["favicon","title","close","audio"]},metrics:{chromeWidth:270,tabHeight:32,toolbarHeight:30},density:"compact",shape:{radius:6,controlRadius:5,tabRadius:4,borderWidth:1,shadow:"none"},elements:{"chrome.tab.active":{style:{"outline":"1px solid var(--accent)","outline-offset":"-1px"}}},customCSS:"@rooted chrome.tab.title {\n  letter-spacing: .02em;\n}\n"}},
    {id:"dunes-bottom",name:"Dunes · снизу",label: t("design.preset.dunesBottom", "Dunes · снизу"),tags:[t("design.tag.bottom", "Снизу"),t("design.tag.photo", "Фото")],swatch:"url(rooted://app/bg-dunes.svg) center/cover,linear-gradient(160deg,#2b1838,#a24d5c 50%,#f3a46a)",patch:{appearance:{theme:"dark",accent:"sand"},tokens:{bg:"#1f1424",surface:"#2c1c2fd9",raised:"#ffffff1f",dialog:"#2a1a2cf2",text:"#fff3ea",muted:"#e0bfb8",line:"#ffffff2a",accent:"#ffc07a",accentInk:"#3b210b",glow:"#ff9a6a30"},background:{type:"image",image:"rooted://app/bg-dunes.svg",fit:"cover",position:"center bottom",brightness:95,overlay:18},layout:{tabsPosition:"bottom",toolbarOrder:["navigation","omnibox","ai","downloads","shields"]},metrics:{tabHeight:34,toolbarHeight:34,tabMaxWidth:220},shape:{radius:18,controlRadius:999,tabRadius:999,shadow:"strong"},typography:{family:"system",scale:101,weight:500,lineHeight:1.5},elements:{"chrome.tab.active":{style:{"background":"var(--accent)","color":"var(--accent-ink, #3b210b)"}}},scopes:{newtab:{elements:{"newtab.greeting":{style:{"text-shadow":"0 4px 30px #00000066"}}}}}}},
    {id:"nebula-live",name:"Nebula Live",tags:[t("design.tag.top", "Сверху"),t("design.tag.video", "Видео")],swatch:"radial-gradient(circle at 25% 40%,#3a2a9e,transparent 45%),radial-gradient(circle at 75% 55%,#0e6f8a,transparent 45%),#060a1c",patch:{appearance:{theme:"dark",accent:"ice"},tokens:{bg:"#060a1c",surface:"#ffffff12",raised:"#ffffff20",dialog:"#0d1430e6",text:"#f3f6ff",muted:"#aeb8d8",line:"#ffffff24",accent:"#7fd7ff",accentInk:"#03131d",glow:"#7fd7ff33"},background:{type:"video",video:"rooted://app/bg-nebula.webm",fit:"cover",position:"center",blur:0,brightness:100,overlay:12},layout:{tabsPosition:"top"},metrics:{tabHeight:36,toolbarHeight:34},shape:{radius:20,controlRadius:14,tabRadius:14,shadow:"strong"},motion:{defaultDuration:260,keyframes:{"nebula-glow":"0%,100%{box-shadow:0 0 0 1px var(--line),0 0 14px var(--glow)}50%{box-shadow:0 0 0 1px var(--accent),0 0 26px var(--glow)}"}},elements:{"chrome.omnibox":{style:{"background":"#00000040","backdrop-filter":"blur(18px)"},animation:"nebula-glow 6s ease-in-out infinite"}},scopes:{ai:{background:{type:"video",video:"rooted://app/bg-nebula.webm",overlay:45}}}}},
    {id:"ember-live",name:"Ember Live · снизу",label: t("design.preset.emberBottom", "Ember Live · снизу"),tags:[t("design.tag.bottom", "Снизу"),t("design.tag.video", "Видео")],swatch:"radial-gradient(circle at 35% 35%,#7a2a14,transparent 45%),radial-gradient(circle at 75% 60%,#a2501f,transparent 40%),#140507",patch:{appearance:{theme:"dark",accent:"sand"},tokens:{bg:"#140507",surface:"#22090ccc",raised:"#ffffff1a",dialog:"#1d080bee",text:"#fff1e8",muted:"#d4ab9e",line:"#ffffff22",accent:"#ff9a52",accentInk:"#2a0e02",glow:"#ff7a3a33"},background:{type:"video",video:"rooted://app/bg-ember.webm",fit:"cover",position:"center",brightness:105,overlay:8},layout:{tabsPosition:"bottom",toolbarOrder:["navigation","omnibox","downloads","shields","ai"]},metrics:{tabHeight:32,toolbarHeight:32},shape:{radius:12,controlRadius:10,tabRadius:10,shadow:"soft"},typography:{family:"serif",scale:102,weight:400,lineHeight:1.55},motion:{defaultDuration:240},elements:{"chrome.tab.active":{style:{"box-shadow":"inset 0 -2px 0 var(--accent),0 0 18px var(--glow)"}}}}},
    {id:"aurora-live",name:"Aurora Live · слева",label: t("design.preset.auroraLeft", "Aurora Live · слева"),tags:[t("design.tag.left", "Слева"),t("design.tag.video", "Видео")],swatch:"radial-gradient(circle at 30% 60%,#1d6a52,transparent 45%),radial-gradient(circle at 80% 40%,#1b3f8a,transparent 40%),#03100f",patch:{appearance:{theme:"dark",accent:"mint"},tokens:{bg:"#03100f",surface:"#06191799",raised:"#ffffff18",dialog:"#071a18ee",text:"#ecfff7",muted:"#a3c9bb",line:"#ffffff1f",accent:"#5ff0b8",accentInk:"#02180f",glow:"#5ff0b830"},background:{type:"video",video:"rooted://app/bg-aurora.webm",fit:"cover",position:"center",overlay:10},layout:{tabsPosition:"left"},metrics:{chromeWidth:300,tabHeight:40,toolbarHeight:34,controlHeight:40},density:"spacious",shape:{radius:18,controlRadius:14,tabRadius:14,shadow:"soft"},motion:{defaultDuration:280,keyframes:{"aurora-breathe":"0%,100%{opacity:.85}50%{opacity:1}"}},elements:{"chrome.tab.active":{style:{"background":"linear-gradient(90deg,#5ff0b833,#ffffff10)"}},"chrome.newTab":{animation:"aurora-breathe 5s ease-in-out infinite"}}}},
    {id:"terminal",name:"Terminal",tags:[t("design.tag.top", "Сверху"),t("design.tag.compact", "Компакт")],swatch:"repeating-linear-gradient(0deg,#00ff8812 0 1px,transparent 1px 4px),linear-gradient(135deg,#000,#04140a)",patch:{appearance:{theme:"dark",accent:"mint"},tokens:{bg:"#020604",surface:"#06110a",raised:"#0b1d11",dialog:"#04100a",text:"#b8ffcf",muted:"#5fae7c",line:"#12402a",accent:"#33ff99",accentInk:"#001a0b",glow:"#33ff9922"},typography:{family:"mono",scale:94,weight:500,lineHeight:1.4},density:"compact",metrics:{tabHeight:28,toolbarHeight:28,bookmarksHeight:22,tabMinWidth:48,tabMaxWidth:160,controlHeight:30},shape:{radius:0,controlRadius:0,tabRadius:0,borderWidth:1,shadow:"none"},motion:{defaultDuration:90,defaultEasing:"steps(3,end)",keyframes:{"term-blink":"0%,49%{opacity:1}50%,100%{opacity:.35}"}},layout:{tabsPosition:"top",tabOrder:["title","audio","close","favicon"]},elements:{"chrome.security":{animation:"term-blink 1.2s steps(1) infinite"}},customCSS:"@rooted chrome.tab.active {\n  text-decoration: underline;\n  text-underline-offset: 4px;\n}\n"}},
    {id:"zen-right",name:"Zen · справа",label: t("design.preset.zenRight", "Zen · справа"),tags:[t("design.tag.right", "Справа"),t("design.tag.light", "Светлая")],swatch:"linear-gradient(135deg,#f6f3ec,#fffdf8 60%,#7a8f6a)",patch:{appearance:{theme:"light",accent:"sand"},tokens:{bg:"#f3efe6",surface:"#fbf9f3",raised:"#ece6d9",dialog:"#fffcf5",text:"#2f3328",muted:"#6f7565",line:"#d8d1c1",accent:"#6f8a5c",accentInk:"#ffffff",glow:"#6f8a5c22"},background:{type:"gradient",gradient:"radial-gradient(circle at 90% 0,#e3ead7 0,transparent 40%),linear-gradient(180deg,#f6f3ec,#efe9dc)",overlay:0},typography:{family:"serif",scale:104,weight:400,lineHeight:1.6},layout:{tabsPosition:"right",toolbarOrder:["navigation","omnibox","ai","downloads","shields"]},metrics:{chromeWidth:250,tabHeight:36,controlHeight:40},density:"spacious",shape:{radius:12,controlRadius:10,tabRadius:10,shadow:"soft"},elements:{"chrome.bookmarksBar":{hidden:true}}}},
  ];
  const partNames = () => ({ navigation: t("design.part.navigation", "Навигация"), omnibox: t("design.part.address", "Адрес"), shields: t("design.part.shield", "Щит"), downloads: t("design.part.downloads", "Загрузки"), ai: t("design.part.ai", "ИИ"), favicon: t("design.part.favicon", "Иконка"), title: t("design.part.title", "Заголовок"), audio: t("design.part.audio", "Звук"), close: t("design.part.close", "Закрытие") });

  let draft, profileState = { revision: 0, active: "", profiles: [] };
  let undoStack = [], redoStack = [], dirty = false, saveTimer = 0, saving = false;
  let selectedElement = "chrome.root", selectedScope = "global", backgroundRegion = "chrome", surfaceBackgroundScope = "settings", errorDesignScope = "error";
  let historyKey = "", historyAt = 0;
  const elements = D.elements();

  function clone(v) { return JSON.parse(JSON.stringify(v)); }
  function merge(base, patch) {
    const out = clone(base);
    for (const [k, v] of Object.entries(patch || {}))
      out[k] = v && typeof v === "object" && !Array.isArray(v) && out[k] && typeof out[k] === "object" && !Array.isArray(out[k]) ? merge(out[k], v) : clone(v);
    return out;
  }
  function scopeDoc(scope = selectedScope, create = true) {
    if (scope === "global") return draft;
    if (create) draft.scopes[scope] ||= {};
    return draft.scopes[scope] || {};
  }
  function splitBackground() { return !!(draft.scopes?.chrome?.background || draft.scopes?.newtab?.background); }
  function currentBackground() {
    if (!splitBackground()) return draft.background;
    draft.scopes ||= {}; draft.scopes[backgroundRegion] ||= {};
    return (draft.scopes[backgroundRegion].background ||= clone(draft.background));
  }
  // OWNER-REQUESTS-8.9.10.6 §2: «Фон в области вкладок» — global draft.background.chrome /
  // chromeService (not the split region): defaults are removed, like normalize() does.
  const TABS_AREA_KINDS = ["rooted", "error", "pdf", "viewSource"];
  function renderTabsAreaBackground() {
    const bg = draft.background || {}, mode = ["service", "never"].includes(bg.chrome) ? bg.chrome : "always";
    $("tabsAreaBackground").value = mode;
    for (const box of document.querySelectorAll("[data-tabs-area-kind]")) {
      box.checked = bg.chromeService?.[box.dataset.tabsAreaKind] !== false;
      box.disabled = mode !== "service";
    }
  }
  function setTabsAreaBackground() {
    const bg = draft.background, mode = $("tabsAreaBackground").value, off = [];
    if (mode === "service" || mode === "never") bg.chrome = mode; else delete bg.chrome;
    for (const box of document.querySelectorAll("[data-tabs-area-kind]")) if (!box.checked) off.push(box.dataset.tabsAreaKind);
    if (off.length) bg.chromeService = Object.fromEntries(TABS_AREA_KINDS.map((kind) => [kind, !off.includes(kind)])); else delete bg.chromeService;
  }
  function setBackgroundMode(mode) {
    draft.scopes ||= {};
    if (mode === "split") {
      draft.scopes.chrome ||= {}; draft.scopes.newtab ||= {};
      draft.scopes.chrome.background ||= clone(draft.background);
      draft.scopes.newtab.background ||= clone(draft.background);
    } else {
      draft.background = clone(currentBackground());
      if (draft.scopes.chrome) delete draft.scopes.chrome.background;
      if (draft.scopes.newtab) delete draft.scopes.newtab.background;
    }
  }
  function previewStyle(node, background) {
    if(!node||!background)return;
    let layer=node.querySelector(":scope > .background-preview-layer");if(!layer){layer=document.createElement("span");layer.className="background-preview-layer";node.prepend(layer);}
    let video=node.querySelector(":scope > .background-preview-video");if(!video){video=document.createElement("video");video.className="background-preview-video";video.muted=true;video.loop=true;video.autoplay=true;video.playsInline=true;node.prepend(video);}
    const blur=Math.max(0,Number(background.blur)||0),overscan=Math.ceil(blur*3),isVideo=background.type==="video"&&background.video;
    video.hidden=!isVideo;if(isVideo){if(video.src!==background.video)video.src=background.video;video.style.objectFit=background.fit==="100% 100%"?"fill":background.fit==="auto"?"none":background.fit||"cover";video.style.objectPosition=background.position||"center";video.style.filter=`blur(${blur}px) brightness(${background.brightness??100}%)`;video.play().catch(()=>{});}else{video.pause();video.removeAttribute("src");}
    const image=background.type==="gradient"?(D.gradientCss(background)||"none"):background.type==="image"&&background.image?`${`linear-gradient(rgb(0 0 0/${background.overlay||0}%),rgb(0 0 0/${background.overlay||0}%))`},url("${String(background.image).replace(/["\\]/g,"")}")`:isVideo?`linear-gradient(rgb(0 0 0/${background.overlay||0}%),rgb(0 0 0/${background.overlay||0}%))`:"none";
    node.style.background="transparent";node.style.filter="none";node.style.opacity="1";layer.style.inset=`-${overscan}px`;layer.style.backgroundColor=background.color||"var(--bg)";layer.style.backgroundImage=image;layer.style.backgroundSize=background.fit||"cover";layer.style.backgroundPosition=background.position||"center";layer.style.backgroundRepeat=background.repeat||"no-repeat";layer.style.filter=isVideo?"none":`blur(${blur}px) brightness(${background.brightness??100}%)`;layer.style.opacity=String((background.opacity??100)/100);node.dataset.previewLabel=`blur ${blur}px · ${background.fit||"cover"}`;
  }
  function updateSplitBackgroundUI() {
    const split = splitBackground();
    $("splitBackgroundUploads").hidden = !split;
    if (!split) return;
    previewStyle($("chromeBackgroundPreview"), draft.scopes.chrome.background);
    previewStyle($("newtabBackgroundPreview"), draft.scopes.newtab.background);
  }
  async function imageData(file) {
    if (!file) return "";
    if (!/^image\/(png|jpeg|webp|gif)$/.test(file.type)) throw new Error(t("design.media.imageType", "Нужен PNG, JPEG, WebP или GIF"));
    if (file.size > 3 * 1024 * 1024) throw new Error(t("design.media.fileSize", "Файл больше 3 МБ"));
    return await new Promise((resolve, reject) => { const reader = new FileReader(); reader.onload = () => resolve(String(reader.result)); reader.onerror = () => reject(new Error(t("design.media.readFailed", "Не удалось прочитать файл"))); reader.readAsDataURL(file); });
  }
  async function mediaData(file){
    if(!file)return null;const image=/^image\/(png|jpeg|webp|gif)$/.test(file.type),video=/^video\/(mp4|webm)$/.test(file.type);
    if(!image&&!video)throw new Error(t("design.media.supported", "Нужен PNG, JPEG, WebP, GIF, MP4 или WebM"));
    const limit=image?3*1024*1024:4*1024*1024;if(file.size>limit)throw new Error(image?t("design.media.imageSize", "Изображение больше 3 МБ"):t("design.media.videoSize", "Видео больше 4 МБ — используйте URL"));
    const value=await new Promise((resolve,reject)=>{const r=new FileReader();r.onload=()=>resolve(String(r.result));r.onerror=()=>reject(new Error(t("design.media.readFailed", "Не удалось прочитать файл")));r.readAsDataURL(file);});
    return {type:image?"image":"video",value};
  }
  // Ссылки CDN часто без расширения (tenor, giphy, discord, googleusercontent),
  // поэтому тип определяем по адресу, а если он молчит — по выбранному режиму.
  function mediaKind(url,expected){
    const raw=String(url||"").trim();
    if(/^data:video\//i.test(raw))return "video";
    if(/^data:image\//i.test(raw))return "image";
    let path=raw;try{const u=new URL(raw,location.href);path=u.pathname+u.search+u.hash;}catch(_){}
    if(/\.(mp4|webm|m4v|mov|ogv)(?:$|[?#&])/i.test(path)||/[?&/=](mp4|webm)(?:$|[?&/=])/i.test(path))return "video";
    if(/\.(png|jpe?g|webp|gif|avif|bmp|svg)(?:$|[?#&])/i.test(path))return "image";
    return expected==="video"?"video":"image";
  }
  function probeMedia(url,kind){
    return new Promise(resolve=>{
      if(!/^https?:/i.test(url))return resolve(true);
      let settled=false;const done=ok=>{if(settled)return;settled=true;clearTimeout(timer);resolve(ok);};
      const timer=setTimeout(()=>done(false),7000);
      if(kind==="video"){const probe=document.createElement("video");probe.muted=true;probe.preload="metadata";probe.onloadedmetadata=()=>done(true);probe.onerror=()=>done(false);probe.src=url;}
      else{const probe=new Image();probe.onload=()=>done(true);probe.onerror=()=>done(false);probe.src=url;}
    });
  }
  // Ссылка сохраняется всегда: проверка нужна только для подсказки. Раньше
  // navigator.onLine (внутри CEF он часто false) и любая неудачная проверка
  // полностью блокировали фон по ссылке, GIF и видео — это и был баг.
  async function useMediaUrl(raw,key,assign,expected){
    const url=String(raw||"").trim();
    if(!url){change(key,()=>assign("",""),true);return;}
    if(/^data:(image|video)\//i.test(url)){change(key,()=>assign(mediaKind(url,expected),url),true);return;}
    let parsed=null;try{parsed=new URL(url,location.href);}catch(_){}
    if(!parsed||!["http:","https:"].includes(parsed.protocol)){status(t("design.media.invalidLink", "Нужна ссылка http:// или https:// либо файл с компьютера"),true);return;}
    const kind=mediaKind(url,expected);
    status(t("design.media.check", "Проверяем ссылку…"));
    const reachable=await probeMedia(url,kind);
    change(key,()=>assign(kind,url),true);
    if(reachable)status(kind==="video"?t("design.media.videoLoaded", "Видео по ссылке подключено"):t("design.media.imageLoaded", "Фото по ссылке подключено"),false,1800);
    else status((kind==="video"?t("design.tag.video", "Видео"):t("design.tag.photo", "Фото"))+t("design.media.noPreview", " по ссылке сохранено, но проверить его не удалось. Если фон не появился — возьмите прямую ссылку на файл (.mp4, .webm, .gif, .jpg, .png), а не на страницу"),true);
  }

  function internalBackgroundMode() { return draft.scopes?.internal?.background?.type === "color" ? "color" : "page"; }
  function setInternalBackgroundMode(mode) {
    draft.scopes ||= {}; draft.scopes.internal ||= {};
    if (mode === "color") {
      const source = draft.scopes.internal.background || clone(draft.background);
      source.type = "color"; source.image = ""; source.gradient = "";
      source.color ||= draft.tokens.bg || "#131916";
      draft.scopes.internal.background = source;
    } else delete draft.scopes.internal.background;
  }

  // 8.9.10.18 (owner: «загрузки и попап загрузок — одно и то же»): one entry per
  // window. «Загрузки» / «Блокировщик» edit the page scope; the toolbar popups
  // inherit its background (design-api.js effective) and keep their own
  // animation in scopes.downloadsPopup / shieldsPopup.panelMotion (native reads it there).
  const SURFACE_POPUP_OF={downloads:"downloadsPopup",shields:"shieldsPopup"};
  function surfaceMotionScope(){return SURFACE_POPUP_OF[surfaceBackgroundScope]||surfaceBackgroundScope;}
  // Editing the page background drops an old popup-only background, so the popup follows the page again.
  function dropPopupBackground(){const popup=SURFACE_POPUP_OF[surfaceBackgroundScope];if(popup&&draft.scopes?.[popup]?.background)delete draft.scopes[popup].background;}
  function surfaceBackground(create=true){draft.scopes ||= {};if(create){draft.scopes[surfaceBackgroundScope] ||= {};dropPopupBackground();}return draft.scopes[surfaceBackgroundScope]?.background;}
  function setSurfaceBackgroundMode(mode){draft.scopes ||= {};draft.scopes[surfaceBackgroundScope] ||= {};dropPopupBackground();if(mode==="inherit"){delete draft.scopes[surfaceBackgroundScope].background;return;}const current=surfaceBackground(false)||clone(draft.background);current.type=mode;current.opacity ??= 100;if(mode==="color"){current.image="";current.video="";current.gradient="";}if(mode==="gradient"){current.image="";current.video="";current.gradientMode="stops";current.gradientSpec ||= {type:"linear",angle:135,position:"center",stops:[{color:current.color||"#131916",position:0},{color:draft.tokens.accent||"#b6e9c7",position:100}]};if(!Array.isArray(current.gradientSpec.stops)||current.gradientSpec.stops.length<2)current.gradientSpec.stops=[{color:"#131916",position:0},{color:"#b6e9c7",position:100}];}if(mode==="image")current.video="";if(mode==="video")current.image="";draft.scopes[surfaceBackgroundScope].background=current;}
  function surfaceMotion(create=true){const scope=surfaceMotionScope();draft.scopes ||= {};if(create)draft.scopes[scope] ||= {};return draft.scopes[scope]?.panelMotion;}
  // 8.9.10.13: «Анимация окна» offers what the browser really plays for the
  // scope (native OSR catalog, OSR-PLAN §4/§10.5) — the same ids the native
  // side parses; old ids of saved themes are shown as their native synonym.
  const motionLabels=()=>({
    popup:{list:[["genie",t("design.motion.genie", "Джинн")],["fold",t("design.motion.fold", "Складка")],["field",t("design.motion.field", "Поле")],["fade",t("design.motion.fade", "Растворение")],["slide",t("design.motion.slide", "Выезд")]],ms:{genie:520,fold:560,field:540,fade:440,slide:420},legacy:{macos:"genie",softScale:"genie",spring:"genie",elastic:"genie",drift:"genie",lift:"genie"}},
    confirm:{list:[["lift",t("design.motion.lift", "Подъём")],["fade",t("design.motion.fade", "Растворение")],["slide",t("design.motion.slide", "Выезд")]],ms:{lift:420,fade:440,slide:420},legacy:{genie:"lift",macos:"lift",softScale:"lift",spring:"lift",elastic:"lift",drift:"lift",fold:"lift",field:"lift"}},
    session:{list:[["genie",t("design.motion.circle", "Круг → полоса")],["fade",t("design.motion.fade", "Растворение")],["slide",t("design.motion.slide", "Выезд")]],ms:{genie:900,fade:440,slide:420},legacy:{macos:"genie",softScale:"genie",spring:"genie",elastic:"genie",drift:"genie",fold:"genie",field:"genie",lift:"genie"}},
    omnibox:{list:[["standard",t("design.motion.standard", "Раскрытие (как сейчас)")]],ms:{standard:180},legacy:{}},
    ai:{list:[["curtain",t("design.motion.curtain", "Шторка")],["genie",t("design.motion.genie", "Джинн")],["slide",t("design.motion.slide", "Выезд")],["spring",t("design.motion.spring", "Пружина")],["jelly",t("design.motion.jelly", "Желе")],["depth",t("design.motion.depth", "Глубина")],["drift",t("design.motion.drift", "Дрейф")],["fade",t("design.motion.fade", "Растворение")]],ms:{curtain:560,genie:580,slide:420,spring:760,jelly:700,depth:480,drift:540,fade:440},legacy:{macos:"genie",softScale:"depth",elastic:"jelly"}},
  });
  const SURFACE_CUSTOM_MS={menu:240,downloadsPopup:220,shieldsPopup:220,session:360,ai:980,confirm:980,omnibox:280};
  function surfaceMotionCatalog(){const SURFACE_MOTION=motionLabels();return surfaceBackgroundScope==="ai"?SURFACE_MOTION.ai:surfaceBackgroundScope==="session"?SURFACE_MOTION.session:surfaceBackgroundScope==="confirm"?SURFACE_MOTION.confirm:surfaceBackgroundScope==="omnibox"?SURFACE_MOTION.omnibox:SURFACE_MOTION.popup;}
  function surfaceMotionMode(mode){const c=surfaceMotionCatalog();if(!mode||mode==="inherit")return "inherit";if(mode==="none"||mode==="custom"||c.ms[mode])return mode;return c.legacy[mode]||c.list[0][0];}
  function surfaceMotionDefaultMs(mode){return mode==="custom"?SURFACE_CUSTOM_MS[surfaceMotionScope()]||980:surfaceMotionCatalog().ms[mode]||surfaceMotionCatalog().ms[surfaceMotionCatalog().list[0][0]];}
  function renderSurfaceMotion(){const supported=["menu","ai","session","downloadsPopup","shieldsPopup","confirm","omnibox"].includes(surfaceMotionScope());$("surfaceMotionEditor").hidden=!supported;if(!supported)return;
    const c=surfaceMotionCatalog(),select=$("surfaceMotionMode"),m=surfaceMotion(false)||{},mode=surfaceMotionMode(m.mode);
    select.replaceChildren(...[["inherit",t("design.motion.inherit", "Общая настройка")],...c.list,["none",t("design.motion.none", "Без анимации")],["custom",t("design.motion.custom", "Свой CSS keyframes")]].map(([value,label])=>{const o=document.createElement("option");o.value=value;o.textContent=label;return o;}));
    select.value=mode;const custom=Number.isFinite(Number(m.duration))&&m.duration!==""&&m.duration!==null&&m.duration!==undefined,ms=custom?Number(m.duration):surfaceMotionDefaultMs(mode==="inherit"?c.list[0][0]:mode);
    $("surfaceMotionDuration").value=ms;$("surfaceMotionDurationOutput").textContent=custom?t("design.motion.ms", `${ms} мс`, {ms}):t("design.motion.defaultMs", `по умолчанию · ${ms} мс`, {ms});$("surfaceMotionDurationReset").hidden=!custom;
    $("surfaceMotionEasing").value=m.easing||"cubic-bezier(.22,1,.36,1)";$("surfaceMotionKeyframes").value=m.keyframes||"";$("surfaceMotionCustomRow").hidden=mode!=="custom";
    $("surfaceMotionShader").value=m.shader||"";$("surfaceMotionShaderRow").hidden=$("surfaceMotionMeshRow").hidden=mode!=="custom";
    $("surfaceMotionMesh").value=Number.isFinite(Number(m.mesh))&&m.mesh!==""&&m.mesh!==null&&m.mesh!==undefined?Number(m.mesh):8;$("surfaceMotionOverflow").value=Number(m.overflow)||0;
    $("surfaceMotionShaderNote").textContent=m.shader&&Number($("surfaceMotionMesh").value)<=1?t("design.motion.perPixel", " по пикселям — может быть тяжело на больших окнах"):"";
    $("surfaceMotionDurationRow").hidden=mode==="inherit"||mode==="none";$("surfaceMotionEasingRow").hidden=mode!=="custom";}
  // 8.9.10.1 (owner notes 8.9.9.9 §3): with «Стандартная страница Chromium»
  // the preview shows what Chromium shows instead of a dimmed ROOTED screen.
  const CHROMIUM_PREVIEW=()=>({error:[t("design.browserError.unreachable", "Не удаётся получить доступ к сайту"),t("design.browserError.load", "Не удалось загрузить страницу."),"ERR_FAILED"],errorOffline:[t("design.browserError.offline", "Нет подключения к интернету"),t("design.browserError.cables", "Проверьте сетевые кабели, модем и маршрутизатор."),"ERR_INTERNET_DISCONNECTED"],errorDns:[t("design.browserError.unreachable", "Не удаётся получить доступ к сайту"),t("design.browserError.dns", "Не удалось найти IP-адрес сервера."),"DNS_PROBE_FINISHED_NXDOMAIN"],errorTimeout:[t("design.browserError.unreachable", "Не удаётся получить доступ к сайту"),t("design.browserError.timeout", "Превышено время ожидания ответа от сайта."),"ERR_CONNECTION_TIMED_OUT"],errorTls:[t("design.browserError.insecure", "Подключение не защищено"),t("design.browserError.warning", "Злоумышленники могут пытаться похитить ваши данные."),"NET::ERR_CERT_AUTHORITY_INVALID"],errorConnection:[t("design.browserError.unreachable", "Не удаётся получить доступ к сайту"),t("design.browserError.refused", "Сайт не позволяет установить соединение."),"ERR_CONNECTION_REFUSED"],errorBlocked:[t("design.browserError.blocked", "Страница заблокирована"),t("design.browserError.denied", "Доступ к странице заблокирован."),"ERR_BLOCKED_BY_CLIENT"],errorHttp:[t("design.browserError.broken", "Страница не работает"),t("design.browserError.server", "Сервер не может обработать этот запрос."),"HTTP ERROR 500"],errorOther:[t("design.browserError.unreachable", "Не удаётся получить доступ к сайту"),t("design.browserError.load", "Не удалось загрузить страницу."),"ERR_FAILED"]});
  const ERROR_PREVIEW=()=>({error:["!",t("design.error.open", "Не удалось открыть страницу"),t("design.error.connection", "Проверьте соединение и повторите попытку.")],errorOffline:["↯",t("design.browserError.offline", "Нет подключения к интернету"),t("design.error.network", "Проверьте сеть и повторите попытку.")],errorDns:["?",t("design.error.notFound", "Не удалось найти сайт"),t("design.error.dns", "Проверьте адрес или DNS-сервер.")],errorTimeout:["◷",t("design.error.timeout", "Сайт отвечает слишком долго"),t("design.error.retry", "Попробуйте ещё раз через несколько секунд.")],errorTls:["◇",t("design.error.insecure", "Соединение не защищено"),t("design.error.certificate", "Сертификат сайта недействителен.")],errorConnection:["↻",t("design.error.connect", "Не удалось подключиться"),t("design.error.unavailable", "Сайт временно недоступен.")],errorBlocked:["⊘",t("design.error.blocked", "Загрузка заблокирована"),t("design.error.policy", "Запрос остановлен политикой безопасности.")],errorHttp:["503",t("design.error.service", "Сервис временно недоступен"),t("design.error.http", "Сервер вернул HTTP 503.")],errorOther:["!",t("design.error.open", "Не удалось открыть страницу"),t("design.error.connection", "Проверьте соединение и повторите попытку.")]});
  function errorBackground(create=true){draft.scopes||={};if(create)draft.scopes[errorDesignScope]||={};return draft.scopes[errorDesignScope]?.background;}
  function inheritedErrorBackground(){if(errorDesignScope!=="error"&&draft.scopes?.error?.background)return draft.scopes.error.background;return draft.background;}
  function setErrorBackgroundMode(mode){draft.scopes||={};draft.scopes[errorDesignScope]||={};if(mode==="inherit"){delete draft.scopes[errorDesignScope].background;return;}const b=errorBackground(false)||clone(inheritedErrorBackground());b.type=mode;b.opacity??=100;b.brightness??=100;b.overlay??=0;b.fit||="cover";if(mode==="color"){b.image="";b.video="";b.gradient="";}if(mode==="gradient"){b.image="";b.video="";b.gradientMode="stops";b.gradientSpec||={type:"linear",angle:135,position:"center",stops:[{color:b.color||"#131916",position:0},{color:draft.tokens.accent||"#b6e9c7",position:100}]};}if(mode==="image")b.video="";if(mode==="video")b.image="";draft.scopes[errorDesignScope].background=b;}
  function setRangeValue(id,value,text){const el=$(id);if(document.activeElement!==el)el.value=value;$(id+"Output").textContent=text;}
  // Dragging blur or dimming used to overwrite the inherited look with a flat
  // colour. The override now starts as a copy of what is actually on screen.
  function ensureErrorBackground(){
    let b=errorBackground(false);
    if(!b){
      b=clone(inheritedErrorBackground()||{});
      b.type=b.type&&b.type!=="default"?b.type:"color";
      b.color||=draft.tokens.bg||"#131916";b.opacity??=100;b.brightness??=100;b.overlay??=0;b.fit||="cover";
      draft.scopes||={};draft.scopes[errorDesignScope]||={};draft.scopes[errorDesignScope].background=b;
    }
    return errorBackground();
  }
  function renderErrorDesign(){const custom=$("errorPageMode").value!=="chromium",chromium=CHROMIUM_PREVIEW(),chromiumCopy=chromium[errorDesignScope]||chromium.error,b=errorBackground(false),effective=b||inheritedErrorBackground(),copies=ERROR_PREVIEW(),copy=copies[errorDesignScope]||copies.error;$("errorDesignControls").hidden=!custom;$("errorDesignScope").value=errorDesignScope;$("errorPreviewIcon").textContent=copy[0];$("errorPreviewTitle").textContent=copy[1];$("errorPreviewText").textContent=copy[2];$("errorDesignPreview").classList.remove("disabled");$("errorDesignPreview").classList.toggle("chromium-mode",!custom);$("errorDesignPreview").dataset.mode=custom?"custom":"chromium";$("errorPreviewCard").hidden=!custom;$("errorPreviewChromium").hidden=custom;$("errorPreviewChromiumTitle").textContent=chromiumCopy[0];$("errorPreviewChromiumText").textContent=chromiumCopy[1];$("errorPreviewChromiumCode").textContent=chromiumCopy[2];$("errorBackgroundMode").value=b?.type||"inherit";const color=b?.color||draft.tokens.bg||"#131916";$("errorBackgroundColor").value=color;$("errorBackgroundColorPicker").value=/^#[0-9a-f]{6}$/i.test(color)?color:"#131916";const stops=b?.gradientSpec?.stops||[];$("errorGradientStart").value=/^#[0-9a-f]{6}$/i.test(stops[0]?.color||"")?stops[0].color:"#131916";$("errorGradientEnd").value=/^#[0-9a-f]{6}$/i.test(stops.at(-1)?.color||"")?stops.at(-1).color:"#b6e9c7";$("errorGradientAngle").value=b?.gradientSpec?.angle??135;const errorMedia=String((b?.type==="video"?b.video:b?.image)||"");$("errorMediaUrl").value=errorMedia.startsWith("data:")?"":errorMedia;$("errorBackgroundFit").value=effective.fit||"cover";setRangeValue("errorBackgroundBlur",effective.blur||0,`${effective.blur||0} px`);setRangeValue("errorBackgroundOverlay",effective.overlay||0,`${effective.overlay||0}%`);$("errorColorControls").hidden=b?.type!=="color";$("errorGradientControls").hidden=b?.type!=="gradient";$("errorMediaControls").hidden=!['image','video'].includes(b?.type);previewStyle($("errorDesignPreview"),effective);}
  function openErrorElements(){selectedScope=errorDesignScope;$("scopeSelect").value=errorDesignScope;buildElementList();selectedElement="error.root";loadElement();document.querySelector(".element-editor")?.scrollIntoView({behavior:"smooth",block:"center"});}
  function openErrorCss(){$("cssScope").value=errorDesignScope;loadCssEditor();$("customCSS")?.scrollIntoView({behavior:"smooth",block:"center"});}
  function renderSurfaceBackground(){const b=surfaceBackground(false),mode=b?.type||"inherit",effective=D.effective(draft,surfaceBackgroundScope).value.background;$("surfaceBackgroundScope").value=surfaceBackgroundScope;$("surfaceBackgroundMode").value=mode;const color=b?.color||draft.tokens.bg||"#131916";$("surfaceBackgroundColor").value=color;$("surfaceBackgroundColorPicker").value=/^#[0-9a-f]{6}$/i.test(color)?color:"#131916";const stops=b?.gradientSpec?.stops||[];$("surfaceGradientStart").value=/^#[0-9a-f]{6}$/i.test(stops[0]?.color||"")?stops[0].color:"#131916";$("surfaceGradientEnd").value=/^#[0-9a-f]{6}$/i.test(stops.at(-1)?.color||"")?stops.at(-1).color:"#b6e9c7";$("surfaceGradientAngle").value=b?.gradientSpec?.angle??135;$("surfaceBackgroundOpacity").value=b?.opacity??100;$("surfaceBackgroundOpacityOutput").textContent=`${b?.opacity??100}%`;$("surfaceColorControls").hidden=mode!=="color";$("surfaceGradientControls").hidden=mode!=="gradient";$("surfacePhotoButton").hidden=!["image","video"].includes(mode);$("surfaceMediaRow").hidden=!["image","video"].includes(mode);const surfaceMedia=String((mode==="video"?b?.video:b?.image)||"");$("surfaceMediaUrl").value=surfaceMedia.startsWith("data:")?"":surfaceMedia;$("surfaceOpacityControls").hidden=mode==="inherit";const preview=$("surfaceBackgroundPreview"),ratios={menu:"320 / 404",downloadsPopup:"380 / 430",shieldsPopup:"360 / 470",confirm:"460 / 240",session:"430 / 230"};preview.style.aspectRatio=ratios[surfaceBackgroundScope]||"16 / 9";previewStyle(preview,effective);preview.dataset.previewLabel=`${surfaceBackgroundScope} · blur ${effective.blur||0}px · ${effective.fit||"cover"}`;
    // 8.9.10.16: scopes.omnibox reads only panelMotion (custom / none; the popup is styled by the chrome scope).
    const motionOnly=surfaceBackgroundScope==="omnibox";for(const id of ["surfaceBackgroundMode","surfaceBackgroundPreview","clearSurfaceBackground"])$(id).hidden=motionOnly;if(motionOnly)for(const id of ["surfaceColorControls","surfaceGradientControls","surfacePhotoButton","surfaceMediaRow","surfaceOpacityControls"])$(id).hidden=true;renderSurfaceMotion();}
  function status(text, error = false, timeout = 0) {
    const el = $("designStatus"); el.textContent = text || ""; el.hidden = !text;
    el.className = "design-status " + (error ? "error" : "ok");
    if (timeout) setTimeout(() => { if (el.textContent === text) el.hidden = true; }, timeout);
  }
  function markDirty(value = true) {
    dirty = value; $("designName").classList.toggle("design-dirty", value);
  }
  function updateHistoryButtons() { $("undo").disabled = !undoStack.length; $("redo").disabled = !redoStack.length; }
  function pushHistory(key) {
    const now = performance.now();
    if (key !== historyKey || now - historyAt > 700) {
      undoStack.push(clone(draft)); if (undoStack.length > 20) undoStack.shift(); redoStack = [];
      historyKey = key; historyAt = now; updateHistoryButtons();
    }
  }
  function change(key, fn, render = false) {
    pushHistory(key); fn(); draft.revision = D.get().revision;
    try { D.preview(draft); markDirty(); updatePreview(); if (render) renderAll(false); scheduleSave(); }
    catch (e) { status(e.message, true); }
  }
  function scheduleSave() { clearTimeout(saveTimer); saveTimer = setTimeout(saveNow, 550); }
  async function saveNow() {
    clearTimeout(saveTimer);
    if (saving) { await new Promise((resolve) => setTimeout(resolve, 140)); return dirty ? saveNow() : draft; }
    if (!dirty) return draft;
    const snapshot = clone(draft), snapshotBody = JSON.stringify({ ...snapshot, revision: 0 });
    saving = true; $("saveDesign").disabled = true; status(t("design.save.saving", "Сохраняем тему…"));
    try {
      const saved = await D.save(snapshot, { source: "design-center" });
      const changedWhileSaving = JSON.stringify({ ...draft, revision: 0 }) !== snapshotBody;
      if (changedWhileSaving) {
        draft.revision = saved.revision; D.preview(draft); markDirty(true); scheduleSave();
        status(t("design.save.pending", "Часть изменений сохранена · сохраняю новые…"), false, 1400);
      } else {
        draft = saved; markDirty(false); status(t("design.save.success", "Сохранено"), false, 1800); refreshJson();
      }
      return draft;
    }
    catch (e) { status(e.message || t("design.save.failed", "Не удалось сохранить тему"), true); throw e; }
    finally { saving = false; $("saveDesign").disabled = false; }
  }

  function setColorPair(text, picker, value, fallback) {
    text.value = value || ""; const color = value && CSS.supports("color", value) && /^#[0-9a-f]{6}$/i.test(value) ? value : fallback;
    picker.value = /^#[0-9a-f]{6}$/i.test(color) ? color : "#000000";
  }
  function buildTokens() {
    const grid = $("tokenGrid"); grid.replaceChildren();
    for (const [key, label, fallback] of TOKEN_LABELS()) {
      const row = document.createElement("div"); row.className = "token-item";
      const title = document.createElement("label"); title.htmlFor = "token-" + key; title.textContent = label;
      const pair = document.createElement("div"); pair.className = "design-color";
      const picker = document.createElement("input"); picker.type = "color"; picker.title = label;
      const text = document.createElement("input"); text.type = "text"; text.id = "token-" + key; text.placeholder = t("design.token.inherit", "наследовать · ") + fallback;
      setColorPair(text, picker, draft.tokens[key], fallback);
      picker.oninput = () => change("token." + key, () => { draft.tokens[key] = picker.value; text.value = picker.value; });
      text.onchange = () => change("token." + key, () => { const value = text.value.trim(); if (value) draft.tokens[key] = value; else delete draft.tokens[key]; setColorPair(text, picker, value, fallback); });
      pair.append(picker, text); row.append(title, pair); grid.append(row);
    }
  }
  function aiViewThemeAccentOn() { return draft.tokens.aiViewAccent === AI_VIEW_THEME_ACCENT.aiViewAccent; }
  function buildAiViewTokens() {
    const grid = $("aiViewTokenGrid"), toggle = $("aiViewThemeAccent");
    if (!grid || !toggle) return;
    grid.replaceChildren();
    const themed = aiViewThemeAccentOn();
    toggle.checked = themed;
    for (const [key, label, fallback] of AI_VIEW_TOKENS()) {
      const row = document.createElement("div"); row.className = "token-item";
      const title = document.createElement("label"); title.htmlFor = "token-" + key; title.textContent = label;
      const pair = document.createElement("div"); pair.className = "design-color";
      const picker = document.createElement("input"); picker.type = "color"; picker.title = label;
      const text = document.createElement("input"); text.type = "text"; text.id = "token-" + key; text.placeholder = t("design.token.viewColor", "цвет вида");
      setColorPair(text, picker, draft.tokens[key], fallback);
      const locked = themed && AI_VIEW_ACCENT_KEYS.has(key);
      picker.disabled = text.disabled = locked;
      if (locked) { text.value = ""; text.placeholder = t("design.token.fromTheme", "из темы"); }
      picker.oninput = () => change("token." + key, () => { draft.tokens[key] = picker.value; text.value = picker.value; });
      text.onchange = () => change("token." + key, () => { const value = text.value.trim(); if (value) draft.tokens[key] = value; else delete draft.tokens[key]; setColorPair(text, picker, value, fallback); });
      pair.append(picker, text); row.append(title, pair); grid.append(row);
    }
  }
  function bindAiViewControls() {
    const toggle = $("aiViewThemeAccent"), reset = $("aiViewReset"), pick = $("aiViewStyle");
    // The view itself is chosen here too (same setting as «Оформление»).
    if (pick) {
      const current = () => String(window.RootedPreferences?.aiChatStyle || document.documentElement.dataset.aiStyle || "base");
      pick.value = current();
      pick.onchange = async () => {
        try { await R.query({ cmd: "setSetting", k: "aiChatStyle", v: pick.value }); status(t("design.ai.view", "Вид ИИ-чата: ") + (pick.selectedOptions[0]?.textContent || pick.value), false, 1600); }
        catch (e) { status(e.message, true); pick.value = current(); }
      };
      addEventListener("rooted-preferences", () => { const v = current(); if (pick.value !== v) pick.value = v; });
    }
    // 8.9.10.13 (OSR-PLAN stage 3): native snapshot motion of the AI chat.
    const motionPick = $("aiViewMotion");
    if (motionPick) {
      const MOTIONS = ["auto", "curtain", "genie", "slide", "spring", "jelly", "depth", "drift", "fade"];
      const currentMotion = () => { const v = String(window.RootedPreferences?.aiMotion || "auto"); return MOTIONS.includes(v) ? v : "auto"; };
      motionPick.value = currentMotion();
      motionPick.onchange = async () => {
        try { await R.query({ cmd: "setSetting", k: "aiMotion", v: motionPick.value }); await R.refreshPreferences?.(); status(t("design.ai.motion", "Анимация ИИ-чата: ") + (motionPick.selectedOptions[0]?.textContent || motionPick.value), false, 1600); }
        catch (e) { status(e.message, true); motionPick.value = currentMotion(); }
      };
      addEventListener("rooted-preferences", () => { const v = currentMotion(); if (motionPick.value !== v) motionPick.value = v; });
    }
    if (toggle) toggle.onchange = () => change("token.aiViewThemeAccent", () => {
      for (const [key, value] of Object.entries(AI_VIEW_THEME_ACCENT)) {
        if (toggle.checked) draft.tokens[key] = value;
        else if (draft.tokens[key] === value) delete draft.tokens[key];
      }
      buildAiViewTokens();
    });
    if (reset) reset.onclick = () => change("token.aiViewReset", () => {
      for (const key of Object.keys(draft.tokens)) if (/^aiView[A-Z]/.test(key)) delete draft.tokens[key];
      buildAiViewTokens();
    });
  }
  // BUGS-r8955 §4: the track fill is drawn from the real value (0 == empty
  // track, thumb flush left), the mouse wheel over a hovered slider steps it,
  // and a mouse click no longer leaves a glow "outline" around the control.
  function syncRangeFill(input) {
    if (!input || input.type !== "range") return;
    const min = Number(input.min || 0), max = Number(input.max || 100), value = Number(input.value);
    const pct = max > min ? Math.max(0, Math.min(100, (value - min) / (max - min) * 100)) : 0;
    input.style.setProperty("--range-fill", pct + "%");
  }
  function syncRangeFills() { document.querySelectorAll('.design-page input[type="range"]').forEach(syncRangeFill); }
  document.addEventListener("input", (e) => { if (e.target?.matches?.('input[type="range"]')) syncRangeFill(e.target); }, true);
  document.addEventListener("wheel", (e) => {
    const input = e.target?.closest?.('.design-page input[type="range"]');
    if (!input || input.disabled || !input.matches(":hover")) return;
    const delta = Math.abs(e.deltaY) >= Math.abs(e.deltaX) ? e.deltaY : e.deltaX;
    if (!delta) return;
    e.preventDefault();
    const step = Number(input.step) > 0 ? Number(input.step) : 1, fine = e.shiftKey ? 1 : ((Number(input.max) - Number(input.min)) / step > 200 ? 10 : 1);
    const before = input.value;
    if (delta < 0) input.stepUp(fine); else input.stepDown(fine);
    if (input.value === before) return;
    syncRangeFill(input);
    input.dispatchEvent(new Event("input", { bubbles: true }));
    input.dispatchEvent(new Event("change", { bubbles: true }));
  }, { passive: false });
  document.addEventListener("pointerdown", (e) => { if (e.target?.matches?.('input[type="range"]')) e.target.dataset.pointerFocus = "1"; }, true);
  document.addEventListener("keydown", (e) => { if (e.target?.matches?.('input[type="range"]')) delete e.target.dataset.pointerFocus; }, true);
  document.addEventListener("focusout", (e) => { if (e.target?.matches?.('input[type="range"]')) delete e.target.dataset.pointerFocus; }, true);
  function buildMetrics() {
    const root = $("metrics"); root.replaceChildren();
    for (const [key, label, min, max, suffix] of METRICS()) {
      const row = document.createElement("div"); row.className = "design-row";
      const title = document.createElement("label"); title.htmlFor = "metric-" + key; title.textContent = label;
      const wrap = document.createElement("div"); wrap.className = "design-range";
      const input = document.createElement("input"); input.type = "range"; input.id = "metric-" + key; input.min = min; input.max = max; input.value = draft.metrics[key];
      const output = document.createElement("output"); output.textContent = input.value + suffix;
      input.oninput = () => { output.textContent = input.value + suffix; change("metric." + key, () => draft.metrics[key] = Number(input.value)); };
      wrap.append(input, output); row.append(title, wrap); root.append(row); syncRangeFill(input);
    }
  }

  function buildGradientStops() {
    const root = $("gradientStops"), stops = currentBackground().gradientSpec.stops; root.replaceChildren();
    stops.forEach((stop, index) => {
      const row = document.createElement("div"); row.className = "gradient-stop";
      const picker = document.createElement("input"); picker.type = "color"; picker.value = /^#[0-9a-f]{6}$/i.test(stop.color) ? stop.color : "#000000"; picker.title = t("design.gradient.color", "Цвет стопа");
      const color = document.createElement("input"); color.value = stop.color; color.placeholder = t("design.gradient.example", "#b6e9c7 или rgb(...)"); color.setAttribute("aria-label", t("design.gradient.stopColor", `Цвет стопа ${index + 1}`, {index:index + 1}));
      const position = document.createElement("input"); position.type = "number"; position.min = 0; position.max = 100; position.step = 1; position.value = stop.position; position.setAttribute("aria-label", t("design.gradient.stopPosition", `Позиция стопа ${index + 1}`, {index:index + 1}));
      const remove = document.createElement("button"); remove.type = "button"; remove.className = "button design-danger"; remove.textContent = "×"; remove.title = t("design.gradient.remove", "Удалить стоп"); remove.disabled = stops.length <= 2;
      picker.oninput = () => change(`gradient.stop.${index}.color`, () => { stop.color = picker.value; color.value = picker.value; });
      color.onchange = () => change(`gradient.stop.${index}.color`, () => { stop.color = color.value.trim(); if (/^#[0-9a-f]{6}$/i.test(stop.color)) picker.value = stop.color; });
      position.oninput = () => change(`gradient.stop.${index}.position`, () => stop.position = Math.max(0, Math.min(100, Number(position.value))));
      remove.onclick = () => change("gradient.stop.remove", () => stops.splice(index, 1), true);
      row.append(picker, color, position, remove); root.append(row);
    });
  }
  function syncGradientControls() {
    const builder = currentBackground().gradientMode === "stops";
    for (const id of ["gradientType", "gradientAngle", "gradientPosition", "addGradientStop"]) $(id).disabled = !builder;
    $("backgroundGradient").disabled = builder;
    $("gradientStops").querySelectorAll("input,button").forEach((el) => el.disabled = !builder || (el.tagName === "BUTTON" && currentBackground().gradientSpec.stops.length <= 2));
  }
  function refreshProfileHint() {
    $("profileHint").textContent = profileState.active ? t("design.profile.active", "Активный профиль обновляется при каждом сохранении дизайна.") : t("design.profile.unlinked", "Текущий дизайн пока не привязан к профилю. Сохраните его, чтобы быстро возвращаться к этой версии.");
  }
  function renderProfiles(selected = profileState.active || "") {
    const select = $("profileSelect"), current = selected || select.value; select.replaceChildren(new Option(t("design.profile.current", "Текущий дизайн · без профиля"), ""));
    for (const profile of profileState.profiles || []) select.append(new Option((profile.id === profileState.active ? "● " : "") + profile.name, profile.id));
    select.value = [...select.options].some((o) => o.value === current) ? current : (profileState.active || "");
    const profile = (profileState.profiles || []).find((x) => x.id === select.value);
    if (profile) $("profileName").value = profile.name;
    $("activateProfile").disabled = !profile || profile.id === profileState.active;
    $("renameProfile").disabled = !profile;
    $("deleteProfile").disabled = !profile;
    refreshProfileHint();
  }
  async function refreshProfiles() {
    try { profileState = await D.profiles(); renderProfiles(); }
    catch (e) { status(t("design.profile.loadFailed", "Не удалось загрузить профили: ") + e.message, true); }
  }

  function buildPresets() {
    const root = $("presets"); root.replaceChildren();
    for (const preset of PRESETS()) {
      // Localize the displayed caption only. Saved theme names keep the original preset name.
      const caption = preset.label || preset.name;
      const b = document.createElement("button"); b.type = "button"; b.className = "preset"; b.title = t("design.preset.use", "Использовать как основу: ") + caption;
      b.style.setProperty("--preset", preset.swatch); b.innerHTML = '<span class="preset-swatch"></span><strong></strong><small class="preset-tags"></small>'; b.querySelector("strong").textContent = caption; b.querySelector(".preset-tags").textContent = (preset.tags || []).join(" · "); if (!preset.tags?.length) b.querySelector(".preset-tags").setAttribute("aria-hidden", "true");
      b.onclick = () => change("preset", () => { const revision = D.get().revision; draft = D.normalize(merge(D.defaults(), preset.patch)); draft.revision = revision; draft.meta.name = preset.name + " Custom"; }, true);
      root.append(b);
    }
  }
  function orderList(id, key) {
    const root = $(id), list = draft.layout[key]; root.replaceChildren(); root.setAttribute("role", "list");
    const move = (part, destination) => {
      const current = draft.layout[key], from = current.indexOf(part);
      if (from < 0) return;
      const to = Math.max(0, Math.min(current.length - 1, destination));
      if (from === to) return;
      change("order." + key, () => { current.splice(from, 1); current.splice(to, 0, part); }, true);
    };
    const drop = (moved, target, after) => {
      const current = draft.layout[key], from = current.indexOf(moved), targetAt = current.indexOf(target);
      if (from < 0 || targetAt < 0 || moved === target) return;
      change("order." + key, () => {
        current.splice(from, 1);
        let to = current.indexOf(target) + (after ? 1 : 0);
        current.splice(Math.max(0, Math.min(current.length, to)), 0, moved);
      }, true);
    };
    const PART_NAMES = partNames();
    list.forEach((part, index) => {
      const name = PART_NAMES[part] || part;
      const chip = document.createElement("div"); chip.className = "order-chip"; chip.dataset.part = part; chip.setAttribute("role", "listitem");
      const handle = document.createElement("button"); handle.type = "button"; handle.className = "drag-handle"; handle.textContent = ""; handle.title = t("design.part.drag", `Перетащить «${name}»`, {part:name}); handle.draggable = true; handle.setAttribute("aria-label", handle.title);
      const number = document.createElement("span"); number.className = "order-number"; number.textContent = String(index + 1);
      const label = document.createElement("span"); label.className = "order-label"; label.textContent = name;
      const actions = document.createElement("span"); actions.className = "order-actions";
      const up = document.createElement("button"), down = document.createElement("button"); up.type = down.type = "button"; up.textContent = "↑"; down.textContent = "↓"; up.title = t("design.part.up", "Сдвинуть выше"); down.title = t("design.part.down", "Сдвинуть ниже"); up.setAttribute("aria-label", up.title); down.setAttribute("aria-label", down.title); up.disabled = index === 0; down.disabled = index === list.length - 1;
      up.onclick = () => { const at = draft.layout[key].indexOf(part); move(part, at - 1); };
      down.onclick = () => { const at = draft.layout[key].indexOf(part); move(part, at + 1); };
      handle.addEventListener("dragstart", (event) => { chip.classList.add("dragging"); event.dataTransfer.effectAllowed = "move"; event.dataTransfer.setData("application/x-rooted-order", part); event.dataTransfer.setData("text/plain", part); });
      handle.addEventListener("dragend", () => { chip.classList.remove("dragging"); root.querySelectorAll(".drop-before,.drop-after").forEach((node) => node.classList.remove("drop-before", "drop-after")); });
      chip.addEventListener("dragover", (event) => { event.preventDefault(); const after = event.clientY >= chip.getBoundingClientRect().top + chip.offsetHeight / 2; chip.classList.toggle("drop-before", !after); chip.classList.toggle("drop-after", after); event.dataTransfer.dropEffect = "move"; });
      chip.addEventListener("dragleave", (event) => { if (!chip.contains(event.relatedTarget)) chip.classList.remove("drop-before", "drop-after"); });
      chip.addEventListener("drop", (event) => { event.preventDefault(); const moved = event.dataTransfer.getData("application/x-rooted-order") || event.dataTransfer.getData("text/plain"); const after = event.clientY >= chip.getBoundingClientRect().top + chip.offsetHeight / 2; drop(moved, part, after); });
      actions.append(up, down); chip.append(handle, number, label, actions); root.append(chip);
    });
  }
  function buildElementList() {
    const term = $("elementSearch").value.toLowerCase(), root = $("elementList"); root.replaceChildren();
    for (const id of Object.keys(elements).filter((x) => x.toLowerCase().includes(term))) {
      const b = document.createElement("button"); b.type = "button"; b.textContent = id; b.classList.toggle("active", id === selectedElement);
      b.onclick = () => { selectedElement = id; buildElementList(); loadElement(); };
      root.append(b);
    }
  }
  const COMPUTED_PROPERTIES=["display","position","inset","z-index","box-sizing","width","min-width","max-width","height","min-height","max-height","margin","padding","gap","order","overflow","opacity","visibility","color","background","border","border-radius","box-shadow","backdrop-filter","filter","transform","transform-origin","transition","animation","font","font-size","font-weight","line-height","letter-spacing","text-align"];
  function inspectorPage(){const prefix=selectedElement.split(".")[0];if(prefix==="chrome")return"index.html";if(prefix==="error")return"error.html";if(prefix==="ai")return"ai.html";if(prefix==="newtab")return"newtab.html";if(prefix==="popup")return"menu.html";const byScope={settings:"settings.html",design:"design.html",newtab:"newtab.html",ai:"ai.html",error:"error.html",errorOffline:"error.html",errorDns:"error.html",errorTimeout:"error.html",errorTls:"error.html",errorConnection:"error.html",errorBlocked:"error.html",errorHttp:"error.html",errorOther:"error.html",popup:"menu.html"};return byScope[selectedScope]||"settings.html";}
  // Many element IDs (tabs, favicons, suggestion rows…) only exist once the
  // native side has pushed state, so a freshly loaded preview page has none of
  // them. Build a throw-away element chain that matches the selector (reusing
  // the deepest ancestor that already exists), read its computed style and
  // remove it again. Pseudo-classes/elements are ignored for the sample.
  function inspectorSample(doc,selector){
    const first=String(selector||"").split(",")[0].replace(/::?[\w-]+(\((?:[^()]|\([^()]*\))*\))?/g,"").trim();if(!first)return null;
    const tokens=first.replace(/\s*([>+~])\s*/g," $1 ").split(/\s+/).filter(Boolean),parts=[];let combinator=" ";
    for(const token of tokens){if(token===">"||token==="+"||token==="~"){combinator=token;continue;}parts.push({sel:token,combinator});combinator=" ";}
    if(!parts.length)return null;
    const parse=(sel)=>{const out={tag:"",id:"",classes:[],attrs:[]};const tag=sel.match(/^[a-zA-Z][\w-]*|^\*/);if(tag&&tag[0]!=="*")out.tag=tag[0].toLowerCase();
      for(const m of sel.matchAll(/#([\w-]+)/g))out.id=m[1];for(const m of sel.matchAll(/\.([\w-]+)/g))out.classes.push(m[1]);
      for(const m of sel.matchAll(/\[\s*([\w-]+)\s*(?:[~|^$*]?=\s*(?:"([^"]*)"|'([^']*)'|([^\]\s]*)))?\s*\]/g))out.attrs.push([m[1],m[2]??m[3]??m[4]??""]);return out;};
    const reverts=[],created=[];
    const decorate=(el,spec)=>{for(const c of spec.classes)if(!el.classList.contains(c)){el.classList.add(c);reverts.push(()=>el.classList.remove(c));}
      for(const [k,v] of spec.attrs)if(!el.hasAttribute(k)){el.setAttribute(k,v);reverts.push(()=>el.removeAttribute(k));}
      if(spec.id&&!el.id){el.id=spec.id;reverts.push(()=>el.removeAttribute("id"));}};
    const prefix=(n)=>parts.slice(0,n+1).map((p,i)=>(i?(p.combinator===" "?" ":` ${p.combinator} `):"")+p.sel).join("");
    let anchor=null,start=0;
    for(let i=parts.length-1;i>=0;i--){try{anchor=doc.querySelector(prefix(i));}catch(_){anchor=null;}if(anchor){start=i+1;break;}}
    const cleanup=()=>{for(const el of created.reverse())el.remove();for(const undo of reverts.reverse())undo();};
    try{
      if(!anchor){
        // Nothing of the chain exists yet. Reuse the last compound whose #id is
        // on the page; the compounds before it (and, without an id, all but the
        // target) are approximated by decorating <html>/<body> (`body.chrome`,
        // `.chrome`, `html[data-…]`), which is where these pages put state.
        if(!doc.body)return null;
        let idIndex=-1;for(let i=parts.length-1;i>=0;i--){const spec=parse(parts[i].sel);if(spec.id&&doc.getElementById(spec.id)){idIndex=i;break;}}
        const outer=(i)=>{const spec=parse(parts[i].sel);decorate(spec.tag==="html"?doc.documentElement:doc.body,spec);};
        if(idIndex>=0){anchor=doc.getElementById(parse(parts[idIndex].sel).id);for(let i=0;i<idIndex;i++)outer(i);decorate(anchor,parse(parts[idIndex].sel));start=idIndex+1;}
        else{anchor=doc.body;start=parts.length-1;for(let i=0;i<start;i++)outer(i);const last=parse(parts[start].sel);if(last.tag==="html"||last.tag==="body"){const el=last.tag==="html"?doc.documentElement:doc.body;decorate(el,last);return {node:el,cleanup};}}
      }
      let current=anchor;
      for(let i=start;i<parts.length;i++){
        const spec=parse(parts[i].sel),el=doc.createElement(spec.tag&&!/^(html|body|head)$/.test(spec.tag)?spec.tag:"div");
        if(spec.id&&!doc.getElementById(spec.id))el.id=spec.id;for(const c of spec.classes)el.classList.add(c);for(const [k,v] of spec.attrs)el.setAttribute(k,v);
        if((parts[i].combinator==="+"||parts[i].combinator==="~")&&current.parentNode&&current!==doc.body)current.after(el);else current.append(el);
        if(i===start||!created.length||!created[0].contains(el))created.push(el);
        current=el;
      }
      return {node:current,cleanup};
    }catch(_){cleanup();return null;}
  }
  let inspectorSerial=0;
  function refreshCurrentElementCss(){if($("elementCurrentCss").closest('.design-card')?.hidden)return;const output=$("elementCurrentCss"),frame=$("elementInspectorFrame"),serial=++inspectorSerial,selector=elements[selectedElement];output.value=t("design.css.loading", "Загружаем фактический CSS…");const file=inspectorPage(),url=location.protocol==="rooted:"?`${location.protocol}//${location.host}/${file}`:file;
    const read=()=>setTimeout(()=>{if(serial!==inspectorSerial)return;try{const doc=frame.contentDocument,win=frame.contentWindow;win.RootedDesign?.preview?.(draft);let node=null;try{node=doc?.querySelector(selector)}catch(_){}let sample=null;if(!node&&doc){sample=inspectorSample(doc,selector);node=sample?.node||null;}if(!node){output.value=`${selector} {\n  /* Элемент отсутствует на странице ${file} */\n}`;return;}try{const style=win.getComputedStyle(node),lines=COMPUTED_PROPERTIES.map(name=>[name,style.getPropertyValue(name).trim()]).filter(([,v])=>v&&v!=="none"&&v!=="normal"&&v!=="auto").map(([k,v])=>`  ${k}: ${v};`);const note=sample?`  /* Элемент создаётся динамически (вкладки, подсказки, списки), поэтому стиль рассчитан на временном образце внутри ${file} */\n`:"";output.value=`${selector} {\n${note}${lines.join("\n")||"  /* Нет нестандартных computed-значений */"}\n}`;}finally{sample?.cleanup();}}catch(e){output.value=`${selector} {\n  /* Не удалось прочитать стили страницы ${file}: ${e.message} */\n}`;}},140);
    if(frame.getAttribute("src")===url&&frame.contentDocument?.readyState==="complete")read();else{frame.onload=read;frame.src=url;}}
  function loadElement() {
    const item = scopeDoc(selectedScope, false).elements?.[selectedElement] || {};
    $("elementTitle").textContent = selectedElement; $("elementSelector").textContent = elements[selectedElement];
    $("elementHidden").checked = !!item.hidden; $("elementMotionMode").value=item.motion==="none"?"none":(item.transition||item.animation?"custom":"inherit"); $("elementOrder").value = Number.isFinite(item.order) ? item.order : "";
    $("elementTransition").value = item.transition || ""; $("elementAnimation").value = item.animation || "";
    $("elementStyle").value = Object.entries(item.style || {}).map(([k, v]) => `${k}: ${v};`).join("\n");refreshCurrentElementCss();
  }
  function parseDeclarations(text) {
    const out = {};
    for (const piece of String(text).split(/;\s*(?:\n|$)|\n+/)) {
      const i = piece.indexOf(":"); if (i < 1) continue;
      const key = piece.slice(0, i).trim(), value = piece.slice(i + 1).trim(); if (key && value) out[key] = value;
    }
    return out;
  }
  function customCssDoc(scope) { return scope === "global" ? draft : (draft.scopes[scope] ||= {}); }
  function loadCssEditor() { const scope=$("cssScope").value;$("customCSS").value = customCssDoc(scope).customCSS || "";$("customCssEffective").value=D.compile(draft,scope==="global"?"design":scope); }
  function refreshJson() { $("jsonEditor").value = JSON.stringify(draft, null, 2); }
  function updatePreview() {
    // The per-page preview previously stayed stale until a full renderAll().
    renderSurfaceBackground();
    updateSplitBackgroundUI();
    $("designName").textContent = draft.meta.name || t("design.preview.untitled", "Без названия");
    const b = currentBackground(), p = $("backgroundPreview"); previewStyle(p, b); p.style.aspectRatio = "16 / 9"; p.dataset.previewLabel = t("design.preview.label", `Окно 16:9 · blur ${b.blur || 0}px · ${b.fit || "cover"}`, {blur:b.blur || 0, fit:b.fit || "cover"});
    for (const id of ["backgroundBlur", "backgroundBrightness", "backgroundOverlay", "fontScale", "fontWeight", "radius", "tabRadius", "motionDuration"]) {
      const out = document.querySelector(`[data-output="${id}"]`), input = $(id); if (!out || !input) continue;
      out.textContent = input.value + ({ backgroundBlur: " px", backgroundBrightness: " %", backgroundOverlay: " %", fontScale: " %", fontWeight: "", radius: " px", tabRadius: " px", motionDuration: " ms" }[id] || "");
     }
    syncRangeFills();
  }
  function renderAll(resetEditors = true) {
    $("metaName").value = draft.meta.name; $("metaAuthor").value = draft.meta.author;
    $("baseTheme").value = draft.appearance.theme; $("baseAccent").value = draft.appearance.accent;
    const split = splitBackground(); $("backgroundMode").value = split ? "split" : "shared"; $("backgroundRegion").disabled = !split; $("backgroundRegion").value = backgroundRegion; updateSplitBackgroundUI();
    const internalMode = internalBackgroundMode(); $("internalBackgroundMode").value = internalMode;
    const internalColor = draft.scopes?.internal?.background?.color || draft.tokens.bg || "#131916";
    $("internalBackgroundColor").value = internalColor; $("internalBackgroundColorPicker").value = /^#[0-9a-f]{6}$/i.test(internalColor) ? internalColor : "#131916";
    $("internalBackgroundColor").disabled = $("internalBackgroundColorPicker").disabled = internalMode !== "color";
    renderSurfaceBackground(); renderErrorDesign();
    renderTabsAreaBackground();
    const b = currentBackground(); $("backgroundType").value = b.type; $("backgroundColor").value = b.color; setColorPair($("backgroundColor"), $("backgroundColorPicker"), b.color, "#131916");
    $("backgroundGradient").value = b.gradient; $("backgroundGradientMode").value = b.gradientMode; $("gradientType").value = b.gradientSpec.type; $("gradientAngle").value = b.gradientSpec.angle; $("gradientPosition").value = b.gradientSpec.position;
    const mediaUrl=b.type==="video"?b.video:b.image;$("backgroundImage").value = (mediaUrl||"").startsWith("data:") ? "" : (mediaUrl||""); buildGradientStops(); syncGradientControls();
    $("backgroundFit").value = b.fit; $("backgroundPosition").value = b.position; $("backgroundBlur").value = b.blur; $("backgroundBrightness").value = b.brightness; $("backgroundOverlay").value = b.overlay;
    const t = draft.typography; $("fontFamily").value = t.family; $("customFamily").value = t.customFamily; $("fontUrl").value = t.fontUrl.startsWith("data:") ? "" : t.fontUrl; $("fontFormat").value = t.fontFormat; $("fontDisplay").value = t.fontDisplay; $("fontScale").value = t.scale; $("fontWeight").value = t.weight;
    const motion = draft.motion; $("motionEnabled").checked = motion.enabled; $("motionDuration").value = motion.defaultDuration; $("motionEasing").value = motion.defaultEasing; $("reducedMotion").value = motion.reducedMotion; $("keyframesEditor").value = JSON.stringify(motion.keyframes, null, 2);
    $("radius").value = draft.shape.radius; $("tabRadius").value = draft.shape.tabRadius; $("shadow").value = draft.shape.shadow;
    $("tabsPosition").value = draft.layout.tabsPosition; $("density").value = draft.density;
    renderSurfaces();
    buildTokens(); buildAiViewTokens(); buildMetrics(); orderList("toolbarOrder", "toolbarOrder"); orderList("tabOrder", "tabOrder"); buildElementList(); loadElement();
    if (resetEditors) { loadCssEditor(); refreshJson(); }
    updatePreview(); updateHistoryButtons();
  }

  // 8.9.9.9 E1: «Панели поверх фона» — draft.surfaces (Design API field).
  const SURFACE_PARTS = ["sidebar", "cards", "search", "chrome", "ai", "popups"];
  // 8.9.10.16: blur per group (surfaces.blurGroups; null + blur:true = every group).
  const SURFACE_BLUR_GROUPS = ["sidebar", "cards", "search", "chrome", "ai", "popups", "session"];
  const POPUP_BORDER_TARGETS = ["menu", "downloadsPopup", "shieldsPopup", "confirm"];
  function surfaces() { draft.surfaces ||= { opacity: 100, sidebar: null, cards: null, search: null, chrome: null, ai: null, popups: null, session: null, blur: false, blurGroups: null, blurRadius: 14 }; return draft.surfaces; }
  function blurGroups(s) { return Array.isArray(s.blurGroups) ? s.blurGroups : s.blur ? [...SURFACE_BLUR_GROUPS] : []; }
  function refreshSurfaceHint(s = surfaces(), base = Number.isFinite(Number(s.opacity)) ? Number(s.opacity) : 100,
                              linked = SURFACE_PARTS.every(k => s[k] == null), blurred = blurGroups(s)) {
    const values = linked ? [base] : SURFACE_PARTS.map((k) => (s[k] === null || s[k] === undefined ? base : Number(s[k])));
    const low = Math.min(...values), noBg = (currentBackground().type || "default") === "default";
    $("surfacesHint").textContent = noBg ? t("design.surfaces.system", "Сейчас фон системный — выберите цвет, градиент, фото или видео в карточке «Фон», чтобы увидеть эффект.") : low < 40 && !blurred.length ? t("design.surfaces.contrast", "Ниже 40 % текст на светлом или пёстром фото читается хуже — включите размытие или добавьте затемнение фона.") : "";
  }
  function renderSurfaces() {
    const s = surfaces(), base = Number.isFinite(Number(s.opacity)) ? Number(s.opacity) : 100;
    const linked = SURFACE_PARTS.every((k) => s[k] === null || s[k] === undefined);
    const blurred = blurGroups(s);
    $("surf-opacity").value = base; $("surf-linked").checked = linked;
    // 8.9.10.18 (owner: «нахуя отдельный пункт размывать фон»): no master switch —
    // the group boxes are the setting (an indeterminate master looked unchecked).
    for (const box of document.querySelectorAll("[data-surface-blur]")) box.checked = blurred.includes(box.dataset.surfaceBlur);
    const radius = Number.isFinite(Number(s.blurRadius)) ? Number(s.blurRadius) : 14;
    $("surf-blur-radius").value = radius; $("surfBlurRadiusRow").hidden = blurred.length === 0;
    const radiusOut = document.querySelector('[data-surface-output="blurRadius"]'); if (radiusOut) radiusOut.textContent = radius + " px";
    const shape = draft.shape || {}, border = shape.popupBorder || "none", targets = Array.isArray(shape.popupBorderTargets) ? shape.popupBorderTargets : POPUP_BORDER_TARGETS;
    $("popupBorder").value = border; $("popupBorderTargets").hidden = border === "none";
    for (const box of document.querySelectorAll("[data-popup-border]")) box.checked = targets.includes(box.dataset.popupBorder);
    for (const k of SURFACE_PARTS) {
      const input = $("surf-" + k), value = linked || s[k] === null || s[k] === undefined ? base : Number(s[k]);
      input.value = value; input.disabled = linked;
      input.closest(".design-row").hidden = linked;
      const out = document.querySelector(`[data-surface-output="${k}"]`); if (out) out.textContent = value + " %";
    }
    const out = document.querySelector('[data-surface-output="opacity"]'); if (out) out.textContent = base + " %";
    // 8.9.10.15: the restore strip has its own value (null = 100 %), not linked.
    const session = s.session === null || s.session === undefined ? 100 : Number(s.session);
    $("surf-session").value = session; const sessionOut = document.querySelector('[data-surface-output="session"]'); if (sessionOut) sessionOut.textContent = session + " %";
    refreshSurfaceHint(s,base,linked,blurred);
    syncRangeFills();
  }
  function bindSurfaces() {
    $("surf-opacity").addEventListener("input", () => change("surfaces.opacity", () => { surfaces().opacity = Number($("surf-opacity").value); }));
    $("surf-opacity").addEventListener("input", renderSurfaces);
    $("surf-linked").addEventListener("change", () => change("surfaces.linked", () => {
      const s = surfaces();
      for (const k of SURFACE_PARTS) s[k] = $("surf-linked").checked ? null : Number(s.opacity);
    }, true));
    for (const box of document.querySelectorAll("[data-surface-blur]")) box.addEventListener("change", () => change("surfaces.blurGroups", () => {
      const s = surfaces(), set = new Set(blurGroups(s));
      if (box.checked) set.add(box.dataset.surfaceBlur); else set.delete(box.dataset.surfaceBlur);
      s.blurGroups = SURFACE_BLUR_GROUPS.filter((g) => set.has(g)); s.blur = s.blurGroups.length > 0;
    }, true));
    $("surf-blur-radius").addEventListener("input", () => { change("surfaces.blurRadius", () => { surfaces().blurRadius = Number($("surf-blur-radius").value); }); renderSurfaces(); });
    $("popupBorder").addEventListener("change", () => change("shape.popupBorder", () => { (draft.shape ||= {}).popupBorder = $("popupBorder").value; }, true));
    for (const box of document.querySelectorAll("[data-popup-border]")) box.addEventListener("change", () => change("shape.popupBorderTargets", () => {
      draft.shape ||= {};
      const set = new Set(Array.isArray(draft.shape.popupBorderTargets) ? draft.shape.popupBorderTargets : POPUP_BORDER_TARGETS);
      if (box.checked) set.add(box.dataset.popupBorder); else set.delete(box.dataset.popupBorder);
      draft.shape.popupBorderTargets = POPUP_BORDER_TARGETS.filter((t) => set.has(t));
    }, true));
    for (const k of SURFACE_PARTS) {
      $("surf-" + k).addEventListener("input", () => { change("surfaces." + k, () => { surfaces()[k] = Number($("surf-" + k).value); }); renderSurfaces(); });
    }
    $("surf-session").addEventListener("input", () => { change("surfaces.session", () => { surfaces().session = Number($("surf-session").value); }); renderSurfaces(); });
  }
  function bind(id, key, setter, event = "change") {
    $(id).addEventListener(event, () => change(key, () => setter($(id))));
  }
  function bindControls() {
    bindSurfaces(); bindAiViewControls();
    bind("metaName", "meta.name", (e) => draft.meta.name = e.value.trim());
    bind("metaAuthor", "meta.author", (e) => draft.meta.author = e.value.trim());
    bind("baseTheme", "appearance.theme", (e) => draft.appearance.theme = e.value);
    bind("baseAccent", "appearance.accent", (e) => draft.appearance.accent = e.value);
    $("backgroundMode").onchange = () => change("background.mode", () => setBackgroundMode($("backgroundMode").value), true);
    $("tabsAreaBackground").onchange = () => change("background.chrome", setTabsAreaBackground, true);
    for (const box of document.querySelectorAll("[data-tabs-area-kind]")) box.onchange = () => change("background.chromeService", setTabsAreaBackground);
    $("internalBackgroundMode").onchange = () => change("background.internal.mode", () => setInternalBackgroundMode($("internalBackgroundMode").value), true);
    $("internalBackgroundColor").onchange = () => change("background.internal.color", () => { setInternalBackgroundMode("color"); draft.scopes.internal.background.color = $("internalBackgroundColor").value.trim() || "#131916"; }, true);
    $("internalBackgroundColorPicker").oninput = () => change("background.internal.color", () => { setInternalBackgroundMode("color"); draft.scopes.internal.background.color = $("internalBackgroundColorPicker").value; }, true);
    $("backgroundRegion").onchange = () => { backgroundRegion = $("backgroundRegion").value; renderAll(false); };
    $("errorPageMode").onchange=async()=>{try{await R.query({cmd:"setSetting",k:"errorPages",v:$("errorPageMode").value});renderErrorDesign();status($("errorPageMode").value==="custom"?t("design.error.rooted", "Включён экран ошибок ROOTED"):t("design.error.chromium", "Включена стандартная страница Chromium"),false,1600);}catch(e){status(e.message,true)}};
    $("errorDesignScope").onchange=()=>{errorDesignScope=$("errorDesignScope").value;renderErrorDesign();};
    $("errorBackgroundMode").onchange=()=>change("background.error.mode",()=>setErrorBackgroundMode($("errorBackgroundMode").value),true);
    $("errorBackgroundColor").onchange=()=>change("background.error.color",()=>{setErrorBackgroundMode("color");errorBackground().color=$("errorBackgroundColor").value.trim()||"#131916";},true);
    $("errorBackgroundColorPicker").oninput=()=>change("background.error.color",()=>{setErrorBackgroundMode("color");errorBackground().color=$("errorBackgroundColorPicker").value;},true);
    const errorGradientChange=()=>change("background.error.gradient",()=>{setErrorBackgroundMode("gradient");const b=errorBackground(),stops=b.gradientSpec.stops;stops[0].color=$("errorGradientStart").value;stops[stops.length-1].color=$("errorGradientEnd").value;b.gradientSpec.angle=Number($("errorGradientAngle").value)||0;},true);
    $("errorGradientStart").oninput=errorGradientChange;$("errorGradientEnd").oninput=errorGradientChange;$("errorGradientAngle").oninput=errorGradientChange;
    $("errorMediaUrl").onchange=()=>useMediaUrl($("errorMediaUrl").value,"background.error.media",(kind,url)=>{if(!url){const b=errorBackground(false);if(b){b.image="";b.video="";}return;}setErrorBackgroundMode(kind==="video"?"video":"image");errorBackground()[kind==="video"?"video":"image"]=url;},errorBackground(false)?.type);
    $("errorMediaFile").onchange=async()=>{try{const media=await mediaData($("errorMediaFile").files[0]);if(media)change("background.error.file",()=>{setErrorBackgroundMode(media.type);errorBackground()[media.type==="video"?"video":"image"]=media.value;},true);}catch(e){status(e.message,true)}finally{$("errorMediaFile").value="";}};
    $("errorMediaClear").onclick=()=>change("background.error.clear",()=>{const b=errorBackground(false);if(b){b.image="";b.video="";}},true);
    $("errorBackgroundFit").onchange=()=>change("background.error.fit",()=>{ensureErrorBackground().fit=$("errorBackgroundFit").value;},true);
    const errorRange=(id,key,format)=>{const input=$(id),out=$(id+"Output");
      input.oninput=()=>{const value=Number(input.value)||0;out.textContent=format(value);change("background.error."+key,()=>{ensureErrorBackground()[key]=value;});previewStyle($("errorDesignPreview"),errorBackground(false)||inheritedErrorBackground());};
      input.onchange=()=>renderErrorDesign();};
    errorRange("errorBackgroundBlur","blur",value=>`${value} px`);
    errorRange("errorBackgroundOverlay","overlay",value=>`${value}%`);
    $("errorEditElements").onclick=openErrorElements;$("errorEditCss").onclick=openErrorCss;
    $("surfaceBackgroundScope").onchange=()=>{surfaceBackgroundScope=$("surfaceBackgroundScope").value;renderSurfaceBackground();};
    $("surfaceBackgroundMode").onchange=()=>change("background.surface.mode",()=>setSurfaceBackgroundMode($("surfaceBackgroundMode").value),true);
    $("surfaceBackgroundColor").onchange=()=>change("background.surface.color",()=>{setSurfaceBackgroundMode("color");surfaceBackground().color=$("surfaceBackgroundColor").value.trim()||"#131916";},true);
    $("surfaceBackgroundColorPicker").oninput=()=>change("background.surface.color",()=>{setSurfaceBackgroundMode("color");surfaceBackground().color=$("surfaceBackgroundColorPicker").value;$("surfaceBackgroundColor").value=$("surfaceBackgroundColorPicker").value;},true);
    const surfaceGradientChange=()=>change("background.surface.gradient",()=>{setSurfaceBackgroundMode("gradient");const b=surfaceBackground(),stops=b.gradientSpec.stops;stops[0].color=$("surfaceGradientStart").value;stops[stops.length-1].color=$("surfaceGradientEnd").value;b.gradientSpec.angle=Number($("surfaceGradientAngle").value)||0;},true);
    $("surfaceGradientStart").oninput=surfaceGradientChange;$("surfaceGradientEnd").oninput=surfaceGradientChange;$("surfaceGradientAngle").oninput=surfaceGradientChange;
    $("surfaceBackgroundOpacity").oninput=()=>change("background.surface.opacity",()=>{if(!surfaceBackground(false)){/* 8.9.10.1: не превращать унаследованный фон в сплошной цвет */draft.scopes ||= {};draft.scopes[surfaceBackgroundScope] ||= {};draft.scopes[surfaceBackgroundScope].background=clone(D.effective(draft,surfaceBackgroundScope).value.background);}surfaceBackground().opacity=Number($("surfaceBackgroundOpacity").value);$("surfaceBackgroundOpacityOutput").textContent=`${surfaceBackground().opacity}%`;},true);
    $("surfaceBackgroundFile").onchange=async()=>{try{const media=await mediaData($("surfaceBackgroundFile").files[0]);if(media)change("background.surface.file",()=>{setSurfaceBackgroundMode(media.type);surfaceBackground()[media.type==="video"?"video":"image"]=media.value;},true);}catch(e){status(e.message,true)}finally{$("surfaceBackgroundFile").value="";}};
    $("surfaceMediaUrl").onchange=()=>useMediaUrl($("surfaceMediaUrl").value,"background.surface.media",(kind,url)=>{if(!url){const b=surfaceBackground(false);if(b){b.image="";b.video="";}return;}setSurfaceBackgroundMode(kind==="video"?"video":"image");surfaceBackground()[kind==="video"?"video":"image"]=url;},surfaceBackground(false)?.type);
    $("clearSurfaceBackground").onclick=()=>change("background.surface.clear",()=>{draft.scopes ||= {};draft.scopes[surfaceBackgroundScope] ||= {};delete draft.scopes[surfaceBackgroundScope].background;},true);
    $("surfaceMotionMode").onchange=()=>change("motion.surface.mode",()=>{const scope=(draft.scopes[surfaceMotionScope()] ||= {}),mode=$("surfaceMotionMode").value;if(mode==="inherit"){delete scope.panelMotion;return;}const m={...(scope.panelMotion||{}),mode};if(mode==="custom"){m.easing=$("surfaceMotionEasing").value.trim()||"cubic-bezier(.22,1,.36,1)";m.keyframes=$("surfaceMotionKeyframes").value;}scope.panelMotion=m;},true);
    $("surfaceMotionDuration").oninput=()=>{ $("surfaceMotionDurationOutput").textContent=t("design.motion.ms", `${$("surfaceMotionDuration").value} мс`, {ms:$("surfaceMotionDuration").value});$("surfaceMotionDurationReset").hidden=false;change("motion.surface.duration",()=>{const m=surfaceMotion();m.mode=surfaceMotionMode(m.mode)==="inherit"?surfaceMotionCatalog().list[0][0]:surfaceMotionMode(m.mode);m.duration=Number($("surfaceMotionDuration").value);},false);};
    $("surfaceMotionDurationReset").onclick=()=>change("motion.surface.duration",()=>{const m=surfaceMotion(false);if(m)delete m.duration;},true);
    $("surfaceMotionEasing").onchange=()=>change("motion.surface.easing",()=>{const m=surfaceMotion();m.mode="custom";m.easing=$("surfaceMotionEasing").value.trim();});
    // 8.9.10.16: RSL shader + mesh / overflow (scopes.<scope>.panelMotion.shader, docs/CUSTOM-EFFECTS-PLAN.md).
    $("surfaceMotionShader").onchange=()=>change("motion.surface.shader",()=>{const m=surfaceMotion();m.mode="custom";const v=$("surfaceMotionShader").value;if(v.trim())m.shader=v;else delete m.shader;},true);
    $("surfaceMotionMesh").onchange=()=>change("motion.surface.mesh",()=>{const m=surfaceMotion();m.mode="custom";m.mesh=Math.max(0,Math.min(256,Number($("surfaceMotionMesh").value)||0));},true);
    $("surfaceMotionOverflow").onchange=()=>change("motion.surface.overflow",()=>{const m=surfaceMotion();m.mode="custom";m.overflow=Math.max(0,Math.min(4000,Number($("surfaceMotionOverflow").value)||0));},true);
    $("surfaceMotionKeyframes").onchange=()=>change("motion.surface.keyframes",()=>{const m=surfaceMotion();m.mode="custom";m.keyframes=$("surfaceMotionKeyframes").value;},true);
    bind("backgroundType", "background.type", (e) => currentBackground().type = e.value);
    bind("backgroundColor", "background.color", (e) => { currentBackground().color = e.value.trim(); setColorPair(e, $("backgroundColorPicker"), e.value, "#131916"); });
    bind("backgroundColorPicker", "background.color", (e) => { currentBackground().color = e.value; $("backgroundColor").value = e.value; }, "input");
    bind("backgroundGradient", "background.gradient", (e) => currentBackground().gradient = e.value.trim());
    bind("backgroundGradientMode", "background.gradientMode", (e) => { currentBackground().gradientMode = e.value; syncGradientControls(); });
    bind("gradientType", "background.gradientSpec.type", (e) => currentBackground().gradientSpec.type = e.value);
    bind("gradientAngle", "background.gradientSpec.angle", (e) => currentBackground().gradientSpec.angle = Number(e.value));
    bind("gradientPosition", "background.gradientSpec.position", (e) => currentBackground().gradientSpec.position = e.value.trim() || "center");
    $("backgroundImage").onchange=()=>useMediaUrl($("backgroundImage").value,"background.media",(kind,url)=>{const b=currentBackground();if(!url){b.image="";b.video="";if(b.type==="image"||b.type==="video")b.type="default";return;}b.type=kind;b[kind==="video"?"video":"image"]=url;},currentBackground().type);
    bind("backgroundFit", "background.fit", (e) => currentBackground().fit = e.value);
    bind("backgroundPosition", "background.position", (e) => currentBackground().position = e.value);
    bind("backgroundBlur", "background.blur", (e) => currentBackground().blur = Number(e.value), "input");
    bind("backgroundBrightness", "background.brightness", (e) => currentBackground().brightness = Number(e.value), "input");
    bind("backgroundOverlay", "background.overlay", (e) => currentBackground().overlay = Number(e.value), "input");
    bind("fontFamily", "typography.family", (e) => draft.typography.family = e.value);
    bind("customFamily", "typography.custom", (e) => draft.typography.customFamily = e.value.trim());
    bind("fontUrl", "typography.fontUrl", (e) => { draft.typography.fontUrl = e.value.trim(); if (draft.typography.fontUrl) draft.typography.family = "custom"; });
    bind("fontFormat", "typography.fontFormat", (e) => draft.typography.fontFormat = e.value);
    bind("fontDisplay", "typography.fontDisplay", (e) => draft.typography.fontDisplay = e.value);
    bind("fontScale", "typography.scale", (e) => draft.typography.scale = Number(e.value), "input");
    bind("fontWeight", "typography.weight", (e) => draft.typography.weight = Number(e.value), "input");
    bind("radius", "shape.radius", (e) => draft.shape.radius = Number(e.value), "input");
    bind("tabRadius", "shape.tabRadius", (e) => draft.shape.tabRadius = Number(e.value), "input");
    bind("shadow", "shape.shadow", (e) => draft.shape.shadow = e.value);
    bind("tabsPosition", "layout.tabs", (e) => draft.layout.tabsPosition = e.value);
    bind("density", "layout.density", (e) => draft.density = e.value);
    bind("motionEnabled", "motion.enabled", (e) => draft.motion.enabled = e.checked);
    bind("motionDuration", "motion.defaultDuration", (e) => draft.motion.defaultDuration = Number(e.value), "input");
    bind("motionEasing", "motion.defaultEasing", (e) => draft.motion.defaultEasing = e.value.trim());
    bind("reducedMotion", "motion.reducedMotion", (e) => draft.motion.reducedMotion = e.value);
    $("keyframesEditor").onchange = () => {
      try {
        const parsed = JSON.parse($("keyframesEditor").value || "{}");
        if (!parsed || typeof parsed !== "object" || Array.isArray(parsed)) throw new Error(t("design.json.object", "Нужен JSON-объект"));
        change("motion.keyframes", () => draft.motion.keyframes = parsed);
      } catch (e) { status("Keyframes: " + e.message, true); renderAll(false); }
    };
    $("addGradientStop").onclick = () => change("gradient.stop.add", () => {
      const stops = currentBackground().gradientSpec.stops; if (stops.length >= 16) return;
      const before = stops.at(-1)?.position ?? 100, prev = stops.at(-2)?.position ?? 0;
      stops.push({ color: stops.at(-1)?.color || "#b6e9c7", position: Math.round((before + Math.max(prev, before - 20)) / 2) });
      stops.sort((a, b) => a.position - b.position);
    }, true);
    $("backgroundFile").onchange = async () => {
      try { const media = await mediaData($("backgroundFile").files[0]); if (media) change("background.file", () => { const b=currentBackground(); b.type=media.type;b[media.type==="video"?"video":"image"]=media.value; }, true); }
      catch (error) { status(error.message, true); }
      $("backgroundFile").value = "";
    };
    for (const region of ["chrome", "newtab"]) {
      const cap = region[0].toUpperCase() + region.slice(1);
      $(region + "BackgroundFile").onchange = async () => {
        try { const media = await mediaData($(region + "BackgroundFile").files[0]); if (media) change("background.file." + region, () => { setBackgroundMode("split"); const b=draft.scopes[region].background;b.type=media.type;b[media.type==="video"?"video":"image"]=media.value; }, true); }
        catch (error) { status(error.message, true); }
        $(region + "BackgroundFile").value = "";
      };
      $("clear" + cap + "Background").onclick = () => change("background.clear." + region, () => { setBackgroundMode("split"); const b=draft.scopes[region].background; b.image=""; b.type="default"; }, true);
    }
    $("clearImage").onclick = () => change("background.clear", () => { const b=currentBackground();b.image="";b.video="";if(b.type==="image"||b.type==="video")b.type="default"; }, true);
    $("fontFile").onchange = async () => {
      const file = $("fontFile").files[0]; if (!file) return;
      const ext = (file.name.split(".").pop() || "").toLowerCase(), formats = { woff2: "woff2", woff: "woff", ttf: "ttf", otf: "otf" };
      if (!formats[ext]) return status(t("design.font.format", "Нужен WOFF2, WOFF, TTF или OTF"), true);
      if (file.size > 3 * 1024 * 1024) return status(t("design.font.size", "Шрифт больше 3 МБ"), true);
      const raw = await new Promise((resolve, reject) => { const r = new FileReader(); r.onload = () => resolve(String(r.result)); r.onerror = reject; r.readAsDataURL(file); });
      const data = raw.replace(/^data:[^;,]+;base64,/i, `data:font/${formats[ext]};base64,`);
      change("typography.fontFile", () => { draft.typography.family = "custom"; draft.typography.fontUrl = data; draft.typography.fontFormat = ext === "ttf" ? "truetype" : ext === "otf" ? "opentype" : ext; if (!draft.typography.customFamily) draft.typography.customFamily = file.name.replace(/\.[^.]+$/, ""); }, true);
    };
    $("clearFont").onclick = () => change("typography.clearFont", () => { draft.typography.fontUrl = ""; draft.typography.fontFormat = "auto"; }, true);
    $("elementSearch").oninput = buildElementList;
    $("copyElementCss").onclick=()=>copyText($("elementCurrentCss").value);
    $("copyEffectiveCss").onclick=()=>copyText($("customCssEffective").value);
    $("scopeSelect").onchange = () => { selectedScope = $("scopeSelect").value; loadElement(); };
    $("applyElement").onclick = () => change("element." + selectedScope + "." + selectedElement, () => {
      const doc = scopeDoc(), elementsDoc = (doc.elements ||= {}), item = { style: parseDeclarations($("elementStyle").value) };
      if ($("elementHidden").checked) item.hidden = true;
      if ($("elementOrder").value !== "") item.order = Number($("elementOrder").value);
      if ($("elementMotionMode").value === "none") item.motion = "none";
      if ($("elementMotionMode").value === "custom" && $("elementTransition").value.trim()) item.transition = $("elementTransition").value.trim();
      if ($("elementMotionMode").value === "custom" && $("elementAnimation").value.trim()) item.animation = $("elementAnimation").value.trim();
      elementsDoc[selectedElement] = item;
    }); loadElement();
    $("removeElement").onclick = () => change("element.remove", () => { const doc = scopeDoc(); if (doc.elements) delete doc.elements[selectedElement]; }, true);
    $("cssScope").onchange = loadCssEditor;
    $("customCSS").onchange = () => { change("customCSS." + $("cssScope").value, () => customCssDoc($("cssScope").value).customCSS = $("customCSS").value, true); loadCssEditor(); };
    $("formatCss").onclick = () => { const e = $("customCSS"); e.value = e.value.replace(/\s*\{\s*/g, " {\n  ").replace(/;\s*/g, ";\n  ").replace(/\s*}\s*/g, "\n}\n").replace(/\n\s*\n/g, "\n").trim() + "\n"; e.dispatchEvent(new Event("change")); };
  }

  async function copyText(text) {
    try { await navigator.clipboard.writeText(text); }
    catch (_) { const t = document.createElement("textarea"); t.value = text; document.body.append(t); t.select(); document.execCommand("copy"); t.remove(); }
  }
  function importFile(file) {
    const reader = new FileReader(); reader.onload = () => {
      try { const report = D.import(reader.result); change("import", () => { const revision = D.get().revision; draft = report.value; draft.revision = revision; }, true); status(report.warnings.length ? report.warnings.join("\n") : t("design.import.success", "Тема импортирована"), false, 2200); }
      catch (e) { status(e.message, true); }
    }; reader.readAsText(file, "utf-8");
  }

  function setupDesignNavigation(){
    const grid=document.querySelector('.design-grid'),cards=[...grid.children];
    const nav=document.createElement('nav');nav.className='design-navigation';nav.setAttribute('aria-label',t("design.nav.label", 'Категории дизайна'));
    const categories=()=>[['basics',t("design.nav.basics", 'Тема и цвета')],['background',t("design.nav.background", 'Фоны')],['layout',t("design.nav.layout", 'Интерфейс')],['advanced',t("design.nav.advanced", 'Для разработчиков')]];
    // Categories follow stable editor controls, not translated heading text.
    for (const card of cards) {
      card.dataset.category = card.querySelector("#backgroundMode,#errorPageMode") ? "background"
        : card.querySelector("#fontFamily,#motionEnabled,#metrics,#tabsPosition") ? "layout"
        : card.querySelector("#scopeSelect,#cssScope,#refreshJson,#elementCount") ? "advanced" : "basics";
    }
    const choose=key=>{cards.forEach(card=>card.hidden=card.dataset.category!==key);nav.querySelectorAll('button').forEach(b=>b.setAttribute('aria-pressed',String(b.dataset.category===key)));if(key==='advanced')refreshCurrentElementCss();};
    for(const [key,label] of categories()){const b=document.createElement('button');b.type='button';b.textContent=label;b.dataset.category=key;b.onclick=()=>choose(key);nav.append(b);}
    addEventListener("rooted-locale", () => {
      nav.setAttribute("aria-label", t("design.nav.label", 'Категории дизайна'));
      for (const [key,label] of categories()) nav.querySelector('[data-category="'+key+'"]').textContent=label;
    });
    grid.before(nav);choose('basics');
    for(const id of ['errorEditElements','errorEditCss'])$(id).addEventListener('click',()=>choose('advanced'),true);
  }
  // Update labels in place. A locale change must not commit or discard a draft,
  // move an editor's caret, reset the selected profile or trigger a native write.
  function refreshDesignLabels() {
    for (const [key,label,color] of [...TOKEN_LABELS(), ...AI_VIEW_TOKENS()]) {
      const input = $("token-" + key);
      if (!input) continue;
      const row = input.closest(".token-item");
      row.querySelector("label").textContent = label;
      row.querySelector('input[type="color"]').title = label;
      input.placeholder = key.startsWith("aiView")
        ? input.disabled ? t("design.token.fromTheme","из темы") : t("design.token.viewColor","цвет вида")
        : t("design.token.inherit","наследовать · ") + color;
    }
    for (const [key,label] of METRICS())
      document.querySelector('label[for="metric-' + key + '"]').textContent = label;
    buildPresets();
    orderList("toolbarOrder","toolbarOrder");
    orderList("tabOrder","tabOrder");
    document.querySelectorAll("#gradientStops .gradient-stop").forEach((row, i) => {
      const [picker,color,position] = row.querySelectorAll("input");
      const index = i + 1;
      picker.title = t("design.gradient.color","Цвет стопа");
      color.placeholder = t("design.gradient.example","#b6e9c7 или rgb(...)");
      color.setAttribute("aria-label",t("design.gradient.stopColor","Цвет стопа " + index,{index}));
      position.setAttribute("aria-label",t("design.gradient.stopPosition","Позиция стопа " + index,{index}));
      row.querySelector("button").title = t("design.gradient.remove","Удалить стоп");
    });
    const first = $("profileSelect").options[0];
    if (first && !first.value) first.textContent = t("design.profile.current","Текущий дизайн · без профиля");
    refreshProfileHint();
    const motion = surfaceMotionCatalog();
    const labels = new Map([["inherit",t("design.motion.inherit","Общая настройка")],
      ...motion.list, ["none",t("design.motion.none","Без анимации")],
      ["custom",t("design.motion.custom","Свой CSS keyframes")]]);
    for (const option of $("surfaceMotionMode").options)
      if (labels.has(option.value)) option.textContent = labels.get(option.value);
    $("surfaceMotionShaderNote").textContent = $("surfaceMotionShader").value && Number($("surfaceMotionMesh").value) <= 1
      ? t("design.motion.perPixel", " по пикселям — может быть тяжело на больших окнах") : "";
    const ms = $("surfaceMotionDuration").value;
    $("surfaceMotionDurationOutput").textContent = $("surfaceMotionDurationReset").hidden
      ? t("design.motion.defaultMs","по умолчанию · " + ms + " мс",{ms})
      : t("design.motion.ms",ms + " мс",{ms});
    const chromium = CHROMIUM_PREVIEW(), custom = ERROR_PREVIEW();
    const copy = custom[errorDesignScope] || custom.error;
    const standard = chromium[errorDesignScope] || chromium.error;
    $("errorPreviewTitle").textContent = copy[1];
    $("errorPreviewText").textContent = copy[2];
    $("errorPreviewChromiumTitle").textContent = standard[0];
    $("errorPreviewChromiumText").textContent = standard[1];
    updatePreview();
    refreshSurfaceHint();
  }

  async function init() {
    setupDesignNavigation();
    R.hydrate(); R.sectionActive("design"); await D.load(); draft = D.get(); await refreshProfiles();
    try{const settings=await R.json({cmd:"settingsData"});$("errorPageMode").value=settings.errorPages==="chromium"?"chromium":"custom";}catch(_){$("errorPageMode").value="custom";}
    // The same setting lives in rooted://settings: re-read it when Design comes
    // back to the front, so the segment, the preview and the real page agree.
    document.addEventListener("visibilitychange",async()=>{if(document.hidden)return;try{const settings=await R.json({cmd:"settingsData"}),mode=settings.errorPages==="chromium"?"chromium":"custom";if($("errorPageMode").value!==mode){$("errorPageMode").value=mode;renderErrorDesign();}}catch(_){}});
    $("elementCount").textContent = Object.keys(elements).length;
    buildPresets(); bindControls(); renderAll(); markDirty(false);
    addEventListener("rooted-locale", refreshDesignLabels);
    $("saveDesign").onclick = () => saveNow().catch(() => {});
    $("profileSelect").onchange = () => renderProfiles($("profileSelect").value);
    $("saveProfile").onclick = async () => {
      clearTimeout(saveTimer); saveTimer = 0;
      const name = $("profileName").value.trim() || draft.meta.name || "Новый профиль";
      try { profileState = await D.saveProfile(name); draft = D.get(); markDirty(false); renderProfiles(profileState.active); refreshJson(); status(t("design.profile.saved", "Профиль сохранён и активирован"), false, 1800); }
      catch (e) { status(e.message, true); }
    };
    $("activateProfile").onclick = async () => {
      const id = $("profileSelect").value; if (!id) return;
      try { clearTimeout(saveTimer); const result = await D.activateProfile(id); profileState = result.profiles; draft = result.design; undoStack = []; redoStack = []; markDirty(false); renderAll(); renderProfiles(id); status(t("design.profile.activated", "Профиль активирован"), false, 1800); }
      catch (e) { status(e.message, true); }
    };
    $("renameProfile").onclick = async () => {
      const id = $("profileSelect").value, name = $("profileName").value.trim(); if (!id || !name) return status(t("design.profile.requireName", "Введите название профиля"), true);
      try { profileState = await D.renameProfile(id, name); renderProfiles(id); status(t("design.profile.renamed", "Профиль переименован"), false, 1600); } catch (e) { status(e.message, true); }
    };
    $("deleteProfile").onclick = async () => {
      const id = $("profileSelect").value, profile = profileState.profiles.find((x) => x.id === id); if (!profile) return;
      if (!(await R.confirm({ title: t("design.profile.confirmTitle", "Удалить профиль?"), text: t("design.profile.confirmBody", `Профиль «${profile.name}» будет удалён. Текущий дизайн останется применённым.`, {name:profile.name}), accept: t("design.profile.delete", "Удалить") }))) return;
      try { profileState = await D.deleteProfile(id); renderProfiles(); status(t("design.profile.deleted", "Профиль удалён"), false, 1600); } catch (e) { status(e.message, true); }
    };
    $("undo").onclick = () => { if (!undoStack.length) return; redoStack.push(clone(draft)); const revision = D.get().revision; draft = undoStack.pop(); draft.revision = revision; D.preview(draft); markDirty(); renderAll(); scheduleSave(); };
    $("redo").onclick = () => { if (!redoStack.length) return; undoStack.push(clone(draft)); const revision = D.get().revision; draft = redoStack.pop(); draft.revision = revision; D.preview(draft); markDirty(); renderAll(); scheduleSave(); };
    $("refreshJson").onclick = refreshJson;
    $("applyJson").onclick = () => { try { const report = D.import($("jsonEditor").value); change("json", () => { const revision = D.get().revision; draft = report.value; draft.revision = revision; }, true); status(report.warnings.length ? report.warnings.join("\n") : t("design.json.applied", "JSON применён"), false, 1800); } catch (e) { status(e.message, true); } };
    $("copyJson").onclick = async () => { refreshJson(); await copyText($("jsonEditor").value); status(t("design.json.copied", "JSON скопирован"), false, 1400); };
    $("importTheme").onchange = () => { const f = $("importTheme").files[0]; if (f) importFile(f); };
    $("exportTheme").onclick = async () => { await saveNow(); D.download(draft.meta.name); };
    $("validateDesign").onclick = () => { const report = D.validate(draft); status(report.valid ? (report.warnings.length ? t("design.json.warnings", "Корректно, предупреждения:\n") + report.warnings.join("\n") : t("design.json.valid", "Тема корректна")) : report.errors.join("\n"), !report.valid); };
    $("resetDesign").onclick = async () => {
      if (!(await R.confirm({ title: t("design.reset.title", "Сбросить весь дизайн?"), text: t("design.reset.body", "Будут удалены палитра, фон, размеры, element overrides и customCSS."), accept: t("design.reset.action", "Сбросить") }))) return;
      try { draft = await D.reset(); undoStack = []; redoStack = []; markDirty(false); renderAll(); status(t("design.reset.done", "Дизайн сброшен"), false, 1800); } catch (e) { status(e.message, true); }
    };
    D.subscribe((e) => { if (!dirty && ["native", "storage"].includes(e.source)) { draft = e.design; renderAll(); } });
  }
  if (document.readyState === "loading") addEventListener("DOMContentLoaded", init, { once: true }); else init();
})();
