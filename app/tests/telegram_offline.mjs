import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import {webcrypto} from 'node:crypto';
import test from 'node:test';

const root = new URL('../', import.meta.url);
// The IIFE extraction must work with either LF or Windows CRLF checkouts.
const source = fs.readFileSync(new URL('ui-source/ai.js', root), 'utf8').replace(/\r\n/g, '\n');
const stateSource = fs.readFileSync(new URL('ui-source/ai-state.js', root), 'utf8');
const plain = value => JSON.parse(JSON.stringify(value));
const deferred = () => {
  let resolve, reject;
  const promise = new Promise((yes, no) => { resolve = yes; reject = no; });
  return {promise, resolve, reject};
};
const flush = async () => { for (let i = 0; i < 100; i++) await Promise.resolve(); };

// Run the complete production IIFE with a small in-memory DOM and fail-closed IPC.
// No browser, sockets, native process, real timers, or third-party packages are used.
async function harness({restored, configGate, toolsEnabled = true} = {}) {
  class Element {
    constructor(tag = 'div') {
      this.tag = tag; this.children = []; this.dataset = {}; this.attrs = {};
      this.hidden = true; this.disabled = false; this.textContent = ''; this._value = '';
      this.style = {setProperty() {}};
      this.classList = {add() {}, remove() {}, toggle() {}};
    }
    get options() { return this.children; }
    get value() { return this.tag === 'select' && !this._value ? this.children[0]?.value || '' : this._value; }
    set value(value) { this._value = String(value); }
    get selectedOptions() { return this.children.filter(o => o.value === this.value); }
    append(...children) { this.children.push(...children); }
    replaceChildren(...children) { this.children = children; if (this.tag === 'select') this._value = ''; }
    setAttribute(key, value) { this.attrs[key] = value; }
    getAttribute(key) { return this.attrs[key]; }
    removeAttribute(key) { delete this.attrs[key]; }
    addEventListener() {}
    querySelector() { return new Element(); }
    focus() {}
  }
  const elements = new Map();
  const el = id => {
    if (!elements.has(id)) elements.set(id, new Element(['model', 'reasoning', 'mode', 'displayMode'].includes(id) ? 'select' : 'div'));
    return elements.get(id);
  };
  const Option = class { constructor(text, value) { this.text = text; this.value = value; } };
  el('mode').append(...['full', 'confirm', 'read'].map(v => new Option(v, v)));
  el('displayMode').append(new Option('smooth', 'smooth'));
  const config = {providers: [{id: 'p', name: 'Provider', kind: 'openai', models: ['first', 'second']}], revision: 1};
  const calls = [], saves = [], timers = new Map(), hooks = new Map(), microtasks = [];
  let timerId = 0, revision = 1;
  const responses = [];
  const store = new Map(restored ? [['rooted.ai.lastChat', restored.id]] : []);
  const context = vm.createContext({
    console, crypto: webcrypto, TextEncoder, URL, AbortController, performance,
    structuredClone, Option, atob,
    innerWidth: 1000, innerHeight: 800,
    localStorage: {getItem: key => store.get(key) ?? null, setItem: (key, value) => store.set(key, value)},
    document: {getElementById: el, createElement: tag => new Element(tag), addEventListener() {}, querySelectorAll: () => []},
    addEventListener() {},
    // The one-shot durable-save retry backoff (1.5 s) runs immediately: the
    // offline harness has no real clock, and other timers stay manual.
    setTimeout(fn, delay) { if (delay === 1500) { Promise.resolve().then(fn); return ++timerId; } timers.set(++timerId, {fn, delay}); return timerId; },
    clearTimeout(id) { timers.delete(id); },
    queueMicrotask(fn) { microtasks.push(fn); },
    rootedGreeting: () => 'Hello',
    RootedChatView: {View: class {render() {} updateStreaming() {}}},
    RootedModelPicker: class {refresh() {}},
    RootedUI: {getPreferences: () => ({displayName: 'Local user'})},
    RootedModels: {meta: () => ({context: 128000, efforts: ['low', 'high'], visionStatus: 'supported'}), requestedOutput: () => 4096},
    RootedAgent: {
      loadOptions: () => ({maxRounds: 4, width: 410, memory: false}),
      effective: chat => chat.messages, shouldCompact: () => false, budget: () => 100000,
      validateQuestion: args => args,
    },
    RootedAIRuntime: {
      chatUsage: () => ({}), dayKey: () => 'offline', retry: fn => fn(0),
      notificationSummary: text => text, usage: () => ({}), imageContent: text => text,
      error: text => Error(text), aborted: () => Error('Stopped'),
    },
    RootedAI: {
      SYSTEM: 'Offline', tools: [{name: 'askUser'}],
      // The production dispatcher authorizes exactly the schemas sent on this request.
      // This wire stub must declare askUser rather than depending on implicit permission.
      body: (kind, model, messages) => ({model, messages, stream: true,
        ...(toolsEnabled ? {tools: [{type: 'function', function: {name: 'askUser', parameters: {type: 'object'}}}]} : {})}),
      ResponseStream: class {push() {} finish() { return responses.shift(); }},
    },
    fetch() { throw Error('Network is forbidden in offline tests'); },
  });
  context.window = context;
  context.__ROOTED_AI_TEST__ = async payload => {
    calls.push(plain(payload));
    const hook = hooks.get(payload.cmd);
    if (hook) {
      const handled = await hook(payload);
      if (handled !== undefined) return handled;
    }
    switch (payload.cmd) {
      case 'aiConfigGet': if (configGate) await configGate.promise; return plain(config);
      case 'skillsList': return {skills: []};
      case 'aiUsageGet': return {today: {}, session: {}};
      case 'aiChatGet': assert.ok(restored); return {document: plain(restored), revision: 1};
      case 'aiChatPut': saves.push(plain(payload.document)); return {revision: ++revision};
      case 'aiTool': assert.equal(payload.op, 'tabs', 'Remote requests must not capture the local page'); return {active: 7, tabs: [{id: 7, title: 'Private page'}]};
      case 'aiRequest': return {};
      case 'aiReady': case 'aiResize': case 'aiBindChat': case 'aiMode': case 'aiInteraction':
      case 'aiFeedbackEnd': case 'aiWaiting': case 'aiTelegramReply': case 'aiCancel':
      case 'aiReplyReady': case 'aiUsageAdd': return {};
      default: throw Error('Unexpected offline RPC: ' + payload.cmd);
    }
  };
  vm.runInContext(stateSource, context, {filename: 'ui-source/ai-state.js'});
  assert.ok(source.endsWith('})();\n'));
  const exposed = source.slice(0, -6) + `
    globalThis.probe={telegramCommand,tgSend,answerWaiting,enqueue,pump,stop,recover,newChat,restoreChat,
      state:()=>({chat,active,paused,telegramPending,contextAttachments,imageAttachments,selectedSkill,waitingResolver:waiters.get(chat)||null}),
      // Round 8: runs/waiters are per chat; \`active\` mirrors the visible chat.
      set:(value)=>{if('active' in value){for(const [c,r] of runs)if(r===active)runs.delete(c);if(value.active)runs.set(value.active.chat||chat,value.active);active=runs.get(chat)||null;}if('paused' in value)paused=value.paused;
        if('waitingResolver' in value){if(value.waitingResolver)waiters.set(chat,value.waitingResolver);else waiters.delete(chat);}},
      localDraft:()=>{chat.draft='Private draft';$('prompt').value=chat.draft;
        contextAttachments=[{text:'Private fragment'}];imageAttachments=[{dataUrl:'data:image/png;base64,PRIVATE'}];
        selectedSkill={id:'local-only',prompt:'Private skill'};chat.draftOrigin=99;showAttachments();},
      drain:()=>telegramChain
    };
  })();`;
  vm.runInContext(exposed, context, {filename: 'ui-source/ai.js'});
  await flush();
  if (!configGate) assert.ok(calls.some(c => c.cmd === 'aiReady'), el('contextNote').textContent);
  const h = {
    api: context.probe, context, el, calls, saves, timers, hooks, responses,
    replies: () => calls.filter(c => c.cmd === 'aiTelegramReply').map(c => c.text),
    commands: async (...commands) => { await Promise.all(commands.map(c => context.probe.telegramCommand(c))); await flush(); },
    async tick() {
      const pending = microtasks.splice(0);
      for (const fn of pending) fn();
      const zero = [...timers].filter(([, t]) => t.delay === 0);
      for (const [id, timer] of zero) { timers.delete(id); timer.fn(); }
      await flush();
    },
    answer(text = 'Done', question = null) {
      const request = calls.findLast(c => c.cmd === 'aiRequest');
      assert.ok(request, 'A real pump request must be pending');
      responses.push({text, calls: question ? [{id: 'question-call', name: 'askUser', args: question}] : [], assistant: {}, stopReason: 'stop'});
      context.__rootedEvent({type: 'aiDone', requestId: request.requestId});
    },
  };
  return h;
}

