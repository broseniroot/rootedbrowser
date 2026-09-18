import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import {fileURLToPath} from 'node:url';

// Scrollspy algorithm contract (BUGS-r8949 §2). The pure picker lives in
// ui-source/pages.js between r8949-spy-pick markers so the test always
// exercises the shipped implementation, never a copy.
const app = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const source = fs.readFileSync(path.join(app, 'ui-source/pages.js'), 'utf8');
const start = source.indexOf('// r8949-spy-pick-start');
const end = source.indexOf('// r8949-spy-pick-end');
assert.ok(start >= 0 && end > start, 'spy pick markers present in pages.js');
const factory = new Function(
  source.slice(start, end).replace(/\/\/ r8949-spy-pick-start[^\n]*\n/, '') +
  '\nreturn rootedSettingsPick;',
);
const pick = factory();
const groups = (tops) => tops.map((top, i) => ({id: 's-' + i, top}));

test('active group is the nearest header at or above the anchor line', () => {
  const g = groups([0, 500, 1200, 2000]);
  assert.equal(pick(g, 120), 's-0');
  assert.equal(pick(g, 500), 's-1');
  assert.equal(pick(g, 619), 's-1');
  assert.equal(pick(g, 620), 's-1');
  assert.equal(pick(g, 1320), 's-2');
});

test('scrolled past the last group keeps the last active', () => {
  const g = groups([0, 400]);
  assert.equal(pick(g, 5000), 's-1');
});

test('above the first group keeps the first active', () => {
  const g = groups([300, 900]);
  assert.equal(pick(g, 0), 's-0');
  assert.equal(pick(g, 299), 's-0');
  assert.equal(pick(g, 300), 's-0');
});

test('single group and empty list never throw', () => {
  assert.equal(pick([{id: 'only', top: 0}], 9999), 'only');
  assert.equal(pick([], 100), '');
});

test('long groups do not flip to the last intersecting one', () => {
  // Three 1500px groups: anchor inside the second must stay on the second,
  // even though the first and third also intersect the viewport band.
  const g = groups([0, 1500, 3000]);
  assert.equal(pick(g, 1600), 's-1');
  assert.equal(pick(g, 2999), 's-1');
  assert.equal(pick(g, 3000), 's-2');
});
