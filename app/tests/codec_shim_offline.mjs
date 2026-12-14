// H.264/AAC shim (app/ui-source/codec-shim.js) with mocked MSE — no browser,
// no codecs needed (docs/MEDIA-CODECS-PLAN.md §9 step 8). Real Chromium MSE
// is covered by codec_shim_browser.mjs.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {execFileSync} from 'node:child_process';

const app = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const shim = fs.readFileSync(path.join(app, 'ui-source/codec-shim.js'), 'utf8');
const tick = () => new Promise((ok) => setTimeout(ok, 0));
const settle = async () => { for (let i = 0; i < 20; i++) await tick(); };

class TimeRanges {
  constructor(r) { this._r = r; }
  get length() { return this._r.length; }
  start(i) { return this._r[i][0]; }
  end(i) { return this._r[i][1]; }
}
class SourceBuffer extends EventTarget {
  constructor(type) { super(); this.type = type; this.appended = []; this._u = false; this.ranges = []; this._tso = 0; this._mode = 'segments'; this.aborts = 0; this.fail = false; }
  get updating() { return this._u; }
  get buffered() { return new TimeRanges(this.ranges); }
  get timestampOffset() { return this._tso; }
  set timestampOffset(v) { if (this._u) throw new DOMException('busy', 'InvalidStateError'); this._tso = v; }
  get mode() { return this._mode; }
  set mode(v) { if (v !== 'segments' && v !== 'sequence') throw new TypeError('bad mode'); this._mode = v; }
  get appendWindowStart() { return 0; }
  set appendWindowStart(v) { this.aws = v; }
  appendBuffer(b) {
    if (this._u) throw new DOMException('busy', 'InvalidStateError');
    this._u = true; this.appended.push(new Uint8Array(b));
    setTimeout(() => { this._u = false; if (this.fail) this.dispatchEvent(new Event('error')); this.dispatchEvent(new Event('updateend')); }, 0);
  }
  remove(s, e) { if (!(e > s)) throw new TypeError('bad range'); this._u = true; this.removed = [s, e]; setTimeout(() => { this._u = false; this.dispatchEvent(new Event('updateend')); }, 0); }
  abort() { this.aborts++; this._u = false; }
}
class MediaSource extends EventTarget {
  constructor() { super(); this._state = 'open'; this.list = []; }
  get readyState() { return this._state; }
  get sourceBuffers() { return this.list; }
  addSourceBuffer(type) { if (this._state !== 'open') throw new DOMException('closed', 'InvalidStateError'); const sb = new SourceBuffer(type); this.list.push(sb); return sb; }
  removeSourceBuffer(sb) { this.list = this.list.filter((x) => x !== sb); }
  endOfStream(error) { this._state = 'ended'; this.eos = error || 'ok'; }
  static isTypeSupported(t) { return /webm/.test(t); }
  static get canConstructInDedicatedWorker() { return true; }
}
class MediaCapabilities { decodingInfo() { return Promise.resolve({supported: false, native: true}); } }
Object.assign(globalThis, {MediaSource, SourceBuffer, TimeRanges, MediaCapabilities});

const log = [];
let nextId = 0, crash = false, outputs = [];
let pendingOpens = null;
const bytes = (...v) => new Uint8Array(v).buffer;
const native = {
  sites: 'twitch.tv', caps: 'h264,aac',
  open: async () => {
    log.push('open');
    const id = ++nextId;
    if (pendingOpens) await new Promise(resolve => pendingOpens.push(resolve));
    return id;
  },
  append: async (sid, buf, off, len) => {
    log.push(`append:${sid}:${len}`);
    if (crash) { crash = false; throw new Error('codec: host-crashed'); }
    return outputs.shift() || {slow: false, tracks: []};
  },
  reset: async (sid) => { log.push(`reset:${sid}`); },
  eos: async (sid) => { log.push(`eos:${sid}`); return {slow: false, tracks: []}; },
  close: (sid) => { log.push(`close:${sid}`); },
  selfTest: async () => '{"ok":true}',
};
const install = (host, extra = {}) => {
  globalThis.location = {protocol: 'https:', hostname: host, ancestorOrigins: extra.ancestors || []};
  globalThis.__rootedCodecNative = {...native, ...(extra.native || {})};
  const result = (0, eval)(shim);
  delete globalThis.__rootedCodecNative;
  return result;
};
// One install per page context (__rootedCodec is non-configurable): cases that
// must install run in a fresh process.
if (process.env.ROOTED_SHIM_CASE) {
  const c = JSON.parse(process.env.ROOTED_SHIM_CASE);
  console.log(install(c.host, c));
  process.exit(0);
}
const installFresh = (host, extra = {}) => execFileSync(process.execPath, [fileURLToPath(import.meta.url)],
  {env: {...process.env, ROOTED_SHIM_CASE: JSON.stringify({host, ...extra})}, encoding: 'utf8'}).trim();

