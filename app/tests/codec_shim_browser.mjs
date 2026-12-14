// H.264/AAC shim (app/ui-source/codec-shim.js) in real Chromium MSE —
// docs/MEDIA-CODECS-PLAN.md §9 step 8.
// The "player" appends a real H.264/AAC fragmented MP4 in 9000-byte pieces
// through the shim's virtual SourceBuffer. The native transport is replaced by
// a replay of real rooted_codec_host output (Linux build with the synthetic
// decoders of codec_fake_decoders.cc + real libvpx/libopus/WebM muxer,
// `--trace`), so the real VP9/Opus SourceBuffers, buffered ranges, playback
// and seeking are exercised end to end. Media Foundation itself is
// Windows-only and checked by tools/ci/codec-tests.ps1.
// SKIP (exit 0) without g++/libvpx/libopus/ffmpeg or Playwright.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const app = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const skip = (why) => { console.log('SKIP codec_shim_browser:', why); process.exit(0); };
let chromium;
try { ({chromium} = await import(process.env.PLAYWRIGHT_MODULE || 'playwright')); } catch { skip('playwright not installed'); }
const has = (cmd) => { try { execFileSync('sh', ['-c', `command -v ${cmd}`], {stdio: 'ignore'}); return true; } catch { return false; } };
if (!has('g++') || !has('ffmpeg')) skip('g++ or ffmpeg missing');

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'rooted-codec-shim-'));
const exe = path.join(tmp, 'codec_host');
const sources = ['fmp4', 'nal', 'webm_muxer', 'vpx_encoder', 'opus_encoder', 'resampler', 'session', 'mp4_file',
  'codec_host_main', 'codec_host_ipc', 'selftest'].map((n) => path.join(app, 'src/codec', n + '.cc'));
try {
  execFileSync('g++', ['-std=c++17', '-O2', '-I' + path.join(app, 'src'), ...sources,
    path.join(app, 'tests/codec_fake_decoders.cc'), '-lvpx', '-lopus', '-o', exe], {stdio: 'pipe'});
} catch { skip('libvpx/libopus development files missing'); }
const clip = path.join(tmp, 'clip.mp4'), trace = path.join(tmp, 'clip.trace');
execFileSync('ffmpeg', ['-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=640x360:rate=30', '-f', 'lavfi', '-i',
  'sine=frequency=440:sample_rate=44100', '-t', '4', '-c:v', 'libx264', '-bf', '2', '-g', '45', '-pix_fmt', 'yuv420p',
  '-c:a', 'aac', '-ac', '2', '-movflags', 'frag_keyframe+empty_moov+default_base_moof', clip]);
execFileSync(exe, ['--file', clip, path.join(tmp, 'out'), '--chunk', '9000', '--trace', trace]);
const cefEmulation = fs.readFileSync(new URL('./codec_cef_emulation.js', import.meta.url), 'utf8');
const shim = fs.readFileSync(path.join(app, 'ui-source/codec-shim.js'), 'utf8');

