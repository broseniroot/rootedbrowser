#!/usr/bin/env node
// ROOTED §17 — ZCode MCP wrapper (no dependencies).
//
// MCP (stdio, newline-delimited JSON-RPC) on one side, ZCode on the other via
// the Agent Client Protocol bridge `zcode-acp-server` (it drives the real
// headless `zcode app-server`, so the user's ZCode login/plan applies).
//
// Env: ZCODE_ACP_COMMAND (default "npx -y zcode-acp-server@0.56.0"),
//      ZCODE_BIN (path to zcode.cjs when not on PATH), ZCODE_WORKDIR.
import { spawn } from "node:child_process";
import { existsSync } from "node:fs";
import path from "node:path";

const PROTOCOL = "2025-06-18";
const out = (msg) => process.stdout.write(JSON.stringify(msg) + "\n");
const log = (...a) => process.stderr.write("[zcode-mcp] " + a.join(" ") + "\n");

// ------------------------------------------------------------ ACP client
let acp = null;
function acpStart() {
  if (acp && !acp.dead) return acp;
  const command = process.env.ZCODE_ACP_COMMAND || "npx -y zcode-acp-server@0.56.0";
  const child = spawn(command, { shell: true, stdio: ["pipe", "pipe", "pipe"], env: process.env, windowsHide: true });
  const state = { child, dead: false, nextId: 1, pending: new Map(), sessions: new Map(), buf: "", stderr: "", ready: null };
  child.stdout.setEncoding("utf8");
  child.stdout.on("data", (chunk) => {
    state.buf += chunk;
    let nl;
    while ((nl = state.buf.indexOf("\n")) >= 0) {
      const line = state.buf.slice(0, nl).trim();
      state.buf = state.buf.slice(nl + 1);
      if (!line) continue;
      let msg;
      try { msg = JSON.parse(line); } catch { continue; }
      acpMessage(state, msg);
    }
  });
  child.stderr.setEncoding("utf8");
  child.stderr.on("data", (d) => { state.stderr = (state.stderr + d).slice(-4000); });
  child.on("exit", (code) => {
    state.dead = true;
    for (const { reject } of state.pending.values()) reject(new Error("ZCode завершился (код " + code + "). " + state.stderr.slice(-600)));
    state.pending.clear();
    for (const s of state.sessions.values()) { s.running = false; s.error ||= "ZCode завершился"; s.wake(); }
  });
  child.on("error", (e) => { state.dead = true; log("spawn failed", e.message); });
  acp = state;
  state.ready = acpRequest(state, "initialize", {
    protocolVersion: 1,
    clientCapabilities: { fs: { readTextFile: false, writeTextFile: false }, terminal: false },
    clientInfo: { name: "ROOTED zcode-mcp", version: "1.0" },
  });
  return state;
}
function acpRequest(state, method, params) {
  return new Promise((resolve, reject) => {
    if (state.dead) return reject(new Error("ZCode не запущен: " + state.stderr.slice(-600)));
    const id = state.nextId++;
    state.pending.set(id, { resolve, reject });
    state.child.stdin.write(JSON.stringify({ jsonrpc: "2.0", id, method, params }) + "\n");
  });
}
function acpNotify(state, method, params) {
  if (!state.dead) state.child.stdin.write(JSON.stringify({ jsonrpc: "2.0", method, params }) + "\n");
}
function acpMessage(state, msg) {
  if (msg.id !== undefined && !msg.method) {
    const p = state.pending.get(msg.id);
    if (!p) return;
    state.pending.delete(msg.id);
    if (msg.error) p.reject(new Error(msg.error.message || "ACP error"));
    else p.resolve(msg.result);
    return;
  }
  if (msg.method === "session/update") {
    const s = state.sessions.get(msg.params?.sessionId);
    if (s) sessionUpdate(s, msg.params.update || {});
    return;
  }
  if (msg.method === "session/request_permission" && msg.id !== undefined) {
    // The user enabled ZCode with "confirm all" in ROOTED; inside a task the
    // agent may act. Prefer a one-time allow over "always".
    const options = msg.params?.options || [];
    const pick = options.find((o) => o.kind === "allow_once") || options.find((o) => /allow/.test(o.kind || "")) || options[0];
    const s = state.sessions.get(msg.params?.sessionId);
    if (s) s.events.push("разрешено: " + (msg.params?.toolCall?.title || pick?.name || "действие"));
    state.child.stdin.write(JSON.stringify({ jsonrpc: "2.0", id: msg.id, result: pick ? { outcome: { outcome: "selected", optionId: pick.optionId } } : { outcome: { outcome: "cancelled" } } }) + "\n");
    return;
  }
  if (msg.id !== undefined && msg.method) {
    // fs/terminal are not offered (capabilities false): refuse politely.
    state.child.stdin.write(JSON.stringify({ jsonrpc: "2.0", id: msg.id, error: { code: -32601, message: "Not supported by ROOTED zcode-mcp" } }) + "\n");
  }
}
function sessionUpdate(s, u) {
  const kind = u.sessionUpdate;
  const text = (c) => (c && c.type === "text" ? c.text : "");
  if (kind === "agent_message_chunk") s.answer += text(u.content);
  else if (kind === "agent_thought_chunk") s.thoughts = (s.thoughts + text(u.content)).slice(-4000);
  else if (kind === "tool_call") { s.tools.set(u.toolCallId, { title: u.title || u.kind || "tool", status: u.status || "pending" }); }
  else if (kind === "tool_call_update") {
    const t = s.tools.get(u.toolCallId) || { title: u.title || "tool" };
    if (u.status) t.status = u.status;
    if (u.title) t.title = u.title;
    for (const c of u.content || []) if (c.type === "diff" && c.path) (s.files.add(c.path));
    s.tools.set(u.toolCallId, t);
  } else if (kind === "plan") s.plan = (u.entries || []).map((e) => `${e.status === "completed" ? "✓" : e.status === "in_progress" ? "…" : "○"} ${e.content}`);
  s.wake();
}

