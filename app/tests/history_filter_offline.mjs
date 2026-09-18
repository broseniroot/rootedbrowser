import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import {fileURLToPath} from 'node:url';

// History date/hour filter contract (r8952 extra). The pure matcher lives in
// ui-source/pages.js between r8952-history-filter markers so the test always
// exercises the shipped implementation, never a copy.
const app = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const source = fs.readFileSync(path.join(app, 'ui-source/pages.js'), 'utf8');
const start = source.indexOf('// r8952-history-filter-start');
const end = source.indexOf('// r8952-history-filter-end');
assert.ok(start >= 0 && end > start, 'history filter markers present in pages.js');
const factory = new Function(
  source.slice(start, end).replace(/\/\/ r8952-history-filter-start[^\n]*\n/, '') +
  '\nreturn rootedHistoryMatch;',
);
const match = factory();
const ts = (y, mo, d, h, mi = 0) =>
  Math.floor(new Date(y, mo - 1, d, h, mi, 0).getTime() / 1000);

test('no date and no time matches everything', () => {
  assert.equal(match(ts(2026, 9, 18, 14, 30), '', ''), true);
  assert.equal(match(0, '', ''), true);
});

test('date keeps only that calendar day', () => {
  assert.equal(match(ts(2026, 9, 18, 0, 0), '2026-09-18', ''), true);
  assert.equal(match(ts(2026, 9, 18, 23, 59), '2026-09-18', ''), true);
  assert.equal(match(ts(2026, 9, 17, 23, 59), '2026-09-18', ''), false);
  assert.equal(match(ts(2026, 9, 19, 0, 0), '2026-09-18', ''), false);
});

test('time keeps only that hour, with or without a date', () => {
  assert.equal(match(ts(2026, 9, 18, 14, 0), '2026-09-18', '14'), true);
  assert.equal(match(ts(2026, 9, 18, 14, 59), '2026-09-18', '14'), true);
  assert.equal(match(ts(2026, 9, 18, 15, 0), '2026-09-18', '14'), false);
  assert.equal(match(ts(2026, 9, 18, 9, 5), '', '09'), true);
  assert.equal(match(ts(2026, 9, 17, 9, 5), '', '09'), true);
  assert.equal(match(ts(2026, 9, 17, 10, 5), '', '09'), false);
});

test('midnight belongs to the new day', () => {
  assert.equal(match(ts(2026, 9, 18, 0, 0), '2026-09-18', '00'), true);
  assert.equal(match(ts(2026, 9, 17, 23, 59), '2026-09-18', '00'), false);
});

test('garbage never matches when a filter is set', () => {
  assert.equal(match(NaN, '2026-09-18', ''), false);
  assert.equal(match(ts(2026, 9, 18, 12, 0), 'not-a-date', ''), false);
  assert.equal(match(ts(2026, 9, 18, 12, 0), '', 'xx'), false);
});
