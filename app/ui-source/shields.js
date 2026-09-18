// ROOTED Ф4 — панель «Блокировщик» (rooted://shields).
// Состояние приходит из src/shields.cc: shieldsState / shieldsSet /
// shieldsResetSite / shieldsResetCounters / shieldsReloadLists.
(() => {
  "use strict";
  if (document.body.dataset.page !== "shields") return;
  const R = window.RootedUI,
    $ = (id) => document.getElementById(id);

  const KEYS = [
    [
      "shields",
      "Блокировщик включён",
      "Главный выключатель. Когда выключен, остальные правила не применяются.",
    ],
    [
      "ads",
      "Блокировать рекламу",
      "Рекламные сети и баннеры из списков ads.",
    ],
    [
      "trackers",
      "Блокировать трекеры",
      "Аналитика, пиксели и телеметрия сторонних сайтов.",
    ],
    [
      "cosmetic",
      "Убирать пустые места",
      "Косметические фильтры прячут контейнеры, оставшиеся от рекламы.",
    ],
    [
      "https",
      "Только HTTPS",
      "Переходы по http поднимаются до https. Если сайт не отвечает — откат.",
    ],
    [
      "params",
      "Чистить метки в ссылках",
      "utm_*, fbclid, yclid, gclid и другие параметры отслеживания.",
    ],
    [
      "referrer",
      "Обрезать referrer",
      "Стороннему сайту уходит только домен, без пути и параметров.",
    ],
  ];
  const COUNTS = [
    ["ads", "реклама"],
    ["trackers", "трекеры"],
    ["telemetry", "телеметрия"],
    ["params", "метки"],
    ["upgrades", "HTTPS"],
  ];

  let state = null,
    busy = false;
  // Панель открывается из тулбара как rooted://shields?site=<адрес вкладки>,
  // иначе адрес текущей вкладки — это сама панель, и сайт неизвестен.
  const siteUrl = (() => {
    try {
      const raw = new URL(location.href).searchParams.get("site") || "";
      return /^https?:\/\//i.test(raw) ? raw : "";
    } catch (_) {
      return "";
    }
  })();

  function status(text, error) {
    const box = $("shieldsStatus");
    box.textContent = text || "";
    box.hidden = !text;
    box.classList.toggle("error", !!error);
    if (text && !error) setTimeout(() => (box.hidden = box.textContent === text), 2600);
  }

  function plural(n, one, few, many) {
    const a = Math.abs(n) % 100,
      b = a % 10;
    if (a > 10 && a < 20) return many;
    if (b > 1 && b < 5) return few;
    if (b === 1) return one;
    return many;
  }

  function switchRow(scope, key, label, note, checked, disabled) {
    const row = document.createElement("div");
    row.className = "setting-row switch-row";
    const text = document.createElement("div");
    text.className = "setting-label";
    text.id = scope + "-" + key + "-label";
    const strong = document.createElement("strong");
    strong.textContent = label;
    const hint = document.createElement("p");
    hint.textContent = note;
    text.append(strong, hint);
    const button = document.createElement("button");
    button.type = "button";
    button.className = "switch";
    button.id = scope + "-" + key;
    button.setAttribute("role", "switch");
    button.setAttribute("aria-checked", String(!!checked));
    button.setAttribute("aria-labelledby", text.id);
    button.disabled = !!disabled;
    const track = document.createElement("span");
    track.className = "switch-track";
    button.append(track);
    button.onclick = () => apply(scope, key, !checked);
    row.append(text, button);
    if (disabled) row.classList.add("is-muted");
    return row;
  }

  function fillPanel(node, scope, toggles) {
    node.textContent = "";
    const master = toggles.shields !== false;
    for (const [key, label, note] of KEYS) {
      node.append(
        switchRow(
          scope,
          key,
          label,
          note,
          toggles[key] !== false,
          key !== "shields" && !master,
        ),
      );
    }
  }

  function breakdown(counters) {
    const box = $("siteBreakdown");
    box.textContent = "";
    const parts = COUNTS.filter(([key]) => Number(counters[key]) > 0);
    if (!parts.length) {
      const empty = document.createElement("span");
      empty.className = "shields-chip quiet";
      empty.textContent = "Пока ничего не заблокировано";
      box.append(empty);
      return;
    }
    for (const [key, label] of parts) {
      const chip = document.createElement("span");
      chip.className = "shields-chip";
      chip.textContent = label + " · " + counters[key];
      box.append(chip);
    }
  }

  function renderLists(lists) {
    const summary = $("listsSummary"),
      files = $("listFiles");
    files.textContent = "";
    if (!lists) {
      summary.textContent = "Списки не загружены";
      return;
    }
    summary.textContent =
      "Правил: " +
      lists.network +
      " сетевых · " +
      lists.cosmetic +
      " косметических";
    const own = (lists.files || []).filter((f) => f && f.name);
    if (!own.length) return;
    for (const file of own) {
      const line = document.createElement("p");
      line.className = "shields-file";
      line.textContent =
        file.name +
        " — " +
        file.network +
        " сетевых, " +
        file.cosmetic +
        " косметических" +
        (file.skipped ? ", пропущено " + file.skipped : "");
      files.append(line);
    }
  }

  function renderSites(sites) {
    const box = $("siteList");
    box.textContent = "";
    if (!sites || !sites.length) {
      const empty = document.createElement("p");
      empty.className = "shields-file";
      empty.textContent = "Исключений нет — везде действуют настройки по умолчанию.";
      box.append(empty);
      return;
    }
    for (const site of sites) {
      const row = document.createElement("div");
      row.className = "setting-row";
      const text = document.createElement("div");
      text.className = "setting-label";
      const strong = document.createElement("strong");
      strong.textContent = site.domain;
      const hint = document.createElement("p");
      const off = KEYS.filter(([key]) => site.toggles[key] === false).map(
        ([, label]) => label.toLowerCase(),
      );
      hint.textContent = off.length
        ? "Выключено: " + off.join(", ")
        : "Все правила блокировщика включены";
      text.append(strong, hint);
      const drop = document.createElement("button");
      drop.type = "button";
      drop.className = "quiet-button";
      drop.textContent = "Сбросить";
      drop.onclick = () => reset("shieldsResetSite", "https://" + site.domain);
      row.append(text, drop);
      box.append(row);
    }
  }

  function render() {
    if (!state) return;
    const host = state.host || "";
    const known = !!siteUrl && !!host;
    $("siteHost").textContent = known ? host : "Сайт не выбран";
    $("siteNote").textContent = known
      ? "Настройки действуют на домен " +
        (state.domain || host) +
        (state.siteOverride ? " · есть исключение" : "")
      : "Откройте сайт и нажмите значок блокировщика в панели браузера.";
    $("countSite").textContent = state.counters.total;
    $("countSession").textContent = state.session.total;
    $("countLifetime").textContent = state.lifetime.total;
    $("countSiteLabel").textContent = plural(
      state.counters.total,
      "запрос на этом сайте",
      "запроса на этом сайте",
      "запросов на этом сайте",
    );
    breakdown(state.counters);
    fillPanel($("sitePanel"), "site", state.site);
    fillPanel($("globalPanel"), "global", state.global);
    $("sitePanel").classList.toggle("is-locked", !known);
    $("sitePanel")
      .querySelectorAll("button.switch")
      .forEach((b) => {
        if (!known) b.disabled = true;
      });
    $("resetSite").hidden = !known || !state.siteOverride;
    renderLists(state.lists);
    renderSites(state.sites);
  }

  async function call(payload) {
    if (busy) return null;
    busy = true;
    try {
      state = await R.json(Object.assign({ url: siteUrl }, payload));
      render();
      return state;
    } catch (e) {
      status(e.message, true);
      return null;
    } finally {
      busy = false;
    }
  }

  async function apply(scope, key, value) {
    if (scope === "site" && !siteUrl) {
      status("Сначала откройте сайт: исключение привязывается к домену.", true);
      return;
    }
    const done = await call({ cmd: "shieldsSet", key, value, scope });
    if (done)
      status(
        (scope === "site" ? "Для сайта: " : "По умолчанию: ") +
          (value ? "включено" : "выключено") +
          ". Обновите страницу, чтобы увидеть результат.",
      );
  }

  async function reset(cmd, url) {
    const done = await call(url ? { cmd, url } : { cmd });
    if (done) status("Готово.");
  }

  $("resetSite").onclick = () => reset("shieldsResetSite");
  $("resetCounters").onclick = () => reset("shieldsResetCounters");
  $("reloadLists").onclick = async () => {
    const done = await call({ cmd: "shieldsReloadLists" });
    if (done) status("Списки перечитаны.");
  };

  call({ cmd: "shieldsState" }).then((ok) => {
    if (!ok) status("Откройте эту страницу в браузере ROOTED.", true);
  });
  setInterval(() => {
    if (!busy && !document.hidden) call({ cmd: "shieldsState" });
  }, 5000);
})();
