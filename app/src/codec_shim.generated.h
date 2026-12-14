#pragma once
inline constexpr char kCodecShim[] =
R"ROOTEDPAGE(/* H.264/AAC compatibility shim — docs/MEDIA-CODECS-PLAN.md §3.1, §9 step 8.
 * Private renderer closure: not a served UI asset. build.py embeds it in
 * app/src/codec_shim.generated.h; codec_renderer.cc evaluates it in
 * OnContextCreated, before any page script, for http(s) frames: on every
 * site («Автоматически», minus the exclusions) or on the sites of the list in
 * Settings «Совместимость H.264/AAC». The native transport arrives as the
 * IIFE argument and is never reachable from the page.
 *
 * MediaSource reports avc1/avc3/mp4a (+ hvc1/ac-3/ec-3 when Windows has the
 * decoder) as supported. addSourceBuffer() for such a type returns a virtual
 * SourceBuffer backed by real `video/webm; codecs="vp9"` / `audio/webm;
 * codecs="opus"` buffers, created immediately (Chromium forbids
 * addSourceBuffer after the first append). Appended MP4 bytes go to
 * rooted_codec_host (session per virtual buffer); its WebM output is appended
 * to the real buffers with the source timestamps.
 * Returns 'rooted-codec:installed' or 'rooted-codec:<reason>'.
 */