function waitingChat(h, live = false) {
  const {chat} = h.api.state();
  const item = {id: 'turn', text: 'Remote task', origin: 'telegram', providerId: 'p', model: 'first', reasoning: 'default', mode: 'full', tabId: 7, pageContext: false, resumeUser: 'turn'};
  chat.messages = [
    {role: 'user', text: 'Remote task', requestId: 'turn', turnStart: true},
    {role: 'assistant', calls: [{id: 'question-call', name: 'askUser'}, {id: 'uncertain-action', name: 'click'}]},
    {role: 'tool', callId: 'question-call', name: 'askUser', data: null, error: false, pending: true},
    {role: 'event', event: 'waiting', status: 'waiting', text: 'Waiting'},
  ];
  chat.waiting = {feedbackId: 'feedback-1', callId: 'question-call', question: 'Choose', options: ['One', 'Two'], item, createdAt: 100};
  chat.recovery = {...item, error: 'Transient failure'};
  let accepted;
  if (live) h.api.set({active: {chat, item, tabId: 7, abort: new AbortController(), children: new Set()}, waitingResolver: {resolve: answer => { accepted = answer; }, reject() {}}});
  else h.api.set({active: null, paused: true, waitingResolver: null});
  return {chat, waiting: chat.waiting, accepted: () => accepted};
}

