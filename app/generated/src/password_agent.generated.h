#pragma once
inline constexpr char kPasswordPageAgent[] =
R"ROOTEDPAGE(/* Private renderer closure. Not a served UI asset; build.py embeds it in C++.
 * Native code retains the returned function. Website code gets no API.
 * A save candidate is an attempted sign-in, NOT proof of authentication.
 */
(function(notify) {
  'use strict';
  if (typeof notify !== 'function') notify = function() {};
  try {
  if (!['https:', 'http:'].includes(location.protocol) && location.href !== 'about:blank') return '__rnm:ineligible:' + (window === window.top ? 'top' : 'sub') + ':' + location.protocol;
  const opaqueDocument = window.origin === 'null'; // sandboxed/opaque documents never receive credentials
  const webDocument = () => !opaqueDocument && ['https:', 'http:'].includes(location.protocol) && location.origin !== 'null';
  const apply = Reflect.apply, descriptor = Object.getOwnPropertyDescriptor;
  const getter = (proto, name) => descriptor(proto, name).get;
  const read = (fn, receiver) => apply(fn, receiver, []);
  const bind = (fn, receiver) => (...args) => apply(fn, receiver, args);
  const instance = Function.prototype[Symbol.hasInstance];
  const is = (value, Type) => apply(instance, Type, [value]);
  const Input = HTMLInputElement, Button = HTMLButtonElement, Form = HTMLFormElement, NativeURL = URL, NativeEvent = Event;
  const attrFn = Element.prototype.getAttribute;
  const attr = (node, name) => apply(attrFn, node, [name]) || '';
  const targetOf = getter(Event.prototype, 'target'), pathOf = Event.prototype.composedPath;
  const rootOf = Node.prototype.getRootNode;
  const shadowHost = getter(ShadowRoot.prototype, 'host'), shadowActive = getter(ShadowRoot.prototype, 'activeElement');
  const elementShadow = getter(Element.prototype, 'shadowRoot');
  const queryFragment = DocumentFragment.prototype.querySelectorAll;
  const valueOf = getter(Input.prototype, 'value'), typeOf = getter(Input.prototype, 'type');
  const setter = descriptor(Input.prototype, 'value').set, focus = HTMLElement.prototype.focus;
  const labelsOf = getter(Input.prototype, 'labels');
  const buttonFormOf = gett)ROOTEDPAGE"
R"ROOTEDPAGE(er(Button.prototype, 'form');
  const elementsOf = getter(Form.prototype, 'elements'), collectionLength = getter(HTMLCollection.prototype, 'length');
  const collectionItem = HTMLCollection.prototype.item;
  const formOf = getter(Input.prototype, 'form'), disabled = getter(Input.prototype, 'disabled'), readonly = getter(Input.prototype, 'readOnly');
  const actionOf = getter(Form.prototype, 'action'), targetOfForm = getter(Form.prototype, 'target');
  const connected = getter(Node.prototype, 'isConnected'), parent = getter(Node.prototype, 'parentElement');
  const textOf = getter(Node.prototype, 'textContent');
  const activeOf = getter(Document.prototype, 'activeElement'), visibleOf = getter(Document.prototype, 'visibilityState');
  const listLength = getter(NodeList.prototype, 'length'), listItem = NodeList.prototype.item;
  const queryDoc = Document.prototype.querySelectorAll, queryEl = Element.prototype.querySelectorAll;
  const closest = Element.prototype.closest, matches = Element.prototype.matches;
  const compare = Node.prototype.compareDocumentPosition, contains = Node.prototype.contains;
  const rectOf = Element.prototype.getBoundingClientRect, rectsOf = Element.prototype.getClientRects;
  const styleOf = bind(window.getComputedStyle, window), css = CSSStyleDeclaration.prototype.getPropertyValue;
  const hasFocus = bind(Document.prototype.hasFocus, document);
  const listen = bind(EventTarget.prototype.addEventListener, window), dispatch = EventTarget.prototype.dispatchEvent;
  const prevent = Event.prototype.preventDefault, stop = Event.prototype.stopImmediatePropagation;
  const later = bind(window.setTimeout, window), clock = bind(performance.now, performance);
  const test = RegExp.prototype.test;
  const urlOrigin = getter(NativeURL.prototype, 'origin'), urlProtocol = getter(NativeURL.prototype, 'protocol');
  const urlUser = getter(NativeURL.prototype, 'username'), urlPass = getter(NativeURL.prototype, 'password'), urlHref = getter(NativeURL.prototype, 'href');
  const newPassword = /(^|\s)new-pas)ROOTEDPAGE"
R"ROOTEDPAGE(sword(\s|$)/i, currentPassword = /(^|\s)current-password(\s|$)/i, otp = /one-time-code/i;
  const loginText = /log[\s_-]*in|sign[\s_-]*in|войти|вход|авториз|continue|продолж|далее|submit/i;
  const accountHint = /(^|[\s_.:-])(user(?:name)?|login|email|e-mail|identifier|account|логин|почта|телефон)([\s_.:-]|$)/i;
  const unrelatedHint = /(^|[\s_.:-])(search|query|captcha|otp|one.time.code|verification|confirm|newsletter|coupon|promo|поиск|код)([\s_.:-]|$)/i;
  let origin = webDocument() ? location.origin : ''; // about:blank is dormant until native activation
  const activation = navigator.userActivation;
  const activeGetter = activation ? getter(UserActivation.prototype, 'isActive') : null;
  const edited = new WeakSet(), knownSecrets = new WeakSet(), weakAdd = WeakSet.prototype.add, weakHas = WeakSet.prototype.has;
  let live = true, used = false, settled = false, lastSecret = null;
  let focusedField = null, focusedPair = null, focusedUrl = '', rememberedField = null, focusId = 0;
  let contextField = null, contextAt = -100000, offerEpoch = 0, nativePreparing = false;
  let lastOffer = -10000, submitIntent = -10000, lastInteraction = -10000, refreshPending = false;
  let popupCount = 0, popupIndex = -1;
  const activated = () => !activation || read(activeGetter, activation) || clock() - lastInteraction < 1500;
  function eventTarget(event) { const path = apply(pathOf, event, []); return path[0] || read(targetOf, event); }
  function deepActive() {
    let node = read(activeOf, document);
    for (let i = 0; is(node, Element) && i < 32; ++i) {
      const shadow = read(elementShadow, node), inner = shadow && read(shadowActive, shadow);
      if (!inner) break;
      node = inner;
    }
    return node;
  }
  function parentOf(node) {
    const p = read(parent, node); if (p) return p;
    const tree = apply(rootOf, node, []); return is(tree, ShadowRoot) ? read(shadowHost, tree) : null;
  }
  function current() {
    return live && webDocument() && location.origin === origin &&
      read(visibleOf, document) ===)ROOTEDPAGE"
R"ROOTEDPAGE( 'visible' && hasFocus();
  }
  // Native-initiated bind (toolbar / right-click / suggest popup): the user intent was
  // already confirmed by the native side (SafeTarget, document token, field id, Confirm
  // dialog). OS activation legitimately rests on the chrome/toolbar/popup window at this
  // moment, so document.hasFocus() is false even though the field is the right target.
  // Keep every other gate; prepareField re-focuses the field explicitly right after.
  function currentNative() {
    return live && webDocument() && location.origin === origin &&
      read(visibleOf, document) === 'visible';
  }
  function query(root, selector) {
    const list = apply(root === document ? queryDoc : is(root, DocumentFragment) ? queryFragment : queryEl, root, [selector]), result = [];
    for (let i = 0, n = read(listLength, list); i < n && i < 512; ++i) result.push(apply(listItem, list, [i]));
    return result;
  }
  function controls(root, selector) {
    if (!is(root, Form)) return query(root, selector);
    const list = read(elementsOf, root), result = [];
    for (let i = 0, n = read(collectionLength, list); i < n && i < 512; ++i) {
      const node = apply(collectionItem, list, [i]);
      if (node && apply(matches, node, [selector])) result.push(node);
    }
    return result;
  }
  function visible(node) {
    if (!node || !read(connected, node) || apply(closest, node, ['[hidden], [inert]'])) return false;
    const r = apply(rectOf, node, []);
    if (r.width <= 0 || r.height <= 0 || r.bottom <= 0 || r.right <= 0 || r.top >= innerHeight || r.left >= innerWidth || !apply(rectsOf, node, []).length) return false;
    for (let p = node; p; p = parentOf(p)) {
      if (apply(matches, p, ['[hidden], [inert]'])) return false;
      const s = styleOf(p);
      if (apply(css, s, ['display']) === 'none' || apply(css, s, ['visibility']) !== 'visible' || +apply(css, s, ['opacity']) === 0) return false;
    }
    return true;
  }
  function usable(node) { return is(node, Input) && visible(node) && !read(disabled, node) )ROOTEDPAGE"