// Replays the trace: same records the browser bridge would deliver.
const fakeNative = `(() => {
  let traceP = null; const load = () => traceP || (traceP = fetch('/trace.bin').then((r) => r.arrayBuffer()).then((b) => new Uint8Array(b)));
  const u32 = (p, i) => (p[i] | (p[i + 1] << 8) | (p[i + 2] << 16) | (p[i + 3] << 24)) >>> 0;
  const decode = (p) => { let pos = 2; const out = {slow: !!(p[0] & 1), gpu: !!(p[0] & 2), tracks: []};
    for (let k = 0; k < p[1]; k++) { const video = !!p[pos], trackId = u32(p, pos + 1), ml = p[pos + 5] | (p[pos + 6] << 8); pos += 7;
      const mime = String.fromCharCode(...p.subarray(pos, pos + ml)); pos += ml;
      const il = u32(p, pos); pos += 4; const init = il ? p.slice(pos, pos + il).buffer : null; pos += il;
      const dl = u32(p, pos); pos += 4; const media = dl ? p.slice(pos, pos + dl).buffer : null; pos += dl;
      out.tracks.push({video, trackId, mime, init, media}); } return out; };
  let recordsP = null; const records = () => recordsP || (recordsP = load().then((t) => { const list = []; for (let i = 0; i < t.length;) { const off = u32(t, i), len = u32(t, i + 4), n = u32(t, i + 8);
    list.push({off, len, body: t.subarray(i + 12, i + 12 + n)}); i += 12 + n; } return list; }));
  const sessions = new Map(); let next = 0; window.__nativeLog = [];
  return {sites: 'twitch.tv,vk.com', caps: 'h264,aac',
    open: async () => { const id = ++next; sessions.set(id, 0); window.__nativeLog.push('open'); return id; },
    append: async (sid, buf, off, len) => { const pos = sessions.get(sid); const r = (await records()).find((x) => x.off === pos && x.len === len);
      if (!r) throw new Error('codec: no trace record at ' + pos + '+' + len); sessions.set(sid, pos + len); window.__nativeLog.push('append');
      return decode(r.body); },
    eos: async () => { const all = await records(); window.__nativeLog.push('eos'); return decode(all[all.length - 1].body); },
    reset: async () => { window.__nativeLog.push('reset'); },
    close: (sid) => { sessions.delete(sid); window.__nativeLog.push('close'); },
    selfTest: async () => '{"ok":true,"videoBytes":1,"audioBytes":1}'};
})()`;
const init = `{
  // This Chromium knows H.264 natively; answer like CEF (page and workers).
  eval(${JSON.stringify(cefEmulation)});
  globalThis.__rootedCodecNative = ${fakeNative};
  window.__shimResult = eval(${JSON.stringify(shim)});
  delete globalThis.__rootedCodecNative;
}`;

const browser = await chromium.launch({headless: true, executablePath: process.env.CHROMIUM_PATH || undefined, args: ['--no-sandbox', '--autoplay-policy=no-user-gesture-required']});
const results = [];
async function test(name, run) {
  try { await run(); results.push(name); console.log('PASS', name); }
  catch (error) { console.log('FAIL', name, error.stack); process.exitCode = 1; }
}
const WORKER = "navigator.mediaCapabilities.decodingInfo({type: 'media-source', video: {contentType: 'video/mp4;codecs=avc1.64002A', width: 1280, height: 720, bitrate: 3e6, framerate: 30}, audio: {contentType: 'audio/mp4;codecs=mp4a.40.2'}})" +
  ".then((i) => postMessage({mse: typeof MediaSource, worker: typeof MediaSource === 'function' ? MediaSource.canConstructInDedicatedWorker : null, handle: typeof MediaSourceHandle," +
  " avc: MediaSource.isTypeSupported('video/mp4;codecs=avc1.64002A'), info: i.supported, str: String(MediaSource.isTypeSupported)}));";
// Worker MSE as seen from inside workers built the ways players build them.
const probeWorkers = () => Promise.all([
  () => new Worker('/worker.js'),
  () => new Worker('/worker.js', {type: 'module'}),
  // Amazon IVS: cross-origin worker script through a blob + importScripts.
  () => new Worker(URL.createObjectURL(new Blob(["importScripts('https://assets.example.net/worker.js')"]))),
].map((make) => new Promise((resolve) => {
  const w = make();
  w.onmessage = (e) => { resolve({...e.data, instance: w instanceof Worker}); w.terminate(); };
  w.onerror = (e) => resolve({error: String(e.message)});
}))).then((list) => ({list, str: String(Worker)}));
async function open(url) {
  const context = await browser.newContext();
  await context.route('**/*', (route) => {
    const u = new URL(route.request().url());
    if (u.pathname === '/clip.mp4') return route.fulfill({body: fs.readFileSync(clip), contentType: 'video/mp4'});
    if (u.pathname === '/worker.js') return route.fulfill({contentType: 'text/javascript', headers: {'access-control-allow-origin': '*'}, body: WORKER});
    if (u.pathname === '/trace.bin') return route.fulfill({body: fs.readFileSync(trace), contentType: 'application/octet-stream'});
    return route.fulfill({contentType: 'text/html', body: '<!doctype html><video id=v muted></video>'});
  });
  await context.addInitScript({content: init});
  const page = await context.newPage();
  const errors = [];
  page.on('pageerror', (e) => errors.push(e.message));
  await page.goto(url);
  return {page, errors, close: () => context.close()};
}

