// Offline checks for resilient context summarization. No provider, no browser:
// every bad provider answer must degrade into a usable checkpoint, never an error.
import assert from 'node:assert/strict';
import path from 'node:path';
import {createRequire} from 'node:module';
import {fileURLToPath} from 'node:url';

const require = createRequire(import.meta.url);
const app = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const loaded = require(path.join(app, 'ui-source/agent-runtime.js'));
const A = loaded && loaded.classifySummary ? loaded : globalThis.RootedAgent;
const estimate = x => Math.ceil((typeof x === 'string' ? x : JSON.stringify(x || '')).length / 4);

let passed = 0;
function check(name, run) {
	run();
	passed++;
	console.log('PASS', name);
}

check('Empty provider answer is classified, never thrown', () => {
	for (const answer of [undefined, {}, {text: ''}, {text: '   '}, {text: '', calls: [{name: 'click'}]}]) {
		const v = A.classifySummary(answer, 1024, estimate);
		assert.equal(v.verdict, 'empty');
		assert.equal(v.salvage, '');
	}
});

check('Cut-off answer is salvaged down to a finished sentence', () => {
	const text = 'Goal: fix the omnibox. Done: rebuilt the popup and ran the tests. Next stepping half-writ';
	const v = A.classifySummary({text, stopReason: 'length'}, 1024, estimate);
	assert.equal(v.verdict, 'truncated');
	assert.ok(v.salvage.endsWith('.'));
	assert.ok(v.salvage.includes('Goal: fix the omnibox.'));
	assert.ok(!v.salvage.includes('half-writ'));
});

check('Tool-call answer is recognized and its text kept', () => {
	const v = A.classifySummary({text: 'Checkpoint: user asked for weather.', calls: [{name: 'tabs'}]}, 1024, estimate);
	assert.equal(v.verdict, 'calls');
	assert.equal(v.salvage, 'Checkpoint: user asked for weather.');
});

check('Oversize answer is trimmed under the ceiling', () => {
	const text = ('The agent opened a tab and verified the result. ').repeat(400);
	const v = A.classifySummary({text}, 512, estimate);
	assert.equal(v.verdict, 'oversize');
	assert.ok(estimate(v.salvage) <= 1024);
	assert.ok(v.salvage.length > 100);
});

check('Clean answer passes through as ok', () => {
	const v = A.classifySummary({text: 'Checkpoint text.', stopReason: 'stop', calls: []}, 1024, estimate);
	assert.equal(v.verdict, 'ok');
	assert.equal(v.salvage, 'Checkpoint text.');
});

check('Salvage is accepted only after a strict retry, and three attempts exist', () => {
	assert.equal(A.SUMMARY_ATTEMPTS, 3);
	assert.equal(A.acceptSalvage('ok', 1), true);
	assert.equal(A.acceptSalvage('empty', 1), false);
	assert.equal(A.acceptSalvage('empty', 3), false);
	for (const verdict of ['truncated', 'calls', 'oversize']) {
		assert.equal(A.acceptSalvage(verdict, 1), false);
		assert.equal(A.acceptSalvage(verdict, 2), true);
		assert.equal(A.acceptSalvage(verdict, 3), true);
	}
});

check('Retry hint forbids tool calls and states a token ceiling', () => {
	const hint = A.summaryHint('calls', 1024);
	assert.ok(hint.includes('No tool calls'));
	assert.ok(hint.includes('819'));
	assert.ok(A.summaryHint('truncated', 1024).includes('shorter'));
	assert.ok(A.summaryHint('empty', 1024).includes('returned nothing'));
	assert.ok(A.summaryHint('oversize', 1024).includes('too long'));
	assert.ok(A.summaryHint('ok', 100).includes('200'));
});

check('trimToTokens never exceeds the limit and keeps a prefix', () => {
	const text = 'abcdefghij'.repeat(500);
	for (const limit of [1, 8, 64, 512, 5000]) {
		const cut = A.trimToTokens(text, limit, estimate);
		assert.ok(estimate(cut) <= limit);
		assert.ok(text.startsWith(cut));
	}
	assert.equal(A.trimToTokens('', 100, estimate), '');
});

check('localDigest keeps tools, call ids and errors inside the limit', () => {
	const fragment = JSON.stringify([
		{role: 'tool', name: 'openTab', callId: 'call_17', result: {ok: true}},
		{role: 'tool', name: 'click', callId: 'call_18', error: 'Инструмент недоступен в текущем запросе: tabs'},
		{role: 'assistant', text: 'x'.repeat(9000)},
	]);
	const digest = A.localDigest(fragment, 400, estimate);
	assert.ok(estimate(digest) <= 400);
	assert.ok(digest.includes('openTab'));
	assert.ok(digest.includes('call_17'));
	assert.ok(digest.includes('LOCAL DIGEST'));
});

check('localCheckpoint keeps the verbatim goal, completed calls and next step', () => {
	const messages = [
		{role: 'user', turnStart: true, text: 'найди погоду в мск на 19.09.2026'},
		{role: 'tool', name: 'openTab', callId: 'c1', data: {}},
		{role: 'tool', name: 'read', callId: 'c2', error: 'HTTP 529'},
		{role: 'assistant', text: 'Открыл вкладку и читаю прогноз.'},
	];
	const text = A.localCheckpoint(messages, 'найди погоду в мск на 19.09.2026', 600, estimate);
	assert.ok(estimate(text) <= 600);
	assert.ok(text.includes('найди погоду в мск на 19.09.2026'));
	assert.ok(text.includes('openTab #c1'));
	assert.ok(text.includes('HTTP 529'));
	assert.ok(text.includes('NEXT STEP'));
});

check('localCheckpoint never reports a pending call as completed', () => {
	const messages = [
		{role: 'tool', name: 'openTab', callId: 'done1', data: {}},
		{role: 'tool', name: 'screenshot', callId: 'flying', pending: true},
	];
	const text = A.localCheckpoint(messages, 'goal', 600, estimate);
	assert.ok(text.includes('openTab #done1'));
	assert.ok(!text.includes('screenshot #flying'));
	assert.ok(text.includes('GOAL (verbatim): goal'));
});

check('localCheckpoint stays inside a tiny limit and still names the goal', () => {
	const messages = Array.from({length: 200}, (_, i) => ({role: 'tool', name: 'tool' + i, callId: 'c' + i, data: {}}));
	const text = A.localCheckpoint(messages, 'короткая цель', 120, estimate);
	assert.ok(estimate(text) <= 120);
	assert.ok(text.includes('короткая цель'));
});

check('fitCheckpoint shrinks a huge checkpoint below the previous context', () => {
	const chat = {messages: [{role: 'user', turnStart: true, text: 'hello'}]};
	const huge = {text: 'слишком длинный checkpoint. '.repeat(2000), goal: 'g', through: 1};
	const fitted = A.fitCheckpoint(chat, huge, 400, estimate, 900);
	assert.equal(fitted.trimmed, true);
	assert.ok(fitted.text.includes('trimmed locally'));
	const assembled = estimate(A.effective(Object.assign({}, chat, {compaction: fitted})));
	assert.ok(assembled <= 400);
	assert.ok(assembled < 900);
	const small = A.fitCheckpoint(chat, {text: 'короткий checkpoint', goal: 'g', through: 1}, 400, estimate, 900);
	assert.equal(small.trimmed, false);
	assert.equal(small.text, 'короткий checkpoint');
});

console.log(passed + '/13 agent summary checks passed');
if (passed !== 13) process.exit(1);
