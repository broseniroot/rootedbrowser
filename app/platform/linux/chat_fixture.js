// rooted-chat-fixture-v1
// rooted-manual-review-v1
// No provider code or credentials here. The current text can reach a local
// echo OR a native review. This document can never approve a transmission.
(() => {
  "use strict";
  const id = name => document.getElementById(name);
  const prompt = id("prompt"), send = id("send"), stop = id("stop");
  const close = id("closeAI"), form = id("composer"), log = id("messages");
  const root = document.documentElement;
  const manual = document.body?.dataset.rootedManual === "1";
  const dark = matchMedia("(prefers-color-scheme: dark)");
  let live = false, disposed = false, ru = false, theme = "dark", sequence = 0;
  let active = 0, review = null;
  const tr = (en, russian) => ru ? russian : en;
  const themeChanged = () => {
    root.dataset.theme = theme === "system" ? (dark.matches ? "dark" : "light") : theme;
  };
  dark.addEventListener("change", themeChanged);
  function ready() {
    return live && !disposed && typeof window.cefQuery === "function";
  }
  function acceptable(text) {
    return typeof text === "string" && text.length > 0 && text.length <= 16000 &&
      !!text.trim() && !/[\u0000-\u0008\u000b-\u001f\u007f]/u.test(text);
  }
  function render() {
    const available = ready();
    prompt.disabled = close.disabled = !available;
    send.disabled = !available || !!active || !acceptable(prompt.value);
    stop.disabled = !available || !active;
    id("activity").hidden = !active;
    prompt.readOnly = review !== null;
    if (manual) {
      id("activityText").textContent = review !== null ? tr("Review…", "Проверка…")
        : tr("Waiting for OpenAI…", "Жду ответ OpenAI…");
    }
    id("aiOrb").dataset.state = active ? "thinking" : "idle";
    id("welcome").hidden = !!log.childElementCount;
    form.setAttribute("aria-busy", String(!!active));
  }
  function message(user, text) {
    const row = document.createElement("article");
    row.className = user ? "message user" : "message assistant";
    const title = document.createElement("header");
    title.textContent = user ? tr("You", "Вы") : manual ? "OpenAI" : tr("Local echo", "Локальное эхо");
    const reply = document.createElement("div");
    reply.className = "reply";
    reply.dir = "auto";
    reply.textContent = text;
    row.append(title, reply);
    log.append(row);
    // Bound the transient transcript; no text is read back from the log.
    while (log.childElementCount > 24) log.firstElementChild.remove();
    row.scrollIntoView({block:"end"});
  }
  function status(text) { id("fixtureStatus").textContent = text; }
  function request(payload, onSuccess, onFailure) {
    try {
      window.cefQuery({request:JSON.stringify(payload), persistent:false, onSuccess, onFailure});
    } catch { onFailure(); }
  }
  function sent() {
    // A queued prompt stays editable on cancellation. Display it as sent
    // only after the host starts its one request (or returns a result).
    if (review === null) return;
    message(true, review);
    if (prompt.value === review) {
      prompt.value = "";
      prompt.rows = 1;
    }
    review = null;
    render();
  }
  function failure(code) {
    if (!manual) return tr("No demo reply. Send again to retry.", "Нет тестового ответа. Повторите отправку.");
    switch (code) {
      case 409: return tr("Canceled before sending.", "Отменено до отправки.");
      case 413: return tr("Review unavailable. Enlarge the window.", "Окно проверки не открылось. Увеличьте окно.");
      case 401: return tr("OpenAI rejected the key.", "OpenAI отклонил ключ.");
      case 429: return tr("OpenAI usage limit reached.", "Достигнут лимит OpenAI.");
      case 400: return tr("OpenAI rejected this request. Check the model ID.", "OpenAI отклонил запрос. Проверьте ID модели.");
      case 504: return tr("Timed out. No automatic retry.", "Время ожидания истекло. Автоповтора нет.");
      case 502: return tr("No complete text reply.", "Полный текстовый ответ не получен.");
      default: return tr("Request unavailable. No automatic retry.", "Запрос недоступен. Автоповтора нет.");
    }
  }
  function submit(event) {
    event.preventDefault();
    if (!event.isTrusted || !ready() || active || !document.hasFocus()) return;
    const text = prompt.value;
    if (!acceptable(text) || sequence >= 2147483647) return;
    const ticket = ++sequence;
    active = ticket;
    status("");
    if (manual) review = text;
    else {
      prompt.value = "";
      prompt.rows = 1;
      message(true, text);
    }
    render();
    prompt.focus();
    const fail = code => {
      if (!ready() || active !== ticket) return;
      if (manual && [401,429,400,504,502].includes(code)) sent();
      active = 0;
      review = null;
      status(failure(code));
      render();
    };
    request({cmd:"chatSubmit", id:ticket, text}, result => {
      if (!ready() || active !== ticket) return;
      if (!acceptable(result)) { fail(502); return; }
      sent();
      active = 0;
      message(false, result);
      render();
    }, fail);
  }
  function cancel() {
    if (!ready() || !active) return;
    const ticket = active;
    active = 0; // invalidate before the native reply can race an acknowledgement
    review = null;
    status(manual ? tr("Stopped waiting. A sent request cannot be recalled.",
                       "Ожидание остановлено. Отправленный запрос нельзя отозвать.")
                  : tr("Stopped", "Остановлено"));
    render();
    prompt.focus();
    request({cmd:"chatStop", id:ticket}, () => {}, () => {});
  }
  function dispose() {
    disposed = true;
    active = 0;
    review = null;
    prompt.value = "";
    log.replaceChildren();
    status("");
    render();
  }
  function dismiss() {
    if (!ready()) return;
    dispose();
    request({cmd:"chatClose"}, () => {}, () => {});
  }
  addEventListener("pagehide", dispose);
  addEventListener("dragover", e => e.preventDefault());
  addEventListener("drop", e => e.preventDefault());
  addEventListener("keydown", e => {
    if (!e.isTrusted || e.isComposing || e.keyCode === 229 || e.altKey || e.ctrlKey ||
        e.metaKey || e.shiftKey || !ready()) return;
    if (e.key === "Escape") {
      e.preventDefault();
      if (!e.repeat) { if (active) cancel(); else dismiss(); }
    } else if (e.key === "Enter" && e.target === prompt) {
      e.preventDefault();
      if (!e.repeat) submit(e);
    }
  });
  // Never infer a human action from a programmatic form submission.
  form.addEventListener("submit", event => event.preventDefault());
  send.addEventListener("click", submit);
  stop.addEventListener("click", e => { if (e.isTrusted) cancel(); });
  close.addEventListener("click", e => { if (e.isTrusted) dismiss(); });
  prompt.addEventListener("input", () => {
    prompt.rows = Math.min(4, prompt.value.split("\n", 5).length);
    render();
  });
  addEventListener("rooted-native", ({detail}) => {
    if (disposed) return;
    if (manual && detail?.type === "chatSending") {
      if (ready() && active && detail.id === active) sent();
      return;
    }
    if (detail?.type !== "chatAppearance" || (detail.manual === true) !== manual ||
        !["en-US","ru-RU"].includes(detail.locale) ||
        !["dark","light","system"].includes(detail.theme) ||
        !["mint","ice","sand","lilac"].includes(detail.accent)) return;
    const focus = !live;
    live = true;
    ru = detail.locale === "ru-RU";
    root.lang = ru ? "ru" : "en";
    theme = detail.theme;
    themeChanged();
    root.dataset.accent = detail.accent;
    for (const node of document.querySelectorAll("[data-en][data-ru]")) {
      const label = ru ? node.dataset.ru : node.dataset.en;
      if (node.tagName === "LABEL") node.textContent = label;
      else {
        node.setAttribute("aria-label", label);
        if (node.tagName === "BUTTON") node.title = label;
      }
    }
    if (manual) {
      id("fixtureLabel").textContent = "OpenAI";
      id("aiGreeting").textContent = tr("Ask OpenAI", "Спросить OpenAI");
      id("fixtureDescription").textContent = tr(
        "Enter opens a review. Only this message goes to OpenAI, never the page or past messages. Enter the model ID and API key in the separate dialog. API charges may apply.",
        "Enter откроет проверку. В OpenAI уйдёт только это сообщение, без страницы и переписки. ID модели и ключ API указываются в отдельном окне. Запрос может быть платным.");
      id("fixtureHint").textContent = tr("Enter · Review first", "Enter · Проверить");
      prompt.placeholder = tr("Message, not your API key…", "Сообщение, не ключ API…");
      send.title = tr("Review before sending", "Проверить перед отправкой");
      send.setAttribute("aria-label", send.title);
    } else {
      id("fixtureLabel").textContent = tr("Demo", "Демо");
      id("aiGreeting").textContent = tr("Try the chat layout", "Проверка чата");
      id("fixtureDescription").textContent = tr(
        "No AI is connected. The local demo repeats what you send. Closing this panel clears the conversation.",
        "ИИ не подключён. Локальная проверка повторит отправленный текст. При закрытии панели переписка исчезнет.");
      id("activityText").textContent = tr("Echoing…", "Повторяю…");
      id("fixtureHint").textContent = tr("Local echo · No AI", "Локальное эхо · без ИИ");
      prompt.placeholder = tr("Write a test message…", "Тестовое сообщение…");
    }
    render();
    if (focus && ready()) prompt.focus();
  });
  render();
})();