await test('not installed outside the site list', async () => {
  const f = await open('https://example.com/');
  try {
    assert.equal(await f.page.evaluate(() => window.__shimResult), 'rooted-codec:ineligible');
    assert.equal(await f.page.evaluate(() => MediaSource.isTypeSupported('video/mp4; codecs="avc1.64001e"')), false);
    assert.equal(await f.page.evaluate(() => typeof window.__rootedCodec), 'undefined');
  } finally { await f.close(); }
});

await test('capabilities: isTypeSupported, decodingInfo, worker MSE off, native-looking functions', async () => {
  const f = await open('https://www.twitch.tv/somechannel');
  try {
    const r = await f.page.evaluate(async () => {
      const t = 'video/mp4; codecs="avc1.64001e, mp4a.40.2"';
      const info = (c) => navigator.mediaCapabilities.decodingInfo({type: 'media-source', video: {contentType: 'video/mp4; codecs="avc1.640028"', width: c[0], height: c[1], bitrate: 4e6, framerate: c[2]}});
      return {installed: window.__shimResult, avc: MediaSource.isTypeSupported(t), aac: MediaSource.isTypeSupported('audio/mp4; codecs="mp4a.40.5"'),
        hevc: MediaSource.isTypeSupported('video/mp4; codecs="hvc1.1.6.L93.B0"'), vp9: MediaSource.isTypeSupported('video/webm; codecs="vp9"'),
        bogus: MediaSource.isTypeSupported('video/mp4; codecs="avc1.64001e, bogus"'),
        hd: await info([1920, 1080, 30]), hd60: await info([1920, 1080, 60]), p720: await info([1280, 720, 60]),
        worker: MediaSource.canConstructInDedicatedWorker,
        str: [MediaSource.isTypeSupported, SourceBuffer.prototype.appendBuffer, Object.getOwnPropertyDescriptor(SourceBuffer.prototype, 'buffered').get, Function.prototype.toString].map(String),
        proto: 'prototype' in SourceBuffer.prototype.appendBuffer, api: Object.keys(window.__rootedCodec), self: await window.__rootedCodec.selfTest()};
    });
    assert.equal(r.installed, 'rooted-codec:installed');
    assert.deepEqual([r.avc, r.aac, r.hevc, r.vp9, r.bogus], [true, true, false, true, false]);
    assert.deepEqual([r.hd.supported, r.hd.smooth, r.hd.powerEfficient], [true, true, false]);
    assert.deepEqual([r.hd60.smooth, r.p720.smooth], [false, true]);
    assert.equal(r.worker, false);
    assert.deepEqual(r.str, ['function isTypeSupported() { [native code] }', 'function appendBuffer() { [native code] }',
      'function get buffered() { [native code] }', 'function toString() { [native code] }']);
    assert.equal(r.proto, false);
    assert.deepEqual(r.api, ['available', 'codecs', 'decoder', 'selfTest']);
    assert.equal(r.self.ok, true);
  } finally { await f.close(); }
});

await test('workers: MSE in dedicated workers reported unavailable (IVS / Twitch)', async () => {
  const base = await open('https://example.com/');
  try {
    const r = await base.page.evaluate(probeWorkers);
    // Without the shim this Chromium really offers MSE in workers.
    assert.deepEqual(r.list.map((x) => [x.worker, x.handle, x.avc, x.info]), Array(3).fill([true, 'function', false, false]));
  } finally { await base.close(); }
  const f = await open('https://www.twitch.tv/somechannel');
  try {
    const r = await f.page.evaluate(probeWorkers);
    // IVS checks formats inside the worker too ("No playable format" otherwise).
    assert.deepEqual(r.list, Array(3).fill({mse: 'function', worker: false, handle: 'undefined', avc: true, info: true,
      str: 'function isTypeSupported() { [native code] }', instance: true}));
    assert.equal(r.str, 'function Worker() { [native code] }');
  } finally { await f.close(); }
});

