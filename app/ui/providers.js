(() => {
  "use strict";
  const tr = (key, fallback, params) => window.RootedI18n?.t(key, params) ??
    (params ? fallback.replace(/\{(\w+)\}/g, (_, name) => params[name]) : fallback);
  // Keep the current inputs and expanded model cards intact on a live language change.
  const modelLabels = [];
  function modelText(node, label, property = "textContent") {
    if (typeof label === "function") {
      const update = () => { node[property] = label(); };
      modelLabels.push(update);
      update();
    } else node[property] = label;
    return node;
  }
  const $ = (id) => document.getElementById(id),
    M = RootedModels;
  let config = { version: 3, providers: [] },
    selected = null,
    dirty = false,
    saving = false,
    candidates = [];
  const revealed = new Map();
  function rpc(payload) {
    return new Promise((resolve, reject) => {
      if (window.__ROOTED_AI_TEST__) {
        Promise.resolve(window.__ROOTED_AI_TEST__(payload)).then(
          resolve,
          reject,
        );
        return;
      }
      if (!window.cefQuery) {
        reject(Error(tr("providers.native", "Настройки сохраняются внутри ROOTED.")));
        return;
      }
      cefQuery({
        request: JSON.stringify(payload),
        onSuccess: (s) => {
          try {
            resolve(JSON.parse(s || "{}"));
          } catch {
            reject(Error(tr("providers.invalidReply", "Некорректный ответ")));
          }
        },
        onFailure: (c, m) => reject(Error(m)),
      });
    });
  }
  function status(text) {
    $("providerStatus").textContent = text;
    $("catalogStatus").textContent = text;
  }
  function changed() {
    dirty = true;
    $("globalSave").hidden = false;
    $("dirtyState").textContent = tr("providers.dirty", "Есть несохранённые изменения");
    $("providerStatus").textContent = "";
  }
  const current = () => config.providers.find((p) => p.id === selected);
  function normalize(c) {
    return {
      ...c,
      version: 3,
      providers: (c.providers || []).map((p, i) => ({
        ...p,
        id: p.id || "legacy-" + i,
        enabled: p.enabled !== false,
        auth: p.auth || (p.kind === "anthropic" ? "x-api-key" : "bearer"),
        modelOptions: p.modelOptions || {},
        models: (p.models || []).filter((m) => typeof m === "string"),
      })),
    };
  }
  function button(text, fn, cls = "") {
    const b = document.createElement("button");
    b.type = "button";
    modelText(b, text);
    b.className = cls;
    b.onclick = fn;
    return b;
  }
  function list() {
    const nav = $("providerList");
    nav.replaceChildren();
    $("providerCount").textContent = config.providers.length;
    for (const p of config.providers) {
      const b = button(
        "",
        () => {
          selected = p.id;
          render();
        },
        "provider-link",
      );
      b.setAttribute("aria-current", String(p.id === selected));
      const icon = document.createElement("span");
      icon.className = "provider-icon";
      icon.textContent = "◇";
      const label = document.createElement("span");
      label.className = "provider-label";
      label.textContent = p.name || tr("providers.new", "Новое подключение");
      const dot = document.createElement("span");
      dot.className = "provider-dot" + (p.enabled ? " on" : "");
      b.append(icon, label, dot);
      nav.append(b);
    }
  }
  function tokenState(p) {
    $("tokenState").textContent =
      p.token === ""
        ? tr("providers.key.remove", "Ключ будет удалён")
        : p.token
          ? tr("providers.key.new", "Новый ключ · сохранится в защищённом хранилище Windows")
          : p.hasToken
            ? tr("providers.key.saved", "Ключ сохранён · нажмите глаз, чтобы посмотреть")
            : tr("providers.key.missing", "Сохранённого ключа нет");
    $("clearToken").hidden = !p.hasToken && !p.token;
  }
  function hideKey() {
    const p = current();
    $("pToken").type = "password";
    $("pToken").value = p?.token || "";
    $("showToken").setAttribute("aria-pressed", "false");
    $("showToken").title = tr("providers.key.show", "Показать API-ключ");
  }
  function renderFallback() {
    const el=$("fallbackChoice");el.replaceChildren(new Option(tr("providers.noFallback", "Не выбрана"), ""));
    for(const p of config.providers.filter(p=>p.enabled!==false))for(const id of p.models||[]) el.append(new Option(p.name+" · "+id,JSON.stringify([p.id,id])));
    el.value=config.fallback?JSON.stringify([config.fallback.providerId,config.fallback.model]):"";
  }
  function relabelFallback() {
    // Preserve native option identity for keyboard focus, unless edits changed the list.
    const options = $("fallbackChoice").options;
    let index = 1;
    for (const p of config.providers) {
      if (p.enabled === false) continue;
      for (const id of p.models || []) {
        const option = options[index++];
        if (option?.value !== JSON.stringify([p.id, id]) || option.textContent !== p.name + " · " + id)
          return renderFallback();
      }
    }
    if (index !== options.length || options[0].value !== "") return renderFallback();
    options[0].textContent = tr("providers.noFallback", "Не выбрана");
  }
  $("fallbackChoice").onchange=()=>{const value=$("fallbackChoice").value;config.fallback=value?{providerId:JSON.parse(value)[0],model:JSON.parse(value)[1]}:null;changed();};
  function render() {
    renderFallback();
    list();
    const p = current();
    $("providerEmpty").hidden = !!p;
    $("providerForm").hidden = !p;
    if (!p) return;
    $("pName").value = p.name || "";
    $("pURL").value = p.baseURL || "";
    $("pKind").value = p.kind || "openai";
    $("pAuth").value = p.auth;
    $("pPath").value = p.endpointPath || "";
    $("pPath").placeholder =
      p.kind === "anthropic"
        ? "/messages"
        : p.kind === "responses"
          ? "/responses"
          : "/chat/completions";
    hideKey();
    $("pEnabled").setAttribute("aria-checked", String(p.enabled));
    $("pEnabled").textContent = p.enabled ? tr("providers.enabled", "Включено") : tr("providers.disabled", "Отключено");
    tokenState(p);
    renderModels();
  }
  function field(label, type, value) {
    const l = document.createElement("label");
    l.className = "field";
    l.append(modelText(document.createTextNode(""), label));
    const input = document.createElement("input");
    input.type = type;
    input.value = value ?? "";
    l.append(input);
    return [l, input];
  }
  function selectField(label, value, options, onchange) {
    const l = document.createElement("label");
    l.className = "field";
    const caption = modelText(document.createTextNode(""), label);
    l.append(caption);
    const input = document.createElement("select");
    // Shared selects refresh first. Sync their names without rebuilding the controls again.
    modelLabels.push(() => {
      l.querySelector('[role="radiogroup"], .rooted-select-trigger')?.setAttribute("aria-label", caption.data);
    });
    for (const [v, text] of options) input.append(modelText(new Option("", v), text));
    input.value = value;
    input.onchange = () => {
      onchange(input.value);
      changed();
    };
    l.append(input);
    return l;
  }
  function renderModels(openIndex = -1) {
    modelLabels.length = 0;
    const p = current(),
      container = $("modelList");
    container.replaceChildren();
    p.models.forEach((id, index) => {
      const meta = M.meta(p, id);
      p.modelOptions[id] = { ...meta };
      const stored = p.modelOptions[id];
      const manual = () => {
        stored._manual = true;
        stored.autoProfile = false;
      };
      const d = document.createElement("details");
      d.className = "model-card";
      d.open = index === openIndex;
      const summary = document.createElement("summary"),
        name = document.createElement("span");
      name.className = "model-id";
      modelText(name, id || (() => tr("providers.model.new", "Новая модель")));
      const caps = document.createElement("span");
      caps.className = "cap-badge";
      caps.textContent =
        (meta.vision ? "Vision · " : "") +
        Math.round(meta.context / 1000) +
        "K";
      summary.append(name, caps);
      const body = document.createElement("div");
      body.className = "model-edit";
      const source = document.createElement("p");
      source.className = "meta-source";
      source.textContent =
        meta.source + (meta.warning ? " · " + meta.warning : "");
      body.append(source);
      const [idLabel, idInput] = field("Model ID", "text", id);
      idInput.required = true;
      idInput.maxLength = 160;
      let original = id;
      idInput.onchange = () => {
        const next = idInput.value.trim();
        if (!next || p.models.some((m, i) => i !== index && m === next)) {
          status(tr("providers.model.unique", "Model ID должен быть непустым и уникальным"));
          idInput.value = original;
          return;
        }
        delete p.modelOptions[original];
        p.models[index] = next;
        p.modelOptions[next] = { ...M.meta(p, next) };
        original = next;
        changed();
        renderModels(index);
      };
      body.append(idLabel);
      const pair = document.createElement("div");
      pair.className = "fields-pair";
      for (const [key, label, fallback, min, max] of [
        ["context", () => tr("providers.model.context", "Размер контекста, токенов · context"), 262144, 1024, 10000000],
        ["maxOutput", () => tr("providers.model.maximum", "Максимум модели, токенов"), 128000, 1, 2000000],
      ]) {
        const [l, input] = field(label, "number", stored[key] || fallback);
        input.min = min;
        input.max = max;
        input.required = true;
        input.oninput = () => {
          manual();
          stored[key] = Number(input.value);
          changed();
        };
        pair.append(l);
      }
      body.append(pair);
      const [limitLabel, limit] = field(
        () => tr("providers.model.output", "Желаемый выход · Auto = до 128 000"),
        "number",
        stored.outputOverride || "",
      );
      modelText(limit, () => tr("providers.model.auto", "Auto · с учётом лимита модели"), "placeholder");
      limit.min = 1;
      limit.max = 2000000;
      limit.oninput = () => {
        if (limit.value) stored.outputOverride = Number(limit.value);
        else delete stored.outputOverride;
        changed();
      };
      body.append(limitLabel);
      const toggles = document.createElement("div");
      toggles.className = "model-toggle-row";
      for (const [key, text] of [
        ["vision", "Vision"],
        ["tools", "Tools"],
        ["reasoning", "Reasoning"],
        ["stream", "Streaming"],
      ]) {
        const label = document.createElement("label"),
          box = document.createElement("input");
        box.type = "checkbox";
        box.checked = !!stored[key];
        box.onchange = () => {
          manual();
          stored[key] = box.checked;
          changed();
        };
        label.append(box, document.createTextNode(text));
        toggles.append(label);
      }
      body.append(toggles);
      body.append(
        selectField(
          () => tr("providers.model.limitField", "Поле лимита ответа · Chat Completions"),
          stored.maxTokenField || "max_tokens",
          [
            ["max_tokens", "max_tokens"],
            ["max_completion_tokens", "max_completion_tokens"],
          ],
          (v) => {
            manual();
            stored.maxTokenField = v;
          },
        ),
      );
      body.append(
        selectField(
          () => tr("providers.model.reasoning", "API мышления"),
          stored.reasoningMode || "none",
          [
            ["none", () => tr("providers.model.default", "Provider default · без параметра")],
            ["effort", "reasoning_effort · OpenAI / Gemini"],
            ["toggle", () => tr("providers.model.toggle", "Способ включения мышления · thinking.type · GLM / совместимый")],
            ["deepseek", "thinking + reasoning_effort · DeepSeek V4"],
            ["adaptive", "Adaptive + effort · Anthropic"],
            ["budget", () => tr("providers.model.anthropic", "Бюджет мышления · thinking budget · older Anthropic")],
            ["zai-forced", "GLM 5.3 · enabled + effort"],
            ["openrouter", "OpenRouter · reasoning.effort"],
          ],
          (v) => {
            manual();
            stored.reasoningMode = v;
          },
        ),
      );
      const [levelsLabel, levels] = field(
        () => tr("providers.model.efforts", "Доступные уровни усилия · Effort через запятую"),
        "text",
        (stored.efforts || []).join(", "),
      );
      levels.placeholder = "low, medium, high";
      levels.oninput = () => {
        manual();
        stored.efforts = [
          ...new Set(
            levels.value
              .split(",")
              .map((v) => v.trim())
              .filter(Boolean),
          ),
        ];
        changed();
      };
      body.append(levelsLabel);
      const [budgetLabel, budget] = field(
        () => tr("providers.model.budget", "Бюджет мышления · thinking budget API"),
        "number",
        stored.thinkingBudget || 10000,
      );
      budget.min = 1024;
      budget.max = 1000000;
      budget.oninput = () => {
        manual();
        stored.thinkingBudget = Number(budget.value);
        changed();
      };
      body.append(budgetLabel);
      body.append(
        button(
          () => tr("providers.model.reset", "Сбросить к данным каталога"),
          () => {
            const m = M.lookup(p, id);
            if (!m) {
              status(
                tr("providers.model.noMatch", "В каталоге нет точного соответствия. Параметры сохранены."),
              );
              return;
            }
            p.modelOptions[id] = { ...m, autoProfile: true, _manual: false };
            changed();
            renderModels(index);
          },
          "add-model",
        ),
        button(
          () => tr("providers.model.delete", "Удалить модель"),
          () => {
            delete p.modelOptions[p.models[index]];
            p.models.splice(index, 1);
            changed();
            renderModels();
          },
          "remove-model",
        ),
      );
      d.append(summary, body);
      container.append(d);
    });
  }
  function addProvider(preset = {}) {
    if (config.providers.length >= 64) {
      status(tr("providers.limit", "Максимум 64 подключения"));
      return;
    }
    const p = {
      id: crypto.randomUUID(),
      name: tr("providers.new", "Новое подключение"),
      baseURL: "",
      kind: "openai",
      auth: "bearer",
      enabled: true,
      models: [],
      modelOptions: {},
      ...preset,
    };
    config.providers.push(p);
    selected = p.id;
    changed();
    render();
    $("pName").focus();
  }
  $("addProvider").onclick = () => addProvider();
  for (const [i, p] of M.presets.entries())
    $("providerPreset").append(new Option(p.name, String(i)));
  $("providerPreset").onchange = () => {
    if ($("providerPreset").value !== "") {
      addProvider(M.presets[Number($("providerPreset").value)]);
      $("providerPreset").value = "";
    }
  };
  for (const [id, key] of [
    ["pName", "name"],
    ["pURL", "baseURL"],
    ["pKind", "kind"],
    ["pAuth", "auth"],
    ["pPath", "endpointPath"],
  ])
    $(id).addEventListener("input", () => {
      const p = current();
      if (!p) return;
      p[key] = $(id).value.trim();
      if (id === "pName") list();
      if (id === "pURL") {
        delete p.catalogProvider;
        hideKey();
      }
      if (id === "pKind") {
        p.auth = p.kind === "anthropic" ? "x-api-key" : "bearer";
        $("pAuth").value = p.auth;
        $("pPath").placeholder =
          p.kind === "anthropic"
            ? "/messages"
            : p.kind === "responses"
              ? "/responses"
              : "/chat/completions";
      }
      changed();
    });
  $("pToken").oninput = () => {
    const p = current();
    if ($("pToken").value) p.token = $("pToken").value.trim();
    else delete p.token;
    revealed.delete(p.id);
    tokenState(p);
    changed();
  };
  $("showToken").onclick = async () => {
    const p = current();
    if ($("pToken").type === "text") {
      hideKey();
      return;
    }
    try {
      let value = p.token;
      if (value === undefined && p.hasToken) {
        value = revealed.get(p.id);
        if (value === undefined) {
          const r = await rpc({ cmd: "aiTokenReveal", providerId: p.id });
          value = r.token || "";
          revealed.set(p.id, value);
        }
      }
      if (current()?.id !== p.id) return;
      $("pToken").value = value || "";
      $("pToken").type = "text";
      $("showToken").setAttribute("aria-pressed", "true");
      $("showToken").title = tr("providers.key.hide", "Скрыть API-ключ");
    } catch (e) {
      status(e.message);
    }
  };
  window.addEventListener("blur", () => {
    if (current()) hideKey();
    revealed.clear();
  });
  $("clearToken").onclick = () => {
    current().token = "";
    revealed.delete(selected);
    hideKey();
    tokenState(current());
    changed();
  };
  $("pEnabled").onclick = () => {
    current().enabled = !current().enabled;
    changed();
    render();
  };
  $("addModel").onclick = () => {
    const p = current();
    let id = "new-model";
    while (p.models.includes(id)) id += "-1";
    p.models.push(id);
    p.modelOptions[id] = M.meta(p, id);
    changed();
    renderModels(p.models.length - 1);
  };
  $("deleteProvider").onclick = () => $("deleteDialog").showModal();
  $("cancelDelete").onclick = () => $("deleteDialog").close();
  $("confirmDelete").onclick = () => {
    config.providers = config.providers.filter((p) => p.id !== selected);
    revealed.delete(selected);
    selected = config.providers[0]?.id || null;
    $("deleteDialog").close();
    changed();
    render();
  };
  function catalogRows() {
    const list = $("catalogList"),
      q = $("catalogSearch").value.toLowerCase();
    list.replaceChildren();
    const filtered = candidates.filter((x) =>
      `${x.id} ${x.name} ${x.provider}`.toLowerCase().includes(q),
    );
    for (const m of filtered.slice(0, 250)) {
      const l = document.createElement("label");
      l.className = "catalog-row";
      const box = document.createElement("input");
      box.type = "checkbox";
      box.checked = !!m.selected;
      box.onchange = () => (m.selected = box.checked);
      const text = document.createElement("span");
      text.textContent = m.id;
      const small = document.createElement("small");
      small.textContent =
        (m.provider || "") +
        " · " +
        Math.round(m.context / 1000) +
        "K · " +
        (m.source || "Unknown");
      text.append(small);
      l.append(box, text);
      list.append(l);
    }
    $("catalogCount").textContent =
      tr("providers.catalog.count", "{count} моделей", {count: filtered.length}) +
      (filtered.length > 250 ? tr("providers.catalog.limited", " · показаны первые 250, уточните поиск") : "");
  }
  function showCatalog(items) {
    candidates = items.map((m) => ({ ...m, selected: false }));
    $("catalogSearch").value = "";
    catalogRows();
    $("catalogDialog").showModal();
  }
  $("openCatalog").onclick = () => showCatalog(M.entries);
  $("catalogSearch").oninput = catalogRows;
  $("catalogClose").onclick = () => $("catalogDialog").close();
  $("refreshCatalog").onclick = async () => {
    const b = $("refreshCatalog");
    b.disabled = true;
    try {
      status(tr("providers.catalog.loading", "Загружаем каталог моделей…"));
      const raw = await rpc({ cmd: "aiCatalogFetch" });
      const items = M.fromModelsDev(raw);
      M.merge(items);
      showOrRefresh();
      status(
        tr("providers.catalog.ready", "Каталог обновлён. Выберите модели для импорта. Streaming/effort, не указанные источником, настраиваются вручную."),
      );
    } catch (e) {
      status(e.message);
    } finally {
      b.disabled = false;
    }
  };
  function showOrRefresh() {
    candidates = M.entries.map((m) => ({ ...m, selected: false }));
    catalogRows();
    if (!$("catalogDialog").open) $("catalogDialog").showModal();
  }
  $("fetchModels").onclick = async () => {
    if (dirty) {
      status(
        tr("providers.catalog.saveFirst", "Сначала сохраните провайдера — /models использует сохранённый URL и ключ."),
      );
      return;
    }
    const p = current(),
      b = $("fetchModels");
    b.disabled = true;
    try {
      const raw = await rpc({ cmd: "aiModelsList", providerId: p.id });
      if (current()?.id !== p.id) return;
      const rows = raw.data || raw.models;
      if (!Array.isArray(rows)) throw Error(tr("providers.catalog.format", "Каталог ответил в неожиданном формате. Попробуйте обновить позже"));
      const items = rows
        .slice(0, 4096)
        .map((m) => {
          const id = typeof m === "string" ? m : m.id || m.name;
          const x = {
            ...M.meta(p, id),
            id,
            provider: M.providerKey(p),
            source: "Provider /models · capabilities unverified",
          };
          if (M.lookup(p, id)) x.source = M.lookup(p, id).source;
          if (m.context_length) x.context = m.context_length;
          if (m.top_provider?.max_completion_tokens)
            x.maxOutput = m.top_provider.max_completion_tokens;
          if (m.architecture?.input_modalities)
            x.vision = m.architecture.input_modalities.includes("image");
          if (m.supported_parameters)
            x.tools = m.supported_parameters.includes("tools");
          return x;
        })
        .filter((m) => m.id && m.id.length <= 160);
      showCatalog(items);
      status(
        raw.has_more
          ? tr("providers.catalog.page", "Показана первая страница /models; остальные ID можно добавить вручную.")
          : tr("providers.catalog.available", "Модели доступны для импорта. /models не всегда сообщает возможности."),
      );
    } catch (e) {
      status(e.message);
    } finally {
      b.disabled = false;
    }
  };
  $("catalogImport").onclick = () => {
    const p = current();
    let n = 0;
    for (const m of candidates.filter((m) => m.selected)) {
      if (p.models.length >= 4096) break;
      if (!p.models.includes(m.id)) {
        p.models.push(m.id);
        const { selected, ...meta } = m;
        p.modelOptions[m.id] = meta;
        n++;
      }
    }
    if (n) changed();
    $("catalogDialog").close();
    renderModels();
    status(
      tr("providers.catalog.imported", "Добавлено моделей: {count}. Custom ID и ручные параметры доступны.", {count:n}),
    );
  };
  async function save(e) {
    e?.preventDefault();
    if (saving) return;
    for (const p of config.providers) {
      let u;
      try {
        u = new URL(p.baseURL);
      } catch {
        status(tr("providers.validation.url", "Укажите Base URL для {name}", {name:p.name}));
        return;
      }
      if (
        u.username ||
        u.password ||
        u.search ||
        u.hash ||
        !["https:", "http:"].includes(u.protocol) ||
        (u.protocol === "http:" &&
          !["localhost", "127.0.0.1", "[::1]"].includes(u.hostname))
      ) {
        status(
          tr("providers.validation.external", "Внешний API должен использовать HTTPS, без query и учётных данных в URL."),
        );
        return;
      }
      if (
        new Set(p.models).size !== p.models.length ||
        p.models.some((m) => !m)
      ) {
        status(tr("providers.validation.ids", "Model ID должны быть непустыми и уникальными"));
        return;
      }
      for (const id of p.models) {
        const m = p.modelOptions[id] || M.meta(p, id);
        if (
          !Number.isFinite(m.context) ||
          m.context < 8192 ||
          m.context > 10000000 ||
          !Number.isFinite(m.maxOutput) ||
          m.maxOutput < 1 ||
          m.maxOutput > 2000000
        ) {
          status(tr("providers.validation.limits", "Проверьте контекст (8 192–10M) и выход (1–2M)."));
          return;
        }
        if (
          m.outputOverride !== undefined &&
          (!Number.isFinite(m.outputOverride) ||
            m.outputOverride < 1 ||
            m.outputOverride > 2000000)
        ) {
          status(tr("providers.validation.output", "Желаемый выход: 1–2 000 000."));
          return;
        }
        if (m.efforts?.some((v) => !/^[-a-z0-9_]{1,24}$/.test(v))) {
          status(tr("providers.validation.effort", "Effort: используйте английские API-значения через запятую."));
          return;
        }
      }
    }
    saving = true;
    document.querySelector(".providers-layout").inert = true;
    $("globalSave").disabled = true;
    try {
      const next = structuredClone(config);
      for (const p of next.providers) {
        p.baseURL = p.baseURL.replace(/\/+$/, "");
        delete p.hasToken;
      }
      await rpc({ cmd: "aiConfigSave", config: next });
      config = normalize(await rpc({ cmd: "aiConfigGet" }));
      dirty = false;
      revealed.clear();
      $("globalSave").hidden = true;
      $("dirtyState").textContent = tr("providers.saved", "Все изменения сохранены");
      render();
      status(
        tr("providers.savedHint", "Сохранено без перезапуска. Начатый ответ завершается; следующий шаг после смены настроек потребует продолжения."),
      );
    } catch (e) {
      status(e.message);
    } finally {
      saving = false;
      document.querySelector(".providers-layout").inert = false;
      $("globalSave").disabled = false;
    }
  }
  $("providerForm").onsubmit = save;
  $("globalSave").onclick = save;
  addEventListener("rooted-locale", () => {
    const p = current();
    relabelFallback();
    list();
    if (p) {
      $("pEnabled").textContent = p.enabled ? tr("providers.enabled", "Включено") : tr("providers.disabled", "Отключено");
      tokenState(p);
      $("showToken").title = $("showToken").getAttribute("aria-pressed") === "true"
        ? tr("providers.key.hide", "Скрыть API-ключ") : tr("providers.key.show", "Показать API-ключ");
      for (const update of modelLabels) update();
    }
    if (dirty) $("dirtyState").textContent = tr("providers.dirty", "Есть несохранённые изменения");
    if ($("catalogDialog").open) catalogRows();
  });
  rpc({ cmd: "aiConfigGet" })
    .then((c) => {
      config = normalize(c);
      selected = config.providers[0]?.id || null;
      render();
    })
    .catch((e) => {
      $("providerEmpty").hidden = false;
      $("providerEmpty").textContent = e.message;
    });
})();
