(function (root) {
  "use strict";
  const uiText = (key, fallback, params) => globalThis.RootedI18n?.t("ai." + key, params) ?? fallback;
  class Picker {
    constructor({
      model,
      reasoning,
      modelButton,
      effortButton,
      getConfig,
      onManage,
      getAuto,
      onAuto,
      getTemporary,
      onTemporary,
    }) {
      Object.assign(this, {
        model,
        reasoning,
        modelButton,
        effortButton,
        getConfig,
        onManage,
        getAuto,
        onAuto,
        getTemporary,
        onTemporary,
      });
      this.provider = null;
      this.popup = document.createElement("section");
      this.popup.className = "model-popover";
      this.popup.id = "rooted-model-picker";
      modelButton.setAttribute("aria-controls", this.popup.id);
      modelButton.setAttribute("aria-haspopup", "dialog");
      this.popup.hidden = true;
      this.popup.setAttribute("role", "dialog");
      this.popup.setAttribute("aria-label", "Выбор модели");
      this.popup.innerHTML =
        '<header class="picker-heading"><div><small>ИИ-ПОМОЩНИК</small><strong>Выберите модель</strong></div><span>Esc · закрыть</span></header><input class="model-search" type="search" placeholder="Найти модель или провайдера…" aria-label="Поиск модели"><div class="picker-columns"><nav class="picker-providers" aria-label="Провайдеры"></nav><div class="picker-models" aria-label="Модели"></div></div><button type="button" class="picker-temp" role="switch" aria-checked="false" title="Не сохранять в историю и не писать в память"><span>Временный чат</span><i class="menu-switch" aria-hidden="true"></i></button><button type="button" class="manage-models">Подключения и модели <span>↗</span></button>';
      document.body.append(this.popup);
      this.search = this.popup.querySelector("input");
      this.search.oninput = () => this.refresh();
      this.temp = this.popup.querySelector(".picker-temp");
      this.temp.hidden = !onTemporary;
      const labels = () => {
        const node = selector => this.popup.querySelector(selector);
        this.popup.setAttribute("aria-label", uiText("picker.label", "Выбор модели"));
        node(".picker-heading small").textContent = uiText("picker.kicker", "ИИ-ПОМОЩНИК");
        node(".picker-heading strong").textContent = uiText("picker.heading", "Выберите модель");
        node(".picker-heading > span").textContent = uiText("picker.escape", "Esc · закрыть");
        this.search.placeholder = uiText("picker.search", "Найти модель или провайдера…");
        this.search.setAttribute("aria-label", uiText("picker.searchLabel", "Поиск модели"));
        node("nav").setAttribute("aria-label", uiText("picker.providers", "Провайдеры"));
        node(".picker-models").setAttribute("aria-label", uiText("picker.models", "Модели"));
        this.temp.title = uiText("picker.tempHint", "Не сохранять в историю и не писать в память");
        node(".picker-temp span").textContent = uiText("picker.temp", "Временный чат");
        node(".manage-models").firstChild.data = uiText("picker.manage", "Подключения и модели") + " ";
      };
      if (root.RootedI18n) {
        labels();
        addEventListener("rooted-locale", () => {
          labels();
          if (this.isOpen(this.popup)) this.refresh();
        });
      }
      this.temp.onclick = () => { onTemporary?.(this.temp.getAttribute("aria-checked") !== "true"); this.syncTemp(); };
      this.popup.querySelector(".manage-models").onclick = () => {
        this.close();
        onManage();
      };
      modelButton.onclick = () => {
        if (this.isOpen(this.popup)) {
          this.close();
          return;
        }
        this.close();
        this.reveal(this.popup);
        this.layout();
        modelButton.setAttribute("aria-expanded", "true");
        this.refresh();
        this.position();
        this.search.focus();
      };
      this.effort = document.createElement("div");
      this.effort.className = "effort-popover";
      this.effort.hidden = true;
      this.effort.setAttribute("role", "menu");
      this.effort.setAttribute("aria-label", "Effort");
      document.body.append(this.effort);
      effortButton.onclick = () => {
        const was = this.isOpen(this.effort);
        this.close();
        if (was) return;
        this.reveal(this.effort);
        effortButton.setAttribute("aria-expanded", "true");
        this.effort.replaceChildren();
        const label = document.createElement("p");
        label.textContent = "Effort";
        this.effort.append(label);
        for (const o of reasoning.options) {
          const b = document.createElement("button");
          b.type = "button";
          b.setAttribute("role", "menuitemradio");
          b.setAttribute("aria-checked", String(reasoning.value === o.value));
          b.textContent = o.text + (reasoning.value === o.value ? "  ✓" : "");
          b.onclick = () => {
            reasoning.value = o.value;
            reasoning.dispatchEvent(new Event("change"));
            this.close();
            effortButton.focus();
          };
          this.effort.append(b);
        }
        this.position();
        this.effort.querySelector("button")?.focus();
      };
      addEventListener("resize",()=>this.position());
      this.anchorObserver=new ResizeObserver(()=>this.position());
      this.anchorObserver.observe(modelButton.closest("form") || modelButton);
      document.addEventListener("pointerdown", (e) => {
        if (
          !this.popup.contains(e.target) &&
          !this.effort.contains(e.target) &&
          !modelButton.contains(e.target) &&
          !effortButton.contains(e.target)
        )
          this.close();
      });
      document.addEventListener("keydown", (e) => {
        const menu = this.isOpen(this.popup)
          ? this.popup
          : this.isOpen(this.effort) ? this.effort : null;
        if (!menu) return;
        if (e.key === "Escape") {
          e.preventDefault();
          const focus = this.isOpen(this.effort) ? effortButton : modelButton;
          this.close();
          focus.focus();
        }
        if (menu===this.popup && ["ArrowLeft","ArrowRight"].includes(e.key) && document.activeElement!==this.search) {
          e.preventDefault();
          this.popup.querySelector(e.key==="ArrowRight" ? ".picker-model" : '.picker-provider[aria-pressed="true"]')?.focus();
        }
        if (["ArrowDown", "ArrowUp"].includes(e.key)) {
          const buttons = [...menu.querySelectorAll("button")];
          const n = buttons.indexOf(document.activeElement);
          e.preventDefault();
          buttons[
            (n + (e.key === "ArrowDown" ? 1 : -1) + buttons.length) %
              buttons.length
          ]?.focus();
        }
      });
    }
    position() {
      for(const [popup,anchor,base] of [[this.popup,this.modelButton,460],[this.effort,this.effortButton,180]]) {
        if(!this.isOpen(popup))continue;
        // A view may set its own width and alignment (--picker-width, --picker-align: center | start).
        const css=getComputedStyle(popup),width=parseFloat(css.getPropertyValue("--picker-width"))||base,align=css.getPropertyValue("--picker-align").trim(),center=align==="center";
        const r=anchor.getBoundingClientRect(),gap=8,pad=12;
        const w=Math.max(0,Math.min(width,innerWidth-pad*2));
        const above=Math.max(0,r.top-gap-pad),below=Math.max(0,innerHeight-r.bottom-gap-pad);
        const upward=above>=Math.min(220,below),room=upward?above:below;
        Object.assign(popup.style,{position:"fixed",width:w+"px",left:Math.max(pad,Math.min(innerWidth-pad-w,center?r.left+r.width/2-w/2:align==="start"?r.left:r.right-w))+"px",right:"auto",
          top:upward?"auto":r.bottom+gap+"px",bottom:upward?innerHeight-r.top+gap+"px":"auto",
          maxHeight:room+"px"});
        if(popup===this.popup)popup.style.height=this.tree?"auto":Math.min(390,room)+"px";
      }
    }
    motionOff() {
      try {
        if (document.documentElement.dataset.motion === "none") return true;
        return matchMedia("(prefers-reduced-motion: reduce)").matches;
      } catch {
        return false;
      }
    }
    // BUGS-r8953 §1: единственный источник истины — класс popover-open
    // (логическое состояние), а не атрибут hidden. Тоггл во время fade-out
    // раньше читал hidden=false как «открыт» и перезапускал закрытие —
    // отсюда «исчезает, появляется, снова пропадает». WAAPI запускает вход
    // явно после unhide; CSS transition с ним не конкурирует.
    isOpen(popup) {
      return !!popup && popup.classList.contains("popover-open");
    }
    reveal(popup) {
      if (popup._closeTimer) {
        clearTimeout(popup._closeTimer);
        popup._closeTimer = 0;
      }
      popup._motion?.cancel();
      popup.hidden = false;
      popup.inert = false;
      popup.classList.add("popover-open");
      this.position();
      if (!this.motionOff()) popup._motion = popup.animate([
        {opacity:0, transform:"translateY(10px) scale(.96)"},
        {opacity:1, transform:"translateY(0) scale(1)"}
      ], {duration:240, easing:"cubic-bezier(.2,.8,.2,1)"});
    }
    close() {
      this.modelButton.setAttribute("aria-expanded", "false");
      this.effortButton.setAttribute("aria-expanded", "false");
      for (const popup of [this.popup, this.effort]) {
        if (popup._closeTimer) {
          clearTimeout(popup._closeTimer);
          popup._closeTimer = 0;
        }
        if (!this.isOpen(popup)) {
          // Уже закрыт или догорает: класс снят, анимация не перезапускается.
          // Осталось только отложить hidden до конца fade-out.
          if (popup.hidden) continue;
          popup._closeTimer = setTimeout(() => {
            popup._closeTimer = 0;
            if (this.isOpen(popup)) return;
            popup.hidden = true;
          }, this.motionOff() ? 0 : 150);
          continue;
        }
        const current=getComputedStyle(popup);
        const from={opacity:current.opacity,transform:current.transform};
        popup._motion?.cancel();
        popup.classList.remove("popover-open");
        popup.inert=true;
        if (this.motionOff()) {
          popup.hidden = true;
          continue;
        }
        popup._motion=popup.animate([from,{opacity:0,transform:"translateY(6px) scale(.97)"}],{duration:150,easing:"ease-out"});
        // Remove from layout only after the exit animation.
        popup._closeTimer = setTimeout(() => {
          popup._closeTimer = 0;
          if (this.isOpen(popup)) return;
          popup.hidden = true;
        }, 150);
      }
    }
    // A view can ask for a single-column tree instead of two columns:
    // providers are folders, models are their rows (--picker-layout: tree).
    layout() {
      this.tree = getComputedStyle(this.popup).getPropertyValue("--picker-layout").trim() === "tree";
      this.popup.classList.toggle("picker-tree", this.tree);
    }
    syncTemp() {
      this.temp?.setAttribute("aria-checked", String(!!this.getTemporary?.()));
    }
    refresh() {
      this.syncTemp();
      let chosen;
      try {
        chosen = JSON.parse(this.model.value);
      } catch {}
      const providers = this.getConfig().providers.filter(
        (p) => p.enabled !== false,
      );
      if (!providers.some((p) => p.id === this.provider))
        this.provider = chosen?.[0] || providers[0]?.id;
      const q = this.search.value.toLowerCase().trim();
      const nav = this.popup.querySelector("nav"),
        list = this.popup.querySelector(".picker-models");
      nav.replaceChildren();
      list.replaceChildren();
      if (this.tree) return this.refreshTree(providers, chosen, q, list);
      for (const p of providers) {
        if (
          q &&
          !p.name.toLowerCase().includes(q) &&
          !p.models.some((m) => m.toLowerCase().includes(q))
        )
          continue;
        const b = document.createElement("button");
        b.type = "button";
        b.className = "picker-provider";
        b.setAttribute("aria-pressed", String(p.id === this.provider));
        // §5.10: a letter badge per provider, stable hue from its name.
        const letter = document.createElement("span");
        letter.className = "provider-letter";
        letter.setAttribute("aria-hidden", "true");
        letter.textContent = (String(p.name || p.id || "?").trim()[0] || "?").toUpperCase();
        letter.style?.setProperty?.("--prov-h", String([...String(p.name || p.id)].reduce((h, c) => (h * 31 + c.charCodeAt(0)) % 360, 11)));
        const n = document.createElement("span");
        n.textContent = p.name;
        const arrow = document.createElement("span");
        arrow.textContent = "›";
        b.append(letter, n, arrow);
        b.dataset.provider=p.id;
        b.onclick = () => {
          this.provider = p.id;
          this.refresh();
          [...nav.children].find(n=>n.dataset.provider===p.id)?.focus();
        };
        b.onpointerenter = e => {
          if(e.pointerType==="touch" || this.provider===p.id || q)return;
          this.provider=p.id;this.refresh();
        };
        nav.append(b);
      }
      const shown = q
        ? providers
        : providers.filter((p) => p.id === this.provider);
      let count = 0;
      // §5.10 «Авто»: keep the chosen model, but switch to a vision model
      // for messages with images when the chosen one cannot see them.
      if (this.onAuto && !q) {
        const auto = document.createElement("button");
        auto.type = "button";
        auto.className = "picker-model picker-auto";
        const on = !!this.getAuto?.();
        auto.setAttribute("aria-pressed", String(on));
        const t = document.createElement("span");
        t.className = "picker-model-name";
        t.textContent = uiText("picker.auto", "Авто");
        const hint = document.createElement("small");
        hint.textContent = uiText("picker.autoHint", "С фото — модель с Vision") + (on ? " · ✓" : "");
        auto.title = uiText("picker.autoInfo", "Выбранная модель остаётся основной; для сообщений с изображениями ROOTED возьмёт подключённую модель с Vision");
        auto.append(t, hint);
        auto.onclick = () => { this.onAuto(!on); this.refresh(); };
        list.append(auto);
      }
      for (const p of shown)
        for (const id of p.models) {
          const m = RootedModels.meta(p, id);
          if (q && !`${p.name} ${id} ${m.name}`.toLowerCase().includes(q))
            continue;
          count++;
          const b = document.createElement("button");
          b.type = "button";
          b.className = "picker-model";
          const selected = chosen?.[0] === p.id && chosen?.[1] === id;
          b.setAttribute("aria-pressed", String(selected));
          const text = document.createElement("span");
          text.className = "picker-model-name";
          text.textContent = m.name || id;
          const badges = document.createElement("small");
          badges.textContent =
            (m.vision ? "Vision · " : "") +
            Math.round(m.context / 1000) +
            "K" +
            (selected ? " · ✓" : "");
          b.title = id + "\n" + m.source + (m.warning ? "\n" + m.warning : "");
          b.append(text, badges);
          b.onclick = () => {
            this.model.value = JSON.stringify([p.id, id]);
            this.model.dispatchEvent(new Event("change"));
            this.close();
            this.modelButton.focus();
          };
          list.append(b);
        }
      this.position();
      if (!count) {
        const empty = document.createElement("p");
        empty.textContent = uiText("picker.empty", "Моделей нет. Откройте Manage models.");
        list.append(empty);
      }
    }
  }
  Picker.prototype.refreshTree = function (providers, chosen, q, list) {
    let count = 0;
    const row = (cls, name, hint, pressed) => {
      const b = document.createElement("button");
      b.type = "button";
      b.className = cls;
      b.setAttribute("aria-pressed", String(!!pressed));
      const t = document.createElement("span");
      t.className = "picker-model-name";
      t.textContent = name;
      b.append(t);
      if (hint) { const s = document.createElement("small"); s.textContent = hint; b.append(s); }
      return b;
    };
    if (this.onAuto && !q) {
      const on = !!this.getAuto?.();
      const auto = row("picker-model picker-auto", uiText("picker.auto", "Авто"), uiText("picker.autoHint", "С фото — модель с Vision"), on);
      auto.title = uiText("picker.autoInfo", "Выбранная модель остаётся основной; для сообщений с изображениями ROOTED возьмёт подключённую модель с Vision");
      auto.onclick = () => { this.onAuto(!on); this.refresh(); };
      list.append(auto);
    }
    for (const p of providers) {
      const models = p.models.filter((id) => !q || `${p.name} ${id} ${RootedModels.meta(p, id).name}`.toLowerCase().includes(q));
      if (q && !models.length) continue;
      const open = !!q || (p.id === this.provider && !this.folded);
      const folder = row("picker-provider picker-folder", p.name, String(p.models.length), open);
      folder.setAttribute("aria-expanded", String(open));
      folder.dataset.provider = p.id;
      folder.onclick = () => { if (q) return; if (open) this.folded = true; else { this.provider = p.id; this.folded = false; } this.refresh(); this.popup.querySelector(`[data-provider="${CSS.escape(p.id)}"]`)?.focus(); };
      list.append(folder);
      if (!open) continue;
      for (const id of models) {
        const m = RootedModels.meta(p, id);
        const selected = chosen?.[0] === p.id && chosen?.[1] === id;
        const b = row("picker-model picker-leaf", m.name || id, (m.vision ? "Vision · " : "") + Math.round(m.context / 1000) + "K", selected);
        b.title = id + "\n" + m.source + (m.warning ? "\n" + m.warning : "");
        b.onclick = () => {
          this.model.value = JSON.stringify([p.id, id]);
          this.model.dispatchEvent(new Event("change"));
          this.close();
          this.modelButton.focus();
        };
        list.append(b);
        count++;
      }
    }
    if (!providers.length || (q && !count)) {
      const empty = document.createElement("p");
      empty.textContent = uiText("picker.empty", "Моделей нет. Откройте «Подключения и модели».");
      list.append(empty);
    }
    this.position();
  };
  root.RootedModelPicker = Picker;
})(globalThis);
