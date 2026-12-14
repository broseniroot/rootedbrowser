import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import {fileURLToPath} from 'node:url';

// BUGS-r8953 §1: the model-picker open/close state machine, exercised against
// the shipped ui-source/model-picker.js with a minimal DOM stub (no browser).
const app = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const source = fs.readFileSync(path.join(app, 'ui-source/model-picker.js'), 'utf8');

function makeClassList() {
  const set = new Set();
  return {
    add(...names) { for (const n of names) set.add(n); },
    remove(...names) { for (const n of names) set.delete(n); },
    toggle(name, force) {
      const next = force === undefined ? !set.has(name) : !!force;
      if (next) set.add(name); else set.delete(name);
      return next;
    },
    contains(name) { return set.has(name); },
  };
}

function makeEl(tag = 'div') {
  const el = {
    tag,
    children: [],
    dataset: {},
    style: {},
    hidden: false,
    value: '',
    focused: false,
    classList: makeClassList(),
    _attrs: {},
    _qs: {},
    setAttribute(k, v) { this._attrs[k] = String(v); },
    getAttribute(k) { return this._attrs[k] ?? null; },
    append(...nodes) { for (const n of nodes) this.children.push(n); },
    replaceChildren() { this.children = []; },
    querySelector(sel) { return (this._qs[sel] ??= makeEl(sel)); },
    querySelectorAll() { return []; },
    // DOM adapter only; animation/layout is covered by workspace_edge_browser.mjs.
    animate(frames, timing) {
      assert.ok(frames.length >= 2);
      assert.ok(timing.duration > 0);
      const animation = {frames, timing, cancelled: false, cancel() { this.cancelled = true; }};
      (this.animations ??= []).push(animation);
      return animation;
    },
    addEventListener() {},
    focus() { this.focused = true; },
    contains(t) { return t === this || this.children.includes(t); },
    closest() { return null; },
    getBoundingClientRect() {
      return {top: 200, bottom: 240, left: 0, right: 200, width: 200, height: 40};
    },
  };
  Object.defineProperty(el, 'offsetWidth', {get() { return 100; }});
  return el;
}

const docListeners = {};
let matchReduced = false;

globalThis.getComputedStyle = element => ({
  opacity: '1', transform: 'none',
  // CSSStyleDeclaration returns the empty string for absent custom properties.
  getPropertyValue(name) { return element.style[name] ?? ''; },
});
globalThis.innerWidth = 1280;
globalThis.innerHeight = 800;
globalThis.matchMedia = () => ({matches: matchReduced});
globalThis.ResizeObserver = class { observe() {} unobserve() {} disconnect() {} };
globalThis.addEventListener = () => {};
globalThis.RootedModels = {meta: () => ({name: 'm', context: 1000})};
globalThis.document = {
  createElement: (tag) => makeEl(tag),
  body: makeEl('body'),
  documentElement: {dataset: {}},
  activeElement: null,
  addEventListener: (type, fn) => { (docListeners[type] ??= []).push(fn); },
};
// eslint-disable-next-line no-eval
(0, eval)(source + '\nthis.RootedModelPicker = RootedModelPicker;');
const Picker = globalThis.RootedModelPicker;
assert.ok(Picker, 'Picker class exported');

function makePicker() {
  const model = makeEl('select');
  const reasoning = makeEl('select');
  reasoning.options = [{value: 'default', text: 'Default'}];
  reasoning.value = 'default';
  reasoning.dispatchEvent = () => {};
  const modelButton = makeEl('button');
  const effortButton = makeEl('button');
  const picker = new Picker({
    model,
    reasoning,
    modelButton,
    effortButton,
    getConfig: () => ({providers: [{id: 'p', name: 'P', enabled: true, models: ['m']}] }),
    onManage: () => {},
  });
  return {picker, model, reasoning, modelButton, effortButton};
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

test('open shows with the open class, toggle closes with a fade then hides', async () => {
  const {picker, modelButton} = makePicker();
  assert.equal(picker.popup.hidden, true);
  modelButton.onclick();
  assert.equal(picker.popup.hidden, false);
  assert.ok(picker.popup.classList.contains('popover-open'));
  modelButton.onclick();
  assert.ok(!picker.popup.classList.contains('popover-open'));
  assert.equal(picker.popup.hidden, false, 'still visible during fade-out');
  await sleep(220);
  assert.equal(picker.popup.hidden, true);
});

test('reopen during fade-out cancels the hide (no appear-disappear flicker)', async () => {
  const {picker, modelButton} = makePicker();
  modelButton.onclick();
  modelButton.onclick();
  await sleep(40);
  modelButton.onclick();
  assert.equal(picker.popup.hidden, false);
  assert.ok(picker.popup.classList.contains('popover-open'));
  await sleep(220);
  assert.equal(picker.popup.hidden, false, 'must stay open, hide was cancelled');
  assert.ok(picker.popup.classList.contains('popover-open'));
});

test('double close does not restart the fade or re-show', async () => {
  const {picker, modelButton} = makePicker();
  modelButton.onclick();
  modelButton.onclick();
  await sleep(40);
  assert.equal(picker.popup.hidden, false);
  picker.close();
  await sleep(220);
  assert.equal(picker.popup.hidden, true);
  assert.ok(!picker.popup.classList.contains('popover-open'));
});

test('Escape closes and returns focus to the chip', async () => {
  const {picker, modelButton} = makePicker();
  modelButton.onclick();
  assert.ok(picker.isOpen(picker.popup));
  for (const fn of docListeners.keydown ?? []) fn({key: 'Escape', preventDefault() {}});
  assert.ok(!picker.isOpen(picker.popup));
  assert.ok(modelButton.focused);
  await sleep(220);
  assert.equal(picker.popup.hidden, true);
});

test('outside pointerdown closes, inside clicks do not', async () => {
  const {picker, modelButton} = makePicker();
  modelButton.onclick();
  for (const fn of docListeners.pointerdown ?? []) fn({target: picker.popup});
  assert.ok(picker.isOpen(picker.popup));
  const outside = makeEl('button');
  for (const fn of docListeners.pointerdown ?? []) fn({target: outside});
  assert.ok(!picker.isOpen(picker.popup));
  await sleep(220);
  assert.equal(picker.popup.hidden, true);
});

test('effort toggle opens and closes on its own state', async () => {
  const {picker, effortButton} = makePicker();
  effortButton.onclick();
  assert.ok(picker.isOpen(picker.effort));
  effortButton.onclick();
  assert.ok(!picker.isOpen(picker.effort));
  await sleep(220);
  assert.equal(picker.effort.hidden, true);
});

test('reduced motion hides instantly without the open class lingering', async () => {
  matchReduced = true;
  try {
    const {picker, modelButton} = makePicker();
    modelButton.onclick();
    assert.equal(picker.popup.hidden, false);
    modelButton.onclick();
    assert.equal(picker.popup.hidden, true);
  } finally {
    matchReduced = false;
  }
});

test('custom width, alignment and layout come from computed CSS', () => {
  const {picker, modelButton} = makePicker();
  Object.assign(picker.popup.style, {
    '--picker-width': '120px', '--picker-align': ' center ', '--picker-layout': ' tree ',
  });
  modelButton.onclick();
  assert.equal(picker.popup.style.width, '120px');
  assert.equal(picker.popup.style.left, '40px');
  assert.ok(picker.popup.classList.contains('picker-tree'));
  picker.close();
});
