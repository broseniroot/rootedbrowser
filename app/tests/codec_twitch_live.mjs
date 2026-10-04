// Manual end-to-end check against the real Twitch player (Amazon IVS), not
// part of CI: needs network. The shim (app/ui-source/codec-shim.js) runs in
// headless Chromium; its native transport goes to codec_stdio_server.cc
// (real Session, libvpx, libopus; synthetic decoders draw a test pattern
// instead of the picture). Reports whether IVS accepts H.264 through the shim
// and whether <video> time advances.
//   PLAYWRIGHT_MODULE=... CHROMIUM_PATH=... node codec_twitch_live.mjs [url]
import {execFileSync, spawn} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const app = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const {chromium} = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const url = process.argv[2] || 'https://www.twitch.tv/';
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'rooted-twitch-'));
const exe = path.join(tmp, 'codec_stdio');
execFileSync('g++', ['-std=c++17', '-O2', '-I' + path.join(app, 'src'),
  ...['fmp4', 'nal', 'webm_muxer', 'vpx_encoder', 'opus_encoder', 'resampler', 'session', 'mp4_file'].map((n) => path.join(app, 'src/codec', n + '.cc')),
  path.join(app, 'tests/codec_fake_decoders.cc'), path.join(app, 'tests/codec_stdio_server.cc'), '-lvpx', '-lopus', '-o', exe]);

const host = spawn(exe, [], {stdio: ['pipe', 'pipe', 'inherit']});
let buffer = Buffer.alloc(0), nextRequest = 0;
const waiting = new Map(), stats = {open: 0, append: 0, bytesIn: 0, bytesOut: 0, errors: []};
host.stdout.on('data', (d) => {
  buffer = Buffer.concat([buffer, d]);
  while (buffer.length >= 16) {
    const len = buffer.readUInt32LE(12);
    if (buffer.length < 16 + len) break;
    const type = buffer.readUInt32LE(0), req = buffer.readUInt32LE(8), payload = buffer.subarray(16, 16 + len);
    buffer = buffer.subarray(16 + len);
    const w = waiting.get(req); waiting.delete(req);
    if (w) w({ok: type === 0x81, payload: Buffer.from(payload)});
  }
});
const call = (type, session, payload = Buffer.alloc(0)) => new Promise((resolve) => {
  const req = ++nextRequest, head = Buffer.alloc(16);
  head.writeUInt32LE(type, 0); head.writeUInt32LE(session, 4); head.writeUInt32LE(req, 8); head.writeUInt32LE(payload.length, 12);
  waiting.set(req, resolve); host.stdin.write(Buffer.concat([head, payload]));
});

const cefEmulation = fs.readFileSync(new URL('./codec_cef_emulation.js', import.meta.url), 'utf8');
const shim = fs.readFileSync(path.join(app, 'ui-source/codec-shim.js'), 'utf8');
const init = `{
  // This Chromium knows H.264 natively; answer like CEF (page and workers).
  eval(${JSON.stringify(cefEmulation)});
  const u32 = (p, i) => (p[i] | (p[i + 1] << 8) | (p[i + 2] << 16) | (p[i + 3] << 24)) >>> 0;
  const b64 = (u8) => { let s = ''; for (let i = 0; i < u8.length; i += 32768) s += String.fromCharCode(...u8.subarray(i, i + 32768)); return btoa(s); };
  const unb64 = (s) => Uint8Array.from(atob(s), (c) => c.charCodeAt(0));
  const decode = (p) => { let pos = 2; const out = {slow: !!(p[0] & 1), tracks: []};
    for (let k = 0; k < p[1]; k++) { const video = !!p[pos], trackId = u32(p, pos + 1), ml = p[pos + 5] | (p[pos + 6] << 8); pos += 7;
      const mime = String.fromCharCode(...p.subarray(pos, pos + ml)); pos += ml;
      const il = u32(p, pos); pos += 4; const init = il ? p.slice(pos, pos + il).buffer : null; pos += il;
      const dl = u32(p, pos); pos += 4; const media = dl ? p.slice(pos, pos + dl).buffer : null; pos += dl;
      out.tracks.push({video, trackId, mime, init, media}); } return out; };
  const go = async (op, sid, bytes) => { const r = await window.__rootedLive(op, sid, bytes ? b64(bytes) : '');
    if (!r.ok) throw new Error(r.error); return r.data ? unb64(r.data) : new Uint8Array(0); };
  let next = 0;
  globalThis.__rootedCodecNative = {sites: 'twitch.tv', caps: 'h264,aac',
    open: async (flags) => { const id = ++next; await go(1, id, new Uint8Array([flags ? 1 : 0])); return id; },
    append: async (sid, buf, off, len) => decode(await go(2, sid, new Uint8Array(buf, off || 0, len === undefined ? buf.byteLength : len))),
    eos: async (sid) => decode(await go(4, sid)),
    reset: async (sid) => { await go(3, sid); },
    close: (sid) => { go(5, sid).catch(() => {}); },
    selfTest: async () => '{"ok":true}'};
  window.__shimResult = eval(${JSON.stringify(shim)});
  delete globalThis.__rootedCodecNative;
}`;

const browser = await chromium.launch({headless: true, executablePath: process.env.CHROMIUM_PATH || undefined,
  args: ['--no-sandbox', '--autoplay-policy=no-user-gesture-required']});
const context = await browser.newContext({viewport: {width: 1280, height: 800}});
await context.exposeBinding('__rootedLive', async (_src, op, sid, data) => {
  const bytes = Buffer.from(data, 'base64');
  if (op === 1) stats.open++;
  if (op === 2) { stats.append++; stats.bytesIn += bytes.length; }
  const r = await call(op, sid, bytes);
  if (!r.ok) { stats.errors.push(r.payload.toString()); return {ok: false, error: r.payload.toString()}; }
  stats.bytesOut += r.payload.length;
  return {ok: true, data: r.payload.toString('base64')};
});
await context.addInitScript({content: init});
const page = await context.newPage();
const logs = [];
page.on('console', (m) => { const t = m.text(); if (/4000|NotSupported|playable|rooted|MediaSource|error/i.test(t)) logs.push(t.slice(0, 300)); });
page.on('worker', (w) => logs.push('worker: ' + w.url().slice(0, 120)));
await page.goto(url, {waitUntil: 'domcontentloaded', timeout: 60000});
const sample = () => page.evaluate(() => ({shim: window.__shimResult,
  videos: [...document.querySelectorAll('video')].map((v) => ({t: +v.currentTime.toFixed(2), rs: v.readyState, paused: v.paused, err: v.error && v.error.code,
    buffered: v.buffered.length ? [+v.buffered.start(0).toFixed(1), +v.buffered.end(v.buffered.length - 1).toFixed(1)] : null})),
  error4000: /#4000|not supported in this browser/i.test(document.body.innerText)}));
for (let i = 0; i < 9; i++) {
  await page.waitForTimeout(5000);
  console.log(JSON.stringify({s: (i + 1) * 5, ...(await sample().catch((e) => ({err: String(e)}))), native: {...stats, errors: stats.errors.slice(0, 3)}}));
}
await page.screenshot({path: path.join(tmp, 'twitch.png')});
console.log('screenshot', path.join(tmp, 'twitch.png'));
console.log(logs.slice(0, 40).join('\n'));
await browser.close(); host.kill(); process.exit(0);
