// tools/codec/codec-probe.js (stage 0 of docs/MEDIA-CODECS-PLAN.md) in a
// mocked window: hooks must record queries and appends without changing
// results, and the MP4 box reader must detect keyframes at chunk starts.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';
import { execFileSync } from 'node:child_process';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const source = fs.readFileSync(path.join(root, 'tools/codec/codec-probe.js'), 'utf8');
// The syntax group only covers app/; check the tools here.
for (const file of ['codec-probe.js', 'codec-probe-run.mjs']) execFileSync(process.execPath, ['--check', path.join(root, 'tools/codec', file)]);

class SourceBuffer {
  constructor() { this.listeners = {}; this.ranges = []; this._offset = 0; }
  addEventListener(name, fn) { (this.listeners[name] ||= []).push(fn); }
  appendBuffer(data) { this.ranges = [[0, 2]]; (this.listeners.updateend || []).forEach((fn) => fn()); return data.byteLength; }
  remove() {}
  abort() {}
  changeType() {}
  get buffered() { const r = this.ranges; return { length: r.length, start: (i) => r[i][0], end: (i) => r[i][1] }; }
  get timestampOffset() { return this._offset; }
  set timestampOffset(v) { this._offset = v; }
}
class MediaSource {
  static isTypeSupported(type) { return type.includes('webm'); }
  static get canConstructInDedicatedWorker() { return true; }
  addSourceBuffer() { return new SourceBuffer(); }
}
class HTMLMediaElement { canPlayType(type) { return type.includes('webm') ? 'probably' : ''; } }
const decodingCalls = [];
const context = {
  MediaSource, SourceBuffer, HTMLMediaElement,
  performance: { now: () => 1000 },
  location: { href: 'https://example.test/live' },
  navigator: {
    userAgent: 'test',
    mediaCapabilities: { decodingInfo: async (c) => { decodingCalls.push(c); return { supported: true, smooth: false, powerEfficient: false }; } },
  },
  document: { createElement: () => new HTMLMediaElement() },
  Worker: function Worker(url) { this.url = url; },
};
context.globalThis = context;
vm.createContext(context);
vm.runInContext(source, context);
vm.runInContext(source, context);  // second injection must be a no-op
const probe = context.__rootedCodecProbe;
assert.ok(probe, 'probe installed');

// Results are passed through unchanged.
assert.equal(context.MediaSource.isTypeSupported('video/mp4; codecs="avc1.64002A"'), false);
assert.equal(context.MediaSource.isTypeSupported('video/webm; codecs="vp8"'), true);
assert.equal(new context.HTMLMediaElement().canPlayType('video/mp4'), '');
assert.equal(context.MediaSource.canConstructInDedicatedWorker, true);
const info = await context.navigator.mediaCapabilities.decodingInfo({ type: 'media-source', video: { contentType: 'video/mp4; codecs="avc1.64002A"' } });
assert.equal(info.supported, true);
assert.equal(decodingCalls.length, 1);
new context.Worker('https://example.test/player-worker.js');

// MP4 boxes: moof with traf/tfhd/trun, first sample flags carry sync info.
function box(type, ...parts) {
  const body = Buffer.concat(parts.map((p) => Buffer.from(p)));
  const head = Buffer.alloc(8);
  head.writeUInt32BE(body.length + 8);
  head.write(type, 4, 'latin1');
  return Buffer.concat([head, body]);
}
function u32(...values) { const b = Buffer.alloc(values.length * 4); values.forEach((v, i) => b.writeUInt32BE(v >>> 0, i * 4)); return b; }
function moof(firstSampleFlags) {
  const tfhd = box('tfhd', u32(0x020000, 1));
  const trun = box('trun', u32(0x000205, 2, 100, firstSampleFlags, 10, 20));  // data offset, first flags, sizes
  return box('moof', box('mfhd', u32(0, 1)), box('traf', tfhd, trun));
}
const key = Buffer.concat([moof(0x02000000), box('mdat', Buffer.alloc(30))]);
const delta = Buffer.concat([moof(0x01010000), box('mdat', Buffer.alloc(30))]);
let parsed = probe.parseBoxes(new Uint8Array(key));
assert.equal(parsed.boxes.join(','), 'moof,mdat');
assert.equal(parsed.keyframe, true);
assert.equal(parsed.samples, 2);
parsed = probe.parseBoxes(new Uint8Array(delta));
assert.equal(parsed.keyframe, false);
parsed = probe.parseBoxes(new Uint8Array(key.subarray(0, key.length - 5)));
assert.equal(parsed.truncated, true);
// Garbage never throws.
for (let i = 0; i < 500; i++) {
  const junk = Buffer.from(key);
  junk[(i * 7) % junk.length] ^= 0xff;
  junk[(i * 13) % junk.length] = i & 0xff;
  probe.parseBoxes(new Uint8Array(junk.subarray(0, (i * 11) % junk.length)));
}

// SourceBuffer appends and events.
const ms = new context.MediaSource();
const sb = ms.addSourceBuffer('video/mp4; codecs="avc1.64002A"');
const init = box('moov', box('mvhd', Buffer.alloc(100)));
sb.appendBuffer(new Uint8Array(init));
sb.appendBuffer(new Uint8Array(key));
sb.appendBuffer(new Uint8Array(delta));
sb.timestampOffset = 5;
sb.remove(0, 1);
await new Promise((r) => setImmediate(r));
const report = probe.report();
assert.equal(report.probe, 'rooted-codec-probe/1');
assert.equal(report.context, 'window');
assert.equal(report.sourceBuffers.length, 1);
const s = report.sourceBuffers[0].summary;
assert.equal(s.count, 3);
assert.equal(s.initAppends, 1);
assert.equal(s.mediaAppends, 2);
assert.equal(s.mediaStartingWithKeyframe, 1);
assert.equal(s.mediaStartingWithoutKeyframe, 1);
assert.equal(JSON.stringify(report.sourceBuffers[0].firstAppends[1].bufferedAfter), '[[0,2]]');
assert.equal(report.sourceBuffers[0].events.map((e) => e.op).join(','), 'timestampOffset,remove');
const kinds = new Set(report.queries.map((q) => q.kind));
for (const k of ['isTypeSupported', 'canPlayType', 'canConstructInDedicatedWorker', 'decodingInfo']) assert.ok(kinds.has(k), k);
assert.equal(report.workers.length, 1);
const matrix = new Map(report.supportMatrix.map((m) => [m.type, m]));
assert.equal(matrix.get('video/webm; codecs="vp8"').mse, true);
assert.equal(matrix.get('audio/mp4; codecs="mp4a.40.2"').mse, false);
assert.equal(matrix.get('video/webm; codecs="vp8"').canPlayType, 'probably');
console.log('codec probe offline: OK');
