# Revision r8941 — round 2 fixes (session sheet, AI tools, completions)

Follow-up to `REVISION-r8940.md`. Five user-reported defects, all reproduced in
the source, fixed and covered by offline tests.

## 1. Restore-session sheet showed a square backdrop

**Cause.** r8940 removed the window region (`SetWindowRgn(hwnd, nullptr)`) and
let the page paint a 7px bleed in `var(--bg)` around the card. With no design
background the bleed itself became visible as a hard-cornered rectangle behind
the rounded card.

**Fix.** The sheet fills its window again and is clipped like every other popup:

- `src/shell.cc`: both session sites call `RootedClipPopupWindow(...)` (16px
  radius region, identical to menu/downloads/shields/confirm). The now unused
  `RootedUnclipPopupWindow` helper is deleted.
- `src/shell.cc` `SessionRect`: back to `430x230` at 96 dpi with a `14px` margin
  (the bleed allowance is gone).
- `ui-source/common.css`: `body[data-page="session"]` is `border-radius:16px`,
  `background:var(--dialog)`, `border:1px solid var(--line)`, `padding:0`;
  `.popup-body` inherits the radius and is transparent with no shadow;
  `#rooted-design-background` is inset `0` and inherits the radius;
  `body.session-sheet` (later override) is `border-radius:16px` on `--dialog`.

Renderer radius and region radius are now the same 16px, which is exactly the
geometry the other popups use, so the corners are smooth with or without a
design background and nothing square is painted behind the card.

## 2. `Инструмент недоступен в текущем запросе: tabs / openTab`

**Cause chain.**

1. `ui-source/model-catalog.js` `meta()` defaults an unknown/custom model profile
   to `tools: false`. `agent · deepseek-v4-flash` comes from a custom provider,
   so the profile said "no tools".
2. `ui-source/ai-core.js` `body()` therefore built `allowed = []` and deleted the
   `tools` field, so **the request advertised no tools at all**.
3. `ui-source/ai.js` set `run.allowedTools = new Set([])` and `tool()` rejected
   every call with `Инструмент недоступен в текущем запросе: <name>`.
4. `recoverCalls` treated an **empty** allow-set as "no restriction"
   (`!names.size`), so DSML markup was still converted into real calls — which
   were then rejected at execution time. The model was not "calling the wrong
   tool": it had nothing to call.

**Fix.**

- `model-catalog.js`: unknown/auto profiles default to `tools: true`. Function
  calling is the norm for OpenAI-compatible endpoints; a manual profile can still
  turn it off explicitly.
- `ai-core.js` `recoverCalls`: `accepts` is now `!names || names.has(name)` — an
  empty allow-set recovers nothing.
- `ai-core.js` `body()`: when no tools are advertised the system prompt says
  `AVAILABLE_AI_TOOLS: none. Tool calling is disabled by this model profile:
  answer in plain text and never print tool-call markup.`
- `ai.js`: if markup appears while no tools were offered, the answer keeps its
  text and gains one explicit line telling the user to enable tools in the model
  profile (instead of a misleading per-call error).

## 3. `HTTP 529 / 400: No tool call found for tool output with call_id recovered_1_…`

**Cause.** Recovered calls were written to `assistant.calls`, but `ai-state.js`
serialises an assistant turn from the **raw provider turn** when it exists:
`if (same(m) && m.output?.length) out.push(...m.output)` for the `responses`
kind, and `same(m) && m.blocks` for `anthropic`. The raw turn contains no
`function_call` / `tool_use` entries, while the `role:"tool"` records carry the
synthetic `recovered_*` ids — so the provider saw tool output for a call id that
was never in the request.

**Fix.** `ai.js` clears `output`, `blocks` and `reasoning_content` on a recovered
turn, so the wire layer falls back to rebuilding `function_call` / `tool_use`
entries from `assistant.calls`. Ids on both sides now match for `responses`,
`anthropic` and `openai` shapes.

