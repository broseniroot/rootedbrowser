# ROOTED module examples

Choose the smallest example that does what you need. [Session Checklist](session-checklist/) adds a control to New Tab. [Web Tab Budget](tab-budget/) reacts to a browser event. Neither example contacts a server.

These instructions use the Windows module host. It runs synchronous JScript (ES5/CommonJS), not Node.js or scripts pasted into a website. The host is a separate process, **not a security sandbox**. Read both files in a module before enabling it.

## Try one module

1. In a test profile, open `rooted://modules` and choose **Open folder**.
2. Copy one example directory into that folder. Keep `manifest.json` and `main.js` together, directly inside the example directory.
3. Choose **Rescan**. Check the module name, version and permissions, then enable it and confirm the warning.
4. Use **Refresh** to reread the status on the Modules page. It does not discover a new directory. Disable the example when you finish.

## A checklist that belongs to one page

[Manifest](session-checklist/manifest.json) · [Source](session-checklist/main.js)

Open two New Tab pages. On the first, use **Tab** to focus “Pick one thing to find” and **Space** to check it. The label gets a line through it. The other page has its own unchecked box. Reloading the widget starts a fresh list.

The manifest requests only `ui`. The entry point calls `rooted.ui.mount` once with `page: "newtab"` and `slot: "main"`. The checkboxes are plain HTML. The browser handles the keyboard and CSS handles the checked state. The module does not store a list or inject a script into the widget.

**Small change to try:** replace “Close unrelated tabs” with your own task in the static HTML. Rescan and review the changed example before enabling it again. Keep the label around the input so clicking the text still checks the box.

## A badge that never closes tabs

[Manifest](tab-budget/manifest.json) · [Source](tab-budget/main.js)

Set **Web tab budget** to **2**. Start with no other web tabs in the test profile, then try this sequence. Refresh the Modules page after each change.

| Action | Expected badge | Why |
| --- | --- | --- |
| Open two HTTP(S) tabs | `2 / 2` | Meeting the budget is allowed. |
| Open a third web tab | `3 / 2 (over)` | The badge warns; all three tabs stay open. |
| Open another New Tab page | `3 / 2 (over)` | Internal pages do not count. |
| Close one web tab | `2 / 2` | The warning clears. |

The host lists HTTP(S) tabs across windows. A second window with a web tab can explain an unexpected count. The module uses only the size of the array, not the titles or URLs in it.

| Permission | Call | Purpose |
| --- | --- | --- |
| `events` | `rooted.events.on("tabs.changed", updateBadge)` | Subscribe before taking the first snapshot. |
| `tabs` | `rooted.tabs.list({})` | Show a badge immediately, even before the next event. |
| `settings` | `rooted.settings.get({})` | Read the latest budget each time the count is evaluated. |
| `ui` | `rooted.ui.badge({ text: badge })` | Send only a changed label to the module card. |

Changing the setting alone may leave the previous badge visible until the next tab change. The example defaults to 6, rounds down and limits the budget to 1–99. It skips malformed snapshots instead of clearing a valid badge.

## Where to go next

- [New Tab Night](newtab-night/) changes styling without adding controls. Compare its scoped design override with the checklist’s mounted HTML.
- [Settings Counter](settings-counter/) declares five kinds of settings. Review its broader page and storage permissions before running it.
- [Manifest schema](../../docs/rooted-module-manifest.schema.json) · [API v2 reference](../../docs/MODULE-API.md) · [Machine-readable catalog](../../api/rooted-api.catalog.json)

