// ROOTED AI composer helpers (AI-CHAT-STYLES-PLAN §5): quick actions,
// @-mentions and the voice recorder. Pure UI; ai.js owns chat state.
(function (root) {
  "use strict";
  const uiText = (key, fallback, params) => globalThis.RootedI18n?.t("ai." + key, params) ?? fallback;
  const ICON_SEARCH = '<svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.5" aria-hidden="true"><circle cx="10" cy="10" r="6"/><path d="m15 15 5 5"/></svg>';
  // §5.3: the ids match RootedAiQuickActionsValid in storage.h.
  const QUICK = {
    summary: { icon: "≡", title: "Выделить главное", hint: "Короткий пересказ этой страницы", prompt: "Кратко перескажи текущую страницу, выдели главное и укажи ограничения доступного контекста." },
    translate: { icon: "文", title: "Перевести страницу", hint: "Смысловой перевод на русский", prompt: "Переведи основное содержимое текущей страницы на русский язык. Сохрани структуру и термины; ничего не меняй на странице." },
    find: { icon: ICON_SEARCH, title: "Найти на странице", hint: "Детали, ссылки и ответы", prompt: "Изучи текущую страницу и найди полезные ссылки по её основному содержанию. Ничего не отправляй и не меняй." },
    compare: { icon: "⇄", title: "Сравнить вкладки", hint: "Что общего и чем отличаются", prompt: "Сравни открытые вкладки по основному содержанию: что общего, чем отличаются, что выбрать. Ничего не меняй на страницах." },
    look: { icon: "▣", title: "Посмотреть вместе", hint: "Снимок текущей области сайта", prompt: "Проверь текущую страницу визуально со скриншотом и объясни, что на ней видно. Не меняй страницу." },
    explain: { icon: "?", title: "Объяснить простыми словами", hint: "Сложное — понятным языком", prompt: "Объясни содержимое текущей страницы простыми словами, как для новичка. Приведи короткий пример." },
  };
  const DEFAULT_QUICK = ["summary", "translate", "find", "compare"];
  function quickList(ids, skills) {
    const list = Array.isArray(ids) ? ids : DEFAULT_QUICK;
    const out = [];
    for (const id of list) {
      if (id === "skills") {
        for (const s of (skills || []).slice(0, 3)) out.push({ id: "skill:" + s.id, icon: s.icon || "✦", title: s.name || s.id, hint: "Навык /" + s.id, skill: s });
      } else if (QUICK[id]) out.push({ id, ...QUICK[id] });
    }
    return out.slice(0, 6);
  }
  function renderQuick(box, ids, skills, onPick) {
    if (!box) return;
    box.replaceChildren();
    for (const q of quickList(ids, skills)) {
      const b = document.createElement("button");
      b.type = "button"; b.dataset.quick = q.id;
      if (q.prompt) b.dataset.prompt = q.prompt;
      const icon = document.createElement("span"); icon.innerHTML = q.icon.startsWith("<svg") ? q.icon : ""; if (!q.icon.startsWith("<svg")) icon.textContent = q.icon;
      const text = document.createElement("div"); text.textContent = q.skill ? q.title : uiText("quick." + q.id, q.title);
      const small = document.createElement("small"); small.textContent = q.skill
        ? uiText("quick.skill", q.hint, { id: q.skill.id })
        : uiText("hint." + q.id, q.hint); text.append(small);
      const arrow = document.createElement("span"); arrow.textContent = "↗"; arrow.setAttribute("aria-hidden", "true");
      b.append(icon, text, arrow);
      b.onclick = () => onPick(q);
      box.append(b);
    }
    box.hidden = !box.children.length;
  }

  // §5.5 @-mentions: tabs, files and media of this chat, past chats, skills.
  const KIND_LABEL = { tab: "Вкладка", file: "Файл чата", chat: "Диалог", skill: "Навык" };
  class Mentions {
    constructor({ input, menu, source, onPick }) {
      this.input = input; this.menu = menu; this.source = source; this.onPick = onPick;
      this.items = []; this.index = 0; this.token = null; this.serial = 0;
      input.addEventListener("input", () => this.update());
      input.addEventListener("click", () => this.update());
      input.addEventListener("blur", () => setTimeout(() => { if (!menu.contains(document.activeElement)) this.close(); }, 120));
      menu.addEventListener("mousedown", (e) => e.preventDefault());
    }
    get open() { return !this.menu.hidden; }
    tokenAt() {
      const v = this.input.value, at = this.input.selectionStart ?? v.length;
      const m = /(^|\s)@([^\s@]{0,40})$/.exec(v.slice(0, at));
      return m ? { start: at - m[2].length - 1, end: at, query: m[2].toLowerCase() } : null;
    }
    async update() {
      const token = this.tokenAt();
      if (!token) { this.close(); return; }
      this.token = token;
      const serial = ++this.serial;
      let all = [];
      try { all = await this.source(); } catch { all = []; }
      if (serial !== this.serial) return;
      const q = token.query;
      this.items = all.filter((x) => !q || (x.title + " " + (x.detail || "")).toLowerCase().includes(q)).slice(0, 12);
      this.index = 0;
      this.render();
    }
    render() {
      const menu = this.menu;
      menu.replaceChildren();
      if (!this.items.length) {
        const empty = document.createElement("p"); empty.className = "mention-empty";
        empty.textContent = this.token?.query ? uiText("mentions.none", "Ничего не найдено") : uiText("mentions.empty", "Нет вкладок, файлов или диалогов");
        menu.append(empty);
      }
      let group = "";
      this.items.forEach((x, i) => {
        if (x.kind !== group) { group = x.kind; const h = document.createElement("span"); h.className = "mention-group"; h.textContent = KIND_LABEL[x.kind] ? uiText("mention." + x.kind, KIND_LABEL[x.kind]) : x.kind; menu.append(h); }
        const b = document.createElement("button");
        b.type = "button"; b.className = "mention-item"; b.setAttribute("role", "option"); b.id = "mention-" + i;
        b.setAttribute("aria-selected", String(i === this.index)); b.dataset.kind = x.kind;
        const icon = document.createElement("span"); icon.className = "mention-icon"; icon.textContent = x.icon || "@"; icon.setAttribute("aria-hidden", "true");
        const text = document.createElement("span"); text.className = "mention-text";
        const title = document.createElement("strong"); title.textContent = x.title;
        text.append(title);
        if (x.detail) { const d = document.createElement("small"); d.textContent = x.detail; text.append(d); }
        b.append(icon, text);
        b.onclick = () => this.pick(i);
        menu.append(b);
      });
      menu.hidden = false;
      this.input.setAttribute("aria-expanded", "true");
      this.input.setAttribute("aria-activedescendant", this.items.length ? "mention-" + this.index : "");
    }
    move(step) {
      if (!this.items.length) return;
      this.index = (this.index + step + this.items.length) % this.items.length;
      for (const b of this.menu.querySelectorAll(".mention-item")) b.setAttribute("aria-selected", String(b.id === "mention-" + this.index));
      this.menu.querySelector("#mention-" + this.index)?.scrollIntoView({ block: "nearest" });
      this.input.setAttribute("aria-activedescendant", "mention-" + this.index);
    }
    pick(i) {
      const x = this.items[i], t = this.token;
      if (!x || !t) return;
      const v = this.input.value;
      this.input.value = v.slice(0, t.start) + v.slice(t.end).replace(/^\s?/, "");
      try { this.input.setSelectionRange(t.start, t.start); } catch {}
      this.input.dispatchEvent(new Event("input", { bubbles: true }));
      this.close();
      this.input.focus();
      this.onPick(x);
    }
    // Returns true when the key was consumed by the open menu.
    key(e) {
      if (!this.open) return false;
      if (e.key === "ArrowDown") { e.preventDefault(); this.move(1); return true; }
      if (e.key === "ArrowUp") { e.preventDefault(); this.move(-1); return true; }
      if ((e.key === "Enter" || e.key === "Tab") && this.items.length && !e.shiftKey) { e.preventDefault(); this.pick(this.index); return true; }
      if (e.key === "Escape") { e.preventDefault(); e.stopPropagation(); this.close(); return true; }
      return false;
    }
    close() {
      this.serial++; this.token = null;
      if (!this.menu.hidden) { this.menu.hidden = true; this.menu.replaceChildren(); }
      this.input.setAttribute("aria-expanded", "false");
      this.input.removeAttribute("aria-activedescendant");
    }
  }

  // §5.13 voice: MediaRecorder for the bubble, 16 kHz mono WAV for whisper.
  const MAX_SEC = 180;
  function fmt(sec) { sec = Math.max(0, Math.floor(sec)); return Math.floor(sec / 60) + ":" + String(sec % 60).padStart(2, "0"); }
  function base64(bytes) {
    let out = "";
    for (let i = 0; i < bytes.length; i += 0x8000) out += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
    return btoa(out);
  }
  function blobDataUrl(blob) {
    return new Promise((resolve, reject) => { const r = new FileReader(); r.onload = () => resolve(String(r.result)); r.onerror = () => reject(r.error || Error(uiText("voice.read", "Не удалось прочитать запись"))); r.readAsDataURL(blob); });
  }
  function wavBytes(samples, rate) {
    const n = samples.length, buf = new ArrayBuffer(44 + n * 2), v = new DataView(buf);
    const str = (o, s) => { for (let i = 0; i < s.length; i++) v.setUint8(o + i, s.charCodeAt(i)); };
    str(0, "RIFF"); v.setUint32(4, 36 + n * 2, true); str(8, "WAVE"); str(12, "fmt ");
    v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true);
    v.setUint32(24, rate, true); v.setUint32(28, rate * 2, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true);
    str(36, "data"); v.setUint32(40, n * 2, true);
    for (let i = 0; i < n; i++) { const s = Math.max(-1, Math.min(1, samples[i])); v.setInt16(44 + i * 2, s < 0 ? s * 0x8000 : s * 0x7fff, true); }
    return new Uint8Array(buf);
  }
  async function toWav16k(blob) {
    const data = await blob.arrayBuffer();
    const ctx = new (root.AudioContext || root.webkitAudioContext)();
    let decoded;
    try { decoded = await ctx.decodeAudioData(data.slice(0)); } finally { ctx.close?.().catch?.(() => {}); }
    const frames = Math.max(1, Math.ceil(decoded.duration * 16000));
    const off = new OfflineAudioContext(1, frames, 16000);
    const src = off.createBufferSource(); src.buffer = decoded; src.connect(off.destination); src.start();
    const out = await off.startRendering();
    return { wav: base64(wavBytes(out.getChannelData(0), 16000)), duration: decoded.duration };
  }
  class Recorder {
    constructor({ bar, time, wave, state, onStop }) {
      this.bar = bar; this.time = time; this.wave = wave; this.state = state; this.onStop = onStop;
      this.active = false;
    }
    static supported() { return !!(root.navigator?.mediaDevices?.getUserMedia && root.MediaRecorder); }
    refreshLabel() {
      if (this.bar.dataset.state === "recording")
        this.state.textContent = uiText("voice.recording", "Запись…");
      if (this.bar.dataset.state === "processing")
        this.state.textContent = uiText("voice.processing", "Расшифровка на этом компьютере…");
    }
    async start() {
      if (this.active) return;
      if (!Recorder.supported()) throw Error(uiText("voice.unsupported", "Запись звука недоступна в этой сборке"));
      let stream;
      try { stream = await navigator.mediaDevices.getUserMedia({ audio: { channelCount: 1, echoCancellation: true, noiseSuppression: true } }); }
      catch (e) { throw Error(e?.name === "NotAllowedError" ? uiText("voice.permission", "Нет доступа к микрофону. Разрешите его в Windows: Параметры → Конфиденциальность → Микрофон") : e?.name === "NotFoundError" ? uiText("voice.notFound", "Микрофон не найден") : uiText("voice.unavailable", "Микрофон недоступен: ") + (e?.message || e)); }
      const mime = ["audio/webm;codecs=opus", "audio/webm", "audio/ogg;codecs=opus"].find((m) => MediaRecorder.isTypeSupported?.(m)) || "";
      this.stream = stream; this.chunks = []; this.levels = []; this.started = performance.now(); this.active = true; this.cancelled = false;
      this.rec = new MediaRecorder(stream, mime ? { mimeType: mime, audioBitsPerSecond: 32000 } : undefined);
      this.rec.ondataavailable = (e) => { if (e.data?.size) this.chunks.push(e.data); };
      this.done = new Promise((resolve) => { this.rec.onstop = resolve; });
      this.rec.start(250);
      try {
        this.ctx = new AudioContext(); const src = this.ctx.createMediaStreamSource(stream);
        this.analyser = this.ctx.createAnalyser(); this.analyser.fftSize = 512; src.connect(this.analyser);
      } catch { this.analyser = null; }
      this.bar.hidden = false; this.bar.dataset.state = "recording";
      this.refreshLabel();
      this.loop();
    }
    loop() {
      if (!this.active) return;
      const sec = (performance.now() - this.started) / 1000;
      this.time.textContent = fmt(sec);
      if (sec >= MAX_SEC) { this.state.textContent = uiText("voice.limit", "Достигнут предел 3 минуты"); this.finish(); return; }
      const g = this.wave.getContext("2d"), w = this.wave.width, h = this.wave.height;
      let level = 0;
      if (this.analyser) {
        const a = new Uint8Array(this.analyser.fftSize); this.analyser.getByteTimeDomainData(a);
        let sum = 0; for (const x of a) sum += ((x - 128) / 128) ** 2; level = Math.min(1, Math.sqrt(sum / a.length) * 4);
      }
      const now = performance.now();
      if (!this.lastLevel || now - this.lastLevel > 90) { this.levels.push(level); this.lastLevel = now; }
      g.clearRect(0, 0, w, h);
      g.fillStyle = getComputedStyle(this.wave).color || "#888";
      const bars = Math.floor(w / 4), tail = this.levels.slice(-bars);
      tail.forEach((l, i) => { const bh = Math.max(2, l * h); g.fillRect(w - (tail.length - i) * 4, (h - bh) / 2, 2, bh); });
      this.raf = requestAnimationFrame(() => this.loop());
    }
    peaks(count = 40) {
      const l = this.levels; if (!l.length) return [];
      const out = [];
      for (let i = 0; i < count; i++) { const a = Math.floor(i * l.length / count), b = Math.max(a + 1, Math.floor((i + 1) * l.length / count)); out.push(Math.round(Math.max(...l.slice(a, b)) * 100) / 100); }
      const max = Math.max(...out, 0.05); return out.map((x) => Math.round(x / max * 100) / 100);
    }
    teardown() {
      this.active = false; cancelAnimationFrame(this.raf);
      try { this.rec?.state !== "inactive" && this.rec?.stop(); } catch {}
      for (const t of this.stream?.getTracks() || []) t.stop();
      this.ctx?.close?.().catch?.(() => {});
    }
    cancel() {
      if (!this.active) return;
      this.cancelled = true; this.teardown();
      this.bar.hidden = true; delete this.bar.dataset.state;
    }
    async finish() {
      if (!this.active) return;
      const duration = (performance.now() - this.started) / 1000;
      const peaks = this.peaks();
      this.teardown();
      await this.done;
      this.bar.dataset.state = "processing"; this.refreshLabel();
      const type = this.rec.mimeType || "audio/webm";
      const blob = new Blob(this.chunks, { type: type.split(";")[0] });
      try {
        if (duration < 0.6 || !blob.size) throw Error(uiText("voice.short", "Запись слишком короткая"));
        const dataUrl = await blobDataUrl(blob);
        const { wav } = await toWav16k(blob);
        await this.onStop({ dataUrl, wav, duration: Math.round(duration * 10) / 10, peaks, mime: blob.type });
        this.bar.hidden = true; delete this.bar.dataset.state;
      } catch (e) {
        this.bar.dataset.state = "error"; this.state.textContent = e.message || String(e);
        setTimeout(() => { if (this.bar.dataset.state === "error") { this.bar.hidden = true; delete this.bar.dataset.state; } }, 5000);
      }
    }
  }
  const api = { QUICK, DEFAULT_QUICK, quickList, renderQuick, Mentions, Recorder, wavBytes, fmt };
  if (typeof module !== "undefined") module.exports = api;
  root.RootedCompose = api;
})(typeof window !== "undefined" ? window : globalThis);
