const $ = (id) => document.getElementById(id);
const state = { active: 0, tabs: [], bookmarks: [] };
let dragCtx = null;
let renderFrame = 0;
const closingTabIds = new Set();
// Keep only the last chip content, not entire native snapshots or closed tabs.
let renderedChips = new WeakMap();
function scheduleRender() { if (!renderFrame) renderFrame = requestAnimationFrame(() => { renderFrame = 0; render(); }); }
addEventListener("rooted-locale", () => {
  renderedChips = new WeakMap();
  // Relabel controls in place: a focused bookmark must not be detached.
  const bar = $("bookmarksbar");
  if (bar) {
    const hint = bar.querySelector(".barhint");
    if (hint) labelBookmarkHint(hint);
    for (const chip of bar.querySelectorAll(".bm")) {
      labelBookmarkRemove(chip.querySelector(".bm-x"), chip.querySelector(".bm-t").textContent);
    }
  }
  labelWindowButton($("maxbtn"));
  labelUnread();
  const badge = $("private-badge");
  if (badge) labelPrivateBadge(badge);
  const zoom = $("zoom-indicator");
  if (zoom && !zoom.hidden) labelZoom(zoom, parseInt(zoom.textContent, 10));
  if (lastBadge) renderBadge(lastBadge);
  scheduleRender();
});
const cmd = (o) => window.RootedUI.send(o);
// 8.9.10.13 (OSR-PLAN stage 1): the native genie/fold flows into the button
// that opened the popup; its rect (CSS px of the chrome page) rides along.
const anchorOf = (id) => { try { const r = document.getElementById(id)?.getBoundingClientRect(); return r && r.width > 0 && r.height > 0 ? { x: Math.round(r.left), y: Math.round(r.top), w: Math.round(r.width), h: Math.round(r.height) } : undefined; } catch { return undefined; } };

window.__rootedEvent = function (json) {
  let ev;
  try {
    ev = typeof json === "string" ? JSON.parse(json) : json;
  } catch (_) {
    return;
  }
  if (!ev || !ev.type) return;
  window.RootedOmnibox?.nativeEvent(ev);
  if(ev.type==='tabDragMove'){
    const ctx=dragCtx;if(!ctx||ctx.id!==ev.id||ctx.released)return;
    ctx.latestX=ev.x;ctx.latestY=ev.y;return;
  }
  if(ev.type==='tabDragEnd'){
    const ctx=dragCtx;if(!ctx||ctx.id!==ev.id)return;
    ctx.nativeEnded=true;
    if(Number.isFinite(ev.x))ctx.latestX=ev.x;if(Number.isFinite(ev.y))ctx.latestY=ev.y;
    if(ev.cancelled||ev.detached){clearTabGesture(ctx);return;}
    ctx.native=false;finishTabGesture(false);return;
  }
  if(ev.type==='audioViz'){window.RootedAudioViz?.frame(ev.bands,ev);return;}
  console.log("rooted ev", ev.type, ev.tabs ? ev.tabs.length : "-");
  if (ev.type === "tabs") {
    state.active = ev.active;
    state.tabs = Array.isArray(ev.tabs) ? ev.tabs.filter((t) => t && t.id !== undefined) : [];
    state.bookmarks = Array.isArray(ev.bookmarks)
      ? ev.bookmarks.filter((b) => b && typeof b.u === "string")
      : [];
    state.showBar = ![false, 0, "0"].includes(ev.showBar);
    state.audioViz = ev.audioViz !== false;
    state.audioVizStyle = /^[a-z0-9][a-z0-9_-]{0,31}$/.test(ev.audioVizStyle || "") ? ev.audioVizStyle : "bars";
    state.audioVizScope = ev.audioVizScope === "tab" ? "tab" : "browser";
    state.audioVizOrder = ["inner", "outer", "ltr", "rtl", "center"].includes(ev.audioVizOrder) ? ev.audioVizOrder : "inner";
    state.audioVizFade = ["out", "in", "none", "mid", "ends", "level"].includes(ev.audioVizFade) ? ev.audioVizFade : "out";
    state.audioVizFadeStrength = Number.isFinite(ev.audioVizFadeStrength) ? Math.max(0, Math.min(100, ev.audioVizFadeStrength)) : 70;
    // "" = not set by the user: the theme (--rooted-audio-viz-round) decides.
    state.audioVizRound = ["none", "top", "both"].includes(ev.audioVizRound) ? ev.audioVizRound : "";
    // 8.9.10.9: «Учитывать громкость» — off = the height ignores loudness (as before 8.9.10.7).
    state.audioVizVolume = ev.audioVizVolume !== false;
    if (state.audioVizScope === "tab") { const a = state.tabs.find((t) => t.id === state.active); if (!a || !a.audible || a.muted) window.RootedAudioViz?.frame([]); }
    for (const id of closingTabIds) if (!state.tabs.some(t => t.id === id)) closingTabIds.delete(id);
    scheduleRender();
    refreshShields();
  } else if (ev.type === "focusOmnibox") {
    const o = $("omnibox");
    o.focus();
    o.select();
  } else if (ev.type === "download") {
    if(ev.state === "start" || ev.state === "complete") toast(ev.state === "start" ? (globalThis.RootedI18n?.t('index.downloading') ?? "Загрузка: ") + ev.name : (globalThis.RootedI18n?.t('index.downloadComplete') ?? "Загрузка завершена"));
  } else if (ev.type === "zoom") {
    showZoomPercent(ev.percent);
  } else if (ev.type === "winstate") {
    const m = $("maxbtn");
    window.RootedUI.buttonIcon(m, ev.maximized ? "restore" : "maximize");
    labelWindowButton(m);
  }
};


function labelWindowButton(m) {
  if (!m) return;
  m.title = m.dataset.icon === "restore" ? (globalThis.RootedI18n?.t('index.restoreDown') ?? "Свернуть в окно") : (globalThis.RootedI18n?.t('index.maximize') ?? "Развернуть");
  m.setAttribute("aria-label", m.title);
}

let zoomIndicatorTimer = 0;
function labelZoom(el, percent) {
  el.title = globalThis.RootedI18n?.t("index.zoom",{percent}) ?? `Масштаб страницы: ${percent}%`;
}
function showZoomPercent(value) {
  const el = $("zoom-indicator"), percent = Math.max(10, Math.min(500, Math.round(Number(value) || 100)));
  if (!el) return;
  clearTimeout(zoomIndicatorTimer);
  el.textContent = `${percent}%`;
  labelZoom(el, percent);
  el.hidden = false;
  el.classList.remove("zoom-pop");
  requestAnimationFrame(() => el.classList.add("zoom-pop"));
  zoomIndicatorTimer = setTimeout(() => { el.hidden = true; el.classList.remove("zoom-pop"); }, 1800);
}

// Chrome-style display URL: internal pages get short pretty forms
// (rooted://history), https strips scheme+www, http stays visible as a
// reminder next to the red badge.
function prettyUrl(url) {
  // BUGS-r8955 §7: internal pages always show their clean route
  // (rooted://shields, never rooted://shields.html).
  const clean = window.RootedUI?.cleanUiUrl ? window.RootedUI.cleanUiUrl(url) : String(url || "");
  return clean.replace(/^https:\/\/(www\.)?/, "");
}

