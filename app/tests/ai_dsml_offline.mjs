import assert from "node:assert";
import { createRequire } from "node:module";

// Offline coverage for tolerant tool-call recovery: weak models print markup
// instead of calling tools, and the chat must keep working.
const require = createRequire(import.meta.url);
const C = require("../ui-source/ai-core.js");

let failures = 0;
function test(name, fn) {
  try {
    fn();
    console.log("ok -", name);
  } catch (error) {
    failures++;
    console.log("FAIL -", name, "::", error.message);
  }
}

const allowed = new Set(["click", "read", "navigate"]);

const deepseek = [
  "Понял. Начинаю с меню моделей (вкладка 7).",
  "<｜｜DSML｜｜ calls>",
  '<｜｜DSML｜｜ invoke name="click">',
  '<｜｜DSML｜｜ parameter name="tabId" string="false">7</｜｜DSML｜｜ parameter>',
  '<｜｜DSML｜｜ parameter name="elementId" string="false">112</｜｜DSML｜｜ parameter>',
  "</｜｜DSML｜｜ invoke>",
  "</｜｜DSML｜｜ calls>",
].join("\n");

test("DSML markup becomes a real tool call", () => {
  assert.equal(C.markupLikely(deepseek), true);
  const out = C.recoverCalls(deepseek, allowed);
  assert.equal(out.recovered, true);
  assert.equal(out.calls.length, 1);
  assert.equal(out.calls[0].name, "click");
  assert.deepEqual(out.calls[0].args, { tabId: 7, elementId: 112 });
  assert.ok(out.calls[0].id, "call needs an id for the tool result");
  assert.ok(out.text.includes("меню моделей"), "prose survives");
  assert.ok(!/DSML|invoke|parameter/i.test(out.text), "markup is stripped");
});

test("markdown-escaped DSML is recovered too", () => {
  const escaped = deepseek.replace(/</g, "\\<").replace(/>/g, "\\>");
  const out = C.recoverCalls(escaped, allowed);
  assert.equal(out.calls.length, 1);
  assert.deepEqual(out.calls[0].args, { tabId: 7, elementId: 112 });
});

test("truncated stream still yields the call", () => {
  const cut = deepseek.split("</｜｜DSML｜｜ invoke>")[0];
  const out = C.recoverCalls(cut, allowed);
  assert.equal(out.calls.length, 1);
  assert.equal(out.calls[0].args.tabId, 7);
});

test("tool_call JSON blocks are recovered", () => {
  const raw = 'Sure.\n<tool_call>{"name":"read","arguments":{"path":"/a.txt"}}</tool_call>';
  const out = C.recoverCalls(raw, allowed);
  assert.equal(out.calls.length, 1);
  assert.equal(out.calls[0].name, "read");
  assert.deepEqual(out.calls[0].args, { path: "/a.txt" });
  assert.equal(out.text, "Sure.");
});

test("function= markup is recovered", () => {
  const out = C.recoverCalls('<function=navigate>{"url":"https://a.test"}</function>', allowed);
  assert.equal(out.calls.length, 1);
  assert.equal(out.calls[0].name, "navigate");
  assert.deepEqual(out.calls[0].args, { url: "https://a.test" });
});

test("deepseek native pipe channel is recovered", () => {
  const raw =
    "<｜tool▁calls▁begin｜><｜tool▁call▁begin｜>function<｜tool▁sep｜>read\n" +
    '```json\n{"path":"/b.txt"}\n```<｜tool▁call▁end｜><｜tool▁calls▁end｜>';
  const out = C.recoverCalls(raw, allowed);
  assert.equal(out.calls.length, 1);
  assert.equal(out.calls[0].name, "read");
  assert.deepEqual(out.calls[0].args, { path: "/b.txt" });
});

test("plain answers are never rewritten", () => {
  const raw = "Вот ответ без вызовов инструментов: 2 + 2 = 4.";
  assert.equal(C.markupLikely(raw), false);
  const out = C.recoverCalls(raw, allowed);
  assert.equal(out.recovered, false);
  assert.equal(out.calls.length, 0);
  assert.equal(out.text, raw);
});

test("unknown tool names are not invented", () => {
  const out = C.recoverCalls(deepseek, new Set(["read"]));
  assert.equal(out.calls.length, 0);
  assert.equal(out.recovered, false);
  assert.equal(out.text, deepseek);
});

test("a request without tools recovers nothing", () => {
  const out = C.recoverCalls(deepseek, new Set());
  assert.equal(out.calls.length, 0);
  assert.equal(out.recovered, false);
  assert.equal(out.text, deepseek);
});

if (failures) {
  console.error(failures + " DSML recovery check(s) failed");
  process.exit(1);
}
console.log("ai dsml recovery: all checks passed");