function assertDraft(h) {
  const s = h.api.state();
  assert.equal(h.el('prompt').value, 'Private draft');
  assert.equal(s.chat.draft, 'Private draft');
  assert.equal(s.contextAttachments[0].text, 'Private fragment');
  assert.equal(s.imageAttachments[0].dataUrl, 'data:image/png;base64,PRIVATE');
  assert.equal(s.selectedSkill.id, 'local-only');
  assert.equal(s.chat.draftOrigin, 99);
}

test('whole UI initializes offline, signals ready only after configuration, and does not opt into Telegram', async () => {
  const gate = deferred(), h = await harness({configGate: gate});
  assert.equal(h.calls.some(c => c.cmd === 'aiReady'), false);
  gate.resolve(); await flush();
  assert.equal(h.calls.filter(c => c.cmd === 'aiReady').length, 1);
  assert.equal(h.calls.some(c => /Telegram|notificationsSave|aiWaiting/.test(c.cmd)), false);
});

test('explicit Telegram request ignores the editor, attachments, skill and automatic page context through the real pump', async () => {
  const h = await harness(); h.api.localDraft();
  await h.commands('/ask Remote text');
  const q = h.api.state().chat.queue[0];
  assert.equal(q.text, 'Remote text'); assert.equal(q.origin, 'telegram');
  assert.equal(q.pageContext, false); assert.deepEqual(plain(q.attachments), []); assert.deepEqual(plain(q.images), []); assert.equal(q.skill, undefined);
  assertDraft(h);
  await h.tick();
  const body = h.calls.find(c => c.cmd === 'aiRequest')?.body;
  assert.ok(body); assert.ok(!JSON.stringify(body).includes('Private'));
  h.answer(); await flush();
  assertDraft(h); assert.equal(h.replies().at(-1), 'Done');
});

test('new-chat persistence is completed before the following ask is inserted', async () => {
  const h = await harness(); h.api.localDraft();
  const old = h.api.state().chat, gate = deferred(); let blocked = false;
  h.hooks.set('aiChatPut', async () => { if (!blocked) { blocked = true; await gate.promise; } });
  const done = Promise.all([h.api.telegramCommand('/new'), h.api.telegramCommand('/ask After new')]);
  await flush(); assert.equal(old.queue.length, 0); assert.equal(h.api.state().chat, old);
  gate.resolve(); await done;
  assert.notEqual(h.api.state().chat, old); assert.equal(old.queue.length, 0);
  assert.equal(h.api.state().chat.queue[0].text, 'After new');
});

test('ask/model/think/mode/ask commands preserve receipt order and request settings', async () => {
  const h = await harness(), gate = deferred(); let blocked = false;
  h.hooks.set('aiTool', async () => { if (!blocked) { blocked = true; await gate.promise; } });
  const done = Promise.all(['/ask First', '/model 2', '/think high', '/mode read', '/ask Second'].map(h.api.telegramCommand));
  await flush(); assert.equal(h.el('model').value, '["p","first"]');
  await h.tick(); assert.equal(h.calls.some(c => c.cmd === 'aiRequest'), false);
  gate.resolve(); await done;
  const [a, b] = h.api.state().chat.queue;
  assert.deepEqual([a.text, a.model, a.reasoning, a.mode], ['First', 'first', 'default', 'full']);
  assert.deepEqual([b.text, b.model, b.reasoning, b.mode], ['Second', 'second', 'high', 'read']);
});

test('ask followed by stop pauses a ready queue before any model request starts', async () => {
  const h = await harness(); await h.commands('/ask Keep queued', '/stop'); await h.tick();
  assert.equal(h.api.state().paused, true); assert.equal(h.api.state().chat.queue.length, 1);
  assert.equal(h.calls.some(c => c.cmd === 'aiRequest'), false);
});

test('new cannot discard a queued Telegram request', async () => {
  const h = await harness(), old = h.api.state().chat;
  await h.commands('/ask Keep this', '/new');
  assert.equal(h.api.state().chat, old); assert.equal(old.queue[0].text, 'Keep this');
  assert.match(h.replies().at(-1), /clear its queue/);
});

test('stop waits for actual pump finalization before new and the following ask', async () => {
  const h = await harness(); await h.commands('/ask First'); await h.tick();
  const old = h.api.state().chat; assert.ok(h.api.state().active);
  await h.commands('/stop', '/new', '/ask Next');
  assert.notEqual(h.api.state().chat, old); assert.equal(h.api.state().chat.queue[0].text, 'Next');
  assert.equal(h.api.state().active, null);
});

test('a failed command does not poison serialization or falsely acknowledge a mode change', async () => {
  const h = await harness(); h.hooks.set('aiMode', () => { throw Error('Offline IPC failure'); });
  await h.commands('/mode read', '/status', '/ask Still works');
  assert.equal(h.el('mode').value, 'full'); assert.match(h.replies()[0], /Offline IPC failure/);
  assert.equal(h.api.state().chat.queue[0].text, 'Still works');
});

