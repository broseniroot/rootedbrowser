#!/usr/bin/env node
// Stage 0 of docs/MEDIA-CODECS-PLAN.md: open a site with tools/codec/codec-probe.js
// injected before page scripts (all frames and workers) and save the report.
//
//   cd app/tests && npm ci                      # Playwright, once
//   node tools/codec/codec-probe-run.mjs https://www.twitch.tv/<channel> --browser chrome --seconds 90
//   node tools/codec/codec-probe-run.mjs https://www.twitch.tv/<channel> --cdp http://127.0.0.1:9222
//
// --browser chrome | msedge | chromium   real Chrome/Edge have H.264/AAC: shows
//                                        what the player does when codecs exist
// --cdp <url>                            attach to a running ROOTED (Automation
//                                        API CDP switch): shows what ROOTED reports
// --seconds N   how long to record (default 60). The window is visible: click
//               "Start watching" / mature-content gates, switch quality, seek.
// --out file    report path (default codec-probe-<host>-<browser>.json)
import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '..', '..');

function parseArgs(argv) {
  const args = { url: null, browser: 'chrome', cdp: null, seconds: 60, out: null };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === '--browser') args.browser = argv[++i];
    else if (a === '--cdp') args.cdp = argv[++i];
    else if (a === '--seconds') args.seconds = Number(argv[++i]);
    else if (a === '--out') args.out = argv[++i];
    else if (!a.startsWith('--') && !args.url) args.url = a;
    else throw new Error('unknown argument ' + a);
  }
  if (!args.url) throw new Error('usage: codec-probe-run.mjs <url> [--browser chrome|msedge|chromium] [--cdp url] [--seconds N] [--out file]');
  if (!(args.seconds > 0)) throw new Error('--seconds must be positive');
  return args;
}

async function loadPlaywright() {
  if (process.env.PLAYWRIGHT_MODULE) return import(pathToFileURL(process.env.PLAYWRIGHT_MODULE).href);
  const require = createRequire(path.join(repo, 'app', 'tests', 'package.json'));
  try {
    return import(pathToFileURL(require.resolve('playwright')).href);
  } catch (_) {
    throw new Error('Playwright not found: run "npm ci" in app/tests or set PLAYWRIGHT_MODULE');
  }
}

async function main() {
  const args = parseArgs(process.argv.slice(2));
  const probe = fs.readFileSync(path.join(here, 'codec-probe.js'), 'utf8');
  const { chromium } = await loadPlaywright();
  let browser;
  let context;
  let ownsBrowser = true;
  if (args.cdp) {
    browser = await chromium.connectOverCDP(args.cdp);
    context = browser.contexts()[0] || await browser.newContext();
    ownsBrowser = false;
  } else {
    const options = { headless: false, args: ['--autoplay-policy=no-user-gesture-required'] };
    if (args.browser !== 'chromium') options.channel = args.browser;
    browser = await chromium.launch(options);
    context = await browser.newContext({ viewport: { width: 1280, height: 800 } });
  }
  await context.addInitScript({ content: probe });
  const page = await context.newPage();
  const workerReports = [];
  const workers = [];
  page.on('worker', (worker) => {
    workers.push(worker);
    worker.evaluate(probe).catch(() => {});
  });
  console.log(`recording ${args.url} for ${args.seconds} s (${args.cdp ? 'ROOTED via CDP' : args.browser}) ...`);
  await page.goto(args.url, { waitUntil: 'domcontentloaded', timeout: 60000 });
  await page.waitForTimeout(args.seconds * 1000);

  const frames = [];
  for (const frame of page.frames()) {
    try {
      const r = await frame.evaluate(() => (globalThis.__rootedCodecProbe ? globalThis.__rootedCodecProbe.report() : null));
      if (r) frames.push(r);
    } catch (_) { /* detached or cross-process frame that went away */ }
  }
  for (const worker of workers) {
    try {
      const r = await worker.evaluate(() => (globalThis.__rootedCodecProbe ? globalThis.__rootedCodecProbe.report() : null));
      if (r) workerReports.push(r);
    } catch (_) { /* worker ended */ }
  }
  const report = {
    tool: 'tools/codec/codec-probe-run.mjs',
    url: args.url,
    browser: args.cdp ? 'rooted-cdp' : args.browser,
    browserVersion: browser.version(),
    recordedSeconds: args.seconds,
    timestamp: new Date().toISOString(),
    frames,
    workers: workerReports,
  };
  const host = new URL(args.url).hostname.replace(/^www\./, '');
  const out = args.out || `codec-probe-${host}-${report.browser}.json`;
  fs.writeFileSync(out, JSON.stringify(report, null, 2) + '\n');

  console.log(`saved ${out}`);
  for (const r of [...frames, ...workerReports]) {
    for (const b of r.sourceBuffers) {
      const s = b.summary;
      console.log(`${r.context} ${b.type}: ${s.count} appends, median ${s.sizeMedian} B every ${s.gapMedianMs} ms, ` +
        `media appends starting with keyframe ${s.mediaStartingWithKeyframe}/${s.mediaAppends}` + (b.worker ? ' [worker]' : ''));
    }
  }
  await page.close();
  if (ownsBrowser) await browser.close();
  process.exit(0);
}

main().catch((error) => {
  console.error(error.message || error);
  process.exit(1);
});
