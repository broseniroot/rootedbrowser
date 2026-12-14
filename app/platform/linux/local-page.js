// rooted-local-page-v1
// Only --tabs supplies the inert wrapper. Keep its fallback visible until
// the real input has been detached from all search and navigation controls.
(() => {
  "use strict";
  const root = document.documentElement;
  const content = document.getElementById("local-content");
  const status = document.getElementById("local-status");
  if (root.dataset.rootedLocalTabs !== "1" || !content?.hidden || !content.inert || !status) return;
  const field = content.querySelector("#q");
  const form = content.querySelector("#searchForm");
  if (!field || !form || field.form !== form || form.matches("[action],[method],[target]")) return;
  const label = form.querySelector('label[for="q"]');
  if (!label) return;
  const box = document.createElement("div");
  box.className = form.className;
  // Detach search entirely, keeping only the original input and label.
  box.append(label, field);
  form.replaceWith(box);
  field.type = "text";
  field.removeAttribute("name");
  field.enterKeyHint = "done";
  field.value = "";
  field.addEventListener("keydown", event => {
    // The shared page clears the query on Escape. Leave IME defaults intact.
    if (event.key === "Escape") event.stopPropagation();
  });
  for (const node of content.querySelectorAll(".top-actions,.favorites,.mini,#dataNote,.foot,dialog")) {
    node.inert = true;
    node.style.setProperty("display", "none", "important");
  }
  // A future shared control outside the known groups should not silently
  // appear to work in this mode. Leave the inert document closed instead.
  for (const node of content.querySelectorAll("a[href],button,input,select,textarea,form")) {
    if (node !== field && node.closest("[inert]") === content) return;
  }
  const hint = document.createElement("p");
  hint.id = "local-input-hint";
  hint.className = "data-note";
  // This warning is required even when the shared page hides its optional data note.
  hint.style.setProperty("display", "block", "important");
  hint.style.textAlign = "start";
  box.after(hint);
  field.setAttribute("aria-describedby", hint.id);
  function describe() {
    const ru = root.lang === "ru-RU";
    label.textContent = field.placeholder = ru ? "Введите текст" : "Type here";
    hint.textContent = ru
      ? "Сайты не открываются. При обновлении или закрытии вкладки текст исчезнет."
      : "Sites are unavailable. Reloading or closing the tab clears this text.";
  }
  describe();
  addEventListener("rooted-locale", describe);
  content.style.display = "contents";
  content.inert = false;
  content.hidden = false;
  status.remove();
})();
