// Node.js 22+. Keep ROOTED_TOKEN in the environment, not in argv/history.
const port = Number(process.env.ROOTED_PORT || 19377);
const token = process.env.ROOTED_TOKEN;
if (!token) throw new Error("Set ROOTED_TOKEN from rooted://automation");

const ws = new WebSocket(`ws://127.0.0.1:${port}`);
const pending = new Map();
let id = 1;

function rpc(method, params = {}) {
  return new Promise((resolve, reject) => {
    const requestId = id++;
    pending.set(requestId, { resolve, reject });
    ws.send(JSON.stringify({ jsonrpc: "2.0", id: requestId, method, params }));
    setTimeout(() => {
      if (!pending.has(requestId)) return;
      pending.delete(requestId);
      reject(new Error(`Timeout: ${method}`));
    }, 10_000).unref();
  });
}

ws.addEventListener("message", ({ data }) => {
  const message = JSON.parse(String(data));
  if (message.method === "event") {
    console.log("event", message.params.name, message.params.payload);
    return;
  }
  const wait = pending.get(message.id);
  if (!wait) return;
  pending.delete(message.id);
  message.error ? wait.reject(new Error(message.error.message)) : wait.resolve(message.result);
});

ws.addEventListener("open", async () => {
  try {
    await rpc("auth", { token });
    console.log(await rpc("app.info"));
    console.log(await rpc("tabs.list"));
    await rpc("events.subscribe", { events: ["tabs.changed", "nav.completed"] });
    console.log("Subscribed for 10 seconds…");
    setTimeout(() => ws.close(1000, "example complete"), 10_000);
  } catch (error) {
    console.error(error);
    ws.close();
    process.exitCode = 1;
  }
});