R"ROOTEDPAGE(&& !read(readonly, node) && !apply(matches, node, [':disabled']); }
  function secretShape(node) {
    if (!is(node, Input)) return false;
    const type = read(typeOf, node);
    if (type === 'password') { apply(weakAdd, knownSecrets, [node]); return true; }
    // The site's "show password" control must not turn a password into a login.
    return type === 'text' && (apply(weakHas, knownSecrets, [node]) || apply(test, currentPassword, [attr(node, 'autocomplete')]));
  }
  function password(node) {
    return usable(node) && secretShape(node) && !apply(test, newPassword, [attr(node, 'autocomplete')]) && !apply(test, otp, [attr(node, 'autocomplete')]);
  }
  function secrets(root) { return controls(root, 'input').filter(node => secretShape(node) && visible(node)); }
  function fieldHint(node) {
    let hint = attr(node, 'name') + ' ' + attr(node, 'id') + ' ' + attr(node, 'aria-label') + ' ' + attr(node, 'placeholder');
    const labels = read(labelsOf, node);
    if (labels) for (let i = 0; i < Math.min(4, read(listLength, labels)); ++i) hint += ' ' + read(textOf, apply(listItem, labels, [i])).slice(0, 200);
    return hint.replace(/([a-z])([A-Z])/g, '$1 $2');
  }
  function userField(node) {
    return usable(node) && !secretShape(node) && ['text', 'email', 'tel'].includes(read(typeOf, node)) &&
      !apply(test, otp, [attr(node, 'autocomplete')]) && !apply(test, newPassword, [attr(node, 'autocomplete')]) &&
      !apply(test, unrelatedHint, [fieldHint(node)]);
  }
  function explicitUser(node) {
    return /(^|\s)(username|email)(\s|$)/i.test(attr(node, 'autocomplete')) || apply(test, accountHint, [fieldHint(node)]);
  }
  function safeAction(value) {
    try {
      const url = new NativeURL(value || location.href, location.href);
      return ['https:', 'http:'].includes(read(urlProtocol, url)) && read(urlOrigin, url) === origin && !read(urlUser, url) && !read(urlPass, url);
    } catch (_) { return false; }
  }
  function scope(secret) {
    const form = read(formOf, secret); if (form) return form;
    let )ROOTEDPAGE"
