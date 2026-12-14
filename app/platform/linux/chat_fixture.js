// rooted-chat-fixture-v1
// A diagnostic loopback, never a provider. The only submitted content is
// the current message. This document has no general browser controller.
(() => {
  "use strict";
  const id = name => document.getElementById(name);
  const prompt = id("prompt"), send = id("send"), stop = id("stop");
  const close = id("closeAI"), form = id("composer"), log = id("messages");
  const root = document.documentElement;
  const dark = matchMedia("(prefers-color-scheme: dark)");
  let live = false, disposed = false, ru = false, theme = "dark", sequence = 0;
  let active = 0;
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
    id("aiOrb").dataset.state = active ? "thinking" : "idle";
    id("welcome").hidden = !!log.childElementCount;
    form.setAttribute("aria-busy", String(!!active));
  }
  function message(user, text) {
    const row = document.createElement("article");
    row.className = user ? "message user" : "message assistant";
    const title = document.createElement("header");
    title.textContent = user ? tr("You", "Вы") : tr("Local echo", "Локальное эхо");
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
  function submit(event) {
    event.preventDefault();
    if (!event.isTrusted || !ready() || active || !document.hasFocus()) return;
    const text = prompt.value;
    if (!acceptable(text) || sequence >= 2147483647) return;
    const ticket = ++sequence;
    active = ticket;
    prompt.value = "";
    prompt.rows = 1;
    status("");
    message(true, text);
    render();
    prompt.focus();
    const fail = () => {
      if (!ready() || active !== ticket) return;
      active = 0;
      status(tr("No demo reply. Send again to retry.", "Нет тестового ответа. Повторите отправку."));
      render();
    };
    request({cmd:"chatSubmit", id:ticket, text}, result => {
      if (!ready() || active !== ticket) return;
      if (!acceptable(result)) { fail(); return; }
      active = 0;
      message(false, result);
      render();
    }, fail);
  }
  function cancel() {
    if (!ready() || !active) return;
    const ticket = active;
    active = 0; // invalidate before the native reply can race an acknowledgement
    status(tr("Stopped", "Остановлено"));
    render();
    prompt.focus();
    request({cmd:"chatStop", id:ticket}, () => {}, () => {});
  }
  function dispose() {
    disposed = true;
    active = 0;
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
    if (disposed || detail?.type !== "chatAppearance" ||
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
    id("fixtureLabel").textContent = tr("Demo", "Демо");
    id("aiGreeting").textContent = tr("Try the chat layout", "Проверка чата");
    id("fixtureDescription").textContent = tr(
      "No AI is connected. The local demo repeats what you send. Closing this panel clears the conversation.",
      "ИИ не подключён. Локальная проверка повторит отправленный текст. При закрытии панели переписка исчезнет.");
    id("activityText").textContent = tr("Echoing…", "Повторяю…");
    id("fixtureHint").textContent = tr("Local echo · No AI", "Локальное эхо · без ИИ");
    prompt.placeholder = tr("Write a test message…", "Тестовое сообщение…");
    render();
    if (focus && ready()) prompt.focus();
  });
  render();
})();
