(function (root) {
  "use strict";
  class Picker {
    constructor({
      model,
      reasoning,
      modelButton,
      effortButton,
      getConfig,
      onManage,
    }) {
      Object.assign(this, {
        model,
        reasoning,
        modelButton,
        effortButton,
        getConfig,
        onManage,
      });
      this.provider = null;
      this.popup = document.createElement("section");
      this.popup.className = "model-popover";
      this.popup.hidden = true;
      this.popup.setAttribute("role", "dialog");
      this.popup.setAttribute("aria-label", "Выбор модели");
      this.popup.innerHTML =
        '<input class="model-search" type="search" placeholder="Найти модель или провайдера…" aria-label="Поиск модели"><div class="picker-columns"><nav class="picker-providers" aria-label="Провайдеры"></nav><div class="picker-models" aria-label="Модели"></div></div><button type="button" class="manage-models">Manage models <span>↗</span></button>';
      document.body.append(this.popup);
      this.search = this.popup.querySelector("input");
      this.search.oninput = () => this.refresh();
      this.popup.querySelector(".manage-models").onclick = () => {
        this.close();
        onManage();
      };
      modelButton.onclick = () => {
        if (!this.popup.hidden) {
          this.close();
          return;
        }
        this.close();
        this.reveal(this.popup);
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
        const was = this.effort.hidden;
        this.close();
        if (!was) return;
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
        const menu = this.popup.hidden ? this.effort : this.popup;
        if (menu.hidden) return;
        if (e.key === "Escape") {
          e.preventDefault();
          const focus = this.effort.hidden ? modelButton : effortButton;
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
      for(const [popup,anchor,width] of [[this.popup,this.modelButton,460],[this.effort,this.effortButton,180]]) {
        if(popup.hidden)continue;
        const r=anchor.getBoundingClientRect(),gap=8,pad=12;
        const w=Math.max(0,Math.min(width,innerWidth-pad*2));
        const above=Math.max(0,r.top-gap-pad),below=Math.max(0,innerHeight-r.bottom-gap-pad);
        const upward=above>=Math.min(220,below),room=upward?above:below;
        Object.assign(popup.style,{position:"fixed",width:w+"px",left:Math.max(pad,Math.min(innerWidth-pad-w,r.right-w))+"px",right:"auto",
          top:upward?"auto":r.bottom+gap+"px",bottom:upward?innerHeight-r.top+gap+"px":"auto",
          maxHeight:room+"px"});
        if(popup===this.popup)popup.style.height=Math.min(390,room)+"px";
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
    reveal(popup) {
      // Открытие заново: гасит отложенное закрытие и перезапускает enter-анимацию.
      popup.dataset.closeSeq = String(Number(popup.dataset.closeSeq || 0) + 1);
      popup.classList.remove("popover-closing");
      popup.hidden = false;
    }
    close() {
      this.modelButton.setAttribute("aria-expanded", "false");
      this.effortButton.setAttribute("aria-expanded", "false");
      for (const popup of [this.popup, this.effort]) {
        popup.dataset.closeSeq = String(Number(popup.dataset.closeSeq || 0) + 1);
        if (popup.hidden) {
          popup.classList.remove("popover-closing");
          continue;
        }
        if (this.motionOff()) {
          popup.hidden = true;
          continue;
        }
        // Быстрый fade 100 мс; seq защищает от hide поверх повторного открытия.
        const seq = popup.dataset.closeSeq;
        popup.classList.add("popover-closing");
        setTimeout(() => {
          if (popup.dataset.closeSeq !== seq || popup.hidden) return;
          popup.hidden = true;
          popup.classList.remove("popover-closing");
        }, 110);
      }
    }
    refresh() {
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
        const n = document.createElement("span");
        n.textContent = p.name;
        const arrow = document.createElement("span");
        arrow.textContent = "›";
        b.append(n, arrow);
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
        empty.textContent = "Моделей нет. Откройте Manage models.";
        list.append(empty);
      }
    }
  }
  root.RootedModelPicker = Picker;
})(globalThis);