await test('virtual SourceBuffer: events, buffered, playback and seek through real VP9/Opus buffers', async () => {
  const f = await open('https://www.twitch.tv/videos/1');
  try {
    const r = await f.page.evaluate(async () => {
      const t = 'video/mp4; codecs="avc1.64001e, mp4a.40.2"';
      const v = document.getElementById('v'), ms = new MediaSource();
      v.src = URL.createObjectURL(ms);
      await new Promise((ok) => ms.addEventListener('sourceopen', ok, {once: true}));
      const sb = ms.addSourceBuffer(t);
      const out = {instance: sb instanceof SourceBuffer, tag: Object.prototype.toString.call(sb), reals: ms.sourceBuffers.length, events: [], handler: 0};
      for (const e of ['updatestart', 'update', 'updateend', 'error', 'abort']) sb.addEventListener(e, () => out.events.push(e));
      sb.onupdateend = () => out.handler++;
      const data = new Uint8Array(await (await fetch('/clip.mp4')).arrayBuffer());
      let appends = 0;
      for (let pos = 0; pos < data.length; pos += 9000) {
        const done = new Promise((ok) => sb.addEventListener('updateend', ok, {once: true}));
        sb.appendBuffer(data.subarray(pos, pos + 9000));
        if (pos === 0) { out.updatingAfterCall = sb.updating; try { sb.appendBuffer(new Uint8Array(1)); out.second = 'no error'; } catch (e) { out.second = e.name; } }
        await done; appends++;
      }
      out.appends = appends;
      out.decoder = window.__rootedCodec.decoder();
      out.eventsPerAppend = out.events.length / appends;
      out.order = out.events.slice(0, 3).join(',');
      const ranges = (tr) => Array.from({length: tr.length}, (_, i) => [+tr.start(i).toFixed(3), +tr.end(i).toFixed(3)]);
      out.buffered = ranges(sb.buffered);
      out.realRanges = Array.from(ms.sourceBuffers, (s) => ranges(s.buffered));
      out.trTag = Object.prototype.toString.call(sb.buffered);
      try { sb.buffered.start(5); out.bounds = 'no error'; } catch (e) { out.bounds = e.name; }
      ms.endOfStream();
      out.duration = +ms.duration.toFixed(2);
      await v.play();
      await new Promise((ok) => { const tick = () => (v.currentTime > 1 ? ok() : setTimeout(tick, 50)); tick(); });
      v.currentTime = 3;
      await new Promise((ok) => v.addEventListener('seeked', ok, {once: true}));
      await new Promise((ok) => { const tick = () => (v.currentTime > 3.4 || v.ended ? ok() : setTimeout(tick, 50)); tick(); });
      out.played = {time: +v.currentTime.toFixed(2), error: v.error && v.error.code, w: v.videoWidth, h: v.videoHeight};
      out.handler = out.handler === appends;
      out.native = window.__nativeLog.filter((x) => x !== 'append');
      return out;
    });
    assert.equal(r.decoder, 'cpu');  // host reported CPU decoding (flags bit1 clear)
    assert.equal(r.instance, true);
    assert.equal(r.tag, '[object SourceBuffer]');
    assert.equal(r.reals, 2, 'real VP9 + Opus buffers exist before the first append');
    assert.equal(r.updatingAfterCall, true);
    assert.equal(r.second, 'InvalidStateError');
    assert.equal(r.order, 'updatestart,update,updateend');
    assert.equal(r.eventsPerAppend, 3);
    assert.equal(r.handler, true, 'onupdateend handler called once per append');
    assert.equal(r.buffered.length, 1, JSON.stringify(r));
    assert.ok(r.buffered[0][0] < 0.1 && r.buffered[0][1] > 3.9, JSON.stringify(r.buffered));
    assert.equal(r.trTag, '[object TimeRanges]');
    assert.equal(r.bounds, 'IndexSizeError');
    assert.equal(r.played.error, null);
    assert.ok(r.played.time > 3.4, JSON.stringify(r.played));
    assert.deepEqual([r.played.w, r.played.h], [640, 360]);
    assert.deepEqual(r.native, ['open']);
    assert.deepEqual(f.errors, []);
  } finally { await f.close(); }
});

