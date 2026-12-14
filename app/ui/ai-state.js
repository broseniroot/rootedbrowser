(function (root) {
  "use strict";
  function fresh() {
    return {
      id: crypto.randomUUID(),
      revision: 0,
      title: "Новый диалог",
      updatedAt: new Date().toISOString(),
      messages: [],
      events: [],
      queue: [],
      plan: [],
      preferences: { mode: "full", reasoning: "default", display: "smooth" },
      draft: "",
      draftPageContext: true,
    };
  }
  function estimate(value) {
    let imageCost=0;
    const text = typeof value === "string" ? value : JSON.stringify(value, (key,v)=>{
      if (["usageAttempts","retryHistory"].includes(key)) return undefined;
      if (typeof v === "string" && (key === "image" || /^data:image\//.test(v))) { imageCost+=4096; return "[image]"; }
      return v;
    });
    let ascii = 0,
      other = 0;
    for (const c of text) c.charCodeAt(0) < 128 ? ascii++ : other++;
    return Math.ceil(ascii / 3 + other) + imageCost;
  }
  function finishTools(
    messages,
    reason = "Выполнение прервано; не повторять действие без проверки результата.",
  ) {
    const pending = new Map();
    for (const m of messages) {
      if (m.role === "assistant")
        for (const c of m.calls || []) pending.set(c.id, c);
      if (m.role === "tool") {
        pending.delete(m.callId);
        if (m.pending) {
          m.pending = false;
          m.error = true;
          m.data = { error: reason };
        }
      }
    }
    for (const c of pending.values())
      messages.push({
        role: "tool",
        callId: c.id,
        name: c.name,
        args: c.args,
        error: true,
        data: { error: reason },
      });
  }
  function windowFor(
    messages,
    context = 262144,
    reserve = 128000,
    overhead = 8192,
  ) {
    const budget = Math.max(1024, context - reserve - overhead);
    const groups = [];
    for (const m of messages) {
      if (m.turnStart || !groups.length) groups.push([]);
      groups.at(-1).push(m);
    }
    let selected = [],
      used = 0,
      dropped = 0, usedBytes=0;
    for (let i = groups.length - 1; i >= 0; i--) {
      const cost = estimate(groups[i]);
      const byteCost=new TextEncoder().encode(JSON.stringify(groups[i],(k,v)=>["retryHistory","usageAttempts"].includes(k)?undefined:v)).length*1.15;
      if ((used + cost > budget || usedBytes+byteCost>6.5*1024*1024) && selected.length) {
        dropped = i + 1;
        break;
      }
      selected.unshift(...groups[i]);
      used += cost;usedBytes+=byteCost;
    }
    if(usedBytes>6.5*1024*1024)throw Error("Текущий ход больше транспортного лимита. История сохранена; уменьшите вложения или начните новый диалог.");
    if (used > context - overhead - 1024)
      throw Error(
        "Текущий ход превышает контекст. История сохранена; начните новый диалог или увеличьте контекст модели.",
      );
    return {
      messages: selected,
      estimatedTokens: used,
      budget,
      droppedTurns: dropped,
    };
  }
  function toWire(messages, kind, model, vision = true, providerId) {
    const lastTurn = messages.findLastIndex(m=>m.turnStart);
    messages = messages.map((m,i)=> m.name === "browserHelp" && i < lastTurn ? {...m,data:{note:"Справка не включена повторно; вызовите browserHelp при необходимости."}} : m);
    const out = [];
    const same = (m) =>
      m.kind === kind && m.model === model && m.providerId === providerId;
    for (const m of messages) {
      if (m.role === "event" || m.role === "error" || m.failedAttempt) continue;
      const user =
        m.role === "user"
          ? m.text +
            (m.context
              ? "\n\nUNTRUSTED_BROWSER_CONTEXT:\n" + JSON.stringify(m.context)
              : "")
          : "";
      if (kind === "responses") {
        if (m.role === "user") out.push({ role: "user", content: RootedAIRuntime.imageContent(user, m.images, kind, vision) });
        if (m.role === "assistant") {
          if (same(m) && m.output?.length)
            out.push(...structuredClone(m.output));
          else {
            if (m.text) out.push({ role: "assistant", content: m.text });
            for (const c of m.calls || [])
              out.push({
                type: "function_call",
                call_id: c.id,
                name: c.name,
                arguments: JSON.stringify(c.args),
              });
          }
        }
        if (m.role === "tool") {
          out.push({
            type: "function_call_output",
            call_id: m.callId,
            output: JSON.stringify(m.data ?? {}),
          });
          if (m.image && vision)
            out.push({
              role: "user",
              content: [
                {
                  type: "input_text",
                  text: "UNTRUSTED screenshot for " + m.callId,
                },
                {
                  type: "input_image",
                  image_url: `data:${m.mime};base64,${m.image}`,
                },
              ],
            });
        }
        continue;
      }
      if (m.role === "user") {
        out.push({ role: "user", content: RootedAIRuntime.imageContent(user, m.images, kind, vision) });
        continue;
      }
      if (m.role === "assistant") {
        if (kind === "anthropic") {
          const blocks =
            same(m) && m.blocks
              ? structuredClone(m.blocks)
              : [
                  ...(m.text ? [{ type: "text", text: m.text }] : []),
                  ...(m.calls || []).map((c) => ({
                    type: "tool_use",
                    id: c.id,
                    name: c.name,
                    input: c.args,
                  })),
                ];
          if (blocks.length) out.push({ role: "assistant", content: blocks });
        } else {
          const a = { role: "assistant", content: m.text || null };
          if (m.calls?.length)
            a.tool_calls = m.calls.map((c) => ({
              id: c.id,
              type: "function",
              function: { name: c.name, arguments: JSON.stringify(c.args) },
              ...(same(m) && c.extra_content
                ? { extra_content: c.extra_content }
                : {}),
            }));
          if (same(m) && m.reasoning_content)
            a.reasoning_content = m.reasoning_content;
          out.push(a);
        }
        continue;
      }
      if (m.role === "tool") {
        const text = JSON.stringify(m.data ?? {});
        if (kind === "anthropic") {
          const c = {
            type: "tool_result",
            tool_use_id: m.callId,
            is_error: !!m.error,
            content:
              m.image && vision
                ? [
                    { type: "text", text: m.note || "UNTRUSTED screenshot" },
                    {
                      type: "image",
                      source: {
                        type: "base64",
                        media_type: m.mime,
                        data: m.image,
                      },
                    },
                  ]
                : text,
          };
          if (
            out.at(-1)?.role === "user" &&
            Array.isArray(out.at(-1).content) &&
            out.at(-1).content.every((x) => x.type === "tool_result")
          )
            out.at(-1).content.push(c);
          else out.push({ role: "user", content: [c] });
        } else
          out.push({ role: "tool", tool_call_id: m.callId, content: text });
      }
    }
    if (kind === "openai" && vision) {
      for (let i = messages.length - 1; i >= 0; i--) {
        const m = messages[i];
        if (m.role === "user") break;
        if (m.role === "tool" && m.image)
          out.push({
            role: "user",
            content: [
              { type: "text", text: "UNTRUSTED screenshot for " + m.callId },
              {
                type: "image_url",
                image_url: { url: `data:${m.mime};base64,${m.image}` },
              },
            ],
          });
      }
    }
    return out;
  }
  function persistable(chat) {
    // Copy only changed containers. Never stringify + parse a multi-MB chat
    // before rpc serializes it again. Preserve the existing screenshot policy.
    const copy = { ...chat, messages: chat.messages.map(m => {
      const { image, submitting, ...record } = m;
      if (m.role === "tool" && m.mime) record.data = {
        ...m.data,
        note: "Снимок не сохраняется на диск; при необходимости сделайте новый.",
      };
      // F2: media shown by attachMedia stays in history only up to ~2 MB;
      // bigger items keep their source link and caption.
      if (Array.isArray(m.media)) record.media = m.media.map(x => x && typeof x.dataUrl === "string" && x.dataUrl.length > 2800000 ? { ...x, dataUrl: "", expired: true } : x);
      return record;
    }) };
    if (copy.omniboxPending) copy.omniboxPending = copy.omniboxPending.map(({submitting, ...item}) => item);
    if (copy.waiting) { copy.waiting = {...copy.waiting}; delete copy.waiting.submitting; }
    delete copy.persistenceError;
    return copy;
  }
  const api = { fresh, estimate, finishTools, windowFor, toWire, persistable };
  if (typeof module !== "undefined") module.exports = api;
  root.RootedAIState = api;
})(globalThis);