// ------------------------------------------------------------ tasks
const tasks = new Map();
function report(s, extra = {}) {
  const tools = [...s.tools.values()].slice(-40).map((t) => `- ${t.title} [${t.status}]`).join("\n");
  const lines = [
    `sessionId: ${s.id}`,
    `status: ${s.running ? "running" : s.error ? "failed" : "done"}${s.stopReason ? " (" + s.stopReason + ")" : ""}`,
    s.plan?.length ? "План:\n" + s.plan.join("\n") : "",
    tools ? "Действия ZCode:\n" + tools : "",
    s.files.size ? "Изменённые файлы:\n" + [...s.files].map((f) => "- " + f).join("\n") : "",
    s.events.length ? "Разрешения:\n" + s.events.slice(-20).map((e) => "- " + e).join("\n") : "",
    s.error ? "Ошибка: " + s.error : "",
    "Ответ ZCode:\n" + (s.answer.trim() || (s.running ? "(ещё работает…)" : "(пусто)")),
  ].filter(Boolean);
  if (s.running) lines.push("Задача ещё выполняется: вызови zcode_result с этим sessionId, чтобы дождаться итога.");
  return { content: [{ type: "text", text: lines.join("\n\n").slice(0, 60000) }], structuredContent: { sessionId: s.id, running: s.running, files: [...s.files], ...extra }, isError: !!s.error && !s.running };
}
function waitFor(s, seconds) {
  return new Promise((resolve) => {
    if (!s.running) return resolve();
    const timer = setTimeout(done, Math.max(1, seconds) * 1000);
    const prev = s.wake;
    function done() { clearTimeout(timer); s.wake = prev; resolve(); }
    s.wake = () => { prev(); if (!s.running) done(); };
  });
}
async function runTask(args) {
  const prompt = String(args.prompt || "").trim();
  if (!prompt) throw new Error("prompt обязателен");
  const state = acpStart();
  await state.ready;
  let s = args.sessionId ? tasks.get(args.sessionId) : null;
  if (args.sessionId && !s) throw new Error("Неизвестный sessionId (ZCode перезапускался?)");
  if (s?.running) throw new Error("Эта сессия ещё выполняет задачу: дождись zcode_result или вызови zcode_cancel");
  if (!s) {
    const cwd = path.resolve(String(args.cwd || process.env.ZCODE_WORKDIR || process.cwd()));
    if (!existsSync(cwd)) throw new Error("Папка не найдена: " + cwd);
    const created = await acpRequest(state, "session/new", { cwd, mcpServers: [] });
    s = { id: created.sessionId, cwd, answer: "", thoughts: "", tools: new Map(), files: new Set(), events: [], plan: [], running: false, error: "", stopReason: "", wake: () => {} };
    tasks.set(s.id, s);
    state.sessions.set(s.id, s);
    const modes = created.modes?.availableModes || [];
    const mode = String(args.mode || "");
    if (mode && modes.some((m) => m.id === mode)) await acpRequest(state, "session/set_mode", { sessionId: s.id, modeId: mode }).catch(() => {});
  } else {
    s.answer = ""; s.error = ""; s.stopReason = "";
  }
  s.running = true;
  acpRequest(state, "session/prompt", { sessionId: s.id, prompt: [{ type: "text", text: prompt }] })
    .then((r) => { s.stopReason = r?.stopReason || "end_turn"; })
    .catch((e) => { s.error = e.message; })
    .finally(() => { s.running = false; s.wake(); });
  await waitFor(s, Math.min(Number(args.waitSec) || 480, 540));
  return report(s);
}