let passed = 0;
async function test(name, run) { await run(); passed++; console.log('PASS', name); }

await test('ineligible site changes nothing', async () => {
  assert.equal(install('youtube.com'), 'rooted-codec:ineligible');
  assert.equal(install('nottwitch.tv'), 'rooted-codec:ineligible');
  // «Автоматически»: every site except the exclusions; an embedded player
  // follows the tab's site (location.ancestorOrigins).
  const auto = {sites: '*', exclude: 'youtube.com,youtube-nocookie.com'};
  assert.equal(install('www.youtube.com', {native: auto}), 'rooted-codec:ineligible');
  assert.equal(install('player.example', {native: auto, ancestors: ['https://m.youtube.com']}), 'rooted-codec:ineligible');
  assert.equal(install('player.example', {ancestors: ['https://nottwitch.tv']}), 'rooted-codec:ineligible');
  assert.equal(MediaSource.isTypeSupported('video/mp4; codecs="avc1.42e01e"'), false);
  assert.equal(typeof globalThis.__rootedCodec, 'undefined');
});

await test('installs on the site and subdomains; capability answers', async () => {
  assert.equal(install('m.twitch.tv'), 'rooted-codec:installed');
  const t = MediaSource.isTypeSupported;
  assert.equal(t('video/mp4; codecs="avc1.42E01E, mp4a.40.2"'), true);
  assert.equal(t('audio/mp4; codecs=mp4a.40.5'), true);
  assert.equal(t('video/mp4; codecs="hvc1.1.6.L93.B0"'), false, 'no HEVC decoder in caps');
  assert.equal(t('video/mp4'), false, 'no codecs parameter: native answer');
  assert.equal(t('video/mp4; codecs="avc1.42E01E, opus"'), false);
  assert.equal(t('video/webm; codecs="vp9"'), true);
  assert.equal(MediaSource.canConstructInDedicatedWorker, false);
  const info = await new MediaCapabilities().decodingInfo({type: 'media-source', video: {contentType: 'video/mp4; codecs="avc1.640028"', width: 1920, height: 1080, framerate: 30}});
  assert.deepEqual([info.supported, info.smooth, info.powerEfficient], [true, true, false]);
  assert.equal((await new MediaCapabilities().decodingInfo({type: 'file', video: {contentType: 'video/mp4; codecs="avc1.640028"'}})).native, true);
  assert.equal(String(t), 'function isTypeSupported() { [native code] }');
  assert.equal(Function.prototype.toString.call(SourceBuffer.prototype.appendBuffer), 'function appendBuffer() { [native code] }');
  assert.equal((await globalThis.__rootedCodec.selfTest()).ok, true);
});

const ms = new MediaSource();
const sb = ms.addSourceBuffer('video/mp4; codecs="avc1.4d401f, mp4a.40.2"');
const [rv, ra] = ms.list;
const events = [];
for (const e of ['updatestart', 'update', 'updateend', 'error', 'abort']) sb.addEventListener(e, () => events.push(e));

await test('addSourceBuffer creates both real WebM buffers immediately', async () => {
  assert.ok(sb instanceof SourceBuffer);
  assert.deepEqual(ms.list.map((x) => x.type), ['video/webm; codecs="vp9"', 'audio/webm; codecs="opus"']);
  assert.equal(sb.updating, false);
});

await test('append: async events, init+media to the right real buffer, copies input', async () => {
  outputs.push({slow: false, tracks: [{video: true, init: bytes(1, 2), media: bytes(3)}, {video: false, init: null, media: bytes(9)}]});
  const input = new Uint8Array([0, 0, 0, 8, 0x6d, 0x6f, 0x6f, 0x76]); // a complete empty 'moov'
  sb.appendBuffer(input);
  input[0] = 99; // the shim must have copied
  assert.equal(sb.updating, true);
  assert.throws(() => sb.appendBuffer(new Uint8Array(1)), {name: 'InvalidStateError'});
  assert.deepEqual(events, [], 'updatestart is async');
  await settle();
  assert.deepEqual(events, ['updatestart', 'update', 'updateend']);
  assert.deepEqual([...rv.appended[0]], [1, 2, 3]);
  assert.deepEqual([...ra.appended[0]], [9]);
  assert.deepEqual(log.slice(-2), ['open', 'append:1:8']);
});