R"ROOTEDPAGE(best = read(parent, secret);
    for (let p = best; p; p = read(parent, p)) {
      if (secrets(p).length !== 1) break;
      best = p;
    }
    return best || apply(rootOf, secret, []);
  }
  function safeForm(field) {
    if (!current() || !usable(field)) return false;
    const form = read(formOf, field);
    if (form) {
      if (!is(form, Form) || !read(connected, form) || !safeAction(read(actionOf, form))) return false;
      const target = read(targetOfForm, form); if (target && target !== '_self') return false;
      for (const c of controls(form, '[formaction], [formtarget]')) {
        if (!safeAction(attr(c, 'formaction')) || (attr(c, 'formtarget') && attr(c, 'formtarget') !== '_self')) return false;
      }
    }
    for (const base of query(document, 'base[target]')) if (attr(base, 'target') && attr(base, 'target') !== '_self') return false;
    return true;
  }
  function safe(secret) {
    if (!password(secret) || !safeForm(secret)) return false;
    const all = secrets(scope(secret));
    return all.length === 1 && all[0] === secret;
  }
  function username(secret) {
    const inputs = controls(scope(secret), 'input').filter(userField);
    let found = null;
    for (const input of inputs) {
      if (explicitUser(input)) return input;
      if (apply(compare, input, [secret]) & Node.DOCUMENT_POSITION_FOLLOWING) found = input;
    }
    return found || (inputs.length === 1 ? inputs[0] : null);
  }
  function fillPair(field) {
    if (password(field)) return safe(field) ? {secret: field, user: username(field)} : null;
    if (!userField(field) || !safeForm(field)) return null;
    let region = read(formOf, field);
    if (!region) {
      const tree = apply(rootOf, field, []);
      region = read(parent, field) || tree;
      while (region !== tree && !secrets(region).length) region = read(parent, region) || tree;
    }
    const all = secrets(region);
    if (all.length) {
      const secret = all[0];
      return all.length === 1 && safe(secret) && username(secret) === field ? {secret, user: fie)ROOTEDPAGE"
R"ROOTEDPAGE(ld} : null;
    }
    if (!explicitUser(field)) {
      if (read(typeOf, field) !== 'email' || !controls(region, 'button, input[type="submit"], [role="button"]').some(node =>
        visible(node) && apply(test, loginText, [read(textOf, node) + ' ' + attr(node, 'value') + ' ' + attr(node, 'aria-label')]))) return null;
    }
    return {secret: null, user: field};
  }
  function samePair(a, b) { return !!a && !!b && a.secret === b.secret && a.user === b.user; }
  function bindField(field, pair) {
    if (focusedField !== field || !samePair(pair, focusedPair) || focusedUrl !== location.href) {
      ++focusId; popupCount = 0; popupIndex = -1;
    }
    focusedField = field; focusedPair = pair; focusedUrl = location.href; rememberedField = field;
    if (pair.secret) lastSecret = pair.secret;
    return focusId;
  }
  function suggest(field, force = false, nativeRequest = false) {
    const pair = fillPair(field);
    // The dropdown is an offer for untouched fields only: any typed or
    // pre-filled text means the visitor is already on their own track.
    if (!pair || read(valueOf, field) !== '' || deepActive() !== field || (!nativeRequest && !activated())) return false;
    if (!force && focusedField === field && samePair(pair, focusedPair) && focusedUrl === location.href && clock() - lastOffer < 500) return true;
    bindField(field, pair); lastOffer = clock();
    const r = apply(rectOf, field, []), scale = window.devicePixelRatio || 1;
    notify('arm'); notify('suggest', focusId, Math.max(0, r.left) * scale, Math.max(0, r.top) * scale,
      Math.min(innerWidth, r.right) * scale, Math.min(innerHeight, r.bottom) * scale);
    return true;
  }
  function dismiss() {
    focusedField = null; focusedPair = null; focusedUrl = ''; popupCount = 0; popupIndex = -1; ++focusId;
    if (live) notify('dismiss');
  }
  function refreshFocused() {
    if (refreshPending || !live || clock() - lastInteraction > 1500) return;
    refreshPending = true;
    later(() => {
      refreshPending = false;
      if (!current() ||)ROOTEDPAGE"
R"ROOTEDPAGE( !activated() || clock() - lastInteraction > 1500 || nativePreparing) return;
      const field = deepActive();
      if (fillPair(field) && read(valueOf, field) === '') suggest(field);
      else if (focusedField) dismiss();
    }, 40);
  }
  function candidate(secret) {
    if (used || !safe(secret) || (!activated() && !apply(weakHas, edited, [secret]))) return;
    const user = username(secret); let name = user ? read(valueOf, user) : '', value = read(valueOf, secret);
    try {
      if (!value || value.length > 4096 || name.length > 1024 || value.includes('\0') || name.includes('\0')) return;
      const form = read(formOf, secret), action = form ? read(actionOf, form) : location.href;
      notify('arm');
      if (notify('candidate', name, value, read(urlHref, new NativeURL(action || location.href, location.href))) !== true) return;
      used = true; settled = true;
      later(() => { if (live) notify('submitted'); }, 0);
    } finally { name = ''; value = ''; }
  }
  function eligibleFor(target, form = null) {
    if (password(target) && (!form || read(formOf, target) === form)) return target;
    if (password(lastSecret) && (!form || read(formOf, lastSecret) === form)) return lastSecret;
    const values = controls(form || document, 'input').filter(password);
    return values.length === 1 ? values[0] : null;
  }
  function nativeField() {
    const active = deepActive();
    if (fillPair(active)) return active;
    // Do not silently leave a deliberately focused search/OTP/payment field.
    if (is(active, Input)) return null;
    if (rememberedField && fillPair(rememberedField)) return rememberedField;
    const regions = [document], pairs = [];
    for (let i = 0; i < regions.length && i < 64; ++i) {
      for (const node of query(regions[i], 'input')) {
        const pair = fillPair(node);
        if (pair && !pairs.some(old => samePair(old.pair, pair))) pairs.push({field: node, pair});
      }
      for (const node of query(regions[i], '*')) {
        const shadow = read(elementShadow, node);
    )ROOTEDPAGE"
R"ROOTEDPAGE(    if (shadow && regions.length < 64) regions.push(shadow);
      }
    }
    return pairs.length === 1 ? pairs[0].field : null;
  }
  function prepareField(field) {
    watchFieldRoot(field);
    // Diagnostic codes (negative) travel to the browser log via kReady; >0 = bound field id.
    if (!currentNative()) return -1;
    if (!fillPair(field)) return -2;
    nativePreparing = true;
    try {
      if (deepActive() !== field) apply(focus, field, [{preventScroll: true}]);
      const pair = fillPair(field);
      if (!pair) return -2;
      if (deepActive() !== field) return -3;
      const bound = bindField(field, pair);
      return bound ? bound : -4;
    } finally { nativePreparing = false; }
  }
  function watchFieldRoot(field) {
    // Document observers cannot see mutations inside a shadow root. Observe
    // only roots the user actually touched, including nested shadow hosts.
    for (let node = field, depth = 0; is(node, Element) && depth < 32; ++depth) {
      const root = apply(rootOf, node, []);
      if (!is(root, ShadowRoot)) break;
      if (!apply(weakHas, observedRoots, [root]) && observedCount < 64) {
        apply(weakAdd, observedRoots, [root]); ++observedCount;
        observer.observe(root, mutationOptions);
      }
      node = read(shadowHost, root);
    }
  }
  listen('pointerdown', event => {
    if (!event.isTrusted) return;
    lastInteraction = clock(); watchFieldRoot(eventTarget(event));
    if (event.button === 2) { contextField = eventTarget(event); contextAt = clock(); }
  }, true);
  listen('contextmenu', event => {
    if (!event.isTrusted || !current()) return;
    contextField = eventTarget(event); contextAt = clock(); lastInteraction = clock();
  }, true);
  listen('keydown', event => { if (event.isTrusted && !event.ctrlKey && !event.metaKey && !event.altKey) lastInteraction = clock(); }, true);
  listen('input', event => {
    if (!event.isTrusted) return;
    const node = eventTarget(event); lastInteraction = clock();
    if (password(node)) { lastSecret = node; apply(w)ROOTEDPAGE"
R"ROOTEDPAGE(eakAdd, edited, [node]); }
    refreshFocused();
  }, true);
  listen('focusin', event => {
    if (!event.isTrusted || nativePreparing) return;
    const node = eventTarget(event); watchFieldRoot(node);
    if (fillPair(node) && read(valueOf, node) === '') suggest(node); else dismiss();
    refreshFocused(); // Frameworks may remove readonly/change type AFTER capture.
  }, true);
  listen('click', event => {
    if (!event.isTrusted || !current() || !activated() || nativePreparing) return;
    const target = eventTarget(event);
    if (fillPair(target) && read(valueOf, target) === '') { suggest(target, true); return; }
    refreshFocused();
    if (!is(target, Element)) return;
    const control = apply(closest, target, ['button, input[type="submit"], [role="button"]']);
    if (!control || !visible(control)) return;
    const kind = attr(control, 'type').toLowerCase();
    if (kind === 'reset' || (is(control, Button) && control.disabled)) return;
    if (kind === 'submit' || (is(control, Button) && !kind) || apply(test, loginText, [read(textOf, control) + ' ' + attr(control, 'value') + ' ' + attr(control, 'aria-label')])) {
      const form = is(control, Button) ? read(buttonFormOf, control) : is(control, Input) ? read(formOf, control) : apply(closest, control, ['form']);
      const secret = eligibleFor(target, form);
      if (secret && (form || apply(contains, scope(secret), [control]))) { submitIntent = clock(); candidate(secret); }
    }
  }, true);
  listen('submit', event => {
    if (!event.isTrusted || !current() || clock() - submitIntent > 1500) return;
    const form = read(targetOf, event); if (!is(form, Form)) return;
    const secret = eligibleFor(deepActive(), form); if (secret) candidate(secret);
  }, true);
  listen('keydown', event => {
    if (!event.isTrusted || !current() || event.isComposing) return;
    if (event.key === 'Escape') { if (popupCount) { apply(prevent, event, []); apply(stop, event, []); } dismiss(); return; }
    if (event.ctrlKey || event.altKey || event.metaKey) return;
  )ROOTEDPAGE"
R"ROOTEDPAGE(  if (popupCount && focusedField === deepActive() && samePair(fillPair(focusedField), focusedPair)) {
      const key = event.key;
      if (key === 'ArrowDown' || key === 'ArrowUp' || (key === 'Enter' && popupIndex >= 0)) {
        if (key === 'ArrowDown') popupIndex = (popupIndex + 1) % popupCount;
        if (key === 'ArrowUp') popupIndex = popupIndex < 0 ? popupCount - 1 : (popupIndex + popupCount - 1) % popupCount;
        apply(prevent, event, []); apply(stop, event, []); notify('pickKey', focusId, key);
        return;
      }
    }
    if (event.key === 'ArrowDown' && fillPair(deepActive())) { suggest(deepActive(), true); return; }
    if (event.key !== 'Enter') return;
    const target = eventTarget(event); if (!is(target, Input)) return;
    const secret = eligibleFor(target, read(formOf, target));
    if (secret && (target === secret || apply(contains, scope(secret), [target]))) { submitIntent = clock(); candidate(secret); }
  }, true);
  listen('scroll', () => { dismiss(); refreshFocused(); }, true);
  listen('resize', () => { dismiss(); refreshFocused(); }, true);
  listen('focusout', () => later(() => { if (focusedField && deepActive() !== focusedField) dismiss(); }, 0), true);
  listen('pagehide', event => {
    if (!live) return;
    live = false; ++offerEpoch; focusedField = null; focusedPair = null; rememberedField = null; contextField = null; lastSecret = null;
    popupCount = 0; popupIndex = -1; ++focusId; notify(event.persisted ? 'suspend' : 'release');
  }, true);
  listen('pageshow', event => {
    if (!event.isTrusted || !event.persisted || location.origin !== origin) return;
    live = true; used = false; settled = false; focusedField = null; focusedPair = null; lastSecret = null; ++focusId; submitIntent = -10000;
    notify('resume'); notify('arm');
  }, true);
  listen('visibilitychange', () => { if (read(visibleOf, document) !== 'visible') dismiss(); }, true);
  // Bounded, debounced, only while the user is interacting; no page-wide polling.
  const observedRoots = new WeakSet(); let )ROOTEDPAGE"