test('failed request persistence keeps the local draft and does not acknowledge or run the request', async () => {
  const h = await harness(); h.api.localDraft();
  h.hooks.set('aiChatPut', () => { throw Error('Disk unavailable'); });
  await h.commands('/ask Not saved'); await h.tick();
  assert.equal(h.api.state().chat.queue.length, 0); assert.equal(h.calls.some(c => c.cmd === 'aiRequest'), false);
  assert.match(h.replies().at(-1), /Disk unavailable/); assertDraft(h);
});

test('remote request validates text length and enabled model before inserting anything', async () => {
  const h = await harness(); await h.commands('/ask ' + 'x'.repeat(16001));
  assert.equal(h.api.state().chat.queue.length, 0); assert.match(h.replies().at(-1), /valid request/);
  h.el('model').value = '["missing","first"]';
  await assert.rejects(h.api.enqueue(false, null, {text: 'Do not insert'}), /valid request/);
});

for (const live of [true, false]) {
  test(`Telegram clarification with local attachments succeeds without touching them (${live ? 'live' : 'restored'})`, async () => {
    const h = await harness(), w = waitingChat(h, live); h.api.localDraft();
    await h.commands('/answer 2');
    assertDraft(h); assert.equal(w.chat.waiting, undefined);
    assert.equal(w.chat.messages.find(m => m.callId === 'question-call').data.answer, 'Two');
    assert.equal(h.calls.filter(c => c.cmd === 'aiFeedbackEnd').length, 1);
    if (live) assert.equal(w.accepted().source, 'telegram');
    else {
      assert.equal(w.chat.queue.length, 1); assert.equal(w.chat.queue[0].resumeUser, 'turn');
      assert.equal(w.chat.messages.find(m => m.callId === 'uncertain-action').error, true);
      assert.equal(w.chat.recovery, undefined);
    }
  });
  for (const failedWrite of [1, 2]) {
    test(`clarification write ${failedWrite} failure preserves the question and retry state (${live ? 'live' : 'restored'})`, async () => {
      const h = await harness(), w = waitingChat(h, live); h.api.localDraft(); let writes = 0;
      const before = plain(w.chat.messages);
      // durable() retries a failed save once, so the write and its retry both fail.
      h.hooks.set('aiChatPut', () => { ++writes; if (writes === failedWrite || writes === failedWrite + 1) throw Error('Transient save failure'); });
      await h.commands('/answer 1');
      assert.equal(w.chat.waiting, w.waiting); assert.equal(w.waiting.submitting, undefined);
      assert.deepEqual(plain(w.chat.messages), before); assert.equal(w.chat.queue.length, 0);
      assert.ok(w.chat.recovery); assert.equal(w.accepted(), undefined); assertDraft(h);
      assert.equal(h.calls.some(c => c.cmd === 'aiFeedbackEnd'), false);
      assert.match(h.replies().at(-1), /not accepted/);
      h.hooks.delete('aiChatPut'); await h.commands('/answer 1');
      assert.equal(w.chat.waiting, undefined);
      assert.equal(w.chat.messages.filter(m => m.event === 'clarified').length, 1);
      assert.equal(w.chat.queue.length, live ? 0 : 1);
    });
  }
}

test('local answers send the attached images and fragments with the clarification', async () => {
  const h = await harness(), w = waitingChat(h, true); h.api.localDraft();
  assert.equal(await h.api.answerWaiting('Local reply'), true);
  const state = h.api.state();
  // Ответ уходит вместе с медиа: изображение несёт отдельный пользовательский ход,
  // фрагмент — возобновлённый, композер пустеет, а результат инструмента остаётся текстовым.
  assert.equal(w.chat.waiting, undefined);
  assert.equal(w.accepted().answer, 'Local reply');
  assert.equal(w.accepted().images, 1);
  // Поэлементно: массив рождён в vm-контексте, у него другой Array.prototype.
  assert.equal(w.accepted().attachments.length, 1);
  assert.equal(w.accepted().attachments[0], 'фрагмент');
  // §2 (BUGS-after-r8946): пиксели больше не привязаны к началу возобновляемого хода —
  // такое сообщение срезала компакция, и модель видела только метаданные вложения.
  assert.equal(w.waiting.item.images, undefined);
  assert.match(w.accepted().imagesDelivery, /отдельным сообщением/);
  const answerTurn = w.chat.messages.find(m => m.clarificationFor === w.waiting.callId);
  assert.ok(answerTurn, 'уточнение обязано создать свой пользовательский ход');
  assert.equal(answerTurn.role, 'user');
  assert.equal(answerTurn.text, 'Local reply');
  assert.equal(answerTurn.images[0].dataUrl, 'data:image/png;base64,PRIVATE');
  assert.equal(answerTurn.turnStart, undefined);
  assert.equal(w.waiting.item.attachments[0].text, 'Private fragment');
  assert.equal(state.imageAttachments.length, 0);
  assert.equal(state.contextAttachments.length, 0);
  assert.equal(h.el('prompt').value, '');
  assert.equal(w.chat.draft, '');
});