await test('buffered is the intersection of the real buffers', async () => {
  rv.ranges = [[0, 4], [5, 9]];
  ra.ranges = [[0.02, 6], [8, 10]];
  const b = sb.buffered;
  assert.equal(Object.prototype.toString.call(b), Object.prototype.toString.call(new TimeRanges([])));
  assert.deepEqual(Array.from({length: b.length}, (_, i) => [b.start(i), b.end(i)]), [[0.02, 4], [5, 6], [8, 9]]);
  assert.throws(() => b.end(3), {name: 'IndexSizeError'});
});

await test('timestampOffset: drain, reset, then move the real buffers', async () => {
  sb.timestampOffset = 10;
  assert.equal(sb.timestampOffset, 10);
  assert.equal(rv.timestampOffset, 0, 'applied only after the drain');
  sb.appendBuffer(new Uint8Array(4));
  await settle();
  assert.deepEqual(log.slice(-3), ['eos:1', 'reset:1', 'append:1:4']);
  assert.deepEqual([rv.timestampOffset, ra.timestampOffset], [10, 10]);
});

await test('abort while updating: abort + updateend, reset before the next append', async () => {
  events.length = 0;
  sb.appendBuffer(new Uint8Array(5));
  sb.abort();
  await settle();
  assert.deepEqual(events, ['abort', 'updateend']);
  assert.equal(rv.aborts, 1);
  sb.appendBuffer(new Uint8Array(6));
  await settle();
  assert.deepEqual(log.slice(-2), ['reset:1', 'append:1:6']);
});

await test('host crash: error + updateend, stream stays open, session reopened with the init', async () => {
  events.length = 0;
  crash = true;
  sb.appendBuffer(new Uint8Array(7));
  await settle();
  assert.deepEqual(events, ['updatestart', 'error', 'updateend']);
  assert.equal(ms.readyState, 'open');
  sb.appendBuffer(new Uint8Array(3));
  await settle();
  assert.deepEqual(log.slice(-4), ['close:1', 'open', 'append:2:8', 'append:2:3'], 'init (8-byte moov) replayed first');
});

await test('remove goes to both real buffers; mode passes through with native validation', async () => {
  events.length = 0;
  sb.remove(1, 2);
  assert.equal(sb.updating, true);
  await settle();
  assert.deepEqual([rv.removed, ra.removed], [[1, 2], [1, 2]]);
  assert.deepEqual(events, ['updatestart', 'update', 'updateend']);
  assert.throws(() => sb.remove(2, 1), TypeError);
  sb.mode = 'sequence';
  assert.equal(rv.mode, 'sequence');
  assert.throws(() => { sb.mode = 'bogus'; }, TypeError);
});

await test('real buffer rejects data: decode error ends the stream', async () => {
  events.length = 0;
  outputs.push({slow: false, tracks: [{video: true, init: null, media: bytes(5)}]});
  rv.fail = true;
  sb.appendBuffer(new Uint8Array(2));
  await settle();
  rv.fail = false;
  assert.deepEqual(events, ['updatestart', 'error', 'updateend']);
  assert.equal(ms.eos, 'decode');
});

await test('removeSourceBuffer closes the session and both real buffers', async () => {
  const ms2 = new MediaSource();
  const v = ms2.addSourceBuffer('video/mp4; codecs="avc1.64001f"');
  assert.equal(ms2.list.length, 1, 'video only: one real buffer');
  v.appendBuffer(new Uint8Array(1));
  await settle();
  const id = nextId;
  ms2.removeSourceBuffer(v);
  assert.deepEqual(log.at(-1), `close:${id}`);
  assert.equal(ms2.list.length, 0);
  assert.throws(() => v.appendBuffer(new Uint8Array(1)), {name: 'InvalidStateError'});
  assert.throws(() => ms2.removeSourceBuffer(v), {name: 'NotFoundError'});
});