R"ROOTEDPAGE(observedCount = 0;
  const mutationOptions = {subtree: true, childList: true, attributes: true,
    attributeFilter: ['type', 'autocomplete', 'readonly', 'disabled', 'hidden', 'inert', 'class', 'style', 'name', 'id', 'form', 'action', 'target']};
  const observer = new MutationObserver(refreshFocused);
  observer.observe(document, mutationOptions);
  return function(mode = 'check', id = 0, name = '', value = '') {
    if (mode === 'activate') {
      if (!live || typeof id !== 'string' || !id || !webDocument() ||
          location.origin !== id || (origin && origin !== id)) return false;
      origin = id;
      return true;
    }
    if (mode === 'offer') {
      const serial = ++offerEpoch;
      const field = clock() - contextAt < 30000 ? contextField : deepActive();
      const attempt = remaining => {
        if (!live || serial !== offerEpoch) return;
        if (!current() && remaining > 0) { later(() => attempt(remaining - 1), 40); return; }
        if (prepareField(field) && suggest(field, true, true)) return;
        notify('arm'); notify('unavailable');
      };
      later(() => attempt(5), 40); // Let the native context menu finish restoring focus.
      return true;
    }
    if (mode === 'prepare') return prepareField(nativeField());
    if (mode === 'reset') { used = false; settled = false; submitIntent = -10000; return true; }
    if (mode === 'check') return used && settled && current();
    if (mode === 'popup') {
      if (id !== focusId || !focusedField) return false;
      popupCount = Number.isInteger(name) ? Math.max(0, Math.min(10000, name)) : 0; popupIndex = -1;
      return true;
    }
    if (!['probe', 'password', 'fill'].includes(mode) || id !== focusId || !focusedField ||
        focusedUrl !== location.href || deepActive() !== focusedField || !focusedPair) return false;
    const pair = fillPair(focusedField);
    if (!samePair(pair, focusedPair)) return false;
    if (mode === 'probe') return true;
    if (mode === 'password') return !!pair.secret;
    if (typeof name !== 'string)ROOTEDPAGE"
R"ROOTEDPAGE(' || typeof value !== 'string' || name.length > 1024 || value.length > 4096 ||
        name.includes('\0') || value.includes('\0') || /[\r\n]/.test(name) || /[\r\n]/.test(value)) return false;
    const {secret, user} = pair;
    if ((!secret && !name) || (secret && !value)) return false;
    const valid = () => id === focusId && focusedUrl === location.href && current() &&
      deepActive() === focusedField && samePair(fillPair(focusedField), pair);
    const change = (input, text) => {
      if (!valid()) return false;
      apply(setter, input, [text]);
      apply(dispatch, input, [new NativeEvent('input', {bubbles: true, composed: true})]);
      if (!valid()) return false;
      apply(dispatch, input, [new NativeEvent('change', {bubbles: true, composed: true})]);
      return valid() && read(valueOf, input) === text;
    };
    // Dispatch username FIRST, then assign the password. Controlled frameworks
    // may render on username input and otherwise overwrite an already-set secret.
    if (user && name && !change(user, name)) return false;
    if (secret && (!change(secret, value) || read(valueOf, secret) !== value)) return false;
    lastInteraction = -10000; // Do not reopen from a queued hydration/layout refresh.
    dismiss();
    return true;
  };
  } catch (err) {
    return '__rnm:throw:' + (err && err.message ? err.message : String(err));
  }
})(window.__rnmNativeSave)
)ROOTEDPAGE"
;
