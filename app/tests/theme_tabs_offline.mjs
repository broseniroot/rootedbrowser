import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

// Offline only: no packages, network, browser, resource generation, or native execution.
// Complete production scripts run unchanged. C++ checks are explicitly labelled static.
const read = name => readFileSync(new URL('../' + name, import.meta.url), 'utf8');
const source = {
  common: read('ui-source/common.js'), design: read('ui-source/design-api.js'),
  app: read('ui-source/app.js'), newtab: read('ui-source/newtab-base.html'),
  shell: read('src/shell.cc'),
};
const plain = value => JSON.parse(JSON.stringify(value));
const drain = async () => { for (let i = 0; i < 24; i++) await Promise.resolve(); };
const appearance = (theme = 'light', accent = 'ice') => ({ theme, accent });
const design = (revision, value = appearance(), extra = {}) => ({ api: 'rooted.design/v1', revision, appearance: value, ...extra });
const tab = (id, extra = {}) => ({ id, title: `Tab ${id}`, url: 'rooted://app/newtab.html', loading: false, ...extra });
function section(text, start, end) {
  const a = text.indexOf(start), b = text.indexOf(end, a + start.length);
  assert.ok(a >= 0 && b > a, `Source anchors missing: ${start} / ${end}`);
  return text.slice(a, b);
}
function deferred() {
  let resolve, reject;
  const promise = new Promise((yes, no) => { resolve = yes; reject = no; });
  return { promise, resolve, reject };
}