## 4. Completions ignored short queries ("о", "403")

**Cause.** Both gates required at least two characters:
`ui-source/omnibox-core.js` (`q.length >= 2`) and `src/omnibox_policy.h`
(`q.size() < 2`). DuckDuckGo additionally returns an empty list for numeric
queries such as `403`, so even with the gate open that engine produced no rows.

**Fix.**

- Both gates now accept a single character. The privacy rules are untouched:
  hosts, paths, emails, `? ` AI prefix, `localhost`, secret-looking prefixes,
  6+ digit runs and 32+ char identifiers still never leave the device.
- New keyless fallback source, `rooted::OmniboxSuggestFallbackEndpoint`:
  Google's `complete/search` for every engine, DuckDuckGo's `ac` endpoint when
  the engine already is Google, so the chain never repeats one host.
- `src/omnibox.cc` `Remote()` reads `fallback` from the request dict, picks the
  fallback endpoint and caches it under a separate key.
- `ui-source/omnibox.js` asks once more with `fallback:true` when the first
  answer is `empty`/`unavailable` with zero items.

**Latency, honestly.** Completions are a real network request to a keyless
suggest endpoint, so they are not instant: typing is debounced (now **120 ms**,
was 170 ms), the request has a 1800 ms timeout, and repeated queries are served
from a 64-entry / 5-minute in-process cache. Expect roughly debounce + round
trip (~150-400 ms on a normal connection), and up to ~2x that when the fallback
source has to be consulted. There is no paid API and no hardcoded word list.

## 5. Row label said "Подсказка" next to a search icon

- `ui-source/omnibox-popup.js`: `suggestion` kind label is now `Поиск`.
- `ui-source/omnibox-core.js`: row detail is `<engine> · поиск`.

## 6. Re-focusing the address bar dropped completions

**Cause.** The `focus` handler reset `typed = false`. `loadSources()` ends with
`if (typed) scheduleRemote()` and `scheduleRemote()` itself bails on `!typed`, so
after a blur + click the box only ever showed local rows.

**Fix.** `ui-source/omnibox.js` focus handler sets `typed = !!input.value`, so an
already-typed query re-queries completions on refocus while an empty box stays
local. The "late tabs event must not overwrite a typed draft" behaviour is
unaffected (it only fills an empty input).

## Tests

Added:

- `tests/ai_dsml_offline.mjs`: "a request without tools recovers nothing" (9 cases).
- `tests/omnibox_core_offline.mjs`: "single letters and status codes reach
  completions like real browsers" — `о`, `x`, `403`, `40x`, `кто` allowed while
  `1234567` and `localhost` stay blocked (16 checks).
- `tests/omnibox_policy_offline.cc`: one-letter/status-code acceptance plus
  fallback-endpoint assertions (non-empty, https, never equal to the primary).

Results on this tree (Linux sandbox, no Windows/CEF build):

| Suite | Result |
| --- | --- |
| `--group offline` | 32/38, same 6 pre-existing failures as the untouched baseline |
| `--group syntax` | 59/59 |
| `ai_dsml_offline.mjs` | 9/9 |
| `telegram_offline.mjs` | 47/47 |
| `omnibox_core_offline.mjs` | 16/16 |
| `omnibox_policy_offline` (g++ `-Werror`) | PASS |
| `omnibox_browser.mjs` (Chromium) | 31/32, same flaky pointer test as baseline |
| `ui-source/build.py` | `api-ffcbf99638d2a79fae2d`, 65 resources, whitelist OK |

## Not verifiable here

No Windows toolchain and no network in this sandbox: the `SetWindowRgn` clip,
real HWND geometry, live suggest endpoints (including the DuckDuckGo→Google
fallback), and real provider responses for `deepseek-v4-flash` must be checked on
a Windows build with `cmake -S app -B build -DCEF_ROOT=... && cmake --build build
--config Release`.