// rooted:// pages have no site favicon: each gets its section's line SVG icon
// (same set as the page sidebar, currentColor, no emoji). null = not ours.
const SYSTEM_PAGE_ICONS = {
  settings: "settings", history: "history", bookmarks: "bookmark", downloads: "downloads",
  shields: "shield", design: "palette", automation: "automation", modules: "modules",
  import: "import", hotkeys: "keyboard", passwords: "key", "password-manager": "key",
  providers: "sparkle", newtab: "newtab", index: "newtab", data: "archive", error: "warning",
};
function systemPageIcon(url) {
  const m = /^rooted:\/\/([^/?#]*)\/?([^?#]*)/i.exec(String(url || ""));
  if (!m) return null;
  let page = m[1].toLowerCase();
  if (page === "app") page = (m[2].split("/").pop() || "index").replace(/\.html$/i, "").toLowerCase();
  return SYSTEM_PAGE_ICONS[page] || "globe";
}
// Generic globe for tabs without a favicon (new tab page, etc).
function audioIcon(muted) {
  const ns="http://www.w3.org/2000/svg",svg=document.createElementNS(ns,"svg");svg.setAttribute("viewBox","0 0 16 16");svg.setAttribute("aria-hidden","true");
  const speaker=document.createElementNS(ns,"path");speaker.setAttribute("d","M2 6h3l3-2.6v9.2L5 10H2Z");speaker.setAttribute("fill","currentColor");svg.append(speaker);
  // Muted: a cross. Playing: two separate arcs; CSS breathes them softly in turn.
  const paths=muted?[["m10.2 6 3.5 4m0-4-3.5 4","mute"]]:[["M10 5.2c1.7 1.5 1.7 4.1 0 5.6","wave wave-1"],["M12 3.8c2.7 2.5 2.7 6.7 0 9.2","wave wave-2"]];
  for(const [d,cls] of paths){const wave=document.createElementNS(ns,"path");wave.setAttribute("d",d);wave.setAttribute("class",cls);wave.setAttribute("fill","none");wave.setAttribute("stroke","currentColor");wave.setAttribute("stroke-width","1.25");wave.setAttribute("stroke-linecap","round");svg.append(wave);}return svg;
}

function globeIcon() {
  const ns = "http://www.w3.org/2000/svg";
  const svg = document.createElementNS(ns, "svg");
  svg.setAttribute("viewBox", "0 0 16 16");
  const circle = document.createElementNS(ns, "circle");
  circle.setAttribute("cx", "8");
  circle.setAttribute("cy", "8");
  circle.setAttribute("r", "6.4");
  circle.setAttribute("fill", "none");
  circle.setAttribute("stroke", "currentColor");
  circle.setAttribute("stroke-width", "1.2");
  svg.appendChild(circle);
  const ell = document.createElementNS(ns, "ellipse");
  ell.setAttribute("cx", "8");
  ell.setAttribute("cy", "8");
  ell.setAttribute("rx", "3");
  ell.setAttribute("ry", "6.4");
  ell.setAttribute("fill", "none");
  ell.setAttribute("stroke", "currentColor");
  ell.setAttribute("stroke-width", "1.1");
  svg.appendChild(ell);
  const line = document.createElementNS(ns, "line");
  line.setAttribute("x1", "1.6");
  line.setAttribute("y1", "8");
  line.setAttribute("x2", "14.4");
  line.setAttribute("y2", "8");
  line.setAttribute("stroke", "currentColor");
  line.setAttribute("stroke-width", "1.1");
  svg.appendChild(line);
  return svg;
}

window.addEventListener("error", (e) => {
  cmd({ cmd: "debugPush", err: "js: " + e.message + " @" + e.lineno });
});

function render() {
  if(dragCtx){
    if(!state.tabs.some(t=>t.id===dragCtx.id)){finishTabGesture(true);return;}
    dragCtx.needsRender=true;return;
  }
  const el = $("tabs");
  const focusedElement = document.activeElement;
  const focusedTab = focusedElement?.closest(".tab")?.dataset.id;
  const nodes = new Map([...el.children].map(node => [node.dataset.id, node]));
  const visible = state.tabs.filter(t => !t._closing && !closingTabIds.has(t.id));
  const nextOrder = visible.map(t => String(t.id)).join(',');
  const structureChanged = el.dataset.order !== nextOrder;
  // Scroll writes force layout after selected-state changes. Only moving,
  // inserting or removing chips can invalidate the saved strip offset.
  const oldScroll = structureChanged ? [el.scrollLeft, el.scrollTop] : null;
  const motion = structureChanged && nodes.size > 0 && tabMotion();
  const before = new Map(motion ? [...nodes].map(([id, node]) => [id, node.getBoundingClientRect()]) : []);
  if (structureChanged) el.dataset.order = nextOrder;
  const active = visible.find(t => t.id === state.active);

  visible.forEach((t, index) => {
    const d = nodes.get(String(t.id)) || document.createElement("div");
    const fresh = !d.dataset.id;
    const selected = t.id === state.active;
    if (fresh) d.className = "tab";
    // The drag path can change selection directly. Always reconcile it against
    // the DOM without resetting the compact class managed by syncTabStrip.
    d.classList.toggle("active", selected);
    if (d.getAttribute("aria-selected") !== String(selected)) d.setAttribute("aria-selected", String(selected));
    const prev = renderedChips.get(d);
    if (prev && prev.id === t.id && prev.url === t.url && prev.title === t.title &&
        prev.fav === t.fav && prev.loading === t.loading && prev.audible === t.audible && prev.muted === t.muted) {
      if (el.children[index] !== d) el.insertBefore(d, el.children[index] || null);
      return;
    }
    d.classList.toggle("loading", !!t.loading);
    d.dataset.id = t.id;
    d.tabIndex = 0;
    d.setAttribute("role", "tab");
    d.title = t.title || t.url || (globalThis.RootedI18n?.t('index.newTab') ?? "Новая вкладка");

    /* favicon: while loading -> animated spinner (always, replaces it);
   once loaded and known -> img; otherwise -> globe */
    const fav = d.querySelector('.fav') || document.createElement("span");
    const systemIcon = t.loading ? null : systemPageIcon(t.url);
    fav.className = systemIcon ? "fav fav-system" : "fav";
    const faviconKey = t.loading ? 'loading' : systemIcon ? 'system:' + systemIcon : String(t.fav || 'globe');
    if (fav.dataset.key !== faviconKey) {
    fav.dataset.key = faviconKey;
    fav.replaceChildren();
    if (t.loading) {
      const spin = document.createElement("span");
      spin.className = "spin";
      fav.appendChild(spin);
    } else if (systemIcon) {
      fav.innerHTML = window.RootedUI.icon(systemIcon);
    } else if (window.RootedUI.safeFavicon(t.fav)) {
      const img = document.createElement("img");
      img.className = "favimg";
      img.src = t.fav;
      img.referrerPolicy = "no-referrer";
      img.onerror = () => {
        fav.textContent = "";
        fav.appendChild(globeIcon());
      };
      fav.appendChild(img);
    } else {
      fav.appendChild(globeIcon());
    }

    }
    const title = d.querySelector('.title') || document.createElement("span");
    title.className = "title";
    title.textContent = t.title || (t.loading ? (globalThis.RootedI18n?.t('index.loading') ?? "загрузка…") : prettyUrl(t.url) || (globalThis.RootedI18n?.t('index.newTabLabel') ?? "новая вкладка"));
    const audio = d.querySelector('.tab-audio') || document.createElement("button");
    audio.type = "button";
    audio.className = "tab-audio";
    audio.hidden = !t.audible && !t.muted;
    audio.dataset.rootedElement = "chrome.tab.audio";
    audio.dataset.playing = String(!!t.audible);
    audio.dataset.muted = String(!!t.muted);
    audio.title = t.muted ? (globalThis.RootedI18n?.t('index.unmuteTab') ?? "Включить звук вкладки") : (globalThis.RootedI18n?.t('index.muteTab') ?? "Отключить звук вкладки");
    audio.setAttribute("aria-label", audio.title);
    audio.setAttribute("aria-pressed", String(!!t.muted));
    if (!audio.hidden && audio.dataset.icon !== String(!!t.muted)) { audio.replaceChildren(audioIcon(!!t.muted)); audio.dataset.icon = String(!!t.muted); }
    audio.onclick = (e) => {
      e.preventDefault();
      e.stopPropagation();
      cmd({ cmd: "tabAudioToggle", id: t.id });
    };
    const x = d.querySelector('.x') || document.createElement("button");
    x.type = "button";
    x.className = "x";
    x.setAttribute("aria-label", (globalThis.RootedI18n?.t('index.closeTab') ?? "Закрыть вкладку: ") + (t.title || (globalThis.RootedI18n?.t('index.newTab') ?? "Новая вкладка")));
    x.textContent = "×";
    x.onclick = (e) => {
      e.stopPropagation();
      closeTab(t, d);
    };
    if (fresh) d.append(fav, title, audio, x);
    d.onclick = e => {if(e.detail===0)cmd({cmd:"activateTab",id:t.id});};
    d.onkeydown = (e) => {
      if (e.target !== d) return;
      if (e.key === "Enter" || e.key === " ") {
        e.preventDefault();
        cmd({ cmd: "activateTab", id: t.id });
      } else if (["ArrowLeft", "ArrowRight", "ArrowUp", "ArrowDown", "Home", "End"].includes(e.key)) {
        const vertical = verticalTabs();
        if ((vertical && ["ArrowLeft", "ArrowRight"].includes(e.key)) || (!vertical && ["ArrowUp", "ArrowDown"].includes(e.key))) return;
        e.preventDefault();
        const nodes = [...el.children];
        const i = nodes.indexOf(d);
        const forward = e.key === "ArrowRight" || e.key === "ArrowDown";
        const j =
          e.key === "Home"
            ? 0
            : e.key === "End"
              ? nodes.length - 1
              : (i + (forward ? 1 : -1) + nodes.length) % nodes.length;
        nodes[j].focus();
        cmd({ cmd: "activateTab", id: +nodes[j].dataset.id });
      }
    };

    d.onpointerdown = e => beginTabPress(e,t,d);
    d.onauxclick = e => { if(e.button===1){e.preventDefault();closeTab(t,d);} };
    renderedChips.set(d, {id:t.id, url:t.url, title:t.title, fav:t.fav, loading:t.loading, audible:t.audible, muted:t.muted});
    if (el.children[index] !== d) el.insertBefore(d, el.children[index] || null);
  });
  const liveIds = new Set(visible.map(t => String(t.id)));
  for (const [id, node] of nodes) if (!liveIds.has(id)) {
    if (motion && node.animate) {
      const rect = before.get(id), ghost = node.cloneNode(true);
      ghost.removeAttribute('id'); ghost.removeAttribute('data-id'); ghost.setAttribute('aria-hidden', 'true');
      ghost.classList.add('tab-exit-ghost'); ghost.inert = true;
      Object.assign(ghost.style, {position:'fixed', left:rect.left+'px', top:rect.top+'px', width:rect.width+'px', height:rect.height+'px', margin:'0', zIndex:'1000', pointerEvents:'none'});
      document.body.append(ghost);
      const anim = ghost.animate([{opacity:1,transform:'scale(1)'},{opacity:0,transform:'scale(.92) translateY(4px)'}], {duration:160,easing:'ease-out'});
      anim.onfinish = anim.oncancel = () => ghost.remove();
    }
    node.remove();
  }
  if (motion) {
    // One layout read batch, then transform/opacity only; no width animation.
    const after = [...el.children].map(node => [node, node.getBoundingClientRect()]);
    for (const [node, rect] of after) {
      node._tabAnimation?.cancel();
      const old = before.get(node.dataset.id);
      // Whole-pixel offsets and no vertical slide-in: fractional / downward transforms
      // left a 1–2px edge of the chip unpainted or clipped by the strip.
      const dx = Math.round(old ? old.left-rect.left : 0), dy = Math.round(old ? old.top-rect.top : 0);
      const frames = old ? [{transform:`translate(${dx}px,${dy}px) scaleX(${rect.width ? Math.round(old.width/rect.width*1000)/1000 : 1})`},{transform:'none'}] : [{opacity:0,transform:'scale(.96)'},{opacity:1,transform:'none'}];
      if (node.animate) node._tabAnimation = node.animate(frames,{duration:200,easing:'cubic-bezier(.2,.8,.2,1)'});
    }
  }

  if (oldScroll) [el.scrollLeft, el.scrollTop] = oldScroll;
  // Vertical strips have no width-based compact mode or scroll arrows.
  // Their layout/position/resize observers still handle geometry changes.
  if (!verticalTabs()) window.__rootedSyncTabStrip?.();
  // A tabs event can change selection without changing children or triggering
  // layout observers. Only reveal on actual changes; respect manual scrolling
  // on title refreshes and other identical snapshots.
  if (previousActive !== state.active || previousCount !== state.tabs.length) {
    previousActive = state.active;
    previousCount = state.tabs.length;
    scheduleTabReveal();
  }
  if (focusedTab) {
    const target =
      [...el.children].find((x) => x.dataset.id === focusedTab) ||
      [...el.children].find((x) => +x.dataset.id === state.active);
    const focusTarget = focusedElement?.isConnected && !focusedElement.hidden ? focusedElement : target;
    if (focusTarget && document.activeElement !== focusTarget) focusTarget.focus({ preventScroll: true });
  }
  const back = $("back"), forward = $("forward");
  if (back.disabled !== !active?.canBack) back.disabled = !active?.canBack;
  if (forward.disabled !== !active?.canForward) forward.disabled = !active?.canForward;
  renderSecurity(active);
  renderStar(active);
  // Do not display the previous site's badge if the new reply takes a frame.
  if (badgeRequest && !sameBadgeTarget(badgeOwner, active)) clearBadge();
  renderBar();

  const o = $("omnibox");
  if (document.activeElement !== o && active) {
    const text = active.url === "rooted://app/newtab.html" ? "" : prettyUrl(active.url);
    if (o.value !== text) o.value = text;
  }
}

// Transient toast above the toolbar (downloads, later: other notices).
let toastTimer = null;
function toast(text) {
  let el = document.getElementById("toast");
  if (!el) {
    el = document.createElement("div");
    el.id = "toast";
    document.body.appendChild(el);
  }
  el.textContent = text;
  el.classList.add("show");
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.classList.remove("show"), 3500);
}

// Bookmarks bar under the omnibox; data rides in every tabs event.
function labelBookmarkHint(hint) {
  hint.textContent = (globalThis.RootedI18n?.t('index.useTheStarToBookmarkASite') ?? "★ — добавляйте сайты в закладки, они появятся здесь");
}
function labelBookmarkRemove(x, name) {
  x.title = (globalThis.RootedI18n?.t('index.removeBookmark') ?? "Удалить закладку");
  x.setAttribute("aria-label", (globalThis.RootedI18n?.t('index.removeBookmarkLabel') ?? "Удалить закладку: ") + name);
}
function renderBar() {
  const bar = $("bookmarksbar");
  if (!bar) return;
  bar.style.display = state.showBar === false ? "none" : "flex";
  const items = state.bookmarks || [];
  const signature = JSON.stringify(items);
  if (bar.dataset.signature === signature) return;
  bar.dataset.signature = signature;
  bar.textContent = "";
  if (!items.length) {
    const hint = document.createElement("span");
    hint.className = "barhint";
    labelBookmarkHint(hint);
    bar.appendChild(hint);
    return;
  }
  for (const b of items) {
    const chip = document.createElement("div");
    chip.className = "bm";
    chip.title = b.t || b.u;
    let host = b.u;
    try {
      host = new URL(b.u).hostname.replace(/^www\./, "");
    } catch (e) {}
    const av = document.createElement("span");
    av.className = "bm-av";
    if (window.RootedUI.safeFavicon(b.f)) {
      const img = document.createElement("img");
      img.src = b.f;
      img.width = 13;
      img.height = 13;
      img.referrerPolicy = "no-referrer";
      av.style.background = "transparent";
      img.onerror = () => {
        av.textContent = (host[0] || "R").toUpperCase();
      };
      av.appendChild(img);
    } else {
      av.textContent = (host[0] || "R").toUpperCase();
      av.style.background = `hsl(${[...host].reduce((a, c) => a + c.charCodeAt(0), 0) % 360} 45% 45%)`;
      av.style.color = "#fff";
    }
    const lbl = document.createElement("button");
    lbl.type = "button";
    lbl.className = "bm-t";
    lbl.textContent = b.t || host;
    const x = document.createElement("button");
    x.type = "button";
    x.className = "bm-x";
    x.textContent = "×";
    labelBookmarkRemove(x, b.t || host);
    x.onclick = async (e) => {
      e.preventDefault(); e.stopPropagation(); if(x.disabled)return;
      x.disabled=true;
      try {await RootedUI.json({cmd:"bookmarkRemove",url:b.u});}
      catch(error){x.disabled=false;toast(error.message||(globalThis.RootedI18n?.t('index.couldnTRemoveTheBookmark') ?? "Не удалось удалить закладку"));}
    };
    chip.append(av, lbl, x);
    chip.onclick = () => cmd({ cmd: "navigate", url: b.u });
    bar.appendChild(chip);
  }
}

// The native close is immediate. Visual ghosts animate independently of CEF.
function closeTab(t, chip) {
  if (closingTabIds.has(t.id)) return;
  // Last tab: the core may ask for confirmation (Settings «Закрытие последней
  // вкладки») and keep it, so it must not vanish optimistically.
  if (state.tabs.length > 1) closingTabIds.add(t.id);
  scheduleRender();
  window.RootedUI.query({cmd:'closeTab',id:t.id}).catch(error => {
    closingTabIds.delete(t.id); scheduleRender(); toast(error.message || (globalThis.RootedI18n?.t('index.couldnTCloseTheTab') ?? "Не удалось закрыть вкладку"));
  });
}

// Suggestion selection, IME and Enter/Escape live in omnibox.js.
$("omnibox").addEventListener("blur", () => scheduleRender());
$("omnibox").addEventListener("focus", (e) => {
  // Show the real URL for editing; the trimmed version is display-only
  // (otherwise re-navigating an https page would downgrade it to http).
  const active = state.tabs.find((t) => t.id === state.active);
  if (active && active.url && active.url !== "rooted://app/newtab.html") {
    // Internal pages are edited as their clean route; it navigates back to the
    // same page (RootedCanonicalUiUrl), so nothing is downgraded.
    const url = active.url.startsWith("rooted://") ? window.RootedUI.cleanUiUrl(active.url) : active.url;
    if (e.target.value !== url) e.target.value = url;
  }
  e.target.select();
});
// BUGS-r8955 §8: a click focuses the field (select-all) and the same press
// then drops a caret, so the selection vanished instantly. Like Chrome, a
// plain click that focused the omnibox keeps the whole URL selected; a drag
// selection and clicks inside an already-focused field behave normally.
let omniboxPointerFocus = false;
$("omnibox").addEventListener("mousedown", (e) => {
  omniboxPointerFocus = document.activeElement !== e.currentTarget;
});
$("omnibox").addEventListener("mouseup", (e) => {
  const o = e.currentTarget;
  if (omniboxPointerFocus && o.selectionStart === o.selectionEnd) {
    e.preventDefault();
    o.select();
  }
  omniboxPointerFocus = false;
});
$("omnibox").addEventListener("keydown", (e) => {
  if (!(
    e.key === "F12" ||
    (e.ctrlKey && !e.altKey && !e.shiftKey && ["t", "w", "l"].includes(e.key.toLowerCase()))
  ))
    e.stopPropagation();
});

$("back").onclick = () => cmd({ cmd: "back" });
$("forward").onclick = () => cmd({ cmd: "forward" });
$("reload").onclick = () => {springPulse($("reload"),"spring-spin");cmd({ cmd: "reload" });};
$("newtab").onclick = () => cmd({ cmd: "newTab", url: "" });

// TLS indicator is embedded inside the omnibox. Internal/rooted pages have
// none, https gets a green closed lock, http gets a red open lock.
function lockSvg(open) {
  const ns = "http://www.w3.org/2000/svg";
  const svg = document.createElementNS(ns, "svg");
  svg.setAttribute("viewBox", "0 0 16 16");
  const body = document.createElementNS(ns, "rect");
  body.setAttribute("x", "3.2");
  body.setAttribute("y", "7");
  body.setAttribute("width", "9.6");
  body.setAttribute("height", "7.2");
  body.setAttribute("rx", "1.5");
  body.setAttribute("fill", "none");
  body.setAttribute("stroke", "currentColor");
  body.setAttribute("stroke-width", "1.4");
  svg.appendChild(body);
  const shackle = document.createElementNS(ns, "path");
  shackle.setAttribute(
    "d",
    open ? "M6 7V5.6C6 3.7 7.2 2.2 9 2.2c1.5 0 2.4.8 2.8 1.7" : "M5.2 7V5.3a2.8 2.8 0 0 1 5.6 0V7",
  );
  shackle.setAttribute("fill", "none");
  shackle.setAttribute("stroke", "currentColor");
  shackle.setAttribute("stroke-width", "1.4");
  shackle.setAttribute("stroke-linecap", "round");
  svg.appendChild(shackle);
  return svg;
}

// Only retain presentation state, not a reference to any tab snapshot.
let lastConnection, connectionLocale;
function renderSecurity(active) {
  const icon = $("security-icon");
  if (!icon) return;
  const url = (active && active.url) || "";
  const secure = url.startsWith("https://");
  const insecure = url.startsWith("http://");
  const mode = secure ? "https" : insecure ? "http" : "hidden";
  const locale = globalThis.RootedI18n?.locale;
  if (lastConnection === mode && connectionLocale === locale) return;
  if (lastConnection !== mode) {
    icon.hidden = mode === "hidden";
    icon.classList.toggle("secure", secure);
    icon.classList.toggle("insecure", insecure);
    if (icon.hidden) icon.replaceChildren();
    else icon.replaceChildren(lockSvg(insecure));
    lastConnection = mode;
  }
  connectionLocale = locale;
  icon.title = secure
    ? (globalThis.RootedI18n?.t('index.secureConnectionHttps') ?? "Защищённое соединение (HTTPS)")
    : insecure
      ? (globalThis.RootedI18n?.t('index.notSecureHttp') ?? "Соединение не защищено (HTTP)")
      : "";
}
$("security-icon").onclick = () => {
  springPulse($("security-icon"));
  const t = state.tabs.find((x) => x.id === state.active);
  // Only an explicit click on the red open lock upgrades the URL.
  if (t && t.url.startsWith("http://")) {
    cmd({ cmd: "navigate", url: t.url.replace(/^http:/, "https:") });
  }
};

// Bookmark star at the omnibox right edge; the tab's "star" flag comes in
// the tabs event, so the glyph is always in sync with C++ after a toggle.
let lastStar, starLocale;
function renderStar(active) {
  const star = $("star");
  if (!star) return;
  const url = (active && active.url) || "";
  const bookmarkable = url && !url.startsWith("rooted://app/newtab");
  const mode = bookmarkable ? !!active.star : null;
  const locale = globalThis.RootedI18n?.locale;
  if (mode === lastStar && locale === starLocale) return;
  lastStar = mode;
  starLocale = locale;
  if (star.hidden !== !bookmarkable) star.hidden = !bookmarkable;
  if (!bookmarkable) return;
  if (star.dataset.icon !== "star" || !star.firstElementChild) window.RootedUI.buttonIcon(star, "star");
  star.classList.toggle("on", !!active.star);
  star.title = active.star ? (globalThis.RootedI18n?.t('index.removeBookmarkLabelAction') ?? "Убрать из закладок") : (globalThis.RootedI18n?.t('index.bookmarkThisPage') ?? "В закладки");
  star.setAttribute("aria-label", star.title);
  star.setAttribute("aria-pressed", String(!!active.star));
}
$("star").onclick = () => {
  const t = state.tabs.find((x) => x.id === state.active);
  if (t && t.url && !t.url.startsWith("rooted://app/newtab")) {
    if(!t.star)springPulse($("star"));
    cmd({ cmd: "bookmarkToggle", url: t.url, title: t.title || "", fav: t.fav || "" });
  }
};

/* window caption buttons + draggable strip */
$("menubtn").onclick = () => cmd({ cmd: "menuToggle", anchor: anchorOf("menubtn") });
$("minbtn").onclick = () => cmd({ cmd: "minimize" });
$("maxbtn").onclick = () => cmd({ cmd: "maxOrRestore" });
$("closebtn").onclick = () => cmd({ cmd: "closeWindow", anchor: anchorOf("closebtn") });

$("tabstrip").addEventListener("mousedown", (e) => {
  if (e.button !== 0) return;
  if (e.target.closest(".tab, button, #wincontrols")) return;
  cmd({ cmd: "dragWindow" });
});
$("tabstrip").addEventListener("dblclick", (e) => {
  if (e.target.closest(".tab, button, #wincontrols")) return;
  cmd({ cmd: "maxOrRestore" });
});
// Hotfix 5: in the sidebar / bottom layouts the empty parts of the window
// row, the toolbar and the sidebar itself move the window as well.
function shellDragTarget(e){
  const pos=document.documentElement.dataset.rootedTabs;
  if(pos!=="left"&&pos!=="right"&&pos!=="bottom")return false;
  const t=e.target;
  return t===document.body||t.id==="wincontrols"||t.id==="toolbar";
}
document.addEventListener("mousedown",(e)=>{if(e.button===0&&shellDragTarget(e))cmd({cmd:"dragWindow"});});
document.addEventListener("dblclick",(e)=>{if(shellDragTarget(e))cmd({cmd:"maxOrRestore"});});

document.addEventListener("keydown", (e) => {
  if (e.repeat) return; // no tab spam on key hold
  if (e.key === "F12") {
    cmd({ cmd: "devtools" });
    e.preventDefault();
    return;
  }
  if (e.ctrlKey && !e.altKey && !e.shiftKey) {
    const k = e.key.toLowerCase();
    if (k === "t") {
      cmd({ cmd: "newTab", url: "" });
      e.preventDefault();
    } else if (k === "w") {
      const t = state.tabs.find((x) => x.id === state.active);
      if (t) closeTab(t, null);
      e.preventDefault();
    } else if (k === "l") {
      const o = $("omnibox");
      o.focus();
      o.select();
      e.preventDefault();
    }
  }
});

$("downloadsbtn").onclick = () => cmd({cmd:"downloadsToggle",anchor:anchorOf("downloadsbtn")});
// Ф4 / V6.7 — блокировщик раскрывает меню сайта под кнопкой (как в Brave), а не
// уводит на отдельную вкладку. Полная страница остаётся: Ctrl/Shift-клик,
// средняя кнопка или ссылка «Все настройки блокировщика» в самом меню.
function openShieldsPage() {
  const t = state.tabs.find((x) => x.id === state.active);
  const url = (t && t.url) || "";
  cmd({cmd:"newTab", url:"rooted://shields" + (/^https?:/i.test(url) ? "?site=" + encodeURIComponent(url) : "")});
}
$("shieldsbtn").onclick = (e) => {
  if (e && (e.ctrlKey || e.metaKey || e.shiftKey)) { openShieldsPage(); return; }
  cmd({cmd:"shieldsToggle",anchor:anchorOf("shieldsbtn")});
};
$("shieldsbtn").onauxclick = (e) => {
  if (e && e.button === 1) { e.preventDefault(); openShieldsPage(); }
};
let badgeRequest = null, badgeOwner = null, lastBadge;
function sameBadgeTarget(target, tab) {
  return !!target && !!tab && target.id === tab.id && target.url === tab.url;
}
function clearBadge() {
  badgeOwner = null;
  renderBadge({count:0, off:false, host:""});
}
function renderBadge({count, off, host}) {
  const b = $("shieldsbtn");
  if (!b) return;
  const locale = globalThis.RootedI18n?.locale;
  if (lastBadge && lastBadge.count === count && lastBadge.off === off &&
      lastBadge.host === host && lastBadge.locale === locale) return;
  lastBadge = {count, off, host, locale};
  const text = count ? (count > 99 ? "99+" : String(count)) : "";
  if (b.dataset.count !== text) b.dataset.count = text;
  b.classList.toggle("off", off);
  b.title = off
    ? (globalThis.RootedI18n?.t('index.shieldsIsOffFor') ?? "Защита выключена для ") + (host || (globalThis.RootedI18n?.t('index.thisSite') ?? "этого сайта"))
    : count ? (globalThis.RootedI18n?.t('index.blockedOnThisSite') ?? "Заблокировано на этом сайте: ") + count
        : (globalThis.RootedI18n?.t('index.shieldsAdsAndTrackers') ?? "Блокировщик — реклама и трекеры");
  b.setAttribute("aria-label", b.title);
}
async function refreshShields() {
  if (!$("shieldsbtn")) return;
  const t = state.tabs.find((x) => x.id === state.active);
  const url = (t && t.url) || "";
  // Coalesce to one outstanding query. Once superseded, even a 1→2→1
  // transition must not let the first answer become current again.
  if (badgeRequest) {
    if (!sameBadgeTarget(badgeRequest, t)) {
      badgeRequest.superseded = true;
      clearBadge();
    }
    return;
  }
  if (!/^https?:/i.test(url)) { clearBadge(); return; }
  const request = badgeRequest = {id:t.id, url, superseded:false};
  try {
    const info = await window.RootedUI.json({cmd:"shieldsBadge", url});
    if (request.superseded || state.active !== request.id) return;
    badgeOwner = request;
    // total also includes tracking parameters and HTTPS upgrades, not blocks.
    const count = Number(info.blocked != null ? info.blocked : info.count) || 0;
    const off = info.shields === false;
    renderBadge({count, off, host:off ? info.host || "" : ""});
  } catch (_) {
    if (!sameBadgeTarget(badgeOwner, t)) clearBadge();
  } finally {
    badgeRequest = null;
    if (request.superseded || state.active !== request.id) refreshShields();
  }
}
setInterval(refreshShields, 4000);
// Переключили блокировщик в меню — бейдж не ждёт следующего опроса.
addEventListener("rooted-native", (e) => {
  if (e.detail && e.detail.type === "shieldsChanged") refreshShields();
});
$("aibtn").onclick = () => cmd({cmd:"aiToggle",anchor:anchorOf("aibtn")});
cmd({ cmd: "ready" });

function labelUnread() {
  const b = $("aibtn");
  if (!b || b.dataset.unread === undefined) return;
  const n = Number(b.dataset.unread);
  b.setAttribute("aria-label",n?(globalThis.RootedI18n?.t('index.newAiReplies') ?? "ИИ: новых ответов ")+n:(globalThis.RootedI18n?.t('index.aiAssistant') ?? "ИИ-помощник"));
  b.title = n?(globalThis.RootedI18n?.t('index.newReplies') ?? "Новых ответов: ")+n:(globalThis.RootedI18n?.t('index.aiAssistantCtrlShiftA') ?? "ИИ-помощник (Ctrl+Shift+A)");
}
addEventListener("rooted-native",e=>{
  if (e.detail?.type !== "aiUnread") return;
  const b = $("aibtn");
  if (!b) return;
  const n = Number(e.detail.count) || 0;
  b.dataset.unread = n ? String(n) : "";
  labelUnread();
});

// Variant B — spring. Native strip geometry remains unchanged.
function springPulse(node,cls="spring-pop"){
 if(!tabMotion())return;
 node.classList.remove(cls);void node.offsetWidth;node.classList.add(cls);
 setTimeout(()=>node.classList.remove(cls),650);
}
for(const id of ["back","forward"]){const button=$(id);const echo=document.createElement("span");echo.className="nav-echo";echo.setAttribute("aria-hidden","true");echo.innerHTML=button.innerHTML;button.append(echo);}

// V6.1: keep the selected tab visible; wheel and buttons reach overflow tabs.
const tabViewport=$('tabs');
const tabBefore=document.createElement('button'),tabAfter=document.createElement('button');
function labelTabArrows() {
  tabBefore.title = globalThis.RootedI18n?.t("index.previousTabs") ?? "Предыдущие вкладки";
  tabAfter.title = globalThis.RootedI18n?.t("index.nextTabs") ?? "Следующие вкладки";
  for (const control of [tabBefore, tabAfter]) control.setAttribute("aria-label", control.title);
}
labelTabArrows();
addEventListener("rooted-locale", labelTabArrows);
for(const [b,sign] of [[tabBefore,-1],[tabAfter,1]]){
 b.type='button';b.className='tabs-scroll';b.textContent=sign<0?'‹':'›';b.hidden=true;
 b.onclick=()=>tabViewport.scrollBy({left:sign*Math.max(120,tabViewport.clientWidth*.7),behavior:tabMotion()?'smooth':'instant'});
}
tabViewport.before(tabBefore);tabViewport.after(tabAfter);
let tabsFrame=0, previousActive, previousCount, revealFrame=0;
function scheduleTabReveal() {
  if (revealFrame) return;
  revealFrame = requestAnimationFrame(() => {
    revealFrame = 0;
    // A newer snapshot may already have arrived but not rendered. Do not
    // scroll back to an obsolete selection before that render runs.
    if (previousActive === state.active && previousCount === state.tabs.length) revealActiveTab();
  });
}
function verticalTabs(){const value=document.documentElement.dataset.rootedTabs;return value==="left"||value==="right";}
function syncTabStrip(){
 cancelAnimationFrame(tabsFrame);tabsFrame=requestAnimationFrame(()=>{
  const vertical=verticalTabs();
  if(vertical){
   if (!tabBefore.hidden) tabBefore.hidden=true;
   if (!tabAfter.hidden) tabAfter.hidden=true;
   for(const tab of tabViewport.children)tab.classList.toggle('compact',false);
  }
  else{
   // Real overflow, not a tab-count estimate: the count also included tabs
   // still closing, so one remaining tab could keep the arrows. With arrows
   // shown, keep them unless the tabs fit into the space the arrows take.
   const overflow=tabViewport.scrollWidth-tabViewport.clientWidth,needed=tabViewport.children.length>1&&overflow>(tabBefore.hidden?1:48);
   if (tabBefore.hidden !== !needed) tabBefore.hidden=!needed;
   if (tabAfter.hidden !== !needed) tabAfter.hidden=!needed;
   for(const tab of tabViewport.children)tab.classList.toggle('compact',tab.getBoundingClientRect().width<76);
   const start=tabViewport.scrollLeft<2, end=tabViewport.scrollLeft+tabViewport.clientWidth>=tabViewport.scrollWidth-2;
   if (tabBefore.disabled !== start) tabBefore.disabled=start;
   if (tabAfter.disabled !== end) tabAfter.disabled=end;
  }
 });
}
function revealActiveTab(){if(dragCtx)return;const tab=tabViewport.querySelector('.tab.active');if(!tab)return;const a=tab.getBoundingClientRect(),b=tabViewport.getBoundingClientRect();if(verticalTabs()){if(a.top<b.top)tabViewport.scrollTop-=b.top-a.top;else if(a.bottom>b.bottom)tabViewport.scrollTop+=a.bottom-b.bottom;}else{if(a.left<b.left)tabViewport.scrollLeft-=b.left-a.left;else if(a.right>b.right)tabViewport.scrollLeft+=a.right-b.right;}}
tabViewport.addEventListener('wheel',e=>{if(e.ctrlKey)return;if(verticalTabs()){if(tabViewport.scrollHeight<=tabViewport.clientHeight+1)return;e.preventDefault();tabViewport.scrollTop+=e.deltaY;}else{if(tabViewport.scrollWidth<=tabViewport.clientWidth+1)return;e.preventDefault();tabViewport.scrollLeft+=Math.abs(e.deltaX)>Math.abs(e.deltaY)?e.deltaX:e.deltaY;}},{passive:false});
// Bookmarks bar: the mouse wheel scrolls it sideways while hovered (no drag needed).
(()=>{const bar=$("bookmarksbar");if(!bar)return;bar.addEventListener('wheel',e=>{if(e.ctrlKey||bar.scrollWidth<=bar.clientWidth+1)return;const d=Math.abs(e.deltaX)>Math.abs(e.deltaY)?e.deltaX:e.deltaY;if(!d)return;e.preventDefault();bar.scrollLeft+=e.deltaMode===1?d*32:d;},{passive:false});})();
tabViewport.addEventListener('scroll',syncTabStrip,{passive:true});
window.__rootedSyncTabStrip=()=>syncTabStrip();  // after render: arrows only
// Tab context menu: the native side builds it (context_menu.cc) for the tab
// reported here on the right-button press; elsewhere in the chrome there is no
// page menu (Back / Print / View source), text fields keep Cut / Copy / Paste.
document.addEventListener('pointerdown',e=>{if(e.button!==2)return;const tab=e.target.closest?.('#tabs .tab');cmd({cmd:'tabContextTarget',id:tab?+tab.dataset.id:0});},true);
document.addEventListener('contextmenu',e=>{const tab=e.target.closest?.('#tabs .tab');if(tab){if(e.button!==2)cmd({cmd:'tabContextTarget',id:+tab.dataset.id});return;}if(!e.target.closest?.('input,textarea,[contenteditable="true"]'))e.preventDefault();},true);
new ResizeObserver(()=>{syncTabStrip();scheduleTabReveal();}).observe(tabViewport);
new MutationObserver(syncTabStrip).observe(tabViewport,{childList:true});
new MutationObserver(()=>{syncTabStrip();scheduleTabReveal()}).observe(document.documentElement,{attributes:true,attributeFilter:['data-rooted-tabs','style']});
addEventListener('resize',()=>{syncTabStrip();scheduleTabReveal()},{passive:true});
syncTabStrip();

// Stable viewport capture survives native state updates and DOM reordering.
function tabMotion(){
 if(matchMedia('(prefers-reduced-motion: reduce)').matches||document.documentElement.dataset.motion==='none')return false;
 try{const design=window.RootedDesign?.get?.();const motion={...design?.motion,...design?.scopes?.chrome?.motion};if(motion.enabled===false||motion.reducedMotion==='reduce')return false;}catch{}
 return true;
}
function beginTabPress(e,t,chip){
 if(e.button!==0||!e.isPrimary||e.target.closest('button')||t._closing)return;
 if(dragCtx)finishTabGesture(true);e.preventDefault();e.stopPropagation();const r=chip.getBoundingClientRect();
 dragCtx={id:t.id,chip,pointer:e.pointerId,startX:e.clientX,startY:e.clientY,latestX:e.clientX,latestY:e.clientY,screenX:e.screenX,screenY:e.screenY,grabX:e.clientX-r.left,grabY:e.clientY-r.top,width:r.width,height:r.height,moved:false,released:false,frame:0};
 try{tabViewport.setPointerCapture(e.pointerId);}catch{finishTabGesture(true);return;}chip.focus({preventScroll:true});
}
function startTabDrag(ctx){
 ctx.moved=true;const ghost=ctx.chip.cloneNode(true);ctx.ghost=ghost;ghost.classList.remove('drag-source','closing');ghost.classList.add('drag-ghost');ghost.removeAttribute('role');ghost.removeAttribute('tabindex');ghost.setAttribute('aria-hidden','true');
 ghost.style.width=ctx.width+'px';ghost.style.height=ctx.height+'px';ghost.querySelectorAll('button').forEach(b=>{b.disabled=true;b.tabIndex=-1;});ctx.chip.classList.add('drag-source');document.body.classList.add('tab-dragging');document.body.append(ghost);
 for(const chip of tabViewport.children){chip.classList.toggle('active',Number(chip.dataset.id)===ctx.id);chip.setAttribute('aria-selected',String(Number(chip.dataset.id)===ctx.id));}
 state.active=ctx.id;cmd({cmd:'activateTab',id:ctx.id,focus:false});paintTabDrag(ctx);ctx.frame=requestAnimationFrame(()=>dragTabFrame(ctx));
 if(window.RootedUI.native){
   ctx.native=true; // Set before releasing capture / CEF focus events.
   try{if(tabViewport.hasPointerCapture(ctx.pointer))tabViewport.releasePointerCapture(ctx.pointer);}catch{}
   window.RootedUI.query({cmd:'beginTabDrag',id:ctx.id,width:Math.round(ctx.width),height:Math.round(ctx.height),grabX:Math.round(ctx.grabX),grabY:Math.round(ctx.grabY)}).then(raw=>{
     if(dragCtx!==ctx)return;
     if(JSON.parse(raw||'{}').native){ctx.ghost.hidden=true;}
     else{ctx.native=false;clearTabGesture(ctx);}
   }).catch(()=>{if(dragCtx===ctx){cmd({cmd:'cancelTabDrag'});ctx.native=false;clearTabGesture(ctx);}});
 }
}
function paintTabDrag(ctx){ctx.transform=`translate3d(${ctx.latestX-ctx.grabX}px,${ctx.latestY-ctx.grabY}px,0)`;ctx.ghost.style.transform=ctx.transform;ctx.detaching=verticalTabs()?(ctx.latestX<0||ctx.latestX>=innerWidth||ctx.latestY<0||ctx.latestY>=innerHeight):(ctx.latestY<0||ctx.latestY>=$('toolbar').getBoundingClientRect().bottom||ctx.latestX<0||ctx.latestX>=innerWidth);ctx.ghost.classList.toggle('detaching',ctx.detaching);}
function placeTabSlot(ctx){
 const vertical=verticalTabs(),bounds=tabViewport.getBoundingClientRect();
 // Layout offsets deliberately exclude the neighbours' in-flight FLIP transforms.
 const scroll=vertical?tabViewport.scrollTop:tabViewport.scrollLeft;
 const leading=(vertical?ctx.latestY-ctx.grabY-bounds.top:ctx.latestX-ctx.grabX-bounds.left)+scroll;
 const size=vertical?ctx.height:ctx.width,children=[...tabViewport.children];
 const start=c=>vertical?c.offsetTop:c.offsetLeft,extent=c=>vertical?c.offsetHeight:c.offsetWidth;
 let index=children.indexOf(ctx.chip);if(index<0)return;
 const original=index;
 const canReverse=direction=>!ctx.slotDirection||ctx.slotDirection===direction||
   (leading-ctx.slotAnchor)*direction>=ctx.slotDeadband;
 const crosses=(c,direction)=>direction>0?leading+size>=start(c)+.4*Math.min(size,extent(c)):
   leading<=start(c)+extent(c)-.4*Math.min(size,extent(c));
 let direction=0;
 if(index+1<children.length&&canReverse(1)&&crosses(children[index+1],1))direction=1;
 else if(index>0&&canReverse(-1)&&crosses(children[index-1],-1))direction=-1;
 if(!direction)return;
 // Choose the final slot from the old layout in one pass: fast drags may skip
 // several tabs, but one frame must never swap forwards and then backwards.
 let neighbour;
 while(index+direction>=0&&index+direction<children.length&&crosses(children[index+direction],direction)){
   neighbour=children[index+direction];index+=direction;
 }
 if(index===original)return;
 const others=children.filter(c=>c!==ctx.chip),old=new Map(others.map(c=>[c,vertical?c.getBoundingClientRect().top:c.getBoundingClientRect().left]));
 for(const c of others)c.getAnimations().forEach(a=>a.cancel());
 tabViewport.insertBefore(ctx.chip,direction>0?(children[index+1]||null):children[index]);
 ctx.slotDirection=direction;ctx.slotAnchor=leading;ctx.slotDeadband=Math.max(4,.2*Math.min(size,extent(neighbour)));
 if(tabMotion())for(const c of others){const delta=old.get(c)-(vertical?c.getBoundingClientRect().top:c.getBoundingClientRect().left);if(Math.abs(delta)>.5)c.animate([{transform:vertical?`translateY(${delta}px)`:`translateX(${delta}px)`},{transform:vertical?'translateY(0)':'translateX(0)'}],{duration:170,easing:'cubic-bezier(.2,.8,.2,1)'});}
}
function dragTabFrame(ctx){
 if(dragCtx!==ctx||ctx.released)return;if(!ctx.chip.isConnected){finishTabGesture(true);return;}
 const now=performance.now(),step=ctx.lastFrame?Math.min(34,now-ctx.lastFrame)/16.667:1;ctx.lastFrame=now;paintTabDrag(ctx);
 if(!ctx.detaching){const r=tabViewport.getBoundingClientRect(),edge=28,vertical=verticalTabs();const point=vertical?ctx.latestY:ctx.latestX,start=vertical?r.top:r.left,end=vertical?r.bottom:r.right;const speed=point<start+edge?-Math.min(18,(start+edge-point)*.45):point>end-edge?Math.min(18,(point-end+edge)*.45):0;if(speed){if(vertical)tabViewport.scrollTop+=speed*step;else tabViewport.scrollLeft+=speed*step;}placeTabSlot(ctx);}
 ctx.frame=requestAnimationFrame(()=>dragTabFrame(ctx));
}
function clearTabGesture(ctx){
 if(dragCtx!==ctx)return;if(ctx.native&&!ctx.nativeEnded)cmd({cmd:'cancelTabDrag'});dragCtx=null;cancelAnimationFrame(ctx.frame);clearTimeout(ctx.settleTimer);ctx.ghost?.getAnimations().forEach(a=>a.cancel());ctx.ghost?.remove();ctx.chip.classList.remove('drag-source');document.body.classList.remove('tab-dragging');
 if(tabViewport.hasPointerCapture(ctx.pointer))try{tabViewport.releasePointerCapture(ctx.pointer);}catch{}render();syncTabStrip();
}
function finishTabGesture(cancel=false,e){
 const ctx=dragCtx;if(!ctx)return;if(ctx.native&&!ctx.nativeEnded){if(cancel)cmd({cmd:'cancelTabDrag'});return;}if(ctx.released){if(cancel)clearTabGesture(ctx);return;}
 if(e){ctx.latestX=e.clientX;ctx.latestY=e.clientY;ctx.screenX=e.screenX;ctx.screenY=e.screenY;}
 if(ctx.moved&&!cancel){paintTabDrag(ctx);if(!ctx.detaching)placeTabSlot(ctx);}ctx.released=true;cancelAnimationFrame(ctx.frame);
 if(tabViewport.hasPointerCapture(ctx.pointer))try{tabViewport.releasePointerCapture(ctx.pointer);}catch{}
 if(cancel){clearTabGesture(ctx);return;}if(!ctx.moved){state.active=ctx.id;cmd({cmd:'activateTab',id:ctx.id});clearTabGesture(ctx);return;}
 if(ctx.detaching){cmd({cmd:'moveTabOut',id:ctx.id,x:Math.round(ctx.screenX),y:Math.round(ctx.screenY)});clearTabGesture(ctx);return;}
 const alive=new Map(state.tabs.map(t=>[t.id,t])),order=[...tabViewport.children].map(c=>Number(c.dataset.id)).filter(id=>alive.has(id));for(const t of state.tabs)if(!order.includes(t.id))order.push(t.id);state.tabs=order.map(id=>alive.get(id));cmd({cmd:'reorderTabs',order});
 const destination=ctx.chip.getBoundingClientRect();if(ctx.ghost&&tabMotion()){const animation=ctx.ghost.animate([{transform:ctx.transform},{transform:`translate3d(${destination.left}px,${destination.top}px,0)`}],{duration:130,easing:'cubic-bezier(.2,.8,.2,1)',fill:'forwards'});animation.finished.then(()=>clearTabGesture(ctx),()=>clearTabGesture(ctx));ctx.settleTimer=setTimeout(()=>clearTabGesture(ctx),200);}else clearTabGesture(ctx);
}
document.addEventListener('pointermove',e=>{const ctx=dragCtx;if(!ctx||ctx.native||ctx.pointer!==e.pointerId||ctx.released)return;if(!(e.buttons&1)){finishTabGesture(true);return;}ctx.latestX=e.clientX;ctx.latestY=e.clientY;ctx.screenX=e.screenX;ctx.screenY=e.screenY;if(!ctx.moved&&Math.hypot(e.clientX-ctx.startX,e.clientY-ctx.startY)>=5)startTabDrag(ctx);});
document.addEventListener('pointerup',e=>{if(dragCtx?.pointer===e.pointerId)finishTabGesture(false,e);});
document.addEventListener('pointercancel',e=>{if(dragCtx?.pointer===e.pointerId&&!dragCtx.native)finishTabGesture(true);});
tabViewport.addEventListener('lostpointercapture',e=>{if(dragCtx?.pointer===e.pointerId&&!dragCtx.native&&!dragCtx.released)finishTabGesture(true);});
document.addEventListener('keydown',e=>{if(e.key==='Escape'&&dragCtx){e.preventDefault();e.stopPropagation();finishTabGesture(true);}},{capture:true});
addEventListener('blur',()=>{if(dragCtx&&!dragCtx.native)finishTabGesture(true);});
// Private window (shell.cc SetIncognito → index.html?private=1): a clear,
// persistent marker next to the address bar; nothing from this window is
// written to history, session or the jump list.
function labelPrivateBadge(badge) {
  badge.title = (globalThis.RootedI18n?.t('index.privateWindowHistoryCookiesAndCacheAre') ?? "Приватное окно: история, cookies и кэш не сохраняются после закрытия");
  badge.querySelector('span').textContent = (globalThis.RootedI18n?.t('index.private') ?? "Приватно");
}
if (new URLSearchParams(location.search).get("private") === "1") {
  document.documentElement.dataset.private = "1";
  const mark = () => {
    const wrap = document.getElementById("url-wrap");
    if (!wrap || document.getElementById("private-badge")) return;
    const badge = document.createElement("span");
    badge.id = "private-badge";
    badge.innerHTML = '<svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M3 12s3.5-6 9-6 9 6 9 6-3.5 6-9 6-9-6-9-6Z"/><path d="m4 4 16 16"/></svg><span></span>';
    labelPrivateBadge(badge);
    wrap.parentNode.insertBefore(badge, wrap);
  };
  if (document.readyState === "loading") addEventListener("DOMContentLoaded", mark, { once: true });
  else mark();
}

// Audio visualizer beside the omnibox: spectrum in the free toolbar space
// while a tab plays sound. Frames come from audio_visualizer.cc / the page
// analyser (~30/s); Settings → «Визуализация звука» turns it off.
// Design API: chrome.audioViz(.left/.right/.single) + --rooted-audio-viz-* vars.
// Modules: window.RootedAudioViz.registerStyle/subscribe (docs/AUDIO-VISUALIZER-API.md).
window.RootedAudioViz=(()=>{
 const bar=$("toolbar"),wrap=$("url-wrap");if(!bar||!wrap)return null;
 const mk=cls=>{const c=document.createElement('canvas');c.className='audio-viz '+cls;c.setAttribute('aria-hidden','true');c.hidden=true;bar.append(c);return c;};
 const canvases=[mk('audio-viz-left'),mk('audio-viz-right')],single=mk('audio-viz-single'),all=[...canvases,single];
 const ID=/^[a-z0-9][a-z0-9_-]{0,31}$/,PLACEMENTS=['sides','left','right','under','behind'];
 let target=[],levels=[],lastFrame=0,raf=0,cfgAt=0,cfgSig='',layoutSig='',level=1,win=1;
 let cfg={style:'',color:'#7ee0b0',placement:'sides',width:180,gap:8,height:0,opacity:1,step:4,bar:2,round:'',radius:3};
 const custom=new Map(),subs=new Set();
 const enabled=()=>state.audioViz!==false&&tabMotion()&&!verticalTabs();
 const num=(cs,name,def,lo,hi)=>{const v=parseFloat(cs.getPropertyValue(name));return Number.isFinite(v)?Math.max(lo,Math.min(hi,v)):def;};
 const str=(cs,name)=>cs.getPropertyValue(name).trim().replace(/^["']|["']$/g,'');
 // Theme / accent / module CSS can change while sound plays: re-read a few times a second.
 function readConfig(now){
  cfgAt=now;const cs=getComputedStyle(single),accent=getComputedStyle(wrap).getPropertyValue('--accent').trim()||getComputedStyle(document.documentElement).getPropertyValue('--accent').trim()||'#7ee0b0';
  const placement=str(cs,'--rooted-audio-viz-placement');
  cfg={style:str(cs,'--rooted-audio-viz-style').toLowerCase(),color:str(cs,'--rooted-audio-viz-color')||accent,placement:PLACEMENTS.includes(placement)?placement:'sides',
   width:num(cs,'--rooted-audio-viz-width',180,24,600),gap:num(cs,'--rooted-audio-viz-gap',8,0,64),height:num(cs,'--rooted-audio-viz-height',0,0,96),
   opacity:num(cs,'--rooted-audio-viz-opacity',placement==='behind'?.22:1,0,1),step:num(cs,'--rooted-audio-viz-step',4,1,32),bar:num(cs,'--rooted-audio-viz-bar',2,1,32),
   round:['none','top','both'].includes(str(cs,'--rooted-audio-viz-round'))?str(cs,'--rooted-audio-viz-round'):'',radius:num(cs,'--rooted-audio-viz-radius',3,0,32)};
  for(const c of all){const own=getComputedStyle(c);c._color=str(own,'--rooted-audio-viz-color')||cfg.color;c._alpha=num(own,'--rooted-audio-viz-opacity',cfg.opacity,0,1);}
  const sig=[cfg.placement,cfg.width,cfg.gap,cfg.height].join('|');if(sig!==cfgSig){cfgSig=sig;return true;}return false;
 }
 // Styles drawn from the toolbar's bottom edge over its whole height («Столбики», modules with fullHeight:true).
 const fullHeight=()=>{const id=styleId();return id==='columns'&&!custom.has(id)||!!custom.get(id)?.fullHeight;};
 // Where the omnibox and the other toolbar parts are now. Design API can reorder them
 // with CSS `order` (no resize of #toolbar), so draw() compares this a few times a second.
 function measure(){
  let sig=(fullHeight()?'T':'C')+bar.clientHeight;const rect=r=>'|'+Math.round(r.left)+','+Math.round(r.right)+','+Math.round(r.top)+','+Math.round(r.height);
  sig+=rect(wrap.getBoundingClientRect());
  for(const child of bar.children){if(child.classList.contains('audio-viz')||child===wrap||child.hidden)continue;sig+=rect(child.getBoundingClientRect());}
  return sig;
 }
 function place(){
  readConfig(performance.now());layoutSig=measure();
  const tb=bar.getBoundingClientRect(),w=wrap.getBoundingClientRect();let leftLimit=tb.left,rightLimit=tb.right;
  for(const child of bar.children){if(child.classList.contains('audio-viz')||child===wrap||child.hidden)continue;const r=child.getBoundingClientRect();if(!r.width)continue;if(r.right<=w.left+1)leftLimit=Math.max(leftLimit,r.right);else if(r.left>=w.right-1)rightLimit=Math.min(rightLimit,r.left);}
  const dpr=devicePixelRatio||1,p=cfg.placement,gap=cfg.gap;
  const size=(c,x,y,width,height,z)=>{c.hidden=width<24||height<2;if(c.hidden)return;Object.assign(c.style,{left:Math.round(x-tb.left)+'px',top:Math.round(y-tb.top)+'px',width:width+'px',height:height+'px',zIndex:z});const pw=Math.round(width*dpr),ph=Math.round(height*dpr);if(c.width!==pw||c.height!==ph){c.width=pw;c.height=ph;}};
  for(const c of all)c.hidden=true;
  if(p==='under'){const h=cfg.height||4;size(single,w.left+8,w.bottom-h-1,Math.floor(w.width-16),h,'1');}
  else if(p==='behind'){const a=Math.max(leftLimit+6,w.left-gap-cfg.width),b=Math.min(rightLimit-6,w.right+gap+cfg.width),tall=fullHeight(),h=cfg.height||(tall?bar.clientHeight:Math.round(w.height+8));size(single,a,tall?tb.top+bar.clientTop+bar.clientHeight-h:w.top+(w.height-h)/2,Math.floor(b-a),h,'0');}
  else{const tall=fullHeight(),h=cfg.height||(tall?bar.clientHeight:Math.max(12,Math.round(w.height+4))),y=tall?tb.top+bar.clientTop+bar.clientHeight-h:w.top+(w.height-h)/2;
   if(p!=='right'){const a=Math.max(leftLimit+6,w.left-gap-cfg.width);size(canvases[0],a,y,Math.floor(w.left-gap-a),h,'0');}
   if(p!=='left'){const b=Math.min(rightLimit-6,w.right+gap+cfg.width);size(canvases[1],w.right+gap,y,Math.floor(b-w.right-gap),h,'0');}}
 }
 // Settings → «Порядок частот» / «Затухание» / «Сила затухания» (audioVizOrder / audioVizFade / audioVizFadeStrength).
 const vizOrder=()=>state.audioVizOrder||'inner',vizFade=()=>state.audioVizFade||'out',vizStrength=()=>Number.isFinite(state.audioVizFadeStrength)?state.audioVizFadeStrength/100:.7;
 // «Скругление» (audioVizRound) of «Полоски»/«Столбики»: user setting > theme > none.
 const vizRound=()=>state.audioVizRound||cfg.round||'none';
 // Loudness 0..1 of the frame: level from audio_visualizer.cc / the page analyser × Windows volume.
 const vizLevel=()=>Math.max(0,Math.min(1,level*win));
 // Height = form (per-band AGC) × loudness, floored at 28 % so quiet sound keeps moving.
 // «Учитывать громкость» off (audioVizVolume): full height, only the form (as before 8.9.10.7).
 const vizSize=()=>state.audioVizVolume===false?1:Math.max(.28,vizLevel());
 // A bar with the current rounding: radius = min(w/2, h/2, --rooted-audio-viz-radius (3 px) × dpr).
 // mode top = only the upper end («Полоски» grow from the centre: their upper end), both = capsules.
 function barRect(g,x,y,w,h,mode,dpr){
  const m=mode||vizRound(),r=Math.max(0,Math.min(w/2,h/2,cfg.radius*(dpr||devicePixelRatio||1)));
  if(m==='none'||r<.5||typeof g.roundRect!=='function'){g.fillRect(x,y,w,h);return;}
  g.beginPath();g.roundRect(x,y,w,h,m==='both'?r:[r,r,0,0]);g.fill();
 }
 // Both halves are drawn (sides / under / behind) — ltr/rtl then span the whole width.
 const twoSided=()=>cfg.placement!=='left'&&cfg.placement!=='right';
 // Spectrum position 0..1 (0 = lowest band) of column k (0 = next to the omnibox / centre) out of count on side 0 (left) / 1 (right).
 function bandPos(k,count,side){
  const n=Math.max(1,count),o=vizOrder();
  if(o==='outer')return (n-1-k)/n;
  // «Басы по центру»: lowest band in the middle of each block, highs towards both of its ends.
  if(o==='center')return Math.min((n-1)/n,Math.abs(k-(n-1)/2)/(n/2));
  if(o!=='ltr'&&o!=='rtl')return k/n;
  // Screen position left → right; on the left half column 0 is its rightmost column.
  const both=twoSided(),width=both?2*n:n;
  const x=side===0?n-1-k:(both?n+k:k);
  return (o==='ltr'?x:width-1-x)/width;
 }
 // Value of column k (0 = next to the omnibox / centre) out of count, on |side| (default left).
 const at=(k,count,side=0)=>levels[Math.max(0,Math.min(levels.length-1,Math.floor(bandPos(k,count,side)*levels.length)))]||0;
 // Dimness 0..1 of column k (0 = brightest, next to the omnibox / centre) out of count.
 // out «К краям» (original look) · in «К адресной строке» · mid «От середины блока» ·
 // ends «К середине блока» · level «По громкости» · none.
 const fadeT=(k,count,side=0)=>{const f=vizFade(),n=Math.max(1,count),t=k/n;
  if(f==='none')return 0;if(f==='in')return 1-t;if(f==='level')return 1-Math.min(1,at(k,count,side)/.9);
  if(f==='mid'||f==='ends'){const d=Math.min(1,Math.abs(k+.5-n/2)/(n/2));return f==='mid'?d:1-d;}
  return t;};
 // Alpha multiplier 0..1 with «Сила затухания» (70% = the original look of bars/dots).
 const fadeA=(k,count,side)=>1-vizStrength()*fadeT(k,count,side);
 const rgbaCache=new Map(),probe=document.createElement('canvas').getContext('2d');
 function rgba(color,a){
  let rgb=rgbaCache.get(color);
  if(!rgb){probe.fillStyle='#000';probe.fillStyle=color;const v=String(probe.fillStyle),m=v.match(/^#([0-9a-f]{6})$/i);
   if(m)rgb=[0,2,4].map(i=>parseInt(m[1].slice(i,i+2),16)).concat(1);else{const p=v.match(/[\d.]+/g)||[0,0,0,1];rgb=[+p[0],+p[1],+p[2],p[3]==null?1:+p[3]];}
   if(rgbaCache.size>32)rgbaCache.clear();rgbaCache.set(color,rgb);}
  return 'rgba('+rgb[0]+','+rgb[1]+','+rgb[2]+','+Math.max(0,Math.min(1,a*rgb[3])).toFixed(3)+')';
 }
 // Gradient along the half (x = W next to the omnibox on the left half) following fadeA.
 const fade=(g,W,side,color)=>{if(vizFade()==='none'||!vizStrength())return color;const n=vizFade()==='level'?24:12,grad=g.createLinearGradient(side===0?W:0,0,side===0?0:W,0);
  for(let i=0;i<=n;i++)grad.addColorStop(i/n,rgba(color,fadeA(i,n,side)));return grad;};
 const BUILTIN={
  bars(g,W,H,side,dpr,color){const step=Math.max(1,Math.round(cfg.step*dpr)),bw=Math.max(1,Math.min(step,Math.round(cfg.bar*dpr))),count=Math.floor(W/step),a=g.globalAlpha;
   for(let k=0;k<count;k++){const v=at(k,count,side),h=Math.max(bw,Math.round(v*H*.9)),x=side===0?W-(k+1)*step:k*step;g.globalAlpha=a*.6*fadeA(k,count,side);barRect(g,x,Math.round((H-h)/2),bw,h,'',dpr);}},
  // «Столбики»: classic spectrum columns growing up from the toolbar's bottom edge.
  columns(g,W,H,side,dpr,color){const step=Math.max(2,Math.round((cfg.step+1)*dpr)),bw=Math.max(1,Math.min(step-1,Math.round((cfg.bar+1)*dpr))),count=Math.floor(W/step),a=g.globalAlpha,base=Math.max(1,Math.round(dpr));
   for(let k=0;k<count;k++){const v=at(k,count,side),h=Math.max(base,Math.round(v*H*.92)),x=side===0?W-(k+1)*step:k*step;g.globalAlpha=a*.7*fadeA(k,count,side);barRect(g,x,H-h,bw,h,'',dpr);}},
  wave(g,W,H,side,dpr,color){const count=Math.max(8,Math.floor(W/(cfg.step*dpr))),mid=H/2,pts=[];
   for(let k=0;k<=count;k++){const x=side===0?W-k*W/count:k*W/count;pts.push([x,Math.max(dpr,at(k,count,side)*H*.45)]);}
   g.fillStyle=fade(g,W,side,color);g.globalAlpha*=.55;g.beginPath();g.moveTo(pts[0][0],mid);
   for(let i=0;i<pts.length-1;i++){const [x0,y0]=pts[i],[x1,y1]=pts[i+1];g.quadraticCurveTo(x0,mid-y0,(x0+x1)/2,mid-(y0+y1)/2);}
   for(let i=pts.length-1;i>0;i--){const [x0,y0]=pts[i],[x1,y1]=pts[i-1];g.quadraticCurveTo(x0,mid+y0,(x0+x1)/2,mid+(y0+y1)/2);}
   g.closePath();g.fill();},
  dots(g,W,H,side,dpr,color){const step=Math.max(2,Math.round((cfg.step+1)*dpr)),size=Math.max(1,Math.min(step,Math.round(cfg.bar*dpr))),rows=Math.max(3,Math.floor(H/step)|1),count=Math.floor(W/step),half=(rows-1)/2,a=g.globalAlpha;
   for(let k=0;k<count;k++){const v=at(k,count,side),lit=Math.round(v*half),x=side===0?W-(k+1)*step:k*step;g.globalAlpha=a*.65*fadeA(k,count,side);
    for(let r=-lit;r<=lit;r++)g.fillRect(x,Math.round(H/2+r*step-size/2),size,size);}},
  line(g,W,H,side,dpr,color){const count=Math.max(8,Math.floor(W/(Math.max(1,cfg.step-1)*dpr))),mid=H/2;
   g.strokeStyle=fade(g,W,side,color);g.lineWidth=Math.max(1,cfg.bar*.7*dpr);g.lineJoin='round';g.beginPath();
   for(let k=0;k<=count;k++){const x=side===0?W-k*W/count:k*W/count,y=mid+(k%2?1:-1)*at(k,count,side)*H*.42;if(k)g.lineTo(x,y);else g.moveTo(x,y);}
   g.stroke();}
 };
 const LABELS={bars:(globalThis.RootedI18n?.t('index.bars') ?? "Полоски"),columns:(globalThis.RootedI18n?.t('index.columns') ?? "Столбики"),wave:(globalThis.RootedI18n?.t('index.wave') ?? "Волна"),dots:(globalThis.RootedI18n?.t('index.dots') ?? "Точки"),line:(globalThis.RootedI18n?.t('index.line') ?? "Линия")};
 function styleId(){let id=state.audioVizStyle||'bars';if(id==='theme')id=ID.test(cfg.style)?cfg.style:'bars';return custom.has(id)||BUILTIN[id]?id:'bars';}
 function publish(){try{localStorage.setItem('rooted.audioViz.styles',JSON.stringify([...custom].filter(([id])=>!BUILTIN[id]).map(([id,s])=>({id,label:s.label}))));}catch{}}
 function paint(g,W,H,side,dpr,color,id,time){
  const s=custom.get(id);
  if(!s){(BUILTIN[id]||BUILTIN.bars)(g,W,H,side,dpr,color);return;}
  try{s.draw(g,{width:W,height:H,dpr,side:side===0?'left':'right',levels:levels.slice(),bands:target.slice(),color,time,at:(k,count)=>at(k,count,side),fade:(k,count)=>fadeT(k,count,side),alpha:(k,count)=>fadeA(k,count,side),fadeStrength:Math.round(vizStrength()*100),order:vizOrder(),fadeMode:vizFade(),fullHeight:fullHeight(),step:cfg.step,bar:cfg.bar,placement:cfg.placement,
   round:vizRound(),radius:cfg.radius,drawBar:(x,y,w,h)=>barRect(g,x,y,w,h,'',dpr),roundRect:(x,y,w,h,mode)=>barRect(g,x,y,w,h,['none','top','both'].includes(mode)?mode:vizRound(),dpr)});s.errors=0;}
  catch(e){console.warn('RootedAudioViz style "'+id+'" failed',e);if(++s.errors>=3){custom.delete(id);publish();}}
 }
 function draw(now){
  raf=0;const stale=now-lastFrame>250;let alive=false;
  if(now-cfgAt>300&&(readConfig(now)|measure()!==layoutSig))place();
  const size=vizSize();
  for(let i=0;i<target.length;i++){const goal=stale?0:(target[i]||0)*size,cur=levels[i]||0;levels[i]=goal>cur?cur+(goal-cur)*.55:cur+(goal-cur)*.12;if(levels[i]>.01)alive=true;}
  const id=styleId(),dpr=devicePixelRatio||1;
  for(const c of all){if(c.hidden)continue;const g=c.getContext('2d'),W=c.width,H=c.height;g.setTransform(1,0,0,1,0,0);g.clearRect(0,0,W,H);if(!levels.length)continue;
   const halves=c===single?[[0,Math.floor(W/2)],[1,Math.ceil(W/2)]]:[[c===canvases[0]?0:1,W]];
   for(const [side,hw] of halves){g.save();if(c===single){const x0=side===0?0:W-hw;g.beginPath();g.rect(x0,0,hw,H);g.clip();g.translate(x0,0);}
    g.globalAlpha=c._alpha??cfg.opacity;g.fillStyle=g.strokeStyle=c._color||cfg.color;paint(g,hw,H,side,dpr,c._color||cfg.color,id,now);g.restore();}}
  for(const c of all)c.classList.toggle('live',alive);
  if(subs.size){const info={bands:target.slice(),levels:levels.slice(),time:now,live:alive,style:id};for(const fn of subs){try{fn(info);}catch(e){console.warn('RootedAudioViz subscriber failed',e);subs.delete(fn);}}}
  if(alive||!stale)raf=requestAnimationFrame(draw);else{levels=[];target=[];}
 }
 {const ro=new ResizeObserver(()=>place());ro.observe(bar);ro.observe(wrap);}addEventListener('resize',()=>place(),{passive:true});
 publish();
 return Object.freeze({
  // meta: the audioViz event ({level, win}); frames without them keep the full size.
  frame(bands,meta){
   level=Number.isFinite(meta?.level)?Math.max(0,Math.min(1,meta.level)):1;win=Number.isFinite(meta?.win)?Math.max(0,Math.min(1,meta.win)):1;
   // Windows volume 0 / muted: the bars fade out like on silence.
   if(Array.isArray(bands)&&bands.length&&win<=.001&&state.audioVizVolume!==false)bands=[];
   if(!enabled()||!Array.isArray(bands)){target=[];if(!raf&&levels.length)raf=requestAnimationFrame(draw);return;}
   if(!levels.length)place();
   target=bands.slice(0,128).map(v=>Math.max(0,Math.min(1,+v||0)));lastFrame=performance.now();if(!bands.length)lastFrame=0;
   if(!raf)raf=requestAnimationFrame(draw);
  },
  // registerStyle('neon',{label:'Неон',draw(ctx,info){...}}) → unregister(). Re-registering a custom id
  // replaces it (ui.mount js re-runs); {replace:true} is needed to override a built-in id.
  registerStyle(id,spec,opts){
   id=String(id||'').toLowerCase();if(!ID.test(id)||id==='theme')throw new TypeError('audioViz style id must match /^[a-z0-9][a-z0-9_-]{0,31}$/');
   if(!spec||typeof spec.draw!=='function')throw new TypeError('audioViz style needs draw(ctx, info)');
   if(BUILTIN[id]&&!custom.has(id)&&!(opts&&opts.replace))throw new Error('audioViz style "'+id+'" is built in; pass {replace:true} to override it');
   const entry={label:String(spec.label||LABELS[id]||id).slice(0,48),draw:spec.draw,fullHeight:spec.fullHeight===true,errors:0};custom.set(id,entry);publish();
   return()=>{if(custom.get(id)===entry){custom.delete(id);publish();}};
  },
  unregisterStyle(id){const ok=custom.delete(String(id||'').toLowerCase());if(ok)publish();return ok;},
  styles(){return[...Object.keys(BUILTIN).filter(id=>!custom.has(id)).map(id=>({id,label:LABELS[id],builtin:true})),...[...custom].map(([id,s])=>({id,label:s.label,builtin:false,replaces:!!BUILTIN[id]}))];},
  subscribe(fn){if(typeof fn!=='function')throw new TypeError('subscribe(fn)');subs.add(fn);return()=>subs.delete(fn);},
  config(){return{...cfg,style:styleId(),setting:state.audioVizStyle||'bars',scope:state.audioVizScope||'browser',order:vizOrder(),fade:vizFade(),fadeStrength:Math.round(vizStrength()*100),round:vizRound(),radius:cfg.radius,fullHeight:fullHeight(),enabled:enabled()};},
  refresh(){place();}
 });
})();
