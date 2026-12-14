// Exercise only the controller shipped in the reduced document. This mock
// transport cannot certify a real CEF view, renderer IPC or persistence.
import assert from "node:assert/strict";
import fs from "node:fs";
import vm from "node:vm";

const {catalog, script} = JSON.parse(fs.readFileSync(0, "utf8"));
let scenarios = 0;
async function scenario(initial, kind) {
  const other = initial === "en-US" ? "ru-RU" : "en-US";
  const events = {}, pending = [], ids = {};
  for (const key of ["uiLocale", "uiLocaleLabel", "uiLocaleHint", "uiLocaleError"]) {
    ids[key] = {
      hidden: key === "uiLocaleError", disabled: false, value: "", textContent: "",
      addEventListener(name, cb) { events[name] = cb; },
    };
  }
  let selected = initial;
  const i18n = {
    get locale() { return selected; },
    t: key => catalog[selected][key],
    setLocale(lang) { selected = lang; events["rooted-locale"](); },
  };
  const env = {
    document: {getElementById: key => ids[key]},
    window: {RootedI18n: i18n},
    addEventListener(name, cb) { events[name] = cb; },
    RootedUI: {
      json: msg => new Promise((resolve, reject) => pending.push({msg, resolve, reject})),
    },
  };
  vm.runInNewContext(script, env, {timeout: 1000});
  function prompt(expected, failed) {
    assert.equal(ids.uiLocale.value, expected);
    assert.equal(ids.uiLocaleLabel.textContent, catalog[expected]["settings.locale.label"]);
    assert.equal(ids.uiLocaleHint.textContent, catalog[expected]["settings.locale.hint"]);
    assert.equal(ids.uiLocaleError.hidden, !failed);
    assert.equal(ids.uiLocaleError.textContent, failed ? catalog[expected]["settings.locale.error"] : "");
  }
  prompt(initial, false);
  ids.uiLocale.value = other;
  const operation = events.change();
  assert.equal(ids.uiLocale.disabled, true);
  await events.change();
  assert.equal(pending.length, 1);
  assert.deepEqual(JSON.parse(JSON.stringify(pending[0].msg)),
                   {cmd: "setSetting", k: "locale", v: other});
  if (kind === "reject") pending[0].reject();
  else if (kind === "mismatch") pending[0].resolve({locale: initial});
  else if (kind === "empty") pending[0].resolve({});
  else if (kind === "null") pending[0].resolve(null);
  else pending[0].resolve({locale: other});
  await operation;
  assert.equal(ids.uiLocale.disabled, false);
  const accepted = kind === "ok";
  prompt(accepted ? other : initial, !accepted);
  if (!accepted) {
    ids.uiLocale.value = other;
    const retry = events.change();
    assert.equal(pending.length, 2);
    pending[1].resolve({locale: other});
    await retry;
    prompt(other, false);
  }
  i18n.setLocale(initial);
  prompt(initial, false);
  assert.equal(pending.length, accepted ? 1 : 2);
  ++scenarios;
}

for (const lang of ["en-US", "ru-RU"])
  for (const kind of ["ok", "reject", "mismatch", "empty", "null"])
    await scenario(lang, kind);
console.log("PASS", scenarios, "simulated language changes, refusal, retry and resync; no CEF");
