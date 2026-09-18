import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';
import {webcrypto} from 'node:crypto';

// BUGS-after-r8946 §2: a photo attached to a clarification must reach the model
// as image content, not as metadata. Runs the production ai-runtime.js and
// ai-state.js in a bare context: no DOM, no network, no native process.
const root = new URL('../', import.meta.url);
const read = rel => fs.readFileSync(new URL(rel, root), 'utf8');
// Wire objects are built inside the vm realm, so compare plain copies.
const plain = value => JSON.parse(JSON.stringify(value));

function load() {
  const context = vm.createContext({
    console, crypto: webcrypto, TextEncoder, TextDecoder, structuredClone,
    URL, atob, btoa, performance, AbortController, setTimeout, clearTimeout,
    document: {createElement: () => ({getContext: () => ({}), toDataURL: () => ''})},
    Image: class {},
  });
  vm.runInContext(read('ui-source/ai-runtime.js'), context, {filename: 'ui-source/ai-runtime.js'});
  vm.runInContext(read('ui-source/ai-state.js'), context, {filename: 'ui-source/ai-state.js'});
  return context.RootedAIState;
}

const base64 = 'A'.repeat(64);
const dataUrl = 'data:image/png;base64,' + base64;
const photo = () => ({id: 'img-1', name: 'screen.png', width: 8, height: 8, dataUrl});

// tool call -> askUser -> user answers with a photo (no turnStart on the answer)
const conversation = () => [
  {role: 'user', text: 'собери отчёт', turnStart: true, startedAt: 1, requestId: 'r1'},
  {role: 'assistant', text: '', calls: [{id: 'call_1', name: 'askUser', args: {question: 'какое фото?'}}]},
  {
    role: 'tool', callId: 'call_1', name: 'askUser',
    data: {answer: 'вот фото', images: 1, imagesDelivery: 'Изображения переданы отдельным сообщением пользователя ниже.'},
  },
  {role: 'user', text: 'вот фото', images: [photo()], requestId: 'r2', clarificationFor: 'call_1', startedAt: 2},
];

test('responses: clarification photo becomes input_image', () => {
  const wire = load().toWire(conversation(), 'responses', 'gpt', true, 'p');
  const last = wire.at(-1);
  assert.equal(last.role, 'user');
  assert.ok(Array.isArray(last.content), 'content must be multimodal, not a string');
  assert.deepEqual(plain(last.content[0]), {type: 'input_text', text: 'вот фото'});
  assert.deepEqual(plain(last.content[1]), {type: 'input_image', image_url: dataUrl});
  assert.ok(wire.some(m => m.type === 'function_call_output' && m.call_id === 'call_1'));
});

test('anthropic: clarification photo becomes a base64 image block', () => {
  const last = load().toWire(conversation(), 'anthropic', 'claude', true, 'p').at(-1);
  assert.deepEqual(plain(last.content[1]), {
    type: 'image',
    source: {type: 'base64', media_type: 'image/png', data: base64},
  });
});

test('chat: clarification photo becomes image_url', () => {
  const last = load().toWire(conversation(), 'chat', 'model', true, 'p').at(-1);
  assert.deepEqual(plain(last.content[1]), {type: 'image_url', image_url: {url: dataUrl}});
});

test('non-vision model reports the problem instead of dropping pixels', () => {
  assert.throws(
    () => load().toWire(conversation(), 'chat', 'text-only', false, 'p'),
    /Vision-модель/,
  );
});

test('the photo turn survives context compaction', () => {
  const S = load();
  const older = {role: 'user', text: 'x'.repeat(200000), turnStart: true, startedAt: 0};
  const window = S.windowFor([older, ...conversation()], 129500);
  assert.ok(window.droppedTurns >= 1, 'the old turn should be dropped first');
  assert.ok(
    window.messages.some(m => m.images?.[0]?.dataUrl === dataUrl),
    'the clarification photo must stay in the window',
  );
  assert.ok(!window.messages.some(m => m.text?.length === 200000));
});

test('the photo turn survives a restart', () => {
  const copy = load().persistable({messages: conversation()});
  const last = copy.messages.at(-1);
  assert.equal(last.images[0].dataUrl, dataUrl);
  assert.equal(last.clarificationFor, 'call_1');
});

test('ai.js no longer pins the pixels to the turn-start message', () => {
  const source = read('ui-source/ai.js');
  assert.ok(!/w\.item\.images\s*=/.test(source), 'answer images must not be merged into the resumed item');
  assert.match(source, /clarificationFor:w\.callId/);
  assert.match(source, /images:answerImages\.map\(x=>\(\{\.\.\.x\}\)\)/);
});