class FakeEvent {
  constructor(type, init = {}) {
    Object.assign(this, { type, bubbles: false, cancelable: true, defaultPrevented: false,
      button: 0, buttons: 1, isPrimary: true, pointerId: 7, detail: 0,
      ctrlKey: false, metaKey: false, altKey: false, shiftKey: false, repeat: false,
      clientX: 0, clientY: 0, screenX: 0, screenY: 0 }, init);
  }
  preventDefault() { if (this.cancelable) this.defaultPrevented = true; }
  stopPropagation() { this.stopped = true; }
  stopImmediatePropagation() { this.stopped = this.immediate = true; }
}
class Target {
  constructor() { this.listeners = new Map(); }
  addEventListener(type, callback, options = {}) {
    const list = this.listeners.get(type) || [];
    list.push({ callback, capture: options === true || !!options.capture, once: !!options.once });
    this.listeners.set(type, list);
  }
  removeEventListener(type, callback) {
    this.listeners.set(type, (this.listeners.get(type) || []).filter(x => x.callback !== callback));
  }
  dispatchEvent(event) {
    event.target ||= this;
    const path = []; for (let p = this.parentNode; p; p = p.parentNode) path.push(p);
    const invoke = (node, capture) => {
      event.currentTarget = node;
      for (const item of [...(node.listeners.get(event.type) || [])]) {
        if (item.capture !== capture) continue;
        if (item.once) node.removeEventListener(event.type, item.callback);
        item.callback.call(node, event);
        if (event.immediate) break;
      }
      if (!capture && !event.immediate) node['on' + event.type]?.call(node, event);
    };
    for (const node of [...path].reverse()) { invoke(node, true); if (event.stopped) return !event.defaultPrevented; }
    invoke(this, true);
    if (!event.immediate) invoke(this, false);
    if (event.bubbles && !event.stopped) for (const node of path) { invoke(node, false); if (event.stopped) break; }
    return !event.defaultPrevented;
  }
}
class Classes {
  constructor(node) { this.node = node; }
  values() { return this.node.className.split(/\s+/).filter(Boolean); }
  contains(name) { return this.values().includes(name); }
  add(...names) { this.node.className = [...new Set([...this.values(), ...names])].join(' '); }
  remove(...names) { this.node.className = this.values().filter(x => !names.includes(x)).join(' '); }
  toggle(name, force = !this.contains(name)) { force ? this.add(name) : this.remove(name); return force; }
  [Symbol.iterator]() { return this.values()[Symbol.iterator](); }
}
function styleObject() {
  return { setProperty(name, value) { this[name] = String(value); },
    removeProperty(name) { const old = this[name] || ''; delete this[name]; return old; },
    getPropertyValue(name) { return this[name] || ''; } };
}
function simpleMatches(node, selector) {
  if (!(node instanceof FakeElement)) return false;
  selector = selector.replace(/:not\(([^()]*)\)/g, (_, inner) => simpleMatches(node, inner) ? ':never' : '');
  selector = selector.replace(/:has\(([^()]*)\)/g, (_, inner) => node.querySelector(inner) ? '' : ':never');
  if (selector.includes(':')) return false;
  const tagName = selector.match(/^[\w-]+/)?.[0];
  if (tagName && node.tagName.toLowerCase() !== tagName.toLowerCase()) return false;
  for (const [, id] of selector.matchAll(/#([\w-]+)/g)) if (node.id !== id) return false;
  const withoutAttrs = selector.replace(/\[[^\]]*\]/g, '');
  for (const [, name] of withoutAttrs.matchAll(/\.([\w-]+)/g)) if (!node.classList.contains(name)) return false;
  for (const [, name, value] of selector.matchAll(/\[([\w-]+)(?:=["']?([^\]"']*)["']?)?\]/g)) {
    if (!node.hasAttribute(name) || (value !== undefined && node.getAttribute(name) !== value)) return false;
  }
  return !!selector;
}
function selectorMatches(node, selector) {
  return selector.split(',').some(part => {
    const parts = part.trim().split(/\s+/);
    if (!simpleMatches(node, parts.pop())) return false;
    let ancestor = node.parentNode;
    while (parts.length) {
      const next = parts.pop();
      while (ancestor && !simpleMatches(ancestor, next)) ancestor = ancestor.parentNode;
      if (!ancestor) return false;
      ancestor = ancestor.parentNode;
    }
    return true;
  });
}
class FakeElement extends Target {
  constructor(tagName, document) {
    super(); this.tagName = tagName.toUpperCase(); this.ownerDocument = document; this.nodeType = 1;
    this.children = []; this.parentNode = null; this.attributes = new Map(); this.className = '';
    this.dataset = new Proxy({}, { set(object, key, value) { object[key] = String(value); return true; } });
    this.classList = new Classes(this); this.style = styleObject(); this.hidden = false; this.disabled = false;
    this.value = ''; this.tabIndex = -1; this.scrollLeft = 0; this.scrollTop = 0; this.captures = new Set();
    this.animations = []; this._text = ''; this.isContentEditable = false;
  }
  get id() { return this.attributes.get('id') || ''; }
  set id(value) { this.attributes.set('id', String(value)); }
  setAttribute(name, value) {
    if (name === 'class') this.className = String(value);
    else if (name.startsWith('data-')) this.dataset[name.slice(5).replace(/-([a-z])/g, (_, c) => c.toUpperCase())] = value;
    else if (name === 'tabindex') this.tabIndex = +value;
    else this.attributes.set(name, String(value));
  }
  getAttribute(name) {
    if (name === 'class') return this.className;
    if (name.startsWith('data-')) return this.dataset[name.slice(5).replace(/-([a-z])/g, (_, c) => c.toUpperCase())] ?? null;
    if (name === 'open') return this.open ? '' : null;
    return this.attributes.get(name) ?? null;
  }
  hasAttribute(name) { return this.getAttribute(name) !== null; }
  removeAttribute(name) {
    if (name.startsWith('data-')) delete this.dataset[name.slice(5).replace(/-([a-z])/g, (_, c) => c.toUpperCase())];
    else this.attributes.delete(name);
  }
  get parentElement() { return this.parentNode instanceof FakeElement ? this.parentNode : null; }
  get nextElementSibling() { return this.parentElement?.children[this.parentElement.children.indexOf(this) + 1] || null; }
  get lastElementChild() { return this.children.at(-1) || null; }
  get firstElementChild() { return this.children[0] || null; }
  get isConnected() { return !!this.parentNode && (this.parentNode.nodeType === 9 || this.parentNode.isConnected); }
  contains(node) { return this === node || this.children.some(c => c.contains(node)); }
  insertBefore(node, reference) {
    assert.ok(reference === null || this.children.includes(reference), 'insertBefore reference must be a child');
    if (node === reference) return node;
    node.remove();
    const index = reference ? this.children.indexOf(reference) : this.children.length;
    this.children.splice(index, 0, node); node.parentNode = this;
    this.ownerDocument.changed(this, [node]); return node;
  }
  appendChild(node) { return this.insertBefore(node, null); }
  append(...nodes) { nodes.forEach(node => this.appendChild(node)); }
  prepend(node) { this.insertBefore(node, this.children[0] || null); }
  before(node) { this.parentElement.insertBefore(node, this); }
  after(node) { this.parentElement.insertBefore(node, this.nextElementSibling); }
  remove() {
    if (!this.parentElement) return;
    const parent = this.parentElement;
    if (this.contains(this.ownerDocument.activeElement)) this.ownerDocument.activeElement = this.ownerDocument.body;
    parent.children.splice(parent.children.indexOf(this), 1); this.parentNode = null;
    this.ownerDocument.changed(parent, []);
  }
  replaceChildren(...nodes) { [...this.children].forEach(c => c.remove()); this._text = ''; this.append(...nodes); }
  get textContent() { return this._text + this.children.map(c => c.textContent).join(''); }
  set textContent(value) { this.replaceChildren(); this._text = String(value); }
  get innerHTML() { return this._html || ''; }
  set innerHTML(value) { this.replaceChildren(); this._html = String(value); }
  matches(selector) { return selectorMatches(this, selector); }
  closest(selector) { for (let p = this; p instanceof FakeElement; p = p.parentNode) if (p.matches(selector)) return p; return null; }
  querySelectorAll(selector) {
    if (selector.startsWith(':scope > ')) return this.children.filter(c => c.matches(selector.slice(9)));
    const out = []; for (const child of this.children) { if (child.matches(selector)) out.push(child); out.push(...child.querySelectorAll(selector)); }
    return out;
  }
  querySelector(selector) { return this.querySelectorAll(selector)[0] || null; }
  focus() { if (this.disabled || !this.isConnected) return; this.ownerDocument.activeElement = this; this.dispatchEvent(new FakeEvent('focus')); }
  blur() { if (this.ownerDocument.activeElement === this) this.ownerDocument.activeElement = this.ownerDocument.body; }
  select() { this.selectionStart = 0; this.selectionEnd = this.value.length; }
  click() { if (!this.disabled) this.dispatchEvent(new FakeEvent('click', { bubbles: true })); }
  showModal() { this.open = true; }
  close() { this.open = false; }
  reset() { this.querySelectorAll('input').forEach(n => { n.value = ''; }); }
  setPointerCapture(id) { this.captures.add(id); }
  hasPointerCapture(id) { return this.captures.has(id); }
  releasePointerCapture(id) { this.captures.delete(id); this.dispatchEvent(new FakeEvent('lostpointercapture', { pointerId: id })); }
  get vertical() { return ['left', 'right'].includes(this.ownerDocument.documentElement.dataset.rootedTabs); }
  get offsetWidth() { return this.rect?.width ?? (this.classList.contains('tab') ? 100 : 400); }
  get offsetHeight() { return this.rect?.height ?? (this.classList.contains('tab') ? 32 : 64); }
  get offsetLeft() { return this.parentElement?.id === 'tabs' && !this.vertical ? this.parentElement.children.indexOf(this) * 100 : 0; }
  get offsetTop() { return this.parentElement?.id === 'tabs' && this.vertical ? this.parentElement.children.indexOf(this) * 32 : 0; }
  get clientWidth() { return this.offsetWidth; }
  get clientHeight() { return this.offsetHeight; }
  get scrollWidth() { return Math.max(this.clientWidth, this.id === 'tabs' && !this.vertical ? this.children.length * 100 : 0); }
  get scrollHeight() { return Math.max(this.clientHeight, this.id === 'tabs' && this.vertical ? this.children.length * 32 : 0); }
  getBoundingClientRect() {
    let { left = 0, top = 0, width = this.offsetWidth, height = this.offsetHeight } = this.rect || {};
    if (this.parentElement?.id === 'tabs') {
      const parent = this.parentElement.getBoundingClientRect();
      left = parent.left + this.offsetLeft - this.parentElement.scrollLeft;
      top = parent.top + this.offsetTop - this.parentElement.scrollTop;
    }
    return { left, top, width, height, right: left + width, bottom: top + height, toJSON() { return { left, top, width, height }; } };
  }
  scrollBy(options) { this.lastScroll = options; this.scrollLeft += options.left || 0; this.scrollTop += options.top || 0; }
  cloneNode(deep) {
    const node = new FakeElement(this.tagName, this.ownerDocument);
    node.attributes = new Map(this.attributes); Object.assign(node.dataset, this.dataset);
    node.className = this.className; node._text = this._text; node.hidden = this.hidden; node.tabIndex = this.tabIndex;
    if (deep) node.append(...this.children.map(c => c.cloneNode(true)));
    return node;
  }
  animate(frames, options) {
    let completion;
    const animation = {
      target: this, frames: plain(frames), options: plain(options), playState: 'running',
      get finished() { return (completion ||= deferred()).promise; },
      finish() { if (this.playState !== 'running') return; this.playState = 'finished'; completion?.resolve(); this.onfinish?.(); },
      cancel() { if (this.playState === 'idle') return; const running = this.playState === 'running'; this.playState = 'idle'; if (running) completion?.reject(new Error('Animation cancelled')); this.oncancel?.(); },
      reverse() { this.reversed = !this.reversed; },
    };
    this.animations.push(animation); this.ownerDocument.animationLog.push(animation); return animation;
  }
  getAnimations() { return this.animations.filter(a => a.playState === 'running'); }
  pause() { this.paused = true; }
  load() {}
  play() { this.paused = false; return Promise.resolve(); }
}
class FakeDocument extends Target {
  constructor(window) {
    super(); this.nodeType = 9; this.parentNode = window; this.observers = []; this.animationLog = [];
    this.documentElement = new FakeElement('html', this); this.documentElement.parentNode = this;
    this.head = new FakeElement('head', this); this.body = new FakeElement('body', this);
    this.documentElement.append(this.head, this.body); this.activeElement = this.body;
    this.visibilityState = 'visible'; this.hidden = false;
  }
  createElement(tag) { return new FakeElement(tag, this); }
  createElementNS(_, tag) { return this.createElement(tag); }
  querySelectorAll(selector) { return [this.documentElement, ...this.documentElement.querySelectorAll(selector)].filter(n => n.matches(selector)); }
  querySelector(selector) { return this.querySelectorAll(selector)[0] || null; }
  getElementById(id) { return this.querySelector('#' + id); }
  changed(target, addedNodes) {
    for (const observer of this.observers) {
      if (!observer.options.childList || !(observer.target === target || (observer.options.subtree && observer.target.contains(target)))) continue;
      observer.records.push({ type: 'childList', target, addedNodes });
      if (!observer.pending) {
        observer.pending = true;
        queueMicrotask(() => { observer.pending = false; const records = observer.records.splice(0); if (records.length) observer.callback(records); });
      }
    }
  }
}
function harness({ native = true, reduced = false, dark = true, body = 'chrome', storage = {} } = {}) {
  const window = new Target(), document = new FakeDocument(window);
  document.body.className = body; document.documentElement.dataset.theme = 'dark'; document.documentElement.dataset.accent = 'mint';
  const requests = [], log = [], raf = new Map(), timers = new Map(), media = new Map();
  let serial = 0, now = 0;
  const store = new Map(Object.entries(storage).map(([key, value]) => [key, typeof value === 'string' ? value : JSON.stringify(value)]));
  const reads = [], writes = [];
  Object.assign(window, {
    window, parent: window, document, URL, URLSearchParams, TextEncoder, TextDecoder,
    Event: FakeEvent, CustomEvent: FakeEvent, Element: FakeElement, HTMLElement: FakeElement,
    console: { log: (...x) => log.push(x), warn: (...x) => log.push(x), error: (...x) => log.push(x) },
    location: { protocol: 'rooted:', hostname: 'app', pathname: '/index.html', search: '', origin: 'rooted://app' },
    navigator: { onLine: false }, innerWidth: 1000, innerHeight: 800,
    performance: { now: () => now }, queueMicrotask,
    localStorage: { getItem(key) { reads.push(key); return store.get(key) ?? null; }, setItem(key, value) { writes.push(key); store.set(key, String(value)); } },
    requestAnimationFrame(callback) { const id = ++serial; raf.set(id, callback); return id; },
    cancelAnimationFrame(id) { raf.delete(id); },
    setTimeout(callback, delay = 0) { const id = ++serial; timers.set(id, { callback, due: now + delay }); return id; },
    clearTimeout(id) { timers.delete(id); },
    setInterval(callback, delay) { const id = ++serial; timers.set(id, { callback, due: now + delay, interval: delay }); return id; },
    clearInterval(id) { timers.delete(id); },
    matchMedia(query) {
      if (!media.has(query)) { const value = new Target(); value.matches = query.includes('reduced-motion') ? reduced : dark; value.media = query; media.set(query, value); }
      return media.get(query);
    },
    getComputedStyle: node => ({ opacity: node.style.opacity || '1' }),
    MutationObserver: class { constructor(callback) { this.callback = callback; this.records = []; } observe(target, options) { this.target = target; this.options = options; document.observers.push(this); } },
    ResizeObserver: class { constructor(callback) { this.callback = callback; } observe() {} },
    Image: class extends FakeElement { constructor() { super('img', document); } },
    open() { throw new Error('Browser launch forbidden'); },
    fetch() { throw new Error('Network forbidden'); },
    rootedGreeting: () => 'Offline greeting',
  });
  for (const name of ['addEventListener', 'removeEventListener', 'dispatchEvent']) window[name] = window[name].bind(window);
  if (native) window.cefQuery = options => requests.push({ ...options, payload: JSON.parse(options.request) });
  const context = vm.createContext(window);
  const run = (code, filename = 'test-driver.js') => vm.runInContext(code, context, { filename, timeout: 5000 });
  const h = {
    window, document, context, requests, log, raf, timers, store, reads, writes, run,
    load(name) { run(source[name], 'ui-source/' + (name === 'design' ? 'design-api' : name) + '.js'); },
    event(target, type, init = {}) { const event = new FakeEvent(type, { bubbles: true, ...init }); target.dispatchEvent(event); return event; },
    nativeEvent(detail) { window.dispatchEvent(new FakeEvent('rooted-native', { detail })); window.__rootedEvent?.(detail); },
    frame() { now += 16.667; const batch = [...raf]; for (const [id, callback] of batch) if (raf.delete(id)) callback(now); },
    tick(ms) { now += ms; for (const [id, timer] of [...timers]) if (timer.due <= now && timers.has(id)) { if (timer.interval) timer.due = now + timer.interval; else timers.delete(id); timer.callback(); } },
    rpc(cmd) { return requests.filter(r => r.payload.cmd === cmd); },
    reply(request, value, raw = false) { assert.ok(request, 'Expected a queued native request'); request.onSuccess(raw ? value : JSON.stringify(value)); },
    fail(request, message = 'Rejected by native') { request.onFailure(-2, message); },
    setMedia(query, value) { const m = window.matchMedia(query); m.matches = value; m.dispatchEvent(new FakeEvent('change', { matches: value })); },
    add(id, tagName = 'div', parent = document.body) { const node = document.createElement(tagName); node.id = id; parent.append(node); return node; },
    ids() { return document.getElementById('tabs').children.map(n => +n.dataset.id); },
    tabs(ids, active = ids[0]) { const rows = ids.map(id => typeof id === 'object' ? id : tab(id)); window.__rootedEvent({ type: 'tabs', active: typeof active === 'object' ? active.id : active, tabs: rows, bookmarks: [] }); },
    finishAnimations() { for (const animation of document.animationLog) animation.finish(); },
  };
  return h;
}
function chrome(options) {
  const h = harness(options), strip = h.add('tabstrip'), wrap = h.add('tabswrap', 'div', strip);
  const tabs = h.add('tabs', 'div', wrap); tabs.rect = { left: 20, top: 0, width: 400, height: 32 };
  h.add('newtab', 'button', wrap);
  for (const id of ['back', 'forward', 'reload', 'security-icon', 'star', 'menubtn', 'minbtn', 'maxbtn', 'closebtn', 'downloadsbtn', 'shieldsbtn', 'aibtn']) h.add(id, 'button');
  h.add('omnibox', 'input'); h.add('bookmarksbar'); h.add('toolbar').rect = { left: 0, top: 32, width: 1000, height: 32 };
  h.load('common'); h.load('app'); return h;
}
function newtab(options = {}) {
  const h = harness({ ...options, body: '' }); h.window.location.pathname = '/newtab.html';
  const markup = section(source.newtab, '<body>', '  <script>');
  // Seed only actual ID-bearing elements and appearance controls, not a general HTML parser.
  for (const [, tagName, attrs, id] of markup.matchAll(/<([\w-]+)\b([^>]*?\bid="([^"]+)"[^>]*)>/g)) {
    const node = h.add(id, tagName);
    for (const [, name, value] of attrs.matchAll(/([\w-]+)="([^"]*)"/g)) node.setAttribute(name, value);
  }
  for (const kind of ['theme', 'accent']) for (const [, value] of markup.matchAll(new RegExp(`data-${kind}-choice="([^"]+)"`, 'g'))) {
    const node = h.add(`${kind}-${value}`, 'button'); node.setAttribute(`data-${kind}-choice`, value);
  }
  const inline = [...source.newtab.matchAll(/<script\b[^>]*>([\s\S]*?)<\/script>/g)].map(m => m[1]).filter(s => s.trim());
  assert.equal(inline.length, 1, 'Review new inline scripts before running them');
  h.load('common');
  if (options.withDesign) h.load('design');
  h.run(inline[0], 'ui-source/newtab-base.html:inline');
  return h;
}
async function loadedDesign(h, revision = 10, value = appearance(), extra = {}) {
  h.load('design'); h.reply(h.rpc('designGet').at(-1), design(revision, value, extra)); await drain();
}
function startDrag(h, id, dx = 110, dy = 0) {
  const chip = h.document.getElementById('tabs').children.find(n => +n.dataset.id === id);
  const r = chip.getBoundingClientRect();
  const point = { clientX: r.left + 20, clientY: r.top + 16, screenX: r.left + 200, screenY: r.top + 100 };
  h.event(chip, 'pointerdown', point);
  h.event(h.document, 'pointermove', { ...point, clientX: point.clientX + dx, clientY: point.clientY + dy });
  return { ...point, clientX: point.clientX + dx, clientY: point.clientY + dy };
}

// Theme startup and asynchronous authority.
test('EXEC common ignores old native appearance caches and storage events', () => {
  const h = harness({ storage: { 'rooted.newtab.v2': appearance('light', 'sand'), 'rooted.design.cache.v1': design(999) } });
  h.load('common');
  assert.deepEqual(plain(h.window.RootedUI.getAppearance()), appearance('dark', 'mint'));
  h.event(h.window, 'storage', { key: 'rooted.newtab.v2', newValue: JSON.stringify(appearance('light', 'sand')) });
  assert.equal(h.document.documentElement.dataset.theme, 'dark');
  assert.ok(!h.reads.includes('rooted.newtab.v2') && !h.reads.includes('rooted.design.cache.v1'));
});
test('EXEC standalone preview retains cached design appearance over legacy preferences', () => {
  const h = harness({ native: false, storage: { 'rooted.newtab.v2': appearance('light', 'sand'), 'rooted.design.cache.v1': design(5, appearance('dark', 'lilac')) } });
  h.load('common'); assert.deepEqual(plain(h.window.RootedUI.getAppearance()), appearance('dark', 'lilac'));
});
test('EXEC Design ignores native cache even when cache revision is much higher', async () => {
  const h = harness({ storage: { 'rooted.design.cache.v1': design(999, appearance('dark', 'sand')) } });
  h.load('common'); h.load('design'); assert.equal(h.document.documentElement.style.visibility, 'hidden');
  h.reply(h.rpc('designGet')[0], design(2)); await drain();
  assert.equal(h.window.RootedDesign.get().revision, 2); assert.equal(h.document.documentElement.dataset.theme, 'light');
  assert.notEqual(h.document.documentElement.style.visibility, 'hidden');
  assert.ok(!h.reads.includes('rooted.design.cache.v1')); assert.ok(!h.writes.includes('rooted.design.cache.v1'));
});
test('EXEC failed native load reveals defaults, never resurrects cached theme', async () => {
  const h = harness({ storage: { 'rooted.design.cache.v1': design(99) } }); h.load('common'); h.load('design');
  h.fail(h.rpc('designGet')[0]); await drain();
  assert.equal(h.document.documentElement.dataset.theme, 'dark'); assert.notEqual(h.document.documentElement.style.visibility, 'hidden');
});
test('EXEC late settingsData cannot override loaded scoped Design', async () => {
  const h = harness(); h.load('common'); const pending = h.window.RootedUI.refreshPreferences();
  await loadedDesign(h, 20, appearance('dark', 'mint'), { scopes: { chrome: { appearance: appearance('light', 'lilac') } } });
  h.reply(h.rpc('settingsData')[0], { ...appearance('dark', 'sand'), motion: 'none', displayName: 'Offline' }); await pending;
  assert.equal(h.document.documentElement.dataset.theme, 'light'); assert.equal(h.document.documentElement.dataset.accent, 'lilac');
  assert.equal(h.window.RootedDesign.get().revision, 20); assert.equal(h.document.documentElement.dataset.motion, 'none');
});
test('EXEC newer native event wins over an older in-flight designGet', async () => {
  const h = harness(); h.load('common'); h.load('design');
  h.nativeEvent({ type: 'settingsChanged', design: design(11, appearance('light', 'sand')) });
  h.reply(h.rpc('designGet')[0], design(10, appearance('dark', 'mint'))); await drain();
  assert.equal(h.window.RootedDesign.get().revision, 11); assert.equal(h.document.documentElement.dataset.accent, 'sand');
});
test('EXEC simultaneous load calls share one native request', async () => {
  const h = harness(); h.load('common'); h.load('design');
  const a = h.window.RootedDesign.load(), b = h.window.RootedDesign.load(); assert.equal(a, b); assert.equal(h.rpc('designGet').length, 1);
  h.reply(h.rpc('designGet')[0], design(10)); await Promise.all([a, b]);
});
test('EXEC equal native revisions preserve a local preview and higher revisions replace it', async () => {
  const h = harness(); h.load('common'); await loadedDesign(h);
  h.window.RootedDesign.preview(design(10, appearance('dark', 'sand')));
  h.nativeEvent({ type: 'settingsChanged', design: design(10) }); assert.equal(h.document.documentElement.dataset.accent, 'sand');
  h.nativeEvent({ type: 'settingsChanged', design: design(11, appearance('light', 'lilac')) }); assert.equal(h.document.documentElement.dataset.accent, 'lilac');
});
test('EXEC stale ordinary save response cannot roll back a newer event', async () => {
  const h = harness(); h.load('common'); await loadedDesign(h);
  const pending = h.window.RootedDesign.save(design(10, appearance('dark', 'sand')));
  h.nativeEvent({ type: 'settingsChanged', design: design(12, appearance('light', 'lilac')) });
  h.reply(h.rpc('designSet')[0], design(11, appearance('dark', 'sand'))); await pending;
  assert.equal(h.window.RootedDesign.get().revision, 12); assert.equal(h.document.documentElement.dataset.accent, 'lilac');
});
test('EXEC REGRESSION appearance save response cannot roll back a newer native revision', async () => {
  const h = harness(); h.load('common'); await loadedDesign(h);
  const pending = h.window.RootedDesign.setAppearance(appearance('dark', 'sand')); await drain();
  assert.equal(h.rpc('designSet')[0].payload.expectedRevision, 10);
  h.nativeEvent({ type: 'settingsChanged', design: design(12, appearance('light', 'lilac')) });
  h.reply(h.rpc('designSet')[0], design(11, appearance('dark', 'sand'))); await pending;
  assert.equal(h.window.RootedDesign.get().revision, 12, 'Native revision 12 must survive the stale appearance save reply at revision 11');
  assert.equal(h.document.documentElement.dataset.accent, 'lilac');
});
test('EXEC rapid appearance writes serialize and use successive expected revisions', async () => {
  const h = harness(); h.load('common'); await loadedDesign(h);
  h.window.RootedDesign.setAppearance(appearance('dark', 'sand')); await drain();
  const pending = h.window.RootedDesign.setAppearance(appearance('light', 'lilac')); await drain();
  assert.equal(h.rpc('designSet').length, 1);
  h.reply(h.rpc('designSet')[0], design(11, appearance('dark', 'sand'))); await drain();
  assert.equal(h.rpc('designSet').length, 2); assert.equal(h.rpc('designSet')[1].payload.expectedRevision, 11);
  assert.deepEqual(h.rpc('designSet')[1].payload.design.appearance, appearance('light', 'lilac'));
  h.reply(h.rpc('designSet')[1], design(12, appearance('light', 'lilac'))); await pending;
  assert.equal(h.window.RootedDesign.get().revision, 12);
});
test('EXEC system theme retains system preference while resolving OS changes', async () => {
  const h = harness(); h.load('common'); await loadedDesign(h, 10, appearance('system', 'ice'));
  h.setMedia('(prefers-color-scheme: dark)', false);
  assert.equal(h.document.documentElement.dataset.theme, 'light'); assert.equal(h.window.RootedUI.getAppearance().theme, 'system');
  h.setMedia('(prefers-color-scheme: dark)', true); assert.equal(h.document.documentElement.dataset.theme, 'dark');
  assert.equal(h.rpc('designSet').length, 0);
});
test('EXEC pre-body Design resolves the real popup scope on DOMContentLoaded', async () => {
  const h = harness({ body: '' }); h.document.body.remove(); h.document.body = null; h.load('common');
  await loadedDesign(h, 4, appearance('dark', 'mint'), { scopes: { session: { appearance: appearance('light', 'sand') } } });
  const body = h.document.createElement('body'); body.dataset.page = 'session'; h.document.body = body; h.document.documentElement.append(body);
  h.event(h.window, 'DOMContentLoaded'); await drain();
  assert.equal(h.document.documentElement.dataset.rootedScope, 'session'); assert.equal(h.document.documentElement.dataset.accent, 'sand');
});

// Raw newtab-base inline script: adapter injection from build.py is not generated or executed.
test('EXEC newtab local focus/stats survive while stale native theme is ignored', () => {
  const h = newtab({ storage: { 'rooted.newtab.v2': { ...appearance('light', 'sand'), focus: true, showStats: false, links: [] } } });
  assert.equal(h.document.documentElement.dataset.theme, 'dark'); assert.equal(h.document.documentElement.dataset.accent, 'mint');
  assert.equal(h.document.getElementById('mini').hidden, true); assert.equal(h.document.body.classList.contains('focus-mode'), true);
});
test('EXEC newtab local controls cannot repaint over a late canonical Design response', async () => {
  const h = newtab({ withDesign: true }); h.reply(h.rpc('designGet')[0], design(15, appearance('light', 'lilac'))); await drain();
  h.document.getElementById('focusToggle').click(); h.document.getElementById('showStats').checked = false;
  h.event(h.document.getElementById('showStats'), 'change');
  assert.equal(h.document.documentElement.dataset.theme, 'light'); assert.equal(h.document.documentElement.dataset.accent, 'lilac');
});
test('EXEC newtab keyboard respects composing, editors, dialogs and browser shortcuts', () => {
  const h = newtab(), doc = h.document, q = doc.getElementById('q');
  q.value = 'offline'; h.event(doc.body, 'keydown', { key: '/' }); assert.equal(doc.activeElement, q); assert.equal(q.selectionEnd, 7);
  q.blur(); const other = doc.getElementById('siteName'); other.focus();
  assert.equal(h.event(other, 'keydown', { key: '/' }).defaultPrevented, false); assert.equal(doc.activeElement, other);
  h.event(other, 'keydown', { key: 'k', ctrlKey: true }); assert.equal(doc.activeElement, q);
  h.event(q, 'keydown', { key: 'Escape' }); assert.equal(q.value, ''); h.event(q, 'keydown', { key: 'Escape' }); assert.notEqual(doc.activeElement, q);
  h.event(doc.body, 'keydown', { key: '/', isComposing: true }); assert.notEqual(doc.activeElement, q);
  doc.getElementById('appearanceDialog').showModal(); h.event(doc.body, 'keydown', { key: '/' }); assert.notEqual(doc.activeElement, q);
  for (const key of ['l', 't']) assert.equal(h.event(doc.body, 'keydown', { key, ctrlKey: true }).defaultPrevented, false);
});

// Tab DOM identity, native acknowledgement, and interaction state machines.
test('EXEC tab metadata updates reuse chip, favicon, title, audio and close elements by ID', async () => {
  const h = chrome(); h.tabs([1, 2]); h.frame(); await drain();
  const chip = h.document.getElementById('tabs').children[0], parts = [...chip.children], icon = chip.querySelector('.fav').firstElementChild;
  h.tabs([tab(1, { title: 'Renamed', audible: true, muted: true }), tab(2)], 2); h.frame();
  assert.equal(h.document.getElementById('tabs').children[0], chip); assert.deepEqual(chip.children, parts);
  assert.equal(chip.querySelector('.fav').firstElementChild, icon); assert.equal(chip.querySelector('.title').textContent, 'Renamed');
  assert.equal(chip.getAttribute('aria-selected'), 'false'); assert.equal(chip.querySelector('.tab-audio').getAttribute('aria-pressed'), 'true');
});
test('EXEC tab reorder keeps identity, scroll and tab focus without replacing siblings', () => {
  const h = chrome(); h.tabs([1, 2, 3, 4, 5, 6]); h.frame(); const el = h.document.getElementById('tabs');
  const nodes = new Map(el.children.map(n => [+n.dataset.id, n])); el.children[1].focus(); el.scrollLeft = 80;
  h.tabs([6, 2, 1, 3, 4, 5], 2); h.frame();
  assert.deepEqual(h.ids(), [6, 2, 1, 3, 4, 5]); assert.equal(el.scrollLeft, 80); assert.equal(h.document.activeElement, nodes.get(2));
  for (const node of el.children) assert.equal(node, nodes.get(+node.dataset.id));
});
test('EXEC REGRESSION metadata refresh preserves keyboard focus on a tab child button', () => {
  const h = chrome(); h.tabs([1, 2]); h.frame(); const close = h.document.getElementById('tabs').children[0].querySelector('.x'); close.focus();
  h.tabs([tab(1, { title: 'Updated' }), tab(2)], 1); h.frame();
  assert.equal(h.document.activeElement, close, 'Reused close button must retain focus, not its parent tab');
});
test('EXEC rapid new-tab commands and state snapshots coalesce without dropping final tabs', () => {
  const h = chrome(); for (let i = 0; i < 12; i++) h.document.getElementById('newtab').click();
  assert.equal(h.rpc('newTab').length, 12);
  for (let i = 1; i <= 12; i++) h.tabs(Array.from({ length: i }, (_, j) => j + 1), i);
  assert.deepEqual(h.ids(), []); h.frame(); assert.deepEqual(h.ids(), Array.from({ length: 12 }, (_, j) => j + 1));
});
test('EXEC close sends native RPC immediately and deduplicates before any animation frame', () => {
  const h = chrome(); h.tabs([1, 2]); h.frame(); const close = h.document.getElementById('tabs').children[0].querySelector('.x');
  close.click(); close.click(); assert.equal(h.rpc('closeTab').length, 1); assert.equal(h.rpc('closeTab')[0].payload.id, 1);
  assert.deepEqual(h.ids(), [1, 2]); h.frame(); assert.deepEqual(h.ids(), [2]);
});
test('EXEC native rejection restores optimistically hidden tab and permits retry', async () => {
  const h = chrome(); h.tabs([1, 2]); h.frame(); h.document.getElementById('tabs').children[0].querySelector('.x').click(); h.frame();
  h.fail(h.rpc('closeTab')[0]); await drain(); h.frame(); assert.deepEqual(h.ids(), [1, 2]);
  h.document.getElementById('tabs').children[0].querySelector('.x').click(); assert.equal(h.rpc('closeTab').length, 2);
});
test('EXEC REGRESSION real shell empty close success must not restore a tab or show an error', async () => {
  const h = chrome(); h.tabs([1, 2]); h.frame(); h.document.getElementById('tabs').children[0].querySelector('.x').click(); h.frame();
  // Derive the actual native success payload; do not substitute a convenient fake {}.
  const handler = section(source.shell, 'bool UiCommandHandler::OnQuery(', '// RootedShell\n');
  const closeBranch = section(handler, '} else if (cmd == "closeTab")', '} else if (cmd == "activateTab")');
  const literal = closeBranch.match(/callback->Success\(("(?:\\.|[^"\\])*")\)/)?.[1]
    ?? [...handler.matchAll(/callback->Success\(("(?:\\.|[^"\\])*")\)/g)].at(-1)?.[1];
  assert.ok(literal, 'Native response extraction failed'); h.reply(h.rpc('closeTab')[0], JSON.parse(literal), true); await drain(); h.frame();
  assert.deepEqual(h.ids(), [2], 'A successful native close must stay hidden while awaiting the tabs event');
  assert.equal(h.document.getElementById('uiToast'), null); assert.equal(h.document.getElementById('toast'), null);
});
test('EXEC rapid open-close snapshots do not duplicate IDs and ghosts stay inert then disappear', async () => {
  const h = chrome(); h.tabs([1, 2, 3]); h.frame();
  for (const node of [...h.document.getElementById('tabs').children].slice(0, 2)) node.querySelector('.x').click();
  assert.deepEqual(h.rpc('closeTab').map(r => r.payload.id), [1, 2]); h.tabs([3, 4], 4); h.frame();
  assert.deepEqual(h.ids(), [3, 4]); const ghosts = h.document.querySelectorAll('.tab-exit-ghost'); assert.equal(ghosts.length, 2);
  for (const ghost of ghosts) { assert.equal(ghost.inert, true); assert.equal(ghost.getAttribute('aria-hidden'), 'true'); assert.equal(ghost.dataset.id, undefined); }
  h.finishAnimations(); await drain(); assert.equal(h.document.querySelectorAll('.tab-exit-ghost').length, 0);
});
test('EXEC horizontal and vertical arrow keys wrap; Home End Enter and Space activate correct IDs', () => {
  for (const vertical of [false, true]) {
    const h = chrome(); if (vertical) h.document.documentElement.dataset.rootedTabs = 'left'; h.tabs([1, 2, 3]); h.frame();
    const el = h.document.getElementById('tabs'), first = el.children[0];
    h.event(first, 'keydown', { key: vertical ? 'ArrowUp' : 'ArrowLeft' }); assert.equal(h.document.activeElement, el.children[2]);
    h.event(el.children[2], 'keydown', { key: 'Home' }); assert.equal(h.document.activeElement, first);
    h.event(first, 'keydown', { key: 'End' }); assert.equal(h.document.activeElement, el.children[2]);
    const count = h.rpc('activateTab').length;
    assert.equal(h.event(first, 'keydown', { key: vertical ? 'ArrowLeft' : 'ArrowUp' }).defaultPrevented, false);
    assert.equal(h.rpc('activateTab').length, count);
    for (const key of ['Enter', ' ']) { assert.equal(h.event(first, 'keydown', { key }).defaultPrevented, true); assert.equal(h.rpc('activateTab').at(-1).payload.id, 1); }
    h.event(first.querySelector('.x'), 'keydown', { key: 'ArrowRight' }); assert.equal(h.rpc('activateTab').length, count + 2);
  }
});
test('EXEC Ctrl T/W/L and repeat suppression preserve native command routing', () => {
  const h = chrome(); h.tabs([1, 2]); h.frame();
  h.event(h.document.body, 'keydown', { key: 't', ctrlKey: true }); h.event(h.document.body, 'keydown', { key: 't', ctrlKey: true, repeat: true });
  assert.equal(h.rpc('newTab').length, 1);
  h.event(h.document.body, 'keydown', { key: 'w', ctrlKey: true }); assert.equal(h.rpc('closeTab').length, 1);
  h.event(h.document.body, 'keydown', { key: 'l', ctrlKey: true }); assert.equal(h.document.activeElement.id, 'omnibox');
});
test('EXEC pointer press activates only on release; close/audio children never start dragging', () => {
  const h = chrome(); h.tabs([1, 2]); h.frame(); const node = h.document.getElementById('tabs').children[1];
  h.event(node, 'pointerdown', { clientX: 140, clientY: 16 }); assert.equal(h.rpc('activateTab').length, 0);
  h.event(h.document, 'pointerup', { clientX: 141, clientY: 16 }); assert.equal(h.rpc('activateTab').at(-1).payload.id, 2);
  for (const child of [node.querySelector('.x'), node.querySelector('.tab-audio')]) { h.event(child, 'pointerdown'); assert.equal(h.run('dragCtx'), null); }
  h.event(node.querySelector('.tab-audio'), 'click'); assert.equal(h.rpc('tabAudioToggle').at(-1).payload.id, 2);
  h.event(node, 'auxclick', { button: 1 }); assert.equal(h.rpc('closeTab').at(-1).payload.id, 2);
});
test('EXEC native drag tolerates capture loss, ignores wrong IDs, and orders on native end', async () => {
  const h = chrome({ reduced: true }); h.tabs([1, 2, 3]); h.frame(); startDrag(h, 1);
  assert.equal(h.rpc('beginTabDrag').length, 1); assert.ok(h.run('dragCtx.native'));
  h.reply(h.rpc('beginTabDrag')[0], { native: true }); await drain();
  h.nativeEvent({ type: 'tabDragMove', id: 999, x: 1, y: 1 }); assert.notEqual(h.run('dragCtx.latestX'), 1);
  h.nativeEvent({ type: 'tabDragMove', id: 1, x: 250, y: 16 }); h.frame();
  h.nativeEvent({ type: 'tabDragEnd', id: 1, x: 250, y: 16 });
  assert.deepEqual(h.rpc('reorderTabs').at(-1).payload.order, [2, 3, 1]); assert.deepEqual(h.ids(), [2, 3, 1]);
  assert.equal(h.run('dragCtx'), null); assert.equal(h.rpc('moveTabOut').length, 0);
});
test('EXEC drop reconciles tabs closed/opened during dragging without resurrecting old IDs', async () => {
  const h = chrome({ reduced: true }); h.tabs([1, 2, 3]); h.frame(); startDrag(h, 1);
  h.reply(h.rpc('beginTabDrag')[0], { native: true }); await drain();
  h.tabs([1, 3, 4], 1); h.frame();
  // Drag frames may move the slot; only membership is frozen until drop.
  assert.deepEqual(h.ids().slice().sort((a, b) => a - b), [1, 2, 3]);
  h.nativeEvent({ type: 'tabDragEnd', id: 1, x: 250, y: 16 });
  assert.deepEqual(h.rpc('reorderTabs').at(-1).payload.order, [3, 1, 4]); assert.deepEqual(h.ids(), [3, 1, 4]);
});
test('EXEC vertical drag uses Y overlap and produces the same stable order', async () => {
  const h = chrome({ reduced: true }); h.document.documentElement.dataset.rootedTabs = 'right';
  h.document.getElementById('tabs').rect = { left: 0, top: 0, width: 180, height: 200 };
  h.tabs([1, 2, 3]); h.frame(); startDrag(h, 1, 0, 40); h.reply(h.rpc('beginTabDrag')[0], { native: true }); await drain();
  h.nativeEvent({ type: 'tabDragEnd', id: 1, x: 20, y: 100 }); assert.deepEqual(h.ids(), [2, 3, 1]);
});
test('EXEC cancelled/detached native drags clean ghosts without reorder or duplicate detach', async () => {
  for (const flag of ['cancelled', 'detached']) {
    const h = chrome(); h.tabs([1, 2, 3]); h.frame(); startDrag(h, 1); h.reply(h.rpc('beginTabDrag')[0], { native: true }); await drain();
    h.nativeEvent({ type: 'tabDragEnd', id: 1, [flag]: true });
    assert.equal(h.run('dragCtx'), null); assert.equal(h.document.querySelectorAll('.drag-ghost').length, 0);
    assert.equal(h.rpc('reorderTabs').length, 0); assert.equal(h.rpc('moveTabOut').length, 0);
  }
});
test('EXEC Escape requests native cancellation once and cleans on its acknowledgement', async () => {
  const h = chrome(); h.tabs([1, 2]); h.frame(); startDrag(h, 1); h.reply(h.rpc('beginTabDrag')[0], { native: true }); await drain();
  h.event(h.document.body, 'keydown', { key: 'Escape' }); assert.equal(h.rpc('cancelTabDrag').length, 1);
  h.nativeEvent({ type: 'tabDragEnd', id: 1, cancelled: true }); assert.equal(h.run('dragCtx'), null);
  assert.equal(h.rpc('cancelTabDrag').length, 1);
});
test('EXEC reduced motion or motion none disables tab FLIP, close ghosts, pulses and smooth scrolling', () => {
  for (const mode of ['reduced', 'none']) {
    const h = chrome({ reduced: mode === 'reduced' }); if (mode === 'none') h.document.documentElement.dataset.motion = 'none';
    h.tabs([1, 2, 3, 4, 5, 6]); h.frame(); h.tabs([6, 3, 2, 1, 4, 5], 6); h.frame(); h.tabs([6, 3, 2, 4, 5], 6); h.frame();
    h.document.getElementById('reload').click(); h.run('tabAfter.onclick()');
    assert.equal(h.document.animationLog.length, 0); assert.equal(h.document.querySelectorAll('.tab-exit-ghost').length, 0);
    assert.equal(h.document.getElementById('reload').classList.contains('spring-spin'), false);
    assert.equal(h.document.getElementById('tabs').lastScroll.behavior, 'instant');
  }
});
test('EXEC REGRESSION Design motion disabled/reduce also disables programmatic tab animations', async () => {
  for (const motion of [{ enabled: false }, { reducedMotion: 'reduce' }]) {
    const h = chrome(); await loadedDesign(h, 8, appearance(), { motion });
    h.tabs([1, 2]); h.frame(); h.tabs([2, 1], 2); h.frame();
    assert.equal(h.document.animationLog.length, 0, `WAAPI must honor Design motion ${JSON.stringify(motion)}`);
  }
});
test('EXEC reduced-motion menu opening has zero-duration WAAPI', async () => {
  const h = harness({ reduced: true, body: 'menu' }); h.document.body.dataset.page = 'menu'; h.load('common');
  const pending = h.window.RootedUI.panelMotion(true); assert.equal(h.document.animationLog.at(-1).options.duration, 0);
  h.finishAnimations(); await pending;
});
test('EXEC REGRESSION session shade honors reduced motion', () => {
  const h = harness({ reduced: true }); h.load('common'); h.window.RootedUI.sessionShade(true);
  assert.ok(h.document.animationLog.every(a => a.options.duration === 0), 'Session shade still animates under reduced motion');
});
test('EXEC wheel scrolling uses the current orientation and leaves Ctrl wheel alone', () => {
  const h = chrome(); h.tabs([1, 2, 3, 4, 5, 6]); h.frame(); const el = h.document.getElementById('tabs');
  assert.equal(h.event(el, 'wheel', { deltaX: 0, deltaY: 50 }).defaultPrevented, true); assert.equal(el.scrollLeft, 50);
  assert.equal(h.event(el, 'wheel', { deltaX: 0, deltaY: 50, ctrlKey: true }).defaultPrevented, false); assert.equal(el.scrollLeft, 50);
  h.document.documentElement.dataset.rootedTabs = 'left';
  assert.equal(h.event(el, 'wheel', { deltaX: 0, deltaY: 30 }).defaultPrevented, true); assert.equal(el.scrollTop, 30);
});

// Native lifecycle cannot execute in Node; these checks make that limitation explicit.
test('STATIC native close removes model entry and publishes state before deferred CEF teardown', () => {
  const close = section(source.shell, 'void RootedShell::CloseTab(', '\nvoid RootedShell::');
  assert.ok(close.indexOf('tabs_.erase(it)') < close.indexOf('SendTabsState()'));
  assert.ok(close.indexOf('SendTabsState()') < close.indexOf('CefPostDelayedTask'));
  assert.match(close, /NewTab\("rooted:\/\/app\/newtab\.html"\)/);
});
test('STATIC native new-tab failure rolls back placeholder and late attachment is safely deferred', () => {
  const create = section(source.shell, 'int64_t RootedShell::NewTab(', 'void RootedShell::CloseTab(');
  assert.match(create, /tab\.id = next_id_\+\+/); assert.match(create, /if \(!created\)[\s\S]*tabs_\.pop_back\(\)/);
  assert.match(create, /active_id_ = previous_id/);
  const attach = section(source.shell, 'void RootedShell::AttachBrowser(', 'void RootedShell::OnTabClosed(');
  assert.match(attach, /if \(it == tabs_\.end\(\)\)[\s\S]*CefPostDelayedTask[\s\S]*return;/);
  assert.match(attach, /id == active_id_ \? SW_SHOW : SW_HIDE/);
});
test('STATIC native reorder splices existing IDs and appends unspecified live tabs', () => {
  const reorder = section(source.shell, 'void RootedShell::ReorderTabs(', 'void RootedShell::Navigate(');
  assert.match(reorder, /reordered\.splice\(reordered\.end\(\), tabs_, it\)/);
  assert.match(reorder, /reordered\.splice\(reordered\.end\(\), tabs_\)/); assert.match(reorder, /SendTabsState\(\)/);
});
test('STATIC native Design writes check expected revision and broadcast before success reply', () => {
  const handler = section(source.shell, '} else if (cmd == "designSet"', '} else if (cmd == "designProfileSave"');
  assert.match(handler, /GetInt\("expectedRevision"\)/); assert.match(handler, /revision-conflict/);
  assert.match(handler, /SettingsChanged\(\);callback->Success\(saved\)/);
  const broadcast = section(source.shell, 'void RootedShell::SettingsChanged()', 'int RootedShell::MotionDelay()');
  assert.match(broadcast, /RootedDesignJson\(\)/); assert.match(broadcast, /RootedTrustedPage\(tab\.url\)/);
});
test('STATIC newtab CSS and native motion gate include system reduced-motion controls', () => {
  assert.match(source.newtab, /@media\s*\(prefers-reduced-motion:\s*reduce\)[^\n]*animation:\s*none\s*!important/);
  const gate = section(source.shell, 'int RootedShell::MotionDelay()', 'void ContentClient::OnLoadEnd(');
  assert.match(gate, /SPI_GETCLIENTAREAANIMATION/); assert.match(gate, /Setting\("motion"\)!="none"/);
});