(function (native) {
  'use strict';
  try {
    if (!native || typeof native.open !== 'function') return 'rooted-codec:no-native';
    if (location.protocol !== 'https:' && location.protocol !== 'http:') return 'rooted-codec:ineligible';
    // Site check: the frame's own host and the tab's top-level host
    // (location.ancestorOrigins), so a player embedded from another domain
    // follows the site of the tab. sites "*" = every site («Автоматически»)
    // except native.exclude.
    const norm = (h) => String(h).toLowerCase().replace(/\.+$/, '');
    const list = (v) => String(v || '').toLowerCase().split(',').map((s) => s.trim()).filter(Boolean);
    const host = norm(location.hostname);
    let top = host;
    try {
      const a = location.ancestorOrigins;
      if (a && a.length) {
        const m = /^[a-z][a-z0-9+.-]*:\/\/([^/:?#]+)/i.exec(String(a[a.length - 1]));
        if (m) top = norm(m[1]);
      }
    } catch (_) { /* no ancestorOrigins: own host o)ROOTEDPAGE"
R"ROOTEDPAGE(nly */ }
    const hosts = top === host ? [host] : [host, top];
    const listed = (names) => hosts.some((h) => names.some((s) => h === s || h.endsWith('.' + s)));
    const sites = list(native.sites);
    if (listed(list(native.exclude))) return 'rooted-codec:ineligible';
    if (!sites.includes('*') && !listed(sites)) return 'rooted-codec:ineligible';
    const caps = new Set(String(native.caps || '').split(',').filter(Boolean));
    if (!caps.size) return 'rooted-codec:no-decoders';
    const MS = globalThis.MediaSource, SB = globalThis.SourceBuffer;
    if (typeof MS !== 'function' || typeof SB !== 'function') return 'rooted-codec:no-mse';

    const apply = Reflect.apply, define = Object.defineProperty, describe = Object.getOwnPropertyDescriptor;
    const ET = EventTarget.prototype, addListener = ET.addEventListener, removeListener = ET.removeEventListener;
    const dispatch = ET.dispatchEvent, NativeEvent = Event, NativeDOMException = DOMException;
    const NativeEventTarget = EventTarget, setProto = Object.setPrototypeOf, U8 = Uint8Array, AB = ArrayBuffer;
    const isView = ArrayBuffer.isView, abSlice = ArrayBuffer.prototype.slice;
    const now = () => performance.now();

    // ---- native-looking replacements --------------------------------------
    const masks = new WeakMap(), fnToString = Function.prototype.toString;
    const mask = (fn, label) => { masks.set(fn, 'function ' + label + '() { [native code] }'); return fn; };
    const toString = { toString() { const m = masks.get(this); return m !== undefined ? m : apply(fnToString, this, arguments); } }.toString;
    mask(toString, 'toString');
    define(Function.prototype, 'toString', { value: toString, writable: true, configurable: true, enumerable: false });
    // Method shorthand: like native methods, no `prototype` and not constructible.
    const named = (name, length, fn) => {
      const m = { [name](...args) { return apply(fn, this, args); } }[name];
      define(m, 'name', { value: name });
      define(m, 'length', { value: length })ROOTEDPAGE"
R"ROOTEDPAGE();
      return mask(m, name);
    };
    function replaceMethod(target, name, make) {
      const d = describe(target, name);
      if (!d || typeof d.value !== 'function') return null;
      const original = d.value;
      define(target, name, { value: named(name, original.length, make(original)), writable: d.writable, enumerable: d.enumerable, configurable: d.configurable });
      return original;
    }
    function replaceAccessor(target, name, makeGet, makeSet) {
      const d = describe(target, name);
      if (!d || !d.get) return null;
      const next = { get: named('get ' + name, 0, makeGet(d.get)), enumerable: d.enumerable, configurable: d.configurable };
      if (d.set) next.set = named('set ' + name, 1, makeSet(d.set));
      define(target, name, next);
      return d;
    }
    const domError = (name, message) => new NativeDOMException(message, name);

    // ---- type checks -------------------------------------------------------
    const nativeIsTypeSupported = MS.isTypeSupported;
    function parseType(type) {
      const m = /^\s*([a-z0-9!#$&^_.+-]+\/[a-z0-9!#$&^_.+-]+)\s*(?:;([\s\S]*))?$/i.exec(String(type));
      if (!m) return null;
      const params = m[2] || '';
      const c = /(?:^|;)\s*codecs\s*=\s*(?:"([^"]*)"|([^;\s]*))/i.exec(params);
      const codecs = c ? (c[1] !== undefined ? c[1] : c[2] || '').split(',').map((s) => s.trim()).filter(Boolean) : [];
      return { container: m[1].toLowerCase(), codecs };
    }
    function kind(codec) {
      const c = codec.toLowerCase();
      if (/^avc[13](\.[0-9a-f]{6})?$/.test(c)) return caps.has('h264') ? 'video' : null;
      if (/^(hvc1|hev1)(\.|$)/.test(c)) return caps.has('hevc') ? 'video' : null;
      if (/^mp4a\.40\.(2|5|29)$/.test(c) || c === 'mp4a.40' || c === 'mp4a') return caps.has('aac') ? 'audio' : null;
      if (c === 'ac-3' || c === 'mp4a.a5') return caps.has('ac3') ? 'audio' : null;
      if (c === 'ec-3' || c === 'mp4a.a6') return caps.has('eac3') ? 'audio' : null;
      return null;
    }
    function nativeSupports(ty)ROOTEDPAGE"
R"ROOTEDPAGE(pe) { try { return !!apply(nativeIsTypeSupported, MS, [type]); } catch (_) { return false; } }
    // {video, audio} when `type` needs transcoding, otherwise null.
    function plan(type) {
      const t = parseType(type);
      if (!t || (t.container !== 'video/mp4' && t.container !== 'audio/mp4') || !t.codecs.length) return null;
      let video = false, audio = false;
      for (const codec of t.codecs) {
        const k = kind(codec);
        if (!k || (k === 'video' && (video || t.container === 'audio/mp4')) || (k === 'audio' && audio)) return null;
        if (k === 'video') video = true; else audio = true;
      }
      return nativeSupports(type) ? null : { video, audio };
    }

    // Default limit 1080p30 / 720p60 (§3.5); one step down on every SLOW
    // from the host (at most every 10 s).
    const LADDER = [1920 * 1080 * 60, 1920 * 1080 * 30, 1280 * 720 * 30, 854 * 480 * 30, 640 * 360 * 30];
    let limit = 1, lastSlow = -Infinity;
    function onSlow() { const t = now(); if (t - lastSlow > 10000 && limit < LADDER.length - 1) { limit++; lastSlow = t; } }
    function smooth(video) {
      if (!video) return true;
      const fps = Number(video.framerate) || 30, w = Number(video.width) || 1920, h = Number(video.height) || 1080;
      return w * h * fps <= LADDER[limit] * 1.02;
    }

    const isTypeSupported = (original) => function (type) {
      if (arguments.length && plan(type)) return true;
      return apply(original, this, arguments);
    };
    replaceMethod(MS, 'isTypeSupported', isTypeSupported);
    const MMS = globalThis.ManagedMediaSource;
    if (typeof MMS === 'function' && Object.prototype.hasOwnProperty.call(MMS, 'isTypeSupported')) replaceMethod(MMS, 'isTypeSupported', isTypeSupported);
    // Keep MSE on the main thread, where this shim lives (§3.1).
    for (const Ctor of [MS, MMS]) {
      if (typeof Ctor !== 'function') continue;
      const d = describe(Ctor, 'canConstructInDedicatedWorker');
      if (d && d.get) define(Ctor, 'canConstructInDedicatedWorker', { get: named('ge)ROOTEDPAGE"
R"ROOTEDPAGE(t canConstructInDedicatedWorker', 0, function () { return false; }), enumerable: d.enumerable, configurable: true });
    }
    const MC = globalThis.MediaCapabilities;
    if (MC && MC.prototype) {
      replaceMethod(MC.prototype, 'decodingInfo', (original) => function (config) {
        try {
          if (config && typeof config === 'object' && config.type === 'media-source' && !config.keySystemConfiguration) {
            const v = config.video, a = config.audio;
            const pv = v && v.contentType ? plan(v.contentType) : null, pa = a && a.contentType ? plan(a.contentType) : null;
            if (pv || pa) {
              const supported = (!v || !!pv || nativeSupports(v.contentType)) && (!a || !!pa || nativeSupports(a.contentType));
              // powerEfficient:false so players that can choose prefer native VP9/AV1.
              return Promise.resolve({ supported, smooth: supported && (!pv || smooth(v)), powerEfficient: false, keySystemAccess: null, configuration: config });
            }
          }
        } catch (_) { /* fall through to the native answer */ }
        return apply(original, this, arguments);
      });
    }

    // ---- fake TimeRanges for the intersection of two real buffers ---------
    const ranges = new WeakMap(), TR = globalThis.TimeRanges;
    const trLength = describe(TR.prototype, 'length').get, trStart = TR.prototype.start, trEnd = TR.prototype.end;
    const boundsError = (i, n) => domError('IndexSizeError', 'The index provided (' + i + ') is greater than or equal to the maximum bound (' + n + ').');
    replaceAccessor(TR.prototype, 'length', (get) => function () { const r = ranges.get(this); return r ? r.length : apply(get, this, []); });
    for (const [name, at] of [['start', 0], ['end', 1]]) {
      replaceMethod(TR.prototype, name, (original) => function (index) {
        const r = ranges.get(this);
        if (!r) return apply(original, this, arguments);
        const i = index >>> 0;
        if (i >= r.length) throw boundsError(i, r.length);
        return r[)ROOTEDPAGE"
R"ROOTEDPAGE(i][at];
      });
    }
    const listRanges = (tr) => { const n = apply(trLength, tr, []), out = []; for (let i = 0; i < n; i++) out.push([apply(trStart, tr, [i]), apply(trEnd, tr, [i])]); return out; };
    function intersect(a, b) {
      const out = [];
      for (let i = 0, j = 0; i < a.length && j < b.length;) {
        const s = Math.max(a[i][0], b[j][0]), e = Math.min(a[i][1], b[j][1]);
        if (s < e) out.push([s, e]);
        if (a[i][1] < b[j][1]) i++; else j++;
      }
      return out;
    }
    function fakeRanges(list) { const tr = Object.create(TR.prototype); ranges.set(tr, list); return tr; }

    // ---- virtual SourceBuffer ----------------------------------------------
    const msAdd = MS.prototype.addSourceBuffer, msRemove = MS.prototype.removeSourceBuffer;
    const msEndOfStream = MS.prototype.endOfStream, msReadyState = describe(MS.prototype, 'readyState').get;
    const msBuffers = describe(MS.prototype, 'sourceBuffers')?.get;
    const SBP = SB.prototype, sbAppend = SBP.appendBuffer, sbAbort = SBP.abort, sbRemove = SBP.remove;
    const sbGet = (name) => describe(SBP, name) && describe(SBP, name).get, sbSet = (name) => describe(SBP, name) && describe(SBP, name).set;
    const sbUpdating = sbGet('updating'), sbBuffered = sbGet('buffered');
    const states = new WeakMap(), byMediaSource = new WeakMap();
    const EVENTS = ['updatestart', 'update', 'updateend', 'error', 'abort'];
    const TRANSIENT = /host-crashed|host-unavailable|no such session|limit: (requests|queue)/;
    const readyState = (ms) => apply(msReadyState, ms, []);
    const fire = (st, name) => apply(dispatch, st.target, [new NativeEvent(name)]);
    const reals = (st) => [st.video, st.audio].filter(Boolean);
    const realUpdating = (sb) => apply(sbUpdating, sb, []);

    function once(sb) {
      return new Promise((resolve) => {
        let failed = false;
        const onError = () => { failed = true; };
        const onEnd = () => { apply(removeListener, sb, ['error', onError]); apply(removeListener, sb, ['update)ROOTEDPAGE"
R"ROOTEDPAGE(end', onEnd]); resolve(!failed); };
        apply(addListener, sb, ['error', onError]);
        apply(addListener, sb, ['updateend', onEnd]);
      });
    }
    async function idle(sb) { while (realUpdating(sb)) await once(sb); }
    async function appendReal(sb, bytes) {
      await idle(sb);
      const done = once(sb);
      apply(sbAppend, sb, [bytes]);
      if (!(await done)) throw new Error('codec: real SourceBuffer rejected the transcoded data');
    }
    function concat(a, b) {
      if (!a) return b; if (!b) return a;
      const out = new U8(a.byteLength + b.byteLength);
      out.set(new U8(a), 0); out.set(new U8(b), a.byteLength);
      return out;
    }
    // Remember the last init segment (ftyp/moov) so a reopened session after
    // a host crash can be primed with it.
    function rememberInit(st, bytes) {
      let pos = 0, start = -1;
      while (pos + 8 <= bytes.byteLength) {
        let size = ((bytes[pos] << 24) >>> 0) + (bytes[pos + 1] << 16) + (bytes[pos + 2] << 8) + bytes[pos + 3];
        const type = String.fromCharCode(bytes[pos + 4], bytes[pos + 5], bytes[pos + 6], bytes[pos + 7]);
        if (size === 1 || size < 8) return; // 64-bit / invalid: no init here
        if (type === 'ftyp' && start < 0) start = pos;
        if (type === 'moov') {
          if (pos + size > bytes.byteLength) return;
          st.init = bytes.slice(start < 0 ? pos : start, pos + size);
          return;
        }
        if (type === 'moof' || type === 'mdat') return;
        pos += size;
      }
    }
    async function session(st, epoch) {
      if (st.sid !== null) return st.sid;
      const sid = await native.open(0);
      // While open was pending the buffer could be removed, its source
      // detached, or a later append started after abort(). Only this reply
      // owns sid: do not overwrite or close a newer session on the buffer.
      if (epoch !== st.epoch) {
        try { native.close(sid); } catch (_) { /* context gone */ }
        return null;
      }
      st.sid = sid;
      if (st.re)ROOTEDPAGE"
R"ROOTEDPAGE(opened && st.init) await feed(st, await native.append(sid, st.init.buffer, st.init.byteOffset, st.init.byteLength));
      st.reopened = false;
      return sid;
    }
    function dropSession(st) {
      if (st.sid !== null) { try { native.close(st.sid); } catch (_) { /* context gone */ } }
      st.sid = null;
    }
    // Last video decoder reported by the host: 'gpu' (D3D11 / DXVA) or 'cpu'.
    let lastDecoder = '';
    async function feed(st, out) {
      if (!out) return;
      if (out.slow) onSlow();
      if (typeof out.gpu === 'boolean' && (out.tracks || []).some((t) => t.video)) lastDecoder = out.gpu ? 'gpu' : 'cpu';
      for (const t of out.tracks || []) {
        const sb = t.video ? st.video : st.audio;
        const bytes = concat(t.init, t.media);
        if (sb && bytes && bytes.byteLength) await appendReal(sb, bytes);
      }
    }
    // Pending timestampOffset: frames still inside the decoders belong to the
    // old offset, so drain them first, then reset and move the real buffers.
    async function applyOffset(st, sid) {
      if (!st.offsetDirty) return;
      st.offsetDirty = false;
      await feed(st, await native.eos(sid));
      await native.reset(sid);
      for (const sb of reals(st)) apply(sbSet('timestampOffset'), sb, [st.offset]);
    }
    function failAppend(st, error) {
      const message = String(error && error.message || error);
      st.updating = false;
      if (/host-crashed|no such session/.test(message)) { dropSession(st); st.reopened = true; }
      fire(st, 'error');
      fire(st, 'updateend');
      // Like a real parse/decode error: the media element gets MEDIA_ERR_DECODE.
      if (!TRANSIENT.test(message) && readyState(st.ms) === 'open') { try { apply(msEndOfStream, st.ms, ['decode']); } catch (_) { /* already ended */ } }
    }
    async function runAppend(st, bytes, epoch) {
      await null;
      if (epoch !== st.epoch) return;
      fire(st, 'updatestart');
      try {
        if (epoch !== st.epoch) return; // an updatestart listener cancelled us
      )ROOTEDPAGE"
R"ROOTEDPAGE(  rememberInit(st, bytes);
        const sid = await session(st, epoch);
        if (epoch !== st.epoch) return;
        if (st.needReset) { st.needReset = false; st.offsetDirty = false; await native.reset(sid); for (const sb of reals(st)) apply(sbSet('timestampOffset'), sb, [st.offset]); }
        await applyOffset(st, sid);
        const out = await native.append(sid, bytes.buffer, bytes.byteOffset, bytes.byteLength);
        if (epoch !== st.epoch) return;
        await feed(st, out);
        if (epoch !== st.epoch) return;
        st.updating = false;
        fire(st, 'update');
        fire(st, 'updateend');
      } catch (error) {
        if (epoch === st.epoch) failAppend(st, error);
      }
    }
    async function runRemove(st, epoch) {
      await null;
      if (epoch !== st.epoch) return;
      fire(st, 'updatestart');
      for (const sb of reals(st)) await idle(sb);
      if (epoch !== st.epoch) return;
      st.updating = false;
      fire(st, 'update');
      fire(st, 'updateend');
    }
    function checkUsable(st) {
      if (st.removed) throw domError('InvalidStateError', 'This SourceBuffer has been removed from the parent media source.');
      if (st.updating) throw domError('InvalidStateError', "This SourceBuffer is still processing an 'appendBuffer' or 'remove' operation.");
    }
    const SAB = globalThis.SharedArrayBuffer;
    function copyBytes(data) {
      if (data instanceof AB) return new U8(apply(abSlice, data, [0]));
      if (isView(data) || (SAB && data instanceof SAB)) {
        // Views may sit on a SharedArrayBuffer (WASM players): copy explicitly.
        const view = isView(data) ? new U8(data.buffer, data.byteOffset, data.byteLength) : new U8(data);
        const out = new U8(view.byteLength);
        out.set(view);
        return out;
      }
      throw new TypeError("Failed to execute 'appendBuffer' on 'SourceBuffer': The provided value is not of type '(ArrayBuffer or ArrayBufferView)'.");
    }

    function onSourceClose() {
      // A player may keep and reattach its)ROOTEDPAGE"
R"ROOTEDPAGE( MediaSource. Do not let the
      // per-source set pin old buffers, listeners and init segments. A queued
      // sourceclose can arrive after the next attachment is already live.
      const list = byMediaSource.get(this);
      if (!list) return;
      const attached = readyState(this) !== 'closed' && msBuffers
        ? Array.from(apply(msBuffers, this, [])) : null;
      for (const st of list) {
        if (attached && reals(st).some(sb => attached.includes(sb))) continue;
        st.epoch++;
        dropSession(st);
        st.init = null;
        st.removed = true;
        st.updating = false;
        list.delete(st);
      }
    }

    function createVirtual(ms, p) {
      const st = { ms, video: null, audio: null, sid: null, init: null, updating: false, removed: false, epoch: 0,
        needReset: false, offset: 0, offsetDirty: false, reopened: false, handlers: Object.create(null), target: null };
      try {
        if (p.video) st.video = apply(msAdd, ms, ['video/webm; codecs="vp9"']);
        if (p.audio) st.audio = apply(msAdd, ms, ['audio/webm; codecs="opus"']);
      } catch (error) {
        for (const sb of reals(st)) { try { apply(msRemove, ms, [sb]); } catch (_) { /* ignore */ } }
        throw error;
      }
      const target = new NativeEventTarget();
      setProto(target, SBP);
      st.target = target;
      for (const name of EVENTS) {
        apply(addListener, target, [name, (event) => { const h = st.handlers[name]; if (typeof h === 'function') apply(h, target, [event]); }]);
      }
      states.set(target, st);
      let list = byMediaSource.get(ms);
      if (!list) {
        list = new Set();
        byMediaSource.set(ms, list);
        apply(addListener, ms, ['sourceclose', onSourceClose]);
      }
      list.add(st);
      return target;
    }

    replaceMethod(MS.prototype, 'addSourceBuffer', (original) => function (type) {
      const p = arguments.length ? plan(type) : null;
      if (!p || !(this instanceof MS)) return apply(original, this, arguments);
      if (readyState)ROOTEDPAGE"
R"ROOTEDPAGE((this) !== 'open') return apply(original, this, arguments); // native InvalidStateError
      return createVirtual(this, p);
    });
    replaceMethod(MS.prototype, 'removeSourceBuffer', (original) => function (sb) {
      const st = states.get(sb);
      if (!st || st.ms !== this) return apply(original, this, arguments);
      if (st.removed) throw domError('NotFoundError', 'The SourceBuffer provided is not contained in this MediaSource.');
      st.epoch++;
      for (const real of reals(st)) { try { apply(original, this, [real]); } catch (_) { /* already gone */ } }
      dropSession(st);
      st.init = null;
      st.removed = true;
      const list = byMediaSource.get(this);
      if (list) list.delete(st);
      if (st.updating) { st.updating = false; fire(st, 'abort'); fire(st, 'updateend'); }
    });
    replaceMethod(MS.prototype, 'endOfStream', (original) => function () {
      const list = byMediaSource.get(this);
      if (list) for (const st of list) if (st.updating) throw domError('InvalidStateError', 'The \'updating\' attribute is true on one or more of this MediaSource\'s SourceBuffers.');
      return apply(original, this, arguments);
    });

    const virtualOr = (impl) => (original) => function () { const st = states.get(this); return st ? impl(st, arguments) : apply(original, this, arguments); };
    replaceMethod(SBP, 'appendBuffer', virtualOr((st, args) => {
      checkUsable(st);
      const bytes = copyBytes(args[0]);
      if (readyState(st.ms) === 'closed') throw domError('InvalidStateError', 'The MediaSource\'s readyState is not \'open\'.');
      st.updating = true;
      runAppend(st, bytes, st.epoch);
    }));
    replaceMethod(SBP, 'abort', virtualOr((st) => {
      if (st.removed) throw domError('InvalidStateError', 'This SourceBuffer has been removed from the parent media source.');
      if (readyState(st.ms) !== 'open') throw domError('InvalidStateError', 'The parent media source\'s readyState is not \'open\'.');
      if (st.removing) throw domError('InvalidStateError', 'Abor)ROOTEDPAGE"
R"ROOTEDPAGE(ting asynchronous remove() operation is disallowed.');
      st.epoch++;
      st.needReset = true;
      for (const sb of reals(st)) { try { apply(sbAbort, sb, []); } catch (_) { /* not open */ } }
      if (st.updating) {
        st.updating = false;
        Promise.resolve().then(() => { fire(st, 'abort'); fire(st, 'updateend'); });
      }
    }));
    replaceMethod(SBP, 'remove', virtualOr((st, args) => {
      checkUsable(st);
      for (const sb of reals(st)) apply(sbRemove, sb, [args[0], args[1]]); // native validation and TypeErrors
      st.updating = true;
      st.removing = true;
      const epoch = st.epoch;
      runRemove(st, epoch).finally(() => { st.removing = false; });
    }));
    replaceMethod(SBP, 'changeType', virtualOr((st, args) => {
      checkUsable(st);
      const p = args.length ? plan(args[0]) : null;
      if (!p || (p.video && !st.video) || (p.audio && !st.audio)) throw domError('NotSupportedError', 'The type provided (\'' + String(args[0]) + '\') is not supported for SourceBuffer.');
      st.needReset = true;
      st.init = null;
    }));
    replaceAccessor(SBP, 'updating', virtualOr((st) => st.updating), virtualOr(() => undefined));
    replaceAccessor(SBP, 'buffered', virtualOr((st) => {
      if (st.removed) throw domError('InvalidStateError', 'This SourceBuffer has been removed from the parent media source.');
      const list = reals(st);
      if (list.length === 1) return apply(sbBuffered, list[0], []);
      return fakeRanges(intersect(listRanges(apply(sbBuffered, list[0], [])), listRanges(apply(sbBuffered, list[1], []))));
    }), virtualOr(() => undefined));
    replaceAccessor(SBP, 'timestampOffset', virtualOr((st) => {
      if (!st.offsetDirty && !st.needReset && st.video && describe(SBP, 'mode') && apply(sbGet('mode'), st.video, []) === 'sequence') return apply(sbGet('timestampOffset'), st.video, []);
      return st.offset;
    }), virtualOr((st, args) => {
      checkUsable(st);
      const value = Number(args[0]);
      if (!Number.isFinite(value)) throw new )ROOTEDPAGE"
R"ROOTEDPAGE(TypeError("Failed to set the 'timestampOffset' property on 'SourceBuffer': The provided double value is non-finite.");
      if (value === st.offset && !st.offsetDirty) return;
      st.offset = value;
      st.offsetDirty = true;
    }));
    for (const name of ['mode', 'appendWindowStart', 'appendWindowEnd']) {
      replaceAccessor(SBP, name, virtualOr((st) => apply(sbGet(name), (st.video || st.audio), [])), virtualOr((st, args) => {
        checkUsable(st);
        for (const sb of reals(st)) apply(sbSet(name), sb, [args[0]]); // native validation
      }));
    }
    for (const [name, pick] of [['videoTracks', 'video'], ['audioTracks', 'audio'], ['textTracks', 'video']]) {
      replaceAccessor(SBP, name, virtualOr((st) => { const sb = st[pick] || st.video || st.audio; return apply(sbGet(name), sb, []); }), virtualOr(() => undefined));
    }
    for (const name of EVENTS) {
      replaceAccessor(SBP, 'on' + name, virtualOr((st) => st.handlers[name] || null),
        virtualOr((st, args) => { const v = args[0]; st.handlers[name] = typeof v === 'function' || (v && typeof v === 'object') ? v : null; }));
    }

    // ---- dedicated workers ---------------------------------------------------
    // Amazon IVS (Twitch) moves MediaSource into its worker when the worker's
    // own MediaSource.canConstructInDedicatedWorker is true; this shim cannot
    // run inside workers, so H.264 would hit the real MSE there (Error #4000).
    // Worker scripts therefore start with a prelude that reports worker MSE
    // as unavailable, and players keep MSE on the main thread.
    // The IVS worker also checks formats itself (navigator.mediaCapabilities
    // .decodingInfo, MediaSource.isTypeSupported inside the worker) and stops
    // with "No playable format" when H.264 is missing there, so the prelude
    // answers those the same way as the main thread. Self-contained: it is
    // serialized into the worker's blob, nothing from this closure is visible.
    function workerPrelude(capsList, limitPixels) {
      try {
  )ROOTEDPAGE"
R"ROOTEDPAGE(      var caps = {}; capsList.forEach(function (c) { caps[c] = true; });
        var apply = Reflect.apply, define = Object.defineProperty, describe = Object.getOwnPropertyDescriptor;
        var fnToString = Function.prototype.toString, masks = new WeakMap();
        var toString = { toString: function () { var m = masks.get(this); return m !== undefined ? m : apply(fnToString, this, arguments); } }.toString;
        masks.set(toString, 'function toString() { [native code] }');
        define(Function.prototype, 'toString', { value: toString, writable: true, configurable: true, enumerable: false });
        var named = function (name, length, fn) {
          var m = ({ [name](...a) { return apply(fn, this, a); } })[name];
          define(m, 'name', { value: name }); define(m, 'length', { value: length });
          masks.set(m, 'function ' + name + '() { [native code] }');
          return m;
        };
        var MS = self.MediaSource, MMS = self.ManagedMediaSource;
        var nativeIts = typeof MS === 'function' ? MS.isTypeSupported : null;
        var kind = function (codec) {
          var c = codec.toLowerCase();
          if (/^avc[13](\.[0-9a-f]{6})?$/.test(c)) return caps.h264 ? 'video' : null;
          if (/^(hvc1|hev1)(\.|$)/.test(c)) return caps.hevc ? 'video' : null;
          if (/^mp4a\.40\.(2|5|29)$/.test(c) || c === 'mp4a.40' || c === 'mp4a') return caps.aac ? 'audio' : null;
          if (c === 'ac-3' || c === 'mp4a.a5') return caps.ac3 ? 'audio' : null;
          if (c === 'ec-3' || c === 'mp4a.a6') return caps.eac3 ? 'audio' : null;
          return null;
        };
        var nativeSupports = function (type) { try { return !!(nativeIts && apply(nativeIts, MS, [type])); } catch (e) { return false; } };
        var plan = function (type) {
          var m = /^\s*([a-z0-9!#$&^_.+-]+\/[a-z0-9!#$&^_.+-]+)\s*(?:;([\s\S]*))?$/i.exec(String(type));
          if (!m) return null;
          var container = m[1].toLowerCase(), c = /(?:^|;)\s*codecs\s*=\s*(?:"([^"]*)"|([^;\s]*))/i.exec(m[2] || '');
)ROOTEDPAGE"
R"ROOTEDPAGE(          var codecs = c ? (c[1] !== undefined ? c[1] : c[2] || '').split(',').map(function (x) { return x.trim(); }).filter(Boolean) : [];
          if ((container !== 'video/mp4' && container !== 'audio/mp4') || !codecs.length) return null;
          var video = false, audio = false;
          for (var i = 0; i < codecs.length; i++) {
            var k = kind(codecs[i]);
            if (!k || (k === 'video' && (video || container === 'audio/mp4')) || (k === 'audio' && audio)) return null;
            if (k === 'video') video = true; else audio = true;
          }
          return nativeSupports(type) ? null : { video: video, audio: audio };
        };
        [MS, MMS].forEach(function (C) {
          if (typeof C !== 'function') return;
          define(C, 'canConstructInDedicatedWorker', { get: named('get canConstructInDedicatedWorker', 0, function () { return false; }), configurable: true });
          var d = describe(C, 'isTypeSupported');
          if (d && typeof d.value === 'function') {
            var original = d.value;
            define(C, 'isTypeSupported', { value: named('isTypeSupported', original.length, function (type) {
              if (arguments.length && plan(type)) return true;
              return apply(original, this, arguments);
            }), writable: d.writable, enumerable: d.enumerable, configurable: d.configurable });
          }
        });
        if ('MediaSourceHandle' in self) delete self.MediaSourceHandle;
        var MC = self.MediaCapabilities, dd = MC && MC.prototype ? describe(MC.prototype, 'decodingInfo') : null;
        if (dd && typeof dd.value === 'function') {
          var decodingInfo = dd.value;
          define(MC.prototype, 'decodingInfo', { value: named('decodingInfo', decodingInfo.length, function (config) {
            try {
              if (config && typeof config === 'object' && config.type === 'media-source' && !config.keySystemConfiguration) {
                var v = config.video, a = config.audio;
                var pv = v && v.contentType ? plan(v.c)ROOTEDPAGE"
R"ROOTEDPAGE(ontentType) : null, pa = a && a.contentType ? plan(a.contentType) : null;
                if (pv || pa) {
                  var supported = (!v || !!pv || nativeSupports(v.contentType)) && (!a || !!pa || nativeSupports(a.contentType));
                  var smooth = supported && (!pv || (Number(v.width) || 1920) * (Number(v.height) || 1080) * (Number(v.framerate) || 30) <= limitPixels * 1.02);
                  return Promise.resolve({ supported: supported, smooth: smooth, powerEfficient: false, keySystemAccess: null, configuration: config });
                }
              }
            } catch (e) { /* native answer */ }
            return apply(decodingInfo, this, arguments);
          }), writable: dd.writable, enumerable: dd.enumerable, configurable: dd.configurable });
        }
      } catch (e) { /* the worker runs natively */ }
    }
    const NativeWorker = globalThis.Worker;
    if (typeof NativeWorker === 'function') {
      const preludeSource = apply(fnToString, workerPrelude, []);
      const NativeURL = URL, NativeBlob = Blob, createObjectURL = URL.createObjectURL, revokeObjectURL = URL.revokeObjectURL;
      const construct = Reflect.construct, stringify = JSON.stringify, later = setTimeout;
      const workerDesc = describe(globalThis, 'Worker');
      const WorkerShim = function Worker(scriptURL) {
        if (!new.target) return apply(NativeWorker, this, arguments);  // native TypeError
        const args = Array.prototype.slice.call(arguments);
        if (args.length) {
          let blobUrl = null;
          try {
            const options = args[1];
            const module = options !== null && typeof options === 'object' && options.type === 'module';
            const abs = new NativeURL(String(args[0]), location.href).href;
            const prelude = '(' + preludeSource + ')(' + stringify([...caps]) + ',' + LADDER[limit] + ');\n';
            const body = prelude + (module ? 'await import(' + stringify(abs) + ');\n' : 'importScripts(' + stringify(abs) + ');\n');
            blobUrl = )ROOTEDPAGE"
R"ROOTEDPAGE(apply(createObjectURL, NativeURL, [new NativeBlob([body], { type: 'text/javascript' })]);
            const worker = construct(NativeWorker, [blobUrl].concat(args.slice(1)), new.target);
            const url = blobUrl;
            later(() => { try { apply(revokeObjectURL, NativeURL, [url]); } catch (_) {} }, 60000);
            return worker;
          } catch (_) {
            if (blobUrl) try { apply(revokeObjectURL, NativeURL, [blobUrl]); } catch (_) {}
            // CSP without blob: workers or an invalid URL: native behaviour.
          }
        }
        return construct(NativeWorker, args, new.target);
      };
      define(WorkerShim, 'length', { value: 1 });
      define(WorkerShim, 'prototype', { value: NativeWorker.prototype, writable: false, enumerable: false, configurable: false });
      setProto(WorkerShim, Object.getPrototypeOf(NativeWorker));
      mask(WorkerShim, 'Worker');
      const ctorDesc = describe(NativeWorker.prototype, 'constructor');
      if (ctorDesc && ctorDesc.configurable) define(NativeWorker.prototype, 'constructor', { value: WorkerShim, writable: ctorDesc.writable, enumerable: ctorDesc.enumerable, configurable: true });
      if (workerDesc && workerDesc.configurable) define(globalThis, 'Worker', { value: WorkerShim, writable: workerDesc.writable, enumerable: workerDesc.enumerable, configurable: true });
    }

    // Read-only debug entry point (§9 step 7): await __rootedCodec.selfTest()
    const api = {};
    define(api, 'available', { value: named('available', 0, function () { return true; }), enumerable: true });
    define(api, 'codecs', { value: Object.freeze([...caps]), enumerable: true });
    // 'gpu' / 'cpu' for the last transcoded video on this page, '' before.
    define(api, 'decoder', { value: named('decoder', 0, function () { return lastDecoder; }), enumerable: true });
    define(api, 'selfTest', { value: named('selfTest', 0, function () { return native.selfTest().then((json) => JSON.parse(json)); }), enumerable: true });
    Object.freeze(api);
    define)ROOTEDPAGE"
R"ROOTEDPAGE((globalThis, '__rootedCodec', { value: api, enumerable: false, configurable: false, writable: false });
    return 'rooted-codec:installed';
  } catch (_) {
    return 'rooted-codec:failed';
  }
})(globalThis.__rootedCodecNative);
)ROOTEDPAGE"
;