test('local text answers still clear a successfully submitted editor draft', async () => {
  const h = await harness(), w = waitingChat(h, true);
  w.chat.draft = 'Typed reply'; h.el('prompt').value = 'Typed reply';
  assert.equal(await h.api.answerWaiting('Typed reply'), true);
  assert.equal(h.el('prompt').value, ''); assert.equal(w.chat.draft, ''); assert.equal(w.accepted().source, 'user');
});

test('a native feedback event can answer a restored checkpoint and rejects stale or duplicate IDs', async () => {
  const h = await harness(), w = waitingChat(h); h.api.localDraft();
  h.context.__rootedEvent({type: 'aiTelegramAnswer', feedbackId: 'old-feedback', text: 'Wrong'});
  await h.api.drain(); assert.equal(w.chat.waiting, w.waiting);
  h.context.__rootedEvent({type: 'aiTelegramAnswer', feedbackId: 'feedback-1', text: 'Two'});
  h.context.__rootedEvent({type: 'aiTelegramAnswer', feedbackId: 'feedback-1', text: 'Duplicate'});
  await h.api.drain();
  assert.equal(w.chat.queue.length, 1); assert.equal(w.chat.messages.find(m => m.callId === 'question-call').data.answer, 'Two');
  assertDraft(h);
});

test('queued plain replies cannot become a fresh ask after another reply closes the question', async () => {
  const h = await harness(), w = waitingChat(h);
  await h.commands('One', 'Two');
  assert.equal(w.chat.queue.length, 1); assert.equal(w.chat.queue[0].text, 'Remote task');
  assert.match(h.replies().at(-1), /question changed/);
});

test('queued native feedback is revalidated when an earlier command replaces its question', async () => {
  const h = await harness(), w = waitingChat(h), gate = deferred();
  h.hooks.set('aiTelegramReply', async () => { await gate.promise; return {}; });
  const status = h.api.telegramCommand('/status'); await flush();
  h.context.__rootedEvent({type: 'aiTelegramAnswer', feedbackId: 'feedback-1', text: 'Old reply'});
  w.chat.waiting = {...w.waiting, feedbackId: 'new-feedback'};
  gate.resolve(); await status; await h.api.drain();
  assert.equal(w.chat.waiting.feedbackId, 'new-feedback'); assert.equal(w.chat.queue.length, 0);
});

test('busy/invalid clarification does not emit a false acceptance', async () => {
  const h = await harness(), w = waitingChat(h, true);
  h.api.set({waitingResolver: null}); await h.commands('/answer 1');
  assert.equal(w.chat.waiting, w.waiting); assert.match(h.replies().at(-1), /not accepted/);
  h.api.set({active: null}); await h.commands('/answer ' + 'x'.repeat(16001));
  assert.equal(w.chat.waiting, w.waiting); assert.match(h.replies().at(-1), /not accepted/);
});

test('a broken checkpoint remains pending with no feedback cancellation', async () => {
  const h = await harness(), w = waitingChat(h); w.chat.messages = [];
  await h.commands('/answer One');
  assert.equal(w.chat.waiting, w.waiting); assert.equal(w.chat.queue.length, 0);
  assert.equal(h.calls.some(c => c.cmd === 'aiFeedbackEnd'), false);
  assert.match(h.replies().at(-1), /not accepted/);
});

test('generic recovery and the queue cannot bypass a restored clarification', async () => {
  const h = await harness(), w = waitingChat(h);
  w.chat.queue.push({...w.waiting.item, id: 'later', ready: true}); h.api.set({paused: false});
  h.api.recover(false); await h.api.pump();
  assert.ok(w.chat.recovery); assert.equal(w.chat.queue.length, 1); assert.equal(h.api.state().active, null);
});

test('stop cancels a restored question and allows new without replaying an uncertain action', async () => {
  const h = await harness(), w = waitingChat(h);
  await h.commands('/stop', '/new');
  assert.equal(w.chat.waiting, undefined); assert.equal(w.chat.recovery, undefined);
  assert.notEqual(h.api.state().chat, w.chat); assert.equal(h.calls.some(c => c.cmd === 'aiRequest'), false);
});

test('slow feedback cancellation does not block answer commit or clear the editor', async () => {
  const h = await harness(), w = waitingChat(h, true), gate = deferred(); h.api.localDraft();
  h.hooks.set('aiFeedbackEnd', () => gate.promise);
  await h.commands('/answer One');
  assert.equal(w.accepted().answer, 'One'); assert.equal(w.chat.waiting, undefined); assertDraft(h);
  gate.resolve({}); await flush();
});

test('saving an answer prevents a concurrent local stop or chat switch from destroying the checkpoint', async () => {
  const h = await harness(), w = waitingChat(h), gate = deferred(); let blocked = false;
  h.hooks.set('aiChatPut', async () => { if (!blocked) { blocked = true; await gate.promise; } });
  const answer = h.api.answerWaiting('One', 'telegram'); await flush();
  assert.equal(await h.api.stop(), false); await h.api.newChat();
  assert.equal(h.api.state().chat, w.chat); assert.equal(w.chat.waiting, w.waiting);
  gate.resolve(); assert.equal(await answer, true);
});