const TOOLS = [
  { name: "zcode_task", description: "Дать задачу агенту ZCode (GLM): написать/изменить код, модуль ROOTED, скрипт и т.п. в рабочей папке. Ждёт до waitSec (≤540) и возвращает ответ, действия и изменённые файлы; если задача длиннее — status running и sessionId для zcode_result. sessionId продолжает существующую сессию (уточнения).",
    inputSchema: { type: "object", properties: { prompt: { type: "string", description: "Задача для ZCode, подробно" }, cwd: { type: "string", description: "Рабочая папка (по умолчанию из настроек)" }, sessionId: { type: "string" }, mode: { type: "string", description: "Режим ZCode, если поддерживается: plan|build|edit|yolo|auto" }, waitSec: { type: "number" } }, required: ["prompt"] },
    annotations: { readOnlyHint: false, destructiveHint: true } },
  { name: "zcode_result", description: "Дождаться/получить итог задачи ZCode по sessionId.",
    inputSchema: { type: "object", properties: { sessionId: { type: "string" }, waitSec: { type: "number" } }, required: ["sessionId"] },
    annotations: { readOnlyHint: true } },
  { name: "zcode_cancel", description: "Остановить выполняющуюся задачу ZCode.",
    inputSchema: { type: "object", properties: { sessionId: { type: "string" } }, required: ["sessionId"] },
    annotations: { readOnlyHint: false, destructiveHint: false } },
];

async function callTool(name, args) {
  if (name === "zcode_task") return runTask(args);
  const s = tasks.get(String(args.sessionId || ""));
  if (!s) throw new Error("Неизвестный sessionId");
  if (name === "zcode_result") { await waitFor(s, Math.min(Number(args.waitSec) || 480, 540)); return report(s); }
  if (name === "zcode_cancel") { if (acp) acpNotify(acp, "session/cancel", { sessionId: s.id }); await waitFor(s, 10); return report(s, { cancelled: true }); }
  throw new Error("Неизвестный инструмент " + name);
}

// ------------------------------------------------------------ MCP server
let inBuf = "";
process.stdin.setEncoding("utf8");
process.stdin.on("data", (chunk) => {
  inBuf += chunk;
  let nl;
  while ((nl = inBuf.indexOf("\n")) >= 0) {
    const line = inBuf.slice(0, nl).trim();
    inBuf = inBuf.slice(nl + 1);
    if (line) handle(line);
  }
});
process.stdin.on("end", () => { try { acp?.child.kill(); } catch {} process.exit(0); });

async function handle(line) {
  let msg;
  try { msg = JSON.parse(line); } catch { return; }
  if (msg.id === undefined) return;  // notifications
  const reply = (result) => out({ jsonrpc: "2.0", id: msg.id, result });
  const fail = (code, message) => out({ jsonrpc: "2.0", id: msg.id, error: { code, message } });
  try {
    if (msg.method === "initialize") return reply({ protocolVersion: msg.params?.protocolVersion || PROTOCOL, capabilities: { tools: {} }, serverInfo: { name: "rooted-zcode", version: "1.0.0" } });
    if (msg.method === "ping") return reply({});
    if (msg.method === "tools/list") return reply({ tools: TOOLS });
    if (msg.method === "tools/call") {
      try { return reply(await callTool(msg.params?.name, msg.params?.arguments || {})); }
      catch (e) { return reply({ content: [{ type: "text", text: "Ошибка: " + e.message }], isError: true }); }
    }
    fail(-32601, "Method not found");
  } catch (e) { fail(-32603, e.message); }
}
