// ROOTED codec probe — stage 0 of docs/MEDIA-CODECS-PLAN.md.
//
// Records how a site's player asks for codecs and feeds Media Source
// Extensions: isTypeSupported / canPlayType / mediaCapabilities / WebCodecs
// queries, MediaSource in workers, SourceBuffer types, every appendBuffer
// (size, top-level MP4 boxes, whether the chunk starts with a keyframe),
// remove / abort / changeType / timestampOffset / mode.
//
// Normally injected before page scripts by tools/codec/codec-probe-run.mjs.
// Can also be pasted into DevTools (F12) of any tab: then only calls made
// after pasting are seen, but __rootedCodecProbe.supportMatrix() works.
// Read results with __rootedCodecProbe.report().
(function () {
  'use strict';
  const g = globalThis;
  if (g.__rootedCodecProbe) return;
  const started = (g.performance && g.performance.now) ? g.performance.now() : Date.now();
  const now = () => Math.round(((g.performance && g.performance.now) ? g.performance.now() : Date.now()) - started);
  const log = [];
  const MAX_LOG = 5000;
  const push = (kind, data) => { if (log.length < MAX_LOG) log.push(Object.assign({ t: now(), kind }, data)); };
  const brief = (value) => {
    try { return JSON.parse(JSON.stringify(value)); } catch (_) { return String(value); }
  };

  // ---- Minimal MP4 box reader (top level + moof/traf/trun sample flags) ----
  function u32(view, at) { return view.getUint32(at); }
  function fourcc(view, at) {
    let s = '';
    for (let i = 0; i < 4; i++) s += String.fromCharCode(view.getUint8(at + i));
    return s;
  }
  function children(view, start, end, visit) {
    let at = start;
    while (at + 8 <= end) {
      let size = u32(view, at);
      const type = fourcc(view, at + 4);
      let header = 8;
      if (size === 1) {
        if (at + 16 > end) return false;
        size = u32(view, at + 8) * 4294967296 + u32(view, at + 12);
        header = 16;
      } else if (size === 0) {
        size = end - at;
      }
      if (size < header) return false;
      if (visit(type, at, Math.min(at + size, end), header, at + size > end) === false) return true;
      at += size;
    }
    return true;
  }
  // Returns { boxes, truncated, keyframe: true|false|null, samples }.
  function parseBoxes(input) {
    const bytes = input instanceof ArrayBuffer ? new Uint8Array(input)
      : ArrayBuffer.isView(input) ? new Uint8Array(input.buffer, input.byteOffset, input.byteLength) : null;
    const result = { boxes: [], truncated: false, keyframe: null, samples: 0 };
    if (!bytes || bytes.length < 8) return result;
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    children(view, 0, bytes.length, (type, at, end, header, cut) => {
      if (!/^[\x20-\x7e]{4}$/.test(type)) return false;
      result.boxes.push(type + (cut ? '(part)' : ''));
      if (cut) result.truncated = true;
      if (type !== 'moof' || cut) return true;
      children(view, at + header, end, (ttype, tat, tend, theader) => {
        if (ttype !== 'traf') return true;
        let defaultFlags = null;
        children(view, tat + theader, tend, (btype, bat, bend, bheader) => {
          const body = bat + bheader;
          if (btype === 'tfhd' && body + 8 <= bend) {
            const flags = u32(view, body) & 0xffffff;
            let p = body + 8;
            if (flags & 0x1) p += 8;
            if (flags & 0x2) p += 4;
            if (flags & 0x8) p += 4;
            if (flags & 0x10) p += 4;
            if ((flags & 0x20) && p + 4 <= bend) defaultFlags = u32(view, p);
          } else if (btype === 'trun' && body + 8 <= bend) {
            const flags = u32(view, body) & 0xffffff;
            const count = u32(view, body + 4);
            result.samples += count;
            let p = body + 8;
            if (flags & 0x1) p += 4;
            let first = null;
            if (flags & 0x4) { if (p + 4 <= bend) first = u32(view, p); p += 4; }
            if (first === null && (flags & 0x400) && count > 0) {
              let q = p + ((flags & 0x100) ? 4 : 0) + ((flags & 0x200) ? 4 : 0);
              if (q + 4 <= bend) first = u32(view, q);
            }
            if (first === null) first = defaultFlags;
            if (first !== null && result.keyframe === null) result.keyframe = (first & 0x10000) === 0;
          }
          return true;
        });
        return true;
      });
      return true;
    });
    return result;
  }

  // ---- Hooks ----
  function wrapMethod(owner, name, kind, after) {
    if (!owner || typeof owner[name] !== 'function') return;
    const original = owner[name];
    const wrapped = function (...args) {
      let value;
      let error = null;
      try { value = original.apply(this, args); } catch (e) { error = e; }
      try { after.call(this, args, value, error); } catch (_) { /* never break the page */ }
      if (error) throw error;
      return value;
    };
    try {
      Object.defineProperty(wrapped, 'name', { value: name });
      Object.defineProperty(wrapped, 'toString', { value: () => original.toString() });
    } catch (_) { /* ignore */ }
    owner[name] = wrapped;
  }

  const MS = g.MediaSource;
  const MMS = g.ManagedMediaSource;
  for (const [ctor, label] of [[MS, 'MediaSource'], [MMS, 'ManagedMediaSource'], [g.WebKitMediaSource, 'WebKitMediaSource']]) {
    if (!ctor) continue;
    wrapMethod(ctor, 'isTypeSupported', label + '.isTypeSupported', (args, value) => push('isTypeSupported', { api: label, type: String(args[0]), result: value }));
    const desc = Object.getOwnPropertyDescriptor(ctor, 'canConstructInDedicatedWorker');
    if (desc && desc.get) {
      Object.defineProperty(ctor, 'canConstructInDedicatedWorker', {
        configurable: true,
        get() { const v = desc.get.call(this); push('canConstructInDedicatedWorker', { api: label, result: v }); return v; },
      });
    }
  }
  if (g.HTMLMediaElement) {
    wrapMethod(g.HTMLMediaElement.prototype, 'canPlayType', 'canPlayType', (args, value) => push('canPlayType', { type: String(args[0]), result: value }));
    const srcDesc = Object.getOwnPropertyDescriptor(g.HTMLMediaElement.prototype, 'src');
    if (srcDesc && srcDesc.set) {
      Object.defineProperty(g.HTMLMediaElement.prototype, 'src', {
        configurable: true, get: srcDesc.get,
        set(v) { push('mediaSrc', { src: String(v).slice(0, 200), tag: this.tagName }); return srcDesc.set.call(this, v); },
      });
    }
  }
  const nav = g.navigator;
  if (nav && nav.mediaCapabilities && typeof nav.mediaCapabilities.decodingInfo === 'function') {
    const mc = nav.mediaCapabilities;
    const original = mc.decodingInfo.bind(mc);
    mc.decodingInfo = function (config) {
      const promise = original(config);
      Promise.resolve(promise).then(
        (r) => push('decodingInfo', { config: brief(config), result: { supported: r.supported, smooth: r.smooth, powerEfficient: r.powerEfficient } }),
        (e) => push('decodingInfo', { config: brief(config), error: String(e) }));
      return promise;
    };
  }
  if (nav && typeof nav.requestMediaKeySystemAccess === 'function') {
    const original = nav.requestMediaKeySystemAccess.bind(nav);
    nav.requestMediaKeySystemAccess = function (keySystem, configs) {
      push('eme', { keySystem: String(keySystem), configs: brief(configs) });
      return original(keySystem, configs);
    };
  }
  for (const name of ['VideoDecoder', 'AudioDecoder']) {
    if (!g[name] || typeof g[name].isConfigSupported !== 'function') continue;
    const ctor = g[name];
    const original = ctor.isConfigSupported.bind(ctor);
    ctor.isConfigSupported = function (config) {
      const promise = original(config);
      Promise.resolve(promise).then((r) => push('webcodecs', { api: name, codec: config && config.codec, supported: r && r.supported }), () => {});
      return promise;
    };
  }
  if (g.MediaRecorder) {
    wrapMethod(g.MediaRecorder, 'isTypeSupported', 'MediaRecorder.isTypeSupported', (args, value) => push('mediaRecorder', { type: String(args[0]), result: value }));
  }
  if (typeof g.Worker === 'function') {
    const OriginalWorker = g.Worker;
    const ProbeWorker = function (url, options) {
      push('worker', { url: String(url).slice(0, 200), type: (options && options.type) || 'classic' });
      return new OriginalWorker(url, options);
    };
    ProbeWorker.prototype = OriginalWorker.prototype;
    g.Worker = ProbeWorker;
  }

  // SourceBuffer bookkeeping.
  const buffers = [];
  const bufferIds = new WeakMap();
  const info = (sb) => buffers[bufferIds.get(sb)];
  function bufferedRanges(sb) {
    const out = [];
    try { for (let i = 0; i < sb.buffered.length; i++) out.push([+sb.buffered.start(i).toFixed(3), +sb.buffered.end(i).toFixed(3)]); } catch (_) { /* detached */ }
    return out;
  }
  for (const ctor of [MS, MMS]) {
    if (!ctor) continue;
    wrapMethod(ctor.prototype, 'addSourceBuffer', 'addSourceBuffer', function (args, sb, error) {
      const id = buffers.length;
      buffers.push({ id, type: String(args[0]), worker: typeof g.document === 'undefined', error: error ? String(error) : null, appends: [], events: [], lastAppendAt: null });
      if (sb) {
        bufferIds.set(sb, id);
        sb.addEventListener && sb.addEventListener('updateend', () => {
          const b = info(sb);
          if (b && b.appends.length) b.appends[b.appends.length - 1].bufferedAfter = bufferedRanges(sb);
        });
      }
      push('addSourceBuffer', { id, type: String(args[0]), error: error ? String(error) : null });
    });
  }
  const SB = g.SourceBuffer || (g.ManagedSourceBuffer && g.ManagedSourceBuffer.prototype && Object.getPrototypeOf(g.ManagedSourceBuffer.prototype).constructor);
  if (SB && SB.prototype) {
    wrapMethod(SB.prototype, 'appendBuffer', 'appendBuffer', function (args) {
      const b = info(this);
      if (!b) return;
      const parsed = parseBoxes(args[0]);
      const t = now();
      if (b.appends.length < 2000) {
        b.appends.push({ t, gap: b.lastAppendAt === null ? null : t - b.lastAppendAt, size: args[0] ? args[0].byteLength : 0, boxes: parsed.boxes.slice(0, 12), keyframe: parsed.keyframe, samples: parsed.samples, truncated: parsed.truncated });
      }
      b.lastAppendAt = t;
    });
    for (const name of ['remove', 'abort', 'changeType']) {
      wrapMethod(SB.prototype, name, name, function (args) { const b = info(this); if (b && b.events.length < 500) b.events.push({ t: now(), op: name, args: brief(args) }); });
    }
    for (const prop of ['timestampOffset', 'mode', 'appendWindowStart', 'appendWindowEnd']) {
      const desc = Object.getOwnPropertyDescriptor(SB.prototype, prop);
      if (!desc || !desc.set) continue;
      Object.defineProperty(SB.prototype, prop, {
        configurable: true, get: desc.get,
        set(v) { const b = info(this); if (b && b.events.length < 500) b.events.push({ t: now(), op: prop, value: v }); return desc.set.call(this, v); },
      });
    }
  }

  const MATRIX = [
    'video/mp4; codecs="avc1.42E01E"', 'video/mp4; codecs="avc1.4D401F"', 'video/mp4; codecs="avc1.64002A"',
    'video/mp4; codecs="avc3.64002A"', 'video/mp4; codecs="hvc1.1.6.L120.90"', 'video/mp4; codecs="hev1.1.6.L120.90"',
    'audio/mp4; codecs="mp4a.40.2"', 'audio/mp4; codecs="mp4a.40.5"', 'audio/mp4; codecs="mp4a.40.29"',
    'audio/mp4; codecs="ac-3"', 'audio/mp4; codecs="ec-3"', 'audio/mpeg',
    'video/webm; codecs="vp8"', 'video/webm; codecs="vp9"', 'video/webm; codecs="av01.0.05M.08"',
    'audio/webm; codecs="opus"', 'audio/webm; codecs="vorbis"',
    'video/mp4; codecs="vp09.00.10.08"', 'video/mp4; codecs="av01.0.05M.08"',
    'audio/mp4; codecs="opus"', 'audio/mp4; codecs="flac"', 'video/mp2t; codecs="avc1.42E01E,mp4a.40.2"',
  ];
  function supportMatrix() {
    const element = typeof g.document !== 'undefined' ? g.document.createElement('video') : null;
    const isSupported = MS && MS.isTypeSupported;
    return MATRIX.map((type) => ({
      type,
      mse: isSupported ? !!isSupported.call(MS, type) : null,
      canPlayType: element ? element.canPlayType(type) : null,
    }));
  }

  function summarizeAppends(appends) {
    const sizes = appends.map((a) => a.size).sort((x, y) => x - y);
    const gaps = appends.map((a) => a.gap).filter((x) => x !== null).sort((x, y) => x - y);
    const median = (v) => (v.length ? v[Math.floor(v.length / 2)] : null);
    const media = appends.filter((a) => a.boxes.some((b) => b.startsWith('moof')));
    return {
      count: appends.length,
      sizeMin: sizes[0] || 0, sizeMedian: median(sizes), sizeMax: sizes[sizes.length - 1] || 0,
      gapMedianMs: median(gaps),
      initAppends: appends.filter((a) => a.boxes.includes('moov')).length,
      mediaAppends: media.length,
      mediaStartingWithKeyframe: media.filter((a) => a.keyframe === true).length,
      mediaStartingWithoutKeyframe: media.filter((a) => a.keyframe === false).length,
      appendsWithPartialBoxes: appends.filter((a) => a.truncated).length,
      samplesPerMediaAppendMedian: median(media.map((a) => a.samples).sort((x, y) => x - y)),
    };
  }

  function report() {
    const queries = {};
    for (const entry of log) {
      if (!['isTypeSupported', 'canPlayType', 'decodingInfo', 'webcodecs', 'mediaRecorder', 'canConstructInDedicatedWorker', 'eme'].includes(entry.kind)) continue;
      const key = entry.kind + ' ' + (entry.type || (entry.config && JSON.stringify(entry.config)) || entry.codec || entry.keySystem || entry.api || '');
      if (!queries[key]) queries[key] = Object.assign({ count: 0 }, entry);
      queries[key].count++;
    }
    return {
      probe: 'rooted-codec-probe/1',
      url: g.location ? String(g.location.href) : null,
      context: typeof g.document === 'undefined' ? 'worker' : 'window',
      userAgent: nav ? nav.userAgent : null,
      elapsedMs: now(),
      supportMatrix: supportMatrix(),
      queries: Object.values(queries),
      workers: log.filter((e) => e.kind === 'worker'),
      mediaSrc: log.filter((e) => e.kind === 'mediaSrc'),
      sourceBuffers: buffers.map((b) => ({ id: b.id, type: b.type, worker: b.worker, error: b.error, summary: summarizeAppends(b.appends), firstAppends: b.appends.slice(0, 40), events: b.events.slice(0, 100) })),
      logTruncated: log.length >= MAX_LOG,
    };
  }

  g.__rootedCodecProbe = { report, supportMatrix, parseBoxes, log };
})();