test('an unadvertised askUser response cannot create a local or Telegram clarification', async () => {
  const h = await harness({toolsEnabled: false});
  await h.commands('/ask Ask a question'); await h.tick();
  h.answer('', {question: 'Do not dispatch', options: ['One', 'Two']}); await flush();
  const {chat} = h.api.state();
  const denied = chat.messages.find(message => message.callId === 'question-call');
  assert.equal(denied.error, true);
  assert.match(denied.data.error, /Инструмент недоступен/);
  assert.equal(chat.waiting, undefined);
  assert.equal(h.api.state().waitingResolver, null);
  assert.equal(h.calls.some(call => call.cmd === 'aiWaiting'), false);
  assert.equal(h.calls.filter(call => call.cmd === 'aiRequest').length, 2);
  h.answer('No clarification executed'); await flush();
  assert.equal(h.api.state().active, null);
  assert.equal(h.replies().at(-1), 'No clarification executed');
});

test('real pump preserves a newly asked clarification when its durable checkpoint fails', async () => {
  const h = await harness(); await h.commands('/ask Ask a question'); await h.tick();
  h.hooks.set('aiChatPut', payload => { if (payload.document.waiting) throw Error('Checkpoint temporarily unavailable'); });
  h.answer('', {question: 'Choose one', options: ['One', 'Two']}); await flush();
  const {chat, active} = h.api.state();
  assert.equal(active, null); assert.ok(chat.waiting); assert.ok(chat.recovery);
  assert.equal(chat.messages.find(m => m.callId === 'question-call').pending, true);
  assert.equal(h.calls.some(c => c.cmd === 'aiFeedbackEnd'), false);
  h.hooks.delete('aiChatPut'); await h.commands('/answer Two');
  assert.equal(chat.waiting, undefined); assert.equal(chat.queue.length, 1);
});

test('transient notification failure does not finish or cancel a live clarification', async () => {
  const h = await harness(); await h.commands('/ask Ask a question'); await h.tick();
  h.hooks.set('aiWaiting', () => { throw Error('Notification offline'); });
  h.answer('', {question: 'Choose one', options: ['One', 'Two']}); await flush();
  assert.ok(h.api.state().chat.waiting); assert.ok(h.api.state().waitingResolver);
  assert.equal(h.calls.some(c => c.cmd === 'aiFeedbackEnd'), false);
  await h.commands('/answer Two'); await flush();
  assert.equal(h.api.state().chat.waiting, undefined);
  assert.equal(h.calls.filter(c => c.cmd === 'aiRequest').length, 2);
  h.answer('Recovered'); await flush(); assert.equal(h.replies().at(-1), 'Recovered');
});

test('startup preserves a stored clarification and does not automatically send or run it', async () => {
  const original = await harness(), w = waitingChat(original); original.api.localDraft();
  const h = await harness({restored: plain(w.chat)});
  assert.ok(h.api.state().chat.waiting); assert.equal(h.api.state().chat.messages.find(m => m.callId === 'question-call').pending, true);
  assert.equal(h.calls.some(c => ['aiRequest', 'aiWaiting', 'aiFeedbackEnd', 'aiTelegramReply'].includes(c.cmd)), false);
  await h.commands('/answer One'); assert.equal(h.api.state().chat.waiting, undefined);
});

test('accepted live answer is durably recoverable without reopening the question after restart', async () => {
  const h = await harness(), w = waitingChat(h, true);
  await h.commands('/answer Two');
  const checkpoint = h.saves.at(-1);
  assert.equal(checkpoint.waiting, undefined); assert.equal(checkpoint.recovery.resumeUser, 'turn');
  assert.equal(checkpoint.messages.find(m => m.callId === 'question-call').data.answer, 'Two');
  const restored = await harness({restored: checkpoint});
  restored.api.recover(false); await restored.tick();
  assert.equal(restored.api.state().chat.messages.filter(m => m.role === 'user').length, 1);
  assert.equal(restored.calls.some(c => c.cmd === 'aiWaiting'), false);
  assert.ok(restored.calls.some(c => c.cmd === 'aiRequest'));
  restored.answer('Continued once'); await flush();
  assert.equal(restored.api.state().chat.recovery, undefined);
});

test('local enqueue and history restore cannot mutate an answer during its final save', async () => {
  const h = await harness(), w = waitingChat(h), gate = deferred(); let writes = 0;
  h.hooks.set('aiChatPut', async () => { if (++writes === 2) await gate.promise; });
  const done = h.api.answerWaiting('One', 'telegram'); await flush();
  h.el('prompt').value = 'New local draft'; w.chat.draft = 'New local draft';
  await h.api.enqueue(); h.api.restoreChat({messages: [], queue: []}, 'another-chat', 0);
  assert.equal(h.api.state().chat, w.chat); assert.equal(h.el('prompt').value, 'New local draft');
  assert.equal(w.chat.queue.length, 1);
  gate.resolve(); assert.equal(await done, true);
  assert.equal(h.el('prompt').value, 'New local draft');
});