for (const action of ['remove', 'sourceclose', 'abort and reappend']) {
  await test('late open is released once after ' + action, async () => {
    const source = new MediaSource();
    const buffer = source.addSourceBuffer('video/mp4; codecs="avc1.64001f"');
    const from = log.length, seen = [];
    for (const name of ['update', 'error', 'abort', 'updateend']) buffer.addEventListener(name, () => seen.push(name));
    pendingOpens = [];
    try {
      buffer.appendBuffer(new Uint8Array(2));
      await tick();
      const old = nextId;
      assert.equal(pendingOpens.length, 1);
      if (action === 'remove') source.removeSourceBuffer(buffer);
      else if (action === 'sourceclose') {
        source._state = 'closed';
        source.dispatchEvent(new Event('sourceclose'));
      } else {
        buffer.abort();
        buffer.appendBuffer(new Uint8Array(4));
        await tick();
        // Resolve the new open first. The old reply must never overwrite its id.
        assert.equal(pendingOpens.length, 2);
        pendingOpens[1]();
        await tick();
      }
      pendingOpens[0]();
      await tick();
      if (action === 'abort and reappend') {
        buffer.appendBuffer(new Uint8Array(6));
        await tick();
        source.removeSourceBuffer(buffer);
        assert.deepEqual(log.slice(from), ['open', 'open', 'reset:' + nextId, 'append:' + nextId + ':4',
          'close:' + old, 'append:' + nextId + ':6', 'close:' + nextId]);
        assert.deepEqual(seen, ['abort', 'updateend', 'update', 'updateend', 'update', 'updateend']);
      } else {
        assert.deepEqual(log.slice(from), ['open', 'close:' + old]);
        assert.deepEqual(seen, action === 'remove' ? ['abort', 'updateend'] : []);
      }
    } finally { pendingOpens = null; }
  });
}

await test('sourceclose releases detached buffers but not a new attachment', async () => {
  const source = new MediaSource();
  const type = 'video/mp4; codecs="avc1.64001f"';
  const old = source.addSourceBuffer(type);
  old.appendBuffer(new Uint8Array(3));
  await tick();
  const oldId = nextId;
  // Detach, then reattach before the queued sourceclose reaches the shim.
  source.list = [];
  const current = source.addSourceBuffer(type);
  current.appendBuffer(new Uint8Array(4));
  await tick();
  const liveId = nextId, from = log.length;
  source.dispatchEvent(new Event('sourceclose'));
  assert.deepEqual(log.slice(from), ['close:' + oldId]);
  assert.throws(() => old.appendBuffer(new Uint8Array(1)), { name: 'InvalidStateError' });
  assert.throws(() => source.removeSourceBuffer(old), { name: 'NotFoundError' });
  current.appendBuffer(new Uint8Array(6));
  await tick();
  assert.equal(log.at(-1), 'append:' + liveId + ':6');
  source._state = 'closed';
  source.list = [];
  source.dispatchEvent(new Event('sourceclose'));
  assert.equal(log.at(-1), 'close:' + liveId);
  assert.throws(() => current.buffered, { name: 'InvalidStateError' });
  source._state = 'open';
  assert.throws(() => current.appendBuffer(new Uint8Array(1)), { name: 'InvalidStateError' });
  assert.doesNotThrow(() => source.endOfStream());
});

await test('slow host lowers the smooth limit', async () => {
  const hd = {type: 'media-source', video: {contentType: 'video/mp4; codecs="avc1.640028"', width: 1920, height: 1080, framerate: 30}};
  outputs.push({slow: true, tracks: []});
  const ms3 = new MediaSource();
  const v = ms3.addSourceBuffer('video/mp4; codecs="avc1.64001f"');
  v.appendBuffer(new Uint8Array(1));
  await settle();
  assert.equal((await new MediaCapabilities().decodingInfo(hd)).smooth, false);
});

await test('automatic mode and embedded players install', async () => {
  assert.equal(installFresh('quartz-as.stravers.live', {native: {sites: '*', exclude: 'youtube.com'}, ancestors: ['https://rufilmtv.tv']}), 'rooted-codec:installed');
  assert.equal(installFresh('player.example', {native: {sites: '*', exclude: ''}}), 'rooted-codec:installed');
  assert.equal(installFresh('quartz-as.stravers.live', {ancestors: ['https://www.twitch.tv']}), 'rooted-codec:installed');
});

console.log(`codec_shim_offline: ${passed} passed`);