await test('reattaching a MediaSource cannot revive a detached virtual buffer', async () => {
  const f = await open('https://www.twitch.tv/videos/3');
  try {
    const r = await f.page.evaluate(async () => {
      const ms = new MediaSource(), video = document.getElementById('v');
      const once = (target, event) => new Promise(ok => target.addEventListener(event, ok, {once: true}));
      const attach = async () => {
        const opened = once(ms, 'sourceopen');
        video.src = URL.createObjectURL(ms);
        await opened;
        URL.revokeObjectURL(video.src);
        return ms.addSourceBuffer('video/mp4; codecs="avc1.64001e, mp4a.40.2"');
      };
      const bytes = (await (await fetch('/clip.mp4')).arrayBuffer()).slice(0, 9000);
      const append = async sb => {
        const done = once(sb, 'updateend');
        sb.appendBuffer(bytes);
        await done;
      };
      const old = await attach();
      await append(old);
      const closed = once(ms, 'sourceclose');
      video.removeAttribute('src');
      video.load();
      await closed;
      const live = await attach();
      await append(live);
      // Simulate delayed delivery while the new real buffers are attached.
      ms.dispatchEvent(new Event('sourceclose'));
      let error = '';
      try { old.appendBuffer(bytes); } catch (e) { error = e.name; }
      return {error, events: [...window.__nativeLog], reals: ms.sourceBuffers.length};
    });
    assert.equal(r.error, 'InvalidStateError');
    assert.equal(r.reals, 2);
    assert.deepEqual(r.events, ['open', 'append', 'close', 'open', 'append']);
    assert.deepEqual(f.errors, []);
  } finally { await f.close(); }
});

await test('timestampOffset drains then resets; abort resets; errors reach the player', async () => {
  const f = await open('https://www.twitch.tv/videos/2');
  try {
    const r = await f.page.evaluate(async () => {
      const ms = new MediaSource(), v = document.getElementById('v');
      v.src = URL.createObjectURL(ms);
      await new Promise((ok) => ms.addEventListener('sourceopen', ok, {once: true}));
      const sb = ms.addSourceBuffer('video/mp4; codecs="avc1.64001e, mp4a.40.2"');
      const data = new Uint8Array(await (await fetch('/clip.mp4')).arrayBuffer());
      const append = (bytes) => new Promise((ok) => { sb.addEventListener('updateend', ok, {once: true}); sb.appendBuffer(bytes); });
      // Replayed host output: the real buffers must have their init segments
      // (first frames) before the drained tail of the trace arrives.
      let pos = 0;
      for (; !sb.buffered.length && pos < data.length / 2; pos += 9000) await append(data.subarray(pos, pos + 9000));
      sb.timestampOffset = 0.5;
      const offset = sb.timestampOffset;
      await append(data.subarray(pos, pos + 9000));
      pos += 9000;
      const afterOffset = window.__nativeLog.slice(-3);
      const events = [];
      for (const e of ['abort', 'updateend', 'error']) sb.addEventListener(e, () => events.push(e));
      sb.appendBuffer(data.subarray(pos, pos + 9000));
      sb.abort();
      await new Promise((ok) => setTimeout(ok, 100));
      const real = Array.from(ms.sourceBuffers, (s) => s.timestampOffset);
      // The trace has no record for this offset: the host error must surface.
      await new Promise((ok) => { sb.addEventListener('updateend', ok, {once: true}); sb.appendBuffer(data.subarray(1, 50)); });
      return {offset, afterOffset, events, real, readyState: ms.readyState, error: v.error && v.error.code, updating: sb.updating};
    });
    assert.equal(r.offset, 0.5);
    assert.deepEqual(r.afterOffset, ['eos', 'reset', 'append']);
    assert.deepEqual(r.events.slice(0, 2), ['abort', 'updateend']);
    assert.deepEqual(r.real, [0.5, 0.5]);
    assert.ok(r.events.includes('error'));
    assert.equal(r.readyState, 'ended', 'decode error ends the stream like real MSE');
    assert.equal(r.updating, false);
  } finally { await f.close(); }
});

await browser.close();
fs.rmSync(tmp, {recursive: true, force: true});
console.log(`codec_shim_browser: ${results.length} passed`);