test('new reports a save failure and leaves the original chat intact', async () => {
  const h = await harness(); h.api.localDraft(); const old = h.api.state().chat;
  h.hooks.set('aiChatPut', () => { throw Error('Save failed'); });
  await h.commands('/new');
  assert.equal(h.api.state().chat, old); assertDraft(h); assert.match(h.replies().at(-1), /no new chat/);
});

test('native startup opt-in remains explicitly gated (read-only source audit, not a native runtime test)', () => {
  const native = fs.readFileSync(new URL('src/desktop_services.cc', root), 'utf8');
  const shell = fs.readFileSync(new URL('src/shell.cc', root), 'utf8');
  const sync = native.slice(native.indexOf('void RootedTelegramControlSync('));
  assert.match(sync, /healthy&&tg&&tg->GetBool\("enabled"\)&&tg->GetBool\("control"\)/);
  assert.match(sync, /std::regex_match\(tg->GetString\("target"\)/);
  assert.match(sync, /if\(on\).*ScheduleNext\(\)/);
  assert.match(shell, /RegisterShell\(main_window_, this\);\s*RootedTelegramControlSync\(main_window_\)/);
});

// Native paths below are SOURCE CONTRACTS, not native execution. Windows/CEF
// acceptance must still test actual callback timing and Telegram delivery.
const native = fs.readFileSync(new URL('src/desktop_services.cc', root), 'utf8');
const between = (start, end) => {const a=native.indexOf(start),b=native.indexOf(end,a+start.length);assert.ok(a>=0&&b>a);return native.slice(a,b);};
const pollDone = between('void PollFeedbackDone(', 'void AskSent(');

test('STATIC: native polling retries past five failures with bounded delay', () => {
  const retry=between('int FeedbackRetryDelay()', 'std::string SafeMessage(');
  assert.match(retry,/std::min\)\(controlFailures,4\)/);assert.match(retry,/std::min\)\(60000,base\*\(1<<shift\)\)/);
  assert.match(pollDone,/controlFailures=\(std::min\)\(controlFailures\+1,5\)/);
  assert.doesNotMatch(pollDone,/controlFailures\s*>=\s*5|controlFailures\s*>\s*4/);
  const failure=pollDone.slice(pollDone.indexOf('if(!error.empty())'),pollDone.indexOf('controlFailures=0;'));
  assert.match(failure,/ScheduleNext\(\);return/);
});
test('STATIC: transient polling failure retains questions, processed IDs and offset', () => {
  const failure=pollDone.slice(pollDone.indexOf('if(!error.empty())'),pollDone.indexOf('controlFailures=0;'));
  assert.doesNotMatch(failure,/feedbackWaits\.(clear|erase)|feedbackOffset\s*=|feedbackHandledAhead\.clear|ResetFeedback/);
  assert.match(failure,/feedbackLimit=\(std::max\)\(1,limit\/2\)/);
  assert.match(failure,/feedbackOversizedWarned=true/);assert.match(failure,/limit==1/);
});
test('STATIC: stale, foreign and forwarded messages are rejected before control IPC', () => {
  assert.match(pollDone,/forward_origin/);assert.match(pollDone,/forward_date/);
  assert.match(pollDone,/TelegramID\(chat,"id"\)!=target\|\|TelegramID\(from,"id"\)!=target/);
  assert.match(pollDone,/m->GetInt\("date"\)<w.since/);assert.match(pollDone,/std::time\(nullptr\)-w.since>1800/);
  assert.match(pollDone,/if\(reply\)continue/);assert.match(pollDone,/sent>controlAcceptSince&&sent<=now\+30&&now-sent<=300/);
  const callback=between('void HandleCallback(', '// Only an authorized update');
  assert.match(callback,/messageId!=wait.messageId/);assert.match(callback,/std::time\(nullptr\)-wait.since>1800/);
  assert.ok(callback.indexOf('feedbackWaits.erase(it)')<callback.indexOf('DeliverAnswer(hwnd'));
});
test('STATIC: bounded adaptive requests propagate tooLarge and limit through the complete callback signature', () => {
  const poll=between('void PollFeedback() {','bool RootedNotificationSettings(');
  assert.match(poll,/limit=\(std::clamp\)\(feedbackLimit,1,10\)/);
  assert.match(poll,/SetInt\("limit",limit\)/);assert.match(poll,/2\*1024\*1024/);
  assert.match(poll,/tooLarge=r.tooLarge/);
  assert.match(poll,/BindOnce\(&PollFeedbackDone,snapshot,generation,std::move\(body\),std::move\(error\),tooLarge,limit\)/);
  assert.match(native,/void PollFeedbackDone\([^\n]+bool tooLarge,int limit\)/);
  assert.match(native,/count>max_response-result.body.size\(\)/);
});
test('STATIC: registration serial rejects an old send after cancel/re-register', () => {
  const start=between('void RootedStartFeedback(', 'void RootedNotificationsResume(');
  const sent=between('void AskSent(', 'void PollFeedback() {');
  assert.match(start,/serial=\+\+feedbackSerial/);assert.match(start,/safe,serial,GetTickCount64\(\)\}/);
  assert.match(start,/const auto run=telegramRun/);assert.match(start,/ScheduleNext\(\)/);
  assert.match(start,/BindOnce\(&AskSent,window,id,generation,serial,messageId\)/);
  assert.match(sent,/generation!=feedbackGeneration/);assert.match(sent,/it->second.serial!=serial/);
  assert.match(sent,/FeedbackUnavailable/);
});
test('STATIC: early answers hold acknowledgement offset but do not block unrelated commands', () => {
  assert.match(pollDone,/feedback&&AwaitingQuestionId\(update,target\)/);
  assert.match(pollDone,/feedbackHandledAhead.count\(uid\)/);assert.match(pollDone,/feedbackHandledAhead.insert\(uid\)/);
  assert.match(pollDone,/feedbackOffset=deferred<0\?nextOffset:deferred/);
  assert.doesNotMatch(pollDone,/if\(wait.messageId==0\)\{ScheduleNext\(\);return;/);
  const defer=between('bool AwaitingQuestionId(', 'void PollFeedbackDone(');
  assert.match(defer,/feedbackWaits.size\(\)==1&&text.rfind\('\/',0\)!=0/);
  assert.match(defer,/wait.messageId>0&&wait.messageId==reply->GetInt\("message_id"\)/);
});
test('STATIC: config changes cancel Telegram sends and notify, unrelated saves retain waits', () => {
  const reset=between('void ResetFeedback()', 'void ScheduleFeedback(int delay)');
  assert.match(reset,/telegramRun->Cancel\(\)/);assert.match(reset,/FeedbackUnavailable/);
  assert.match(reset,/telegramReplies.clear\(\)/);assert.match(reset,/feedbackHandledAhead.clear\(\)/);
  assert.match(native,/settings=next;if\(telegramChanged\)ResetFeedback\(\)/);
  assert.match(native,/void RootedNotificationsCancel\(\)\{notificationRun->Cancel\(\);ResetFeedback\(\);\}/);
  assert.match(native,/if\(telegramRun->cancel\)telegramRun=std::make_shared<RootedHttpRun>\(\)/);
  assert.match(native,/void RootedTelegramWindowClosed\(HWND window\) \{feedbackWaits.erase\(window\);controlWindows.erase\(window\);\}/);
});
test('STATIC: outgoing replies are sequential, bounded, checked and config-cancellable', () => {
  const drain=between('void DrainTelegramReplies() {','// Регистрация/снятие окна');
  assert.match(drain,/telegramSending\|\|telegramReplies.empty\(\)\|\|telegramRun->cancel/);
  assert.match(drain,/const auto run=telegramRun/);assert.match(drain,/telegramSending=true/);
  assert.match(drain,/response->GetBool\("ok"\)/);assert.match(drain,/telegramReplies.size\(\)>=32/);
  assert.match(native,/telegramSending=false;[\s\S]*generation==feedbackGeneration[\s\S]*DrainTelegramReplies\(\)/);
});
test('STATIC: question and response Unicode limits preserve an explicit shortening marker', () => {
  const safe=between('std::string SafeMessage(', '// Текст inline-кнопки');
  assert.match(safe,/suffix=L"\\n… \[сокращено; полный текст в ROOTED\]"/);
  assert.match(safe,/w.back\(\)>=0xd800&&w.back\(\)<=0xdbff/);
  assert.match(native,/SafeMessage\(question,2200\)/);assert.match(native,/ShortOption\(safe\[i\]\)/);
});
test('actual JS does not pre-truncate outgoing text or split a surrogate pair', async () => {
  const h=await harness(), text='x'.repeat(3499)+'🔑'+'漢'.repeat(1000);
  await h.api.tgSend(text);assert.equal(h.replies().at(-1),text);
});
test('actual JS shows remote unavailability without deleting the pending question or local draft', async () => {
  const h=await harness(), w=waitingChat(h);h.api.localDraft();
  h.context.__rootedEvent({type:'aiTelegramFeedbackState',feedbackId:w.waiting.feedbackId,state:'unavailable',message:'Remote disabled; answer locally'});
  assert.equal(h.api.state().chat.waiting,w.waiting);assert.equal(w.waiting.telegramUnavailable,'Remote disabled; answer locally');
  assertDraft(h);assert.equal(h.calls.some(c=>c.cmd==='aiFeedbackEnd'),false);
  h.context.__rootedEvent({type:'aiTelegramFeedbackState',feedbackId:'older-question',state:'unavailable',message:'stale'});
  assert.equal(w.waiting.telegramUnavailable,'Remote disabled; answer locally');
});
test('actual JS surfaces failure to queue a remote reply', async () => {
  const h=await harness();h.hooks.set('aiTelegramReply',()=>{throw Error('IPC failed');});
  await h.api.tgSend('hello');assert.match(h.el('contextNote').textContent,/IPC failed/);
});
