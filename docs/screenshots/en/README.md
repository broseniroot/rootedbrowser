# ROOTED UI preview (English)

These are screenshots of ROOTED’s generated interface in an isolated Chromium preview. The data are synthetic. They do not prove the native browser, network integrations or installation work. Nothing has been published.

42 distinct PNGs · 1440 × 900 · en-US · Windows-oriented main source snapshot (not the Linux parity branch).

| UI document | Screenshot(s) | What this does and does not show |
|---|---|---|
| ai.html | [14-ai-chat-sample](02/14-ai-chat-sample.png), [15-ai-model-picker](02/15-ai-model-picker.png), [16-ai-agent-settings](02/16-ai-agent-settings.png), [17-ai-agent-settings-advanced](02/17-ai-agent-settings-advanced.png) | Rendered chat, model picker, agent interaction and settings; no real inference or browser/tool execution |
| automation.html | [11-automation-controls](02/11-automation-controls.png) | Controls only; native server, CDP and permissions not exercised |
| bookmarks.html | [01-bookmarks-library](06/01-bookmarks-library.png) | Redirect to data.html?tab=bookmarks; no separate interface |
| confirm.html | [11-close-confirmation](06/11-close-confirmation.png) | Official close prompt; no actual window closure or active transfer |
| data.html | [01-bookmarks-library](06/01-bookmarks-library.png), [02-history-library](06/02-history-library.png) | Both tabs rendered with non-personal fixture data; profile persistence not tested |
| design.html | [06-design-themes](05/06-design-themes.png), [07-design-background](05/07-design-background.png), [08-design-layout](05/08-design-layout.png), [09-design-advanced](05/09-design-advanced.png) | Themes, background, layout and generated Design API CSS (partial editor view); native drawing not verified |
| downloads-popup.html | [04-downloads-quick-panel](06/04-downloads-quick-panel.png) | Quick panel with fixture progress |
| downloads.html | [03-downloads-library](06/03-downloads-library.png) | History and progress fixtures, no real file transfer |
| error.html | [14-page-load-error](06/14-page-load-error.png) | Default error UI, no network error generated |
| history.html | [02-history-library](06/02-history-library.png) | Redirect to data.html?tab=history; no separate interface |
| hotkeys.html | [06-keyboard-shortcuts](06/06-keyboard-shortcuts.png) | Keyboard shortcuts page, native system routing not tested |
| import.html | [04-import-review](05/04-import-review.png), [05-import-data](06/05-import-data.png) | Setup review plus import page; no profile access, secrets or real file chooser |
| index.html | [05-new-tab](05/05-new-tab.png), [10-browser-menu](06/10-browser-menu.png) | Browser chrome (tabs, toolbar, omnibox, bookmark bar) in browser preview |
| menu.html | [10-browser-menu](06/10-browser-menu.png) | Menu UI; new/close/private windows not executed in native shell |
| modules.html | [09-modules-overview](02/09-modules-overview.png), [10-modules-settings](02/10-modules-settings.png) | Module controls and sample data; no real module or permissions execution |
| newtab.html | [05-new-tab](05/05-new-tab.png) | English new tab with synthetic bookmarks |
| omnibox-popup.html | [13-omnibox-suggestions](06/13-omnibox-suggestions.png) | Official popup with local fixture suggestions; not native layout/focus or live search |
| password-manager.html | [07-password-manager](06/07-password-manager.png) | Empty/native-only view; no credential storage, reveal or autofill |
| providers.html | [12-ai-providers](02/12-ai-providers.png), [13-ai-provider-model](02/13-ai-provider-model.png) | Provider/model controls only; no key, account or model catalog access |
| session.html | [12-session-restore](06/12-session-restore.png) | Restore prompt; no real profile/session restored |
| settings.html | [01-settings-general](02/01-settings-general.png), [01b-settings-search-and-pages](02/01b-settings-search-and-pages.png), [02-settings-ai-and-modules](02/02-settings-ai-and-modules.png), [03-settings-module-controls](02/03-settings-module-controls.png), [04-settings-ai-notifications](02/04-settings-ai-notifications.png), [05-settings-mcp-servers](02/05-settings-mcp-servers.png), [06-settings-mcp-custom](02/06-settings-mcp-custom.png), [07-settings-browser-and-data](02/07-settings-browser-and-data.png), [08-settings-reset](02/08-settings-reset.png), [15-browser-data-controls](06/15-browser-data-controls.png) | Settings and sample connections; no external service or actual reset |
| shields-popup.html | [09-shields-quick-panel](06/09-shields-quick-panel.png) | Per-site controls with synthetic counters; no network blocking exercised |
| shields.html | [08-shields-settings](06/08-shields-settings.png) | Shields settings fallback (requires ROOTED); no live filtering verified |
| welcome.html | [01-setup-language](05/01-setup-language.png), [02-setup-theme](05/02-setup-theme.png), [03-setup-import-choice](05/03-setup-import-choice.png) | Three first-run steps, no real profile or external import |

## Native checks pending

- Windows/CEF and desktop Linux/X11/Wayland behavior, window focus and product sandbox
- Live sites, remote search, transport, real downloads or file associations
- Native profile persistence, DPAPI, actual imports/exports or startup restore
- CEF browser playback, codecs, streaming, audio devices and voice transcription
- Actual model responses, MCP, notification deliveries, Automation server, CDP and permissions
- Native module host, executable installation, update, rollback or removal
