// rooted://settings#mcp — MCP servers (native: mcp.cc). Secrets never come
// back to the page: the list contains only "secretsSet" names; empty secret
// inputs on edit mean "keep the stored value".
(() => {
  const root = document.getElementById("mcpSettings");
  if (!root || !window.RootedUI) return;
  const KEEP = "__rooted_keep__";
  const $ = (s, el = root) => el.querySelector(s);
  const el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text != null) e.textContent = text; return e; };
  const call = (cmd, extra = {}, timeout) => RootedUI.json({ cmd, ...extra }, {}, { timeout: timeout || 6500 });
  let state = { servers: [], presets: [], node: true };
  const status = $("#mcpStatus");
  function say(text, error) { status.hidden = !text; status.textContent = text || ""; status.classList.toggle("error", !!error); }
  const STATUS = { connected: ["Подключён", "on"], starting: ["Запускается", ""], stopped: ["Остановлен", "error"], idle: ["Не запущен", ""] };

  async function refresh() {
    try { state = await call("mcpList"); render(); }
    catch (e) { say(e.message, true); }
  }
  // 8.9.9.9 (BUGS-8.9.9.8 C3): список перерисовывается целиком после каждого
  // переключателя — раньше высота схлопывалась и страницу бросало к верху
  // раздела, а фокус терялся. Теперь новые узлы строятся отдельно и ставятся
  // одной операцией, прокрутка всех предков и фокус (data-focus-key) сохраняются.
  function scrollers(node) {
    const out = [];
    for (let n = node && node.parentElement; n; n = n.parentElement) if (n.scrollTop) out.push([n, n.scrollTop]);
    const doc = document.scrollingElement;
    if (doc) out.push([doc, doc.scrollTop]);
    return out;
  }
  function render() {
    const saved = scrollers(root);
    const focusKey = document.activeElement?.closest?.("[data-focus-key]")?.dataset.focusKey || "";
    renderLists();
    for (const [n, top] of saved) if (n.scrollTop !== top) n.scrollTop = top;
    if (focusKey) [...root.querySelectorAll("[data-focus-key]")].find((n) => n.dataset.focusKey === focusKey)?.focus({ preventScroll: true });
  }
  function renderLists() {
    $("#mcpNode").hidden = state.node !== false;
    const list = $("#mcpList");
    const items = document.createDocumentFragment();
    if (!state.servers?.length) items.append(el("p", "mcp-empty", "Серверы не подключены. Добавьте готовый пресет или свой сервер — либо попросите ИИ, он сам предложит подключение."));
    for (const s of state.servers || []) {
      const row = el("div", "mcp-row");
      const info = el("div", "mcp-row-info");
      const title = el("strong", "", s.name || s.id);
      const [label, cls] = s.enabled ? (STATUS[s.status] || STATUS.idle) : ["Выключен", ""];
      const chip = el("span", "p6-chip " + cls, label);
      info.append(title, chip, el("small", "", (s.transport === "http" ? s.url : [s.command, ...(s.args || [])].join(" ")) + " · подтверждение: " + ({ all: "всех действий", none: "не спрашивать", writes: "изменяющих действий" }[s.confirm] || "изменяющих действий")));
      const actions = el("div", "mcp-row-actions");
      const toggle = el("button", "switch", ""); toggle.type = "button"; toggle.setAttribute("role", "switch"); toggle.setAttribute("aria-checked", String(!!s.enabled)); toggle.setAttribute("aria-label", "Включить " + (s.name || s.id)); toggle.dataset.focusKey = "enable:" + s.id; toggle.append(el("span", "switch-track"));
      toggle.onclick = async () => { try { state = await call("mcpEnable", { id: s.id, enabled: !s.enabled }); render(); } catch (e) { say(e.message, true); } };
      const test = el("button", "quiet-button", "Проверить"); test.type = "button";
      test.onclick = async () => { say("Проверяю " + (s.name || s.id) + "… первый запуск может скачивать пакет."); try { const r = await call("mcpTest", { id: s.id }, 130000); say(r.ok ? (s.name || s.id) + ": " + (r.tools || []).length + " инструментов — " + (r.tools || []).slice(0, 12).map((t) => t.name).join(", ") : "Ошибка: " + r.error, !r.ok); refresh(); } catch (e) { say(e.message, true); } };
      const edit = el("button", "quiet-button", "Изменить"); edit.type = "button"; edit.onclick = () => openForm(s);
      const del = el("button", "quiet-button danger", "Удалить"); del.type = "button";
      del.onclick = async () => { if (!(await RootedUI.confirm({ title: "Удалить MCP-сервер?", text: "«" + (s.name || s.id) + "» и его сохранённые ключи будут удалены.", accept: "Удалить" }))) return; try { state = await call("mcpRemove", { id: s.id }); render(); say("Удалено."); } catch (e) { say(e.message, true); } };
      actions.append(test, edit, del, toggle);
      row.append(info, actions, accountsBlock(s));
      items.append(row);
    }
    list.replaceChildren(items);
    const presets = $("#mcpPresets");
    const presetItems = document.createDocumentFragment();
    for (const p of state.presets || []) {
      const used = (state.servers || []).some((s) => s.preset === p.id);
      const b = el("button", "mcp-preset", ""); b.type = "button";
      b.append(el("strong", "", p.name), el("small", "", used ? "Уже добавлен — изменить" : p.description || ""));
      b.onclick = () => openForm((state.servers || []).find((s) => s.preset === p.id) || { preset: p.id });
      presetItems.append(b);
    }
    presets.replaceChildren(presetItems);
  }

  // ---- multi-account: any server may hold several accounts; one is active
  // for the AI. Optionally the AI may switch accounts itself (mcpAccountUse).
  const openAccount = new Map();
  function accountsOf(s) {
    return [{ id: "main", label: s.accountLabel || "Основной", values: s.values || {}, secretsSet: s.secretsSet || [], primary: true }, ...(s.accounts || [])];
  }
  function accountsBlock(s) {
    const box = el("div", "mcp-accounts"); box.dataset.server = s.id;
    const head = el("div", "mcp-accounts-head");
    head.append(el("span", "mcp-accounts-title", "Аккаунты"), el("small", "", "Активный аккаунт использует ИИ"));
    const chips = el("div", "mcp-account-chips");
    const active = (s.accounts || []).some((a) => a.id === s.activeAccount) ? s.activeAccount : "main";
    for (const a of accountsOf(s)) {
      const chip = el("div", "mcp-account" + (a.id === active ? " active" : ""));
      const pick = el("button", "mcp-account-pick", ""); pick.type = "button";
      pick.setAttribute("aria-pressed", String(a.id === active)); pick.dataset.focusKey = "pick:" + s.id + ":" + a.id;
      pick.title = a.id === active ? "Сейчас используется ИИ" : "Сделать активным для ИИ";
      const who = a.values && Object.values(a.values).find((v) => v && String(v).length < 80);
      pick.append(el("span", "mcp-account-dot"), el("span", "mcp-account-label", a.label), ...(who ? [el("small", "", who)] : []));
      pick.onclick = async () => { if (a.id === active) return; try { await call("mcpAccountUse", { id: s.id, account: a.id }); await refresh(); say("«" + (s.name || s.id) + "»: активный аккаунт — " + a.label + "."); } catch (e) { say(e.message, true); } };
      const edit = el("button", "mcp-account-act", "✎"); edit.type = "button"; edit.title = a.primary ? "Переименовать / изменить основной" : "Изменить аккаунт"; edit.setAttribute("aria-label", edit.title);
      edit.onclick = () => accountForm(s, a, box);
      chip.append(pick);
      if (loginPreset(s)) {
        const qr = el("button", "mcp-account-act", "QR"); qr.type = "button"; qr.title = "Войти по QR-коду"; qr.setAttribute("aria-label", "Войти по QR-коду: " + a.label);
        qr.onclick = () => loginPanel(s, a.id, a.label, box);
        chip.append(qr);
      }
      chip.append(edit);
      if (!a.primary) {
        const del = el("button", "mcp-account-act danger", "×"); del.type = "button"; del.title = "Удалить аккаунт"; del.setAttribute("aria-label", "Удалить аккаунт " + a.label);
        del.onclick = async () => { if (!(await RootedUI.confirm({ title: "Удалить аккаунт?", text: "«" + a.label + "» и его ключи будут удалены из ROOTED.", accept: "Удалить" }))) return; try { state = await call("mcpAccountRemove", { id: s.id, account: a.id }); render(); say("Аккаунт удалён."); } catch (e) { say(e.message, true); } };
        chip.append(del);
      }
      chips.append(chip);
    }
    const add = el("button", "mcp-account-add", "+ Аккаунт"); add.type = "button"; add.onclick = () => accountForm(s, null, box);
    chips.append(add);
    const opt = el("label", "mcp-account-option");
    const sw = el("button", "switch", ""); sw.type = "button"; sw.setAttribute("role", "switch"); sw.setAttribute("aria-checked", String(!!s.aiSwitch)); sw.append(el("span", "switch-track"));
    sw.setAttribute("aria-label", "ИИ может переключать аккаунты " + (s.name || s.id)); sw.dataset.focusKey = "aiswitch:" + s.id;
    sw.onclick = async () => { try { state = await call("mcpServerOptions", { id: s.id, aiSwitch: !s.aiSwitch }); render(); } catch (e) { say(e.message, true); } };
    opt.append(el("span", "", "ИИ может сам переключать аккаунты этого сервера, если это нужно для задачи"), sw);
    box.append(head, chips, opt);
    if (openAccount.has(s.id)) queueMicrotask(() => accountForm(s, openAccount.get(s.id), box));
    return box;
  }
  // ---- QR sign-in right in settings (Telegram): the preset's login tool is
  // run for the chosen account (native mcpLogin switches the server to it),
  // then its status tool is polled until the session is authorised.
  const loginPreset = (s) => { const p = (state.presets || []).find((x) => x.id === s.preset); return p?.login ? p : null; };
  const LOGIN_OK = /^Connected as|^Logged in|authori[sz]ed/i;
  function loginPanel(s, accountId, accountLabel, box) {
    box.querySelector(".mcp-login")?.remove();
    const preset = loginPreset(s);
    if (!preset) return;
    let alive = true, timer = 0;
    const card = el("div", "mcp-login");
    const head = el("div", "mcp-login-head");
    head.append(el("strong", "", "Вход в " + (preset.name || s.name || s.id)), el("span", "mcp-login-tag", accountLabel || "Аккаунт"));
    const body = el("div", "mcp-login-body");
    const frame = el("div", "mcp-qr"); const img = document.createElement("img"); img.alt = "QR-код для входа"; frame.append(el("span", "mcp-qr-wait", "Готовлю QR-код…"));
    const side = el("div", "mcp-login-side");
    const steps = el("ol", "mcp-login-steps");
    for (const step of ["Откройте Telegram на телефоне", "Настройки → Устройства → Подключить устройство", "Наведите камеру на код"]) steps.append(el("li", "", step));
    const stat = el("p", "mcp-login-status", "Запускаю сервер… первый запуск может скачивать пакет.");
    const row = el("div", "mcp-row-actions");
    const again = el("button", "quiet-button", "Обновить код"); again.type = "button";
    const close = el("button", "quiet-button", "Закрыть"); close.type = "button";
    row.append(again, close); side.append(steps, stat, row); body.append(frame, side); card.append(head, body);
    const stop = () => { alive = false; clearTimeout(timer); };
    close.onclick = () => { stop(); card.remove(); };
    const textOf = (r) => (Array.isArray(r?.content) ? r.content : []).filter((p) => p?.type === "text").map((p) => String(p.text || "")).join("\n");
    const hint = (t) => /SESSION_PASSWORD_NEEDED|2FA|password/i.test(t) ? " На аккаунте включён облачный пароль: укажите его в настройках аккаунта (✎) и нажмите «Обновить код»." : "";
    const done = (t) => { stop(); frame.replaceChildren(el("span", "mcp-qr-ok", "✓")); stat.className = "mcp-login-status ok"; stat.textContent = (t.split("\n")[0] || "Вход выполнен") + " — аккаунт готов."; again.hidden = true; refresh(); };
    async function poll() {
      if (!alive || !card.isConnected) return stop();
      try {
        const r = await call("mcpLogin", { id: s.id, account: accountId, op: "status" }, 60000);
        const t = textOf(r);
        if (LOGIN_OK.test(t.trim())) return done(t);
        if (hint(t)) { stat.className = "mcp-login-status error"; stat.textContent = "Ожидаю…" + hint(t); }
      } catch {}
      if (alive) timer = setTimeout(poll, 2500);
    }
    async function start() {
      clearTimeout(timer); again.disabled = true; alive = true;
      stat.className = "mcp-login-status"; stat.textContent = "Получаю QR-код…";
      try {
        const r = await call("mcpLogin", { id: s.id, account: accountId }, 190000);
        const t = textOf(r);
        const part = (r?.content || []).find((p) => p?.type === "image" && p.data);
        if (part) { img.src = "data:" + (part.mimeType || "image/png") + ";base64," + part.data; frame.replaceChildren(img); stat.textContent = "Жду сканирования…"; timer = setTimeout(poll, 2500); }
        else if (LOGIN_OK.test(t.trim()) || /already/i.test(t)) done(t);
        else { stat.className = "mcp-login-status error"; stat.textContent = (t || "Сервер не вернул QR-код.") + hint(t); }
      } catch (e) { stat.className = "mcp-login-status error"; stat.textContent = e.message + hint(e.message); }
      again.disabled = false;
    }
    again.onclick = start;
    box.append(card);
    card.scrollIntoView({ block: "nearest", behavior: "smooth" });
    start();
  }
  function accountForm(s, account, box) {
    box.querySelector(".mcp-account-form")?.remove();
    openAccount.set(s.id, account);
    const preset = (state.presets || []).find((p) => p.id === s.preset);
    const primary = account?.primary;
    const f = el("form", "mcp-account-form");
    f.append(el("h4", "", account ? (primary ? "Основной аккаунт" : "Аккаунт: " + account.label) : "Новый аккаунт · " + (s.name || s.id)));
    const name = el("label", "mcp-form-field"); name.append(el("span", "", "Название *"));
    const nameInput = el("input", "p6-field"); nameInput.value = account?.label || ""; nameInput.placeholder = "Например: Рабочий"; nameInput.maxLength = 120; nameInput.required = true;
    name.append(nameInput); f.append(name);
    const fieldsBox = el("div", "mcp-account-fields");
    let envBox = null, headersBox = null;
    if (primary) f.append(el("p", "mcp-account-hint", "Ключи основного аккаунта меняются кнопкой «Изменить» у сервера; здесь — только название."));
    else if (preset) {
      // Shared app-level fields (Telegram api_id/api_hash, Steam Web API key…)
      // are inherited from the primary account; an extra account only adds its
      // own login data. They stay overridable under «Свои ключи приложения».
      const primaryHas = (field) => field.secret ? (s.secretsSet || []).includes(field.key) : !!s.values?.[field.key];
      const own = (field) => field.secret ? (account?.secretsSet || []).includes(field.key) : !!account?.values?.[field.key];
      const inherited = (preset.fields || []).filter((field) => field.shared && primaryHas(field));
      let sharedBox = null;
      if (inherited.length) {
        sharedBox = el("details", "mcp-account-shared");
        sharedBox.open = inherited.some(own);
        sharedBox.append(el("summary", "", "Свои ключи приложения (необязательно): " + inherited.map((field) => field.label).join(", ")));
        fieldsBox.append(el("p", "mcp-account-hint", inherited.map((field) => field.label).join(" и ") + " берутся из основного аккаунта — вводить их заново не нужно."));
      }
      if (preset.accountHint) fieldsBox.append(el("p", "mcp-account-hint", preset.accountHint));
      for (const field of preset.fields || []) {
        const shared = inherited.includes(field);
        const label = el("label", "mcp-form-field"); label.append(el("span", "", field.label + (field.required && !shared ? " *" : "")));
        const input = el("input", "p6-field"); input.type = field.secret ? "password" : "text"; input.autocomplete = "off"; input.spellcheck = false;
        const saved = field.secret && (account?.secretsSet || []).includes(field.key);
        input.placeholder = saved ? "сохранено — оставьте пустым" : field.placeholder || "";
        if (!field.secret && account?.values?.[field.key]) input.value = account.values[field.key];
        if (shared && !saved && !input.value) input.placeholder = "как у основного аккаунта";
        input.dataset.key = field.key; input.dataset.secret = field.secret ? "1" : ""; input.dataset.saved = saved ? "1" : "";
        label.append(input); (shared ? sharedBox : fieldsBox).append(label);
      }
      if (sharedBox) fieldsBox.append(sharedBox);
      if (preset.browserCookies?.length) fieldsBox.append(el("p", "mcp-account-hint", "Вход на сайте (cookies браузера) общий для всех аккаунтов этого сервера."));
      f.append(fieldsBox);
    } else {
      for (const kind of ["env", "headers"]) {
        const head = el("div", "mcp-kv-head"); head.append(el("span", "", kind === "env" ? "Переменные окружения" : "HTTP-заголовки"));
        const addRow = el("button", "quiet-button", "+ строка"); addRow.type = "button"; head.append(addRow);
        const rows = el("div", "mcp-kv-list");
        addRow.onclick = () => kvRow(kind, "", "", false, false, rows);
        const prefix = kind === "env" ? "env:" : "header:";
        for (const [k, v] of Object.entries(account?.[kind] || {})) kvRow(kind, k, v, false, false, rows);
        for (const k of account?.secretsSet || []) if (k.startsWith(prefix)) kvRow(kind, k.slice(prefix.length), "", true, true, rows);
        if (!rows.children.length && kind === "env") kvRow(kind, "", "", true, false, rows);
        if (kind === "env") envBox = rows; else headersBox = rows;
        f.append(head, rows);
      }
    }
    const act = el("label", "mcp-consent-row"); const activate = el("input"); activate.type = "checkbox"; activate.checked = !account; act.append(activate, el("span", "", "Сделать активным для ИИ после сохранения"));
    if (!primary) f.append(act);
    const buttons = el("div", "mcp-row-actions");
    const cancel = el("button", "quiet-button", "Отмена"); cancel.type = "button"; cancel.onclick = () => { openAccount.delete(s.id); f.remove(); };
    const save = el("button", "button", "Сохранить аккаунт"); save.type = "submit";
    buttons.append(cancel, save); f.append(buttons);
    f.onsubmit = async (e) => {
      e.preventDefault();
      const payload = { id: account?.id || "", label: nameInput.value.trim() };
      if (!primary && preset) { payload.values = {}; for (const input of fieldsBox.querySelectorAll("input")) payload.values[input.dataset.key] = input.dataset.secret && !input.value && input.dataset.saved ? KEEP : input.value.trim(); }
      else if (!primary) { payload.env = collectKv("env", envBox); payload.headers = collectKv("headers", headersBox); }
      try {
        const before = new Set((s.accounts || []).map((a) => a.id));
        state = await call("mcpAccountSave", { id: s.id, account: payload, activate: !primary && activate.checked });
        for (const input of f.querySelectorAll('input[type="password"]')) input.value = "";
        openAccount.delete(s.id); render(); say("Аккаунт сохранён.");
        // New/edited account of a QR-login preset: sign in right here.
        const fresh = (state.servers || []).find((x) => x.id === s.id);
        const savedId = account?.id || (fresh?.accounts || []).find((a) => !before.has(a.id))?.id;
        if (!primary && savedId && fresh && loginPreset(fresh)) {
          const holder = [...document.querySelectorAll("#mcpList .mcp-accounts")].find((b) => b.dataset.server === s.id);
          if (holder) loginPanel(fresh, savedId, payload.label, holder);
        }
      } catch (err) { say(err.message, true); }
    };
    box.append(f);
    nameInput.focus();
  }

  // ---- form: preset fields or a custom stdio/http server.
  const form = $("#mcpForm");
  let editing = null;
  function kvRow(kind, name = "", value = "", secret = false, saved = false, box = null) {
    const row = el("div", "mcp-kv");
    row.innerHTML = '<input class="p6-field" data-k="name" spellcheck="false" placeholder="' + (kind === "env" ? "ИМЯ_ПЕРЕМЕННОЙ" : "Header-Name") + '"><input class="p6-field" data-k="value" spellcheck="false" autocomplete="off"><label class="mcp-secret"><input type="checkbox" data-k="secret"> секрет</label><button type="button" class="quiet-button" aria-label="Удалить строку">×</button>';
    const [n, v, sec] = row.querySelectorAll("input");
    n.value = name; v.value = secret ? "" : value; sec.checked = secret;
    v.type = secret ? "password" : "text"; v.placeholder = saved ? "сохранено — оставьте пустым" : "значение";
    v.dataset.saved = saved ? "1" : "";
    sec.onchange = () => { v.type = sec.checked ? "password" : "text"; };
    row.querySelector("button").onclick = () => row.remove();
    (box || $("#mcp-" + kind)).append(row);
  }
  function openForm(server) {
    editing = server || {};
    const preset = (state.presets || []).find((p) => p.id === editing.preset);
    form.hidden = false; form.reset();
    $("#mcpFormTitle").textContent = editing.id ? "Изменить: " + (editing.name || editing.id) : preset ? "Подключить: " + preset.name : "Свой MCP-сервер";
    $("#mcpPresetBox").hidden = !preset; $("#mcpCustomBox").hidden = !!preset;
    const fields = $("#mcpPresetFields"); fields.replaceChildren();
    if (preset) {
      $("#mcpPresetInfo").replaceChildren(el("p", "", preset.description || ""), ...(preset.setup ? [el("p", "mcp-setup", preset.setup)] : []), ...(preset.requires === "node" && state.node === false ? [el("p", "mcp-warn", "Нужен Node.js (nodejs.org) — установите и перезапустите браузер.")] : []));
      for (const f of preset.fields || []) {
        const label = el("label", "mcp-form-field"); label.append(el("span", "", f.label + (f.required ? " *" : "")));
        const input = el("input", "p6-field"); input.type = f.secret ? "password" : "text"; input.autocomplete = "off"; input.spellcheck = false;
        const saved = f.secret && (editing.secretsSet || []).includes(f.key);
        input.placeholder = saved ? "сохранено — оставьте пустым" : f.placeholder || "";
        if (!f.secret && editing.values?.[f.key]) input.value = editing.values[f.key];
        input.dataset.key = f.key; input.dataset.secret = f.secret ? "1" : ""; input.dataset.saved = saved ? "1" : "";
        label.append(input); fields.append(label);
      }
    } else {
      $("#mcpName").value = editing.name || "";
      form.elements.transport.value = editing.transport === "http" ? "http" : "stdio";
      $("#mcpCommand").value = editing.command || "";
      $("#mcpArgs").value = (editing.args || []).join("\n");
      $("#mcpUrl").value = editing.url || "";
      for (const kind of ["env", "headers"]) {
        $("#mcp-" + kind).replaceChildren();
        const prefix = kind === "env" ? "env:" : "header:";
        for (const [k, v] of Object.entries(editing[kind] || {})) kvRow(kind, k, v);
        for (const k of editing.secretsSet || []) if (k.startsWith(prefix)) kvRow(kind, k.slice(prefix.length), "", true, true);
      }
      syncTransport();
    }
    form.elements.confirm.value = editing.confirm || "writes";
    $("#mcpConsent").checked = false;
    $("#mcpConsentText").textContent = "Разрешаю ROOTED запускать этот MCP-сервер" + (preset?.permissions?.length ? ": " + preset.permissions.join("; ") : " (команда выполняется с правами вашего пользователя Windows)") + ".";
    form.scrollIntoView({ block: "nearest", behavior: "smooth" });
    (form.querySelector("#mcpPresetFields input") || $("#mcpName")).focus?.();
  }
  function syncTransport() {
    const http = form.elements.transport.value === "http";
    $("#mcpStdioBox").hidden = http; $("#mcpHttpBox").hidden = !http;
  }
  form.addEventListener("change", (e) => { if (e.target.name === "transport") syncTransport(); });
  $("#mcpAddEnv").onclick = () => kvRow("env");
  $("#mcpAddHeader").onclick = () => kvRow("headers");
  $("#mcpCancel").onclick = () => { form.hidden = true; editing = null; };
  $("#mcpAddCustom").onclick = () => openForm(null);
  function collectKv(kind, box = null) {
    const out = {};
    for (const row of (box || $("#mcp-" + kind)).children) {
      const [n, v, sec] = row.querySelectorAll("input");
      const name = n.value.trim(); if (!name) continue;
      out[name] = { value: sec.checked && !v.value && v.dataset.saved ? KEEP : v.value, secret: sec.checked };
    }
    return out;
  }
  form.onsubmit = async (e) => {
    e.preventDefault();
    const consent = $("#mcpConsent").checked;
    const preset = (state.presets || []).find((p) => p.id === editing?.preset);
    const server = { id: editing?.id || "", confirm: form.elements.confirm.value };
    if (preset) {
      server.preset = preset.id; server.values = {};
      for (const input of $("#mcpPresetFields").querySelectorAll("input")) server.values[input.dataset.key] = input.dataset.secret && !input.value && input.dataset.saved ? KEEP : input.value.trim();
    } else {
      Object.assign(server, { name: $("#mcpName").value.trim(), transport: form.elements.transport.value, command: $("#mcpCommand").value.trim(), args: $("#mcpArgs").value.split(/\r?\n/).map((a) => a.trim()).filter(Boolean), url: $("#mcpUrl").value.trim(), env: collectKv("env"), headers: collectKv("headers") });
    }
    say("Сохраняю…");
    try {
      const saved = await call("mcpSave", { server, consent });
      for (const input of form.querySelectorAll('input[type="password"]')) input.value = "";
      state = saved; form.hidden = true; editing = null; render();
      say("Сохранено. Проверяю подключение…");
      const r = await call("mcpTest", { id: saved.id }, 130000);
      say(r.ok ? "Готово: " + (r.tools || []).length + " инструментов доступно ИИ." : "Сохранено, но не подключилось: " + r.error, !r.ok);
      refresh();
    } catch (err) { say(err.message, true); }
  };
  refresh();
})();
