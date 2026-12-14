/* v6.6 — drill-down: ask about a fragment of the assistant reply or about one tool call.
   Owns no transport and no chat state: it only reports a plain-text fragment upward. */
(function (root) {
  "use strict";
  const MAX = 4000;
  const cut = (v, n = MAX) => {
    const s = String(v ?? "");
    return s.length > n ? s.slice(0, n) + "\n… фрагмент сокращён" : s;
  };
  const squeeze = (s) => String(s || "").replace(/\s+/g, " ").trim();
  // Same redaction contract as the JSON diagnostics: never echo pixels or secrets.
  const redact = (key, value) =>
    /^(image|dataUrl)$/i.test(key)
      ? "[изображение]"
      : /^(password|token|authorization|api[_-]?key|secret|cookie)$/i.test(key)
        ? "[скрыто]"
        : value;
  function json(value, limit) {
    if (value === undefined || value === null) return "";
    if (typeof value === "string") return cut(value, limit);
    try {
      return cut(JSON.stringify(value, redact, 2) || "", limit);
    } catch {
      return "[неотображаемые данные]";
    }
  }
  // A tool call is quoted as text, not as a re-runnable instruction.
  function describeToolCall(name, title, records) {
    const list = Array.isArray(records) ? records : [records];
    const parts = [
      "ВЫЗОВ ИНСТРУМЕНТА: " + name + (title && title !== name ? " · " + title : ""),
    ];
    list.slice(0, 4).forEach((m, i) => {
      if (!m) return;
      if (list.length > 1) parts.push("— запись " + (i + 1) + " из " + list.length);
      parts.push(
        "Статус: " +
          (m.pending ? "выполняется" : m.error ? "ошибка" : "успешно") +
          (Number.isFinite(m.durationMs) ? " · " + Math.round(m.durationMs) + " мс" : ""),
      );
      const args = json(m.args, 1200);
      if (args) parts.push("Аргументы:\n" + args);
      const data = m.pending ? "" : json(m.data, 2400);
      if (data) parts.push("Результат:\n" + data);
      if (m.image) parts.push("Результат содержит изображение (пиксели не пересылаются повторно).");
    });
    if (list.length > 4) parts.push("… ещё записей: " + (list.length - 4));
    return {
      kind: "toolCall",
      tool: name,
      label: "Вызов · " + (title || name),
      text: cut(parts.filter(Boolean).join("\n")),
    };
  }
  function within(node, container) {
    const el = node?.nodeType === 1 ? node : node?.parentElement;
    return !!el && container.contains(el);
  }
  function origin(range, container) {
    let el = range.commonAncestorContainer;
    el = el.nodeType === 1 ? el : el.parentElement;
    if (!el || !container.contains(el)) return null;
    const toolRow = el.closest(".tool-row");
    if (toolRow) {
      const title = squeeze(toolRow.querySelector(".tool-title")?.textContent) || "инструмент";
      return { kind: "toolFragment", label: "Фрагмент вызова · " + title, tool: title };
    }
    const message = el.closest(".message");
    if (message?.classList.contains("assistant"))
      return { kind: "replyFragment", label: "Фрагмент ответа ИИ" };
    if (message?.classList.contains("user"))
      return { kind: "userFragment", label: "Фрагмент вашего сообщения" };
    if (el.closest(".model-thinking"))
      return { kind: "thinkingFragment", label: "Фрагмент thinking" };
    if (el.closest(".context-details"))
      return { kind: "contextFragment", label: "Фрагмент контекста страницы" };
    return { kind: "chatFragment", label: "Фрагмент диалога" };
  }
  function install(options) {
    const container = options.container;
    const onAsk = options.onAsk || (() => {});
    const onCopy = options.onCopy || (() => {});
    if (!container || container.dataset.drilldown === "on") return null;
    container.dataset.drilldown = "on";

    const bar = document.createElement("div");
    bar.className = "drill-bar";
    bar.setAttribute("role", "toolbar");
    bar.setAttribute("aria-label", "Действия с выделенным фрагментом");
    bar.hidden = true;
    const ask = document.createElement("button");
    ask.type = "button";
    ask.className = "drill-primary";
    ask.textContent = "↳ Уточнить";
    ask.title = "Добавить фрагмент цитатой к следующему сообщению";
    const copy = document.createElement("button");
    copy.type = "button";
    copy.textContent = "Копировать";
    const close = document.createElement("button");
    close.type = "button";
    close.className = "drill-close";
    close.textContent = "×";
    close.setAttribute("aria-label", "Скрыть панель фрагмента");
    bar.append(ask, copy, close);
    document.body.append(bar);

    let current = null;
    function hide() {
      if (bar.hidden) return;
      bar.hidden = true;
      current = null;
    }
    function place(rect) {
      bar.hidden = false;
      bar.style.visibility = "hidden";
      const box = bar.getBoundingClientRect();
      const margin = 8;
      let left = rect.left + rect.width / 2 - box.width / 2;
      left = Math.max(margin, Math.min(left, innerWidth - box.width - margin));
      let top = rect.top - box.height - margin;
      if (top < margin) top = Math.min(rect.bottom + margin, innerHeight - box.height - margin);
      bar.style.left = Math.round(left) + "px";
      bar.style.top = Math.round(Math.max(margin, top)) + "px";
      bar.style.visibility = "";
    }
    function evaluate() {
      const selection = getSelection();
      if (!selection || selection.isCollapsed || !selection.rangeCount) return hide();
      const range = selection.getRangeAt(0);
      if (!within(selection.anchorNode, container) || !within(selection.focusNode, container))
        return hide();
      const text = squeeze(selection.toString());
      if (text.length < 2) return hide();
      const source = origin(range, container);
      if (!source) return hide();
      const rect = range.getBoundingClientRect();
      if (!rect.width && !rect.height) return hide();
      current = { ...source, text: cut(selection.toString().trim()) };
      place(rect);
    }
    let frame = 0;
    const schedule = () => {
      cancelAnimationFrame(frame);
      frame = requestAnimationFrame(evaluate);
    };
    document.addEventListener("selectionchange", schedule);
    container.addEventListener("scroll", () => (bar.hidden ? null : schedule()), { passive: true });
    addEventListener("resize", () => (bar.hidden ? null : schedule()));
    addEventListener(
      "pointerdown",
      (e) => {
        if (!bar.hidden && !bar.contains(e.target)) hide();
      },
      true,
    );
    addEventListener("keydown", (e) => {
      if (e.key === "Escape" && !bar.hidden) {
        hide();
        return;
      }
      // Keyboard path: no pointer needed to reach the action.
      if (e.key?.toLowerCase() === "q" && (e.ctrlKey || e.metaKey) && e.shiftKey) {
        evaluate();
        if (current) {
          e.preventDefault();
          ask.click();
        }
      }
    });
    ask.onclick = () => {
      if (!current) return;
      const payload = current;
      hide();
      getSelection()?.removeAllRanges();
      onAsk(payload);
    };
    copy.onclick = async () => {
      if (!current) return;
      const text = current.text;
      try {
        await navigator.clipboard.writeText(text);
        copy.textContent = "Скопировано";
      } catch {
        copy.textContent = "Скопируйте вручную";
      }
      setTimeout(() => {
        copy.textContent = "Копировать";
        hide();
      }, 900);
      onCopy(text);
    };
    close.onclick = hide;

    // Tool cards report themselves; the view owns their records.
    container.addEventListener("rooted-ask-tool", (e) => {
      const d = e.detail || {};
      onAsk(describeToolCall(d.name || "tool", d.title, d.records));
    });
    return { hide, evaluate };
  }
  root.RootedDrillDown = { install, describeToolCall };
})(globalThis);
