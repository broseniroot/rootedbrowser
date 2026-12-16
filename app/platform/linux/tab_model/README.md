# Offline tab model

The [Linux pilot](../../../../docs/linux-pilot.md#local-tabs) uses this single-threaded C++17 model in `--tabs` mode. The model does not create windows, processes, browsers, profiles or network requests. Its tests do not verify a native CEF window.

## Host integration

- `tab_protocol.cc` parses `ready`, `newTab` with an empty URL, `activateTab` and `closeTab` through CEF. Repeating `ready` requests a snapshot. The pilot allows up to twelve tabs and uses the Keep policy.
- `../tab_window.cc` maps IDs to views. `../tab_ledger.h` counts pending and closing views as well. A request may fail even when the strip appears to have space. Delayed callbacks must respect a more recent selection.
- The strip receives the same snapshot through `rooted-native` for add-button availability and `window.__rootedEvent` for rendering. Hiding a tab before confirmation does not release capacity. Activation leaves focus on the strip unless explicitly requested with `focus:true`.
- The host checks command origin, handles focus and publishes state after changes or resynchronization. Ready means the view is attached. Document loading can still be in progress.

## Lifecycle rules

1. Share one process-wide `TabIds` across window models. Positive IDs increase without reuse. Zero represents no tab. Exhausting the integer range returns `exhausted`.
2. Open on the right. The first tab becomes active even for a background request. A nonempty list always has one active tab. Activation and cycling preserve order.
3. Consume each returned `Effects` once. Report creation with `Created(id)` or `Failed(id)`. A failure removes only the pending tab. Restore the previous selection only if the user has not selected another tab. The host decides whether to retry.
4. Closing a background tab preserves selection. For an active tab, prefer its opener, then the right and left neighbors. Remove the visible entry immediately. Process `defer_close` asynchronously, including late creation. Never destroy the browser inside its creation callback. Acknowledge completion with `Closed(id)`.
5. Confirm mode takes one response via `Answer(ticket, accepted)` and ignores stale tickets. The host checks downloads and other constraints before permitting `CloseWindow`. Keep mode retains the last live tab until its replacement is ready. Unexpected closure requests a replacement. If that fails, the add button permits a retry.
6. Shutdown blocks new tabs. Wait for `drained()` to cover pending, live and closing tabs. The host tracks other views separately. Never retain iterators across transitions.

## Standalone tests

Run here without CMake, CEF or network access.

```sh
out=$(mktemp -d)
g++ -std=c++17 -O2 -DNDEBUG -Wall -Wextra -Werror -pedantic -fno-exceptions \
  -fno-rtti tab_model.cc test_tab_model.cc -o "$out/test"
"$out/test"
g++ -std=c++17 -O1 -g -D_GLIBCXX_DEBUG -Wall -Wextra -Werror -pedantic \
  -fsanitize=undefined -fno-sanitize-recover=all tab_model.cc test_tab_model.cc \
  -o "$out/test-ubsan"
"$out/test-ubsan"
```

Coverage includes six attachment orders, 120 event permutations, replacement failure, repeated close and delayed confirmations.

## Shared tab strip

Install Playwright and Chromium for `app/tests` first. Run from this directory.

```sh
out=$(mktemp -d)
g++ -std=c++17 -O2 -DNDEBUG -Wall -Wextra -Werror -pedantic -fno-exceptions \
  -fno-rtti tab_model.cc test_strip.cc -o "$out/test-strip"
timeout 30 node test_strip.mjs "$out/test-strip"
```

The offline Chromium harness serves the tracked UI, including the omnibox worker. It substitutes the CEF transport and startup settings and design responses. Node validates commands and forwards them to C++. The normal event handler consumes the resulting snapshots. This checks interaction rather than appearance. See [pilot checks](../../../../docs/linux-pilot.md#local-tabs) for the adapter tests with synthetic lifecycle events.
