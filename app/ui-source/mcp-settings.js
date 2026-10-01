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
  function render() {
    $("#mcpNode").hidden = state.node !== false;
    const list = $("#mcpList");
    list.replaceChildren();
    if (!state.servers?.length) list.append(el("p", "mcp-empty", "Серверы не подключены. Добавьте готовый пресет или свой сервер — либо попросите ИИ, он сам предложит подключение."));
    for (const s of state.servers || []) {
      const row = el("div", "mcp-row");
      const info = el("div", "mcp-row-info");
      const title = el("strong", "", s.name || s.id);
      const [label, cls] = s.enabled ? (STATUS[s.status] || STATUS.idle) : ["Выключен", ""];
      const chip = el("span", "p6-chip " + cls, label);
      info.append(title, chip, el("small", "", (s.transport === "http" ? s.url : [s.command, ...(s.args || [])].join(" ")) + " · подтверждение: " + ({ all: "всех действий", none: "не спрашивать", writes: "изменяющих действий" }[s.confirm] || "изменяющих действий")));
      const actions = el("div", "mcp-row-actions");
      const toggle = el("button", "switch", ""); toggle.type = "button"; toggle.setAttribute("role", "switch"); toggle.setAttribute("aria-checked", String(!!s.enabled)); toggle.setAttribute("aria-label", "Включить " + (s.name || s.id)); toggle.append(el("span", "switch-track"));
      toggle.onclick = async () => { try { state = await call("mcpEnable", { id: s.id, enabled: !s.enabled }); render(); } catch (e) { say(e.message, true); } };
      const test = el("button", "quiet-button", "Проверить"); test.type = "button";
      test.onclick = async () => { say("Проверяю " + (s.name || s.id) + "… первый запуск может скачивать пакет."); try { const r = await call("mcpTest", { id: s.id }, 130000); say(r.ok ? (s.name || s.id) + ": " + (r.tools || []).length + " инструментов — " + (r.tools || []).slice(0, 12).map((t) => t.name).join(", ") : "Ошибка: " + r.error, !r.ok); refresh(); } catch (e) { say(e.message, true); } };
      const edit = el("button", "quiet-button", "Изменить"); edit.type = "button"; edit.onclick = () => openForm(s);
      const del = el("button", "quiet-button danger", "Удалить"); del.type = "button";
      del.onclick = async () => { if (!(await RootedUI.confirm({ title: "Удалить MCP-сервер?", text: "«" + (s.name || s.id) + "» и его сохранённые ключи будут удалены.", accept: "Удалить" }))) return; try { state = await call("mcpRemove", { id: s.id }); render(); say("Удалено."); } catch (e) { say(e.message, true); } };
      actions.append(test, edit, del, toggle);
      row.append(info, actions);
      list.append(row);
    }
    const presets = $("#mcpPresets");
    presets.replaceChildren();
    for (const p of state.presets || []) {
      const used = (state.servers || []).some((s) => s.preset === p.id);
      const b = el("button", "mcp-preset", ""); b.type = "button";
      b.append(el("strong", "", p.name), el("small", "", used ? "Уже добавлен — изменить" : p.description || ""));
      b.onclick = () => openForm((state.servers || []).find((s) => s.preset === p.id) || { preset: p.id });
      presets.append(b);
    }
  }

  // ---- form: preset fields or a custom stdio/http server.
  const form = $("#mcpForm");
  let editing = null;
  function kvRow(kind, name = "", value = "", secret = false, saved = false) {
    const row = el("div", "mcp-kv");
    row.innerHTML = '<input class="p6-field" data-k="name" spellcheck="false" placeholder="' + (kind === "env" ? "ИМЯ_ПЕРЕМЕННОЙ" : "Header-Name") + '"><input class="p6-field" data-k="value" spellcheck="false" autocomplete="off"><label class="mcp-secret"><input type="checkbox" data-k="secret"> секрет</label><button type="button" class="quiet-button" aria-label="Удалить строку">×</button>';
    const [n, v, sec] = row.querySelectorAll("input");
    n.value = name; v.value = secret ? "" : value; sec.checked = secret;
    v.type = secret ? "password" : "text"; v.placeholder = saved ? "сохранено — оставьте пустым" : "значение";
    v.dataset.saved = saved ? "1" : "";
    sec.onchange = () => { v.type = sec.checked ? "password" : "text"; };
    row.querySelector("button").onclick = () => row.remove();
    $("#mcp-" + kind).append(row);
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
  function collectKv(kind) {
    const out = {};
    for (const row of $("#mcp-" + kind).children) {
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
