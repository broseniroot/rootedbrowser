import fs from 'fs';
import vm from 'vm';

const root = new URL('../', import.meta.url);
const cpp = fs.readFileSync(new URL('src/module_host_main.cc', root), 'utf8');
const match = cpp.match(/const wchar_t kBootstrap\[\] = LR"ROOTED_JS\(([\s\S]*?)\)ROOTED_JS";/);
if (!match) throw new Error('kBootstrap not found');
const calls = [];
const context = {
  JSON: undefined,
  encodeURIComponent,
  rootedNative: {
    call(method, payload) {
      calls.push([method, payload]);
      if (method === 'settings.register' || method === 'settings.get') return '{"values":{"enabled":false}}';
      if (method === 'tabs.list') return '{"active":""}';
      return '{"ok":true}';
    },
    log() {},
    memory() { return '{"ok":true}'; },
    readModule() { return ''; }
  }
};
vm.runInNewContext(match[1], context, { filename: 'bootstrap.js' });
if (!context.JSON || typeof context.JSON.parse !== 'function' || typeof context.JSON.stringify !== 'function') throw new Error('global JSON binding missing');
const roundtrip = context.JSON.parse(context.JSON.stringify({ a: 1, text: 'a\nb', values: [true, null] }));
if (roundtrip.a !== 1 || roundtrip.text !== 'a\nb') throw new Error('JSON roundtrip failed');
for (const rel of ['examples/modules/hello-world/main.js', 'examples/modules/settings-counter/main.js']) {
  const code = fs.readFileSync(new URL(rel, root), 'utf8');
  context.module = { exports: {} };
  context.exports = context.module.exports;
  vm.runInNewContext('(function(module,exports,require,rooted){\n' + code + '\n}).call(this,module,exports,require,rooted);', context, { filename: rel });
}
if (!calls.some(([method]) => method === 'ui.badge')) throw new Error('navigation notifier did not start');
if (!calls.some(([method]) => method === 'settings.register')) throw new Error('settings counter did not start');
console.log('PASS: global JSON binding survives separate module scripts');
console.log('PASS: hello-world and settings-counter initialize without native JSON');
