<p align="center">
  <img src="docs/assets/rooted-logo.png" width="112" height="112" alt="ROOTED logo">
</p>

<h1 align="center">ROOTED Browser</h1>
<p align="center"><strong>Your browser. Your rules. Your AI. Your freedom.</strong></p>
<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MITNC--1.0-9bdcb6" alt="MIT + NO CLAUDE license"></a>
  <img src="https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-2463a3" alt="Windows 10 and 11 x64">
  <img src="https://img.shields.io/badge/CEF-144-585172" alt="CEF 144">
</p>

**Current version [8.9.10.19](app/src/version.h) · [main](https://github.com/broseniroot/rootedbrowser/tree/main)** · [Source code](app/) · [Build on Windows](#building-from-source)

[Getting started](#getting-started) · [Tabs and search](#everyday-browsing) · [Privacy and data](#privacy-and-local-data) · [Design](#design-your-workspace) · [Media](#sound-and-video) · [AI](#work-with-an-agent)

[Modules](#local-modules) · [MCP](#mcp-servers) · [Automation](#connect-a-local-client) · [Design API](#preview-a-layout) · [Testing](#development-and-testing) · [Documentation](#documentation) · [License](#license)

ROOTED is a Chromium-based browser for Windows. Give a research project a wide vertical tab list, keep a compact toolbar for writing, and switch between the two with saved design profiles. You can make these changes in the editor, in code, or by asking an AI agent.

[Browse the English screenshot gallery](docs/screenshots/en/README.md) for the setup, browsing, design, modules, MCP and AI screens. The screenshots use the offline interface preview with sample data, not a native Windows or Linux window.

## Getting started

1. The default branch contains the current source. [Build from source](#building-from-source) on Windows 10 or 11 x64. Contributors with repository access can also use the **installer** artifact from a successful [Windows workflow](.github/workflows/installer.yml) for the intended commit.
2. For an installer, compare `Get-FileHash .\RootedSetup-8.9.10.19.exe -Algorithm SHA256` with the matching `.sha256` file before running it. The installer is unsigned. Windows SmartScreen may warn you.
3. In the Windows installer, choose **English** or **Russian**. For a new installation, **English** is selected by default. If Setup finds an earlier installation, it can reuse the previous installer language. This choice does not change the language saved in your browser profile.
4. The first regular launch with a new profile starts in English. Choose **English** or **Russian**, then select **Continue**. Choose **Dark**, **Light** or **System** and select **Continue**.
5. **Choose data** only opens the import page. To transfer data from a browser profile, review the selected profiles and data types, then confirm with **Start import**. **Skip** opens a new tab without importing anything. You can return to `rooted://import` later.

**Change the language.** Press `Ctrl+L`, enter `rooted://settings` and go to **Settings → General → Interface language**. ROOTED applies the saved language before drawing its pages. Existing profiles without a language choice keep Russian and skip setup. This changes browser controls, not websites. System dialogs, native errors and some less common screens may still appear in another language.

**Try the wizard locally.** Run `python app/ui-source/build.py app` from the repository root and open `app/preview.html` in a desktop browser. Append `?page=welcome` to the address in the browser, so it ends in `app/preview.html?page=welcome`. Do not rename the file. The Chromium preview uses sample data and a simulated native bridge. It does not verify Windows startup, module execution or service connections. Reloading the preview restarts the wizard; the installed browser remembers when you’ve finished setup.

Normal browsing requires no AI model, module or MCP server.

![English selected in the language step of first-run setup](docs/screenshots/en/05/01-setup-language.png)

*First-run preview: choose your language before choosing a theme or reviewing import options.*

## Everyday browsing

### Tabs and shortcuts

| Action | Default shortcut |
| --- | --- |
| Open, close or reopen a tab | `Ctrl+T`, `Ctrl+W`, `Ctrl+Shift+T` |
| Next or previous tab; jump to a tab | `Ctrl+Tab`, `Ctrl+Shift+Tab`; `Ctrl+1` to `Ctrl+8`, `Ctrl+9` for the last |
| New window; private window | `Ctrl+N`; `Ctrl+Shift+N` |
| Find on page, reload, print | `Ctrl+F`, `F5`, `Ctrl+P` |
| Zoom in, out or reset page zoom | `Ctrl++`, `Ctrl+-`, `Ctrl+0`; keypad plus and minus also work |
| Full screen; DevTools | `F11`; `F12` |
| Show or hide the AI panel | `Ctrl+Shift+A` |

Drag tabs to reorder them. Right-click a tab to duplicate it, mute it or close tabs to its right. In Settings → **Downloads and data**, choose what happens when you close the last tab: ask, close the window immediately or keep a new tab. If the session bar appears at startup, choose **Restore** to reopen saved tabs or **Not now** to continue without them.

Open `rooted://hotkeys` to find an action, change a binding or assign another combination to the same action. Press the new keys together. ROOTED reports conflicts; `Esc` cancels capture.

### Address bar and search

- Press `Ctrl+L` and type part of a title or URL. Local results include open tabs, bookmarks and history, with matching for some typos and Russian/English layout mix-ups. Select with the arrow keys and `Enter`. Use `Alt+Enter` to open in a new tab or `Esc` to dismiss suggestions.
- Under **General**, choose DuckDuckGo, Google, Bing or Brave Search for the address bar and new tab. **Search suggestions are on by default.** Eligible text can leave the browser as you type. Brave uses DuckDuckGo for completions, and a fallback provider may be tried. Choose **Search suggestions in the address bar → Local only** to keep suggestions local. Submitting a web search still sends the query.
- Type `?`, a space and a question to get the AI action instead. Selecting it sends the question to the chat with its current model and access mode. Typing alone does not ask the model.

### Bookmarks and downloads

Use `Ctrl+D` to toggle a bookmark and `Ctrl+Shift+B` to show the bookmarks bar. Manage saved pages in `rooted://bookmarks`; find a previous visit in `rooted://history` (`Ctrl+H`). Quick links on the new tab page are separate from bookmarks.

The download popup shows all active transfers, including paused ones, plus up to 24 recent inactive entries. For the full searchable list open `rooted://downloads` (`Ctrl+J`). Pause, resume, cancel or retry where available, open a file or its folder, or copy the path. Removing a history entry does not delete the file. Speed is the total for ROOTED downloads, not the whole computer.

In **Downloads and data**, choose whether to ask where to save and how to handle duplicate names: rename automatically, ask or overwrite. Let transfers finish before closing the last window.

## Privacy and local data

**Shields.** Open the shield on a site to check blocked requests. At `rooted://shields`, set browser defaults or exceptions for one site. Controls cover ads, trackers, telemetry, hiding empty ad space, removing tracking tags from links, limiting referrers and trying HTTPS. If a page breaks, try a site exception first. List rules apply to embedded requests, not addresses entered in the address bar. To supplement the built-in filters, place `ads.txt`, `trackers.txt`, `telemetry.txt` or `custom.txt` in the profile’s `filters` directory and choose **Reload lists**.

**Import.** At `rooted://import`, choose data types first, then select your own detected profiles in Chrome, Edge, Brave or Firefox. The selection applies to **all** checked profiles. Use **Refresh** to rescan, **Start import** to start, then review the counts and skipped items. Stopping midway does not undo items already imported. For bookmarks alone, **Bookmarks HTML file** accepts an exported bookmarks file. Protected cookies and passwords may need separate authorization or be unavailable. Local Storage, IndexedDB and device keys do not transfer; sites may require a fresh sign-in.

**Profile.** The Windows profile is in `%LOCALAPPDATA%\Rooted`. A private window uses a separate browsing context; it does not hide network activity from websites. Manage saved logins at `rooted://passwords`. Windows DPAPI protects saved secrets such as provider keys under your Windows account, not the entire profile. Keep the directory, logs and chat exports private. Under **Reset**, clearing history, deleting bookmarks and resetting appearance are separate actions.

## Design your workspace

Open `rooted://design`. A design profile changes the browser’s look, not the identity or data you browse with.

1. **Keep a way back.** Use **Save as** to name your current layout. Saved edits update the active profile, so make a second copy for experiments. Use **Switch** to go back, or rename and delete profiles in the same bar.
2. **Try a layout.** Put tabs on the left or right for long titles, or at the top or bottom for wider pages. Change sidebar width, tab height, density, button order, icons, fonts, colors, corner radii and panel transparency.
3. **Set backgrounds separately.** The tab area and individual internal pages can use colors, gradients, images, GIFs or video. Remote assets require network requests. Choose a custom error screen or Chromium’s standard page under **General**. `F5` retries the original address.
4. **Share a theme.** Export the theme as JSON. To try [Vertical Arc](app/docs/examples/vertical-arc.rooted-theme.json), [Forest](app/docs/examples/forest.rooted-theme.json) or [OLED Glass](app/docs/examples/oled-glass.rooted-theme.json), choose **Import** in the JSON editor. **Apply JSON** replaces the whole `rooted.design/v1` document. Review custom CSS, embedded images and remote URLs before sharing.

![Design editor with profile controls and theme presets](docs/screenshots/en/05/06-design-themes.png)

*Design preview: profile controls and editable theme presets. See the gallery for background, layout and generated CSS views.*

**Quick adjustments.** Settings → **Appearance** offers dark, light and system themes, an accent color, eight chat styles and UI scaling independent of page zoom. Under **Downloads and data**, let the window and taskbar logo follow the active theme, custom colors, the time of day or download activity.

**Motion.** In **General**, choose a genie, fade, slide or no animation for panels and menus. The system’s reduced-motion preference takes priority. The editor also supports per-element styles, keyframes and window effects. In this revision the address suggestions use a separate native popup; [custom effects for that popup do not apply](docs/feedback/8.9.10.19/NOTES.md).

## Sound and video

- Mute a tab without silencing the others. Under **Appearance → Audio visualizer**, show a spectrum on both sides of the address bar across the browser or only when the active tab plays audio. Choose bars, a wave, dots or a line, adjust frequency order and fading, or use a [theme or module visualizer](docs/AUDIO-VISUALIZER-API.md).
- If a site only offers H.264/AAC, builds with the codec host and compatible Windows decoders can convert it to VP9/Opus. In **General → Video**, choose sites or use automatic mode with exclusions, then restart ROOTED. Hardware decoding can help, but VP9 encoding still uses CPU and adds delay. Playback is not guaranteed. **Widevine DRM and Chrome Web Store extensions are unsupported.**

## Work with an agent

### Choose a model

1. Open `rooted://providers`. Use **Quick setup** or add a compatible cloud or local provider. Match the base URL, request path and API format: OpenAI-compatible Chat Completions, OpenAI Responses or Anthropic-compatible Messages. A custom URL does not enable arbitrary protocols.
2. Add the exact model ID manually or load a list from the provider with **Load /models**. Fetching a catalog or model list may contact a service. Check tool support for browser actions and vision support for images. A catalog entry does not guarantee either.
3. Save, open the AI panel with `Ctrl+Shift+A` and select a model. The provider indicator means enabled, not connected. After repeated failures you can accept a switch to a configured fallback. The new provider may receive the conversation and context; switching does not undo completed actions.

### Choose what the agent can do

| Mode | What to expect |
| --- | --- |
| **Read only** | Tools marked as read-only. This does not mean offline or private. |
| **Ask first** | Review proposed changes that require confirmation. It is not a prompt before every request. |
| **Full access** | Fewer prompts for supported changes. Separate module trust and MCP policies still apply. |

Attach selected text, ask for a summary or translation, compare tabs or supply an image to a vision model. Check which pages, screenshots and tool results you are sharing: they can go to the provider or connected services. Try this in **Ask first** on a copy of your design:

> Move my tabs to the left, give the toolbar a darker background, and save this layout as ‘Focus’.

The [screenshot gallery](docs/screenshots/en/README.md) also shows the AI chat preview with sample data. No provider was contacted.

Review the action and arguments on each confirmation card. Allow once, allow that tool for the task, or decline. Task-wide permission can cover different arguments later. If the preview is truncated and you cannot tell what will happen, decline.

### Chats and ongoing tasks

- **Skills and subagents.** Save reusable instructions as skills. Optional subagents can work on up to five independent tasks concurrently. They start disabled, with a default of 150 steps per subagent, adjustable from 1 to 500.
- **History and cost.** Search and rename chats, start a temporary chat or export Markdown. Inspect exports for private tool results. Disabling memory does not delete existing memories. Automatic summaries can make extra model requests. Usage estimates for a chat, today or the session are separate from remaining context and are not a bill.
- **Voice.** With local transcription support, download a speech model in **AI and modules**, select a language or auto-detect, and enable review before sending. Audio is transcribed locally; sending the text still uses the chat provider.
- **Background tasks.** Ask for a one-time or recurring check. Review the schedule, tool and action before approving it. Use **Background tasks** in chat to see the last result or error, pause, run now or remove a task. These tasks require ROOTED to stay open.
- **Notifications.** Configure Windows alerts or opt into Telegram or Discord delivery separately under **AI and modules**. Status, response excerpts and chat titles have different privacy implications. Private Telegram replies and commands are optional while ROOTED runs. These controls are separate from MCP.

## Extend ROOTED

| What you want | Use | Who initiates the action? |
| --- | --- | --- |
| Reuse a look | [Design API](#preview-a-layout) | A trusted internal page previews or saves a theme. |
| Add behavior to ROOTED | [Local module](#local-modules) | JavaScript in a separate Windows host responds to browser events. |
| Give chat tools from another app | [MCP](#mcp-servers) | ROOTED acts as the client of a tool server. |
| Control ROOTED from another program | [Automation API](#connect-a-local-client) | A local client calls ROOTED’s WebSocket server. |

### Local modules

![Modules page showing two sample modules and their controls](docs/screenshots/en/02/09-modules-overview.png)

*Modules preview: sample module cards, permissions and status. No module code ran; the status is simulated.*

A module adds behavior on Windows: it can react to events, keep its own settings and storage, update a badge, or mount a small panel on a supported internal page. It is not a Chrome extension, a chat skill, or an MCP server. The separate `rooted_module_host.exe` runs synchronous **Windows JScript (ES5/CommonJS)**, not Node.js. The process boundary helps isolate crashes; it is **not** a security sandbox for untrusted scripts.

**Install and review.** In `rooted://modules`, choose **Open folder** and put a module folder with `manifest.json` and its entry file directly inside. Choose **Rescan**, review the code and permissions, then enable it and confirm the warning. **Refresh** only reloads the displayed state. New or changed modules, including AI-generated ones, start disabled pending your approval. The manifest requires `id`, `name`, `version`, `entry` and `permissions`; `minApi`, `description` and `settings` are optional. Declared settings can be booleans, strings, numbers, selections or colors. Values belong to the module, not to individual pages.

**Two Windows examples to try in a test profile:**

| Example | What to try | Permissions |
| --- | --- | --- |
| [Session Checklist](app/examples/modules/session-checklist/) | Open New Tab and check an item with the mouse or keyboard. The checklist resets when the page or widget reloads. Disable it to remove the checklist without changing the theme. | `ui`: `ui.mount` adds static HTML and CSS. No script runs in the widget. |
| [Web Tab Budget](app/examples/modules/tab-budget/) | Set **Web tab budget** to 2 on the module card and open 3 HTTP(S) tabs. Return to **Modules** and choose **Refresh** to see **Badge: 3 / 2 (over)**. Close a web tab and refresh again to see **2 / 2**. | `tabs` and `events` get the count and track changes; `settings` reads the limit; `ui` updates the badge. |

Web Tab Budget ignores internal pages and uses the size of the returned tab list, not individual titles or URLs. Its limit takes effect on the next tab change. Neither example makes network requests. The budget does not close tabs, and the checklist does not store its state.

For a style-only alternative, [newtab-night](app/examples/modules/newtab-night/) uses only `design.scoped` to recolor New Tab until disabled. [Settings Counter](app/examples/modules/settings-counter/) demonstrates five control types, a badge and module storage; unlike the examples above, it reads page text.

Use `rooted.system.list()` to inspect the installed contract and `rooted.call(name, params)` for a permitted method. The [Module API v2 guide](app/docs/MODULE-API.md), [manifest schema](app/docs/rooted-module-manifest.schema.json) and [API catalog](app/rooted-api.catalog.json) list the accepted arguments and required permissions. Treat `limited`, `experimental` and `unavailable` as distinct from fully available features. The module cards in the preview are sample data; they do not start a host or run a module.

### MCP servers

![MCP settings with an inactive sample server and connection presets](docs/screenshots/en/02/05-settings-mcp-servers.png)

*MCP preview: a disabled sample server and connection presets. No server was contacted and no account connected.*

**Model Context Protocol (MCP)** gives a tool-capable model in ROOTED’s AI chat access to tools advertised by a configured server. ROOTED is the **client**, not a general-purpose MCP server for browser control. [Automation API](#connect-a-local-client) serves external clients via local WebSocket/JSON-RPC; CDP is a separate opt-in browser protocol. Local modules have their own permissions and do not become MCP tools simply by being installed.

In `rooted://settings` → **MCP servers**, choose a preset or **Custom server**:

| Connection | What it connects to |
| --- | --- |
| Local command (`stdio`) | A program under your Windows account. Review the executable, arguments and environment. Node.js is needed for Node-based presets; a first `npx` run may download a package. |
| Streamable HTTP | A remote HTTPS server or a local loopback endpoint. Review the destination, headers and what the server can access. |

The presets cover GitHub (remote HTTP), Gmail, Mail.ru, Telegram and Discord (local packages), plus included Node.js bridges for [Steam](app/mcp/steam-mcp.mjs) and [ZCode](app/mcp/zcode-mcp.mjs). A preset is not a connected account. Some services require their own sign-in or local software. Even a local MCP process can use the network.

Review launch consent before using **Save and test**: this starts the process or contacts the endpoint and attempts tool discovery. For a new server, start with **For all calls**. **For actions that make changes** depends on the server’s read-only hint; it is not an independent audit. **Don’t ask** skips the MCP confirmation. Check the active account and tool arguments before approving a call. Allowing a tool for the task can cover different arguments later, and disabling a server does not undo actions already completed. On Windows, saved secret fields are protected by DPAPI; that does not prevent an authorized call from sharing data with the model provider or service.

**Example: a read-only catalog tool (illustrative metadata only).** An independently implemented tool could expose a fixed sample collection with this declaration. The JSON is not a ROOTED configuration file and does not start or connect to anything.

```json
{
  "name": "list_topics",
  "description": "List topic names from a fixed sample reading catalog.",
  "inputSchema": {"type": "object", "properties": {}, "additionalProperties": false},
  "annotations": {"readOnlyHint": true}
}
```

In a real test environment with that trusted tool already configured, the narrowly scoped task would be “List the sample topics; do not change the catalog.” The preview shows the settings and an inert sample configuration. It does not discover, start or call a real MCP server. See the [native MCP client](app/src/mcp.cc) and [settings implementation](app/ui-source/mcp-settings.js) for the actual protocol and controls.

### Preview a layout

**Design API** changes what ROOTED looks like, not what its controls do. In `rooted://design`, adjust palette, typography, spacing, corners, tab placement, toolbar order and backgrounds. Set different styles for internal pages and stable elements, or keep named design profiles for different workflows. For example, put tabs on the left for long titles, keep a plain background on Settings and choose a different accent for New Tab.

Themes are `rooted.design/v1` JSON. Import and export in the editor; keep a copy before applying a whole document. Review any custom CSS and explicitly configured remote media or fonts. For an offline theme, use colors, gradients or embedded local assets. The theme format cannot run JavaScript, replace click handlers or restyle arbitrary websites.

**Two offline themes for the Windows Design editor:**

| Theme | What it changes |
| --- | --- |
| [Glacier Grid](app/docs/examples/glacier-grid.rooted-theme.json) | A cool blue palette, a layered CSS grid behind New Tab, and an underline on the active tab. |
| [After Hours](app/docs/examples/after-hours.rooted-theme.json) | Violet gradients with rounded search and shortcut controls. |

In `rooted://design`, use **Save as** to make a copy of your current layout first. Open **Developer tools → Theme document · JSON → Import** and select a theme file. The editor saves the import to the active design profile. Open New Tab to see the result; switch back to the previous profile to restore your layout. Both themes use local colors and gradients, with no remote assets.

**Example: try a warmer accent without saving.** On a trusted internal document exposing `RootedDesign`, get an independent draft and use `preview()`. This changes the current document’s visual preview, not the native profile or window geometry.

```js
const before = RootedDesign.get();
const draft = RootedDesign.get();
draft.tokens.accent = "#ffb78d";
draft.shape.radius = 14;
RootedDesign.preview(draft);
// Later, to restore the original: RootedDesign.preview(before);
```

For a lasting change, use the native editor or `RootedDesign.save(draft)` in a trusted native context. `RootedDesign.import(text)` validates a theme without saving it, and `RootedDesign.export()` returns JSON for the current design. `RootedDesign.elements()` and `RootedDesign.scopes()` list the named targets. Start from the [Forest theme](app/docs/examples/forest.rooted-theme.json), then consult the [Design API guide](app/docs/ROOTED-DESIGN-API.md), [theme schema](app/docs/rooted-design-theme.schema.json) and [CSS recipes](app/docs/examples/design-recipes.css). A browser preview illustrates the UI; it does not demonstrate native window placement, persistent profiles or availability in the [Linux pilot](docs/linux-pilot.md).

### Connect a local client

Automation is off by default. For a local test with a blank tab, open `rooted://automation`, enable the WebSocket API, and check the actual endpoint shown. ROOTED listens on `127.0.0.1` and may choose another free port. In **Live console**, choose **Connect**, enter method `app.info` with parameters `{}` and choose **Call**. The equivalent JSON-RPC 2.0 request after authentication is:

```json
{"jsonrpc":"2.0","id":1,"method":"app.info","params":{}}
```

The [Node.js 22+ example](app/examples/automation/node-jsonrpc.mjs) uses `ROOTED_PORT` and `ROOTED_TOKEN`, reads app and tab information and subscribes to `tabs.changed` and `nav.completed` for ten seconds. With a local test instance configured, run `node app/examples/automation/node-jsonrpc.mjs`. Keep the token out of code, logs and chat. Use a test profile: responses can include private page details. Also available: a [Python client](app/examples/automation/rooted_rpc.py) and the [Automation guide](app/docs/AUTOMATION-API.md). For current v2 methods, parameters and events, query `app.apiSchema` with `{}`; the guide also contains older v1 examples. Extended external rights are a separate opt-in.

**CDP is separate.** The [Playwright example](app/examples/automation/playwright-cdp.mjs) uses the Chrome DevTools Protocol, not the Automation token. Local applications can control pages while CDP is enabled. Leave it off outside trusted debugging sessions. Restart ROOTED after changing ports or CDP settings.

## Building from source

The native shell uses **C++17**, MSVC and **CEF 144.0.34** with Chromium **144.0.7559.261**. Internal `rooted://` pages use HTML, CSS and JavaScript.

Start from the default branch.

```powershell
git clone https://github.com/broseniroot/rootedbrowser.git
cd rootedbrowser
```

Install Visual Studio 2022 with **Desktop development with C++**, CMake 3.21+, PowerShell 7 and Python 3.12. From a Windows x64 checkout, fetch the matching minimal CEF SDK with the repository script, or extract it under `cef_engine/` using the directory name in [CMakeLists.txt](app/CMakeLists.txt).

```powershell
pwsh .\tools\ci\installer-ci.ps1 -Step cef
python app/ui-source/build.py app
cmake -S app -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
.\build\Release\rooted.exe
```

Close any running copy before rebuilding. Optional components include the codec host (libvpx and Opus via vcpkg) and local voice transcription (whisper.cpp). See the [Windows build steps](tools/ci/installer-ci.ps1) for the installer configuration.

### Linux pilot

The [Linux x86_64 pilot](docs/linux-pilot.md) is a build experiment, **not a browser release**. Build with `-DROOTED_LINUX_PILOT=ON`. The default view is an offline New Tab page in CEF. Use `--locale=en-US` (default) or `--locale=ru-RU` to set the starting language.

After following the linked guide, run `"$prefix/bin/rooted-linux-pilot" --setup` in the same shell. In the two-step wizard, choose a language and a theme, then select **Open a new tab**. Both choices last only until the process exits. There’s no import or external navigation. The pilot never reads or changes your browser profile.

To try local tabs, run `"$prefix/bin/rooted-linux-pilot" --tabs` instead of `--setup`. This mode starts with two offline tabs and supports up to 12 at a time. Use **+** to add a tab or **×** to close one. Closing the last tab creates a blank replacement. [Tab strip tests ran without a CEF window](docs/linux-pilot.md#local-tabs).

Earlier local packaging tests based on `8e513a6` produced DEB, RPM, Arch and AppImage packages. The Arch package was built on Debian without checking dependencies on Arch. The unpacked AppImage was checked with `AppRun --version`, not launched through FUSE. Flatpak reached `build-finish` only; there is no bundle. That packaging run did not verify installation or window display under X11 or Wayland.

**Separate Linux parity check.** The desktop smoke test passed in English and Russian on Debian 13 x86-64 under X11/Xvfb, offline, as a non-root user and with the standard sandbox enabled. The team ran it from the extracted [Linux parity](https://github.com/broseniroot/rootedbrowser/commit/f493660895bc7f7c259cd1fbf9a13ee7f92521f0) RPM payload (SHA-256 `729bbf751b8e392fcad72f253d02820c5f7c4dfbf1decb9b741f07c131d262e2`), not the earlier pilot above. This does not verify RPM installation on Fedora, Wayland, live sites, external services or the full native interface.

## Development and testing

Linux is a test environment here, not a supported desktop build. Run these commands from the repository root on Linux with Python 3.12, Node.js 22+, npm, g++, FFmpeg and ffprobe available. Install the libvpx and Opus development packages for the local media tests (`libvpx-dev` and `libopus-dev` on Debian or Ubuntu). Use a Python virtual environment.

```bash
python -m pip install beautifulsoup4 pillow
npm ci --prefix app/tests
(cd app/tests && npx playwright install --with-deps chromium)
python app/ui-source/build.py app
git diff --exit-code -- app
python app/tests/run_revision_checks.py --group syntax
python app/tests/run_revision_checks.py --group offline
python app/tests/run_revision_checks.py --group browser
```

Reports go to `app/verification/`. The live Twitch check is opt-in and runs separately from the local media tests. The browser suite uses Chromium with simulated native services. Windows CI separately builds the browser and tests installation and removal. Check the [current CI results](https://github.com/broseniroot/rootedbrowser/actions) and [known failures](app/tests/known_failures.txt) for the revision you use. Native input, scaling and animation quality also need [interactive checks](docs/feedback/8.9.10.19/NOTES.md).

## Project structure

| Path | Purpose |
| --- | --- |
| [app/src](app/src/) | Native window management, CEF integration and browser services |
| [app/ui-source](app/ui-source/) → [app/ui](app/ui/) | Editable shell and generated resources |
| [app/api](app/api/), [app/docs](app/docs/), [app/examples](app/examples/) | API contracts, manuals, themes and clients |
| [app/tests](app/tests/) | Regression tests and local test runner |
| [installer](installer/), [tools](tools/) | Inno Setup, packaging and CI scripts |
| [docs](docs/), [archive](docs/archive/) | Engineering notes and historical decisions |

## Documentation

| Task | Guide |
| --- | --- |
| Connect an external client | [Automation API](app/docs/AUTOMATION-API.md) |
| Write a module | [Module API](app/docs/MODULE-API.md) and [examples](app/examples/README.md) |
| Build a theme | [Design API](app/docs/ROOTED-DESIGN-API.md) and [panel effects](docs/CUSTOM-EFFECTS-PLAN.md) |
| Add a visualizer style | [Audio visualizer](docs/AUDIO-VISUALIZER-API.md) |
| Compare performance | [Frame timing](tools/perf/FRAMES.md) and [memory measurements](tools/perf/MEMORY.md) |

For details beyond this overview, browse the [built-in help topics](app/docs/browser-help.source.json) and the [generated API catalog](app/api/rooted-api.catalog.json). The [project guide](PROJECT-GUIDE.md) maps the codebase. See [project status](docs/PROJECT-STATUS.md), [branch and rollback policy](docs/BRANCHES.md), [rendering notes](docs/OSR-PLAN.md) and [installer design](docs/INSTALLER-PLAN.md) for implementation details. The [archive index](docs/archive/README.md) links the English summaries to the complete historical records.

## Roadmap

Next priorities include checking native popup behavior across Windows display scales, exercising real provider integrations and reviewing the remaining release requirements. Code signing and automatic updates are future work. See [project status](docs/PROJECT-STATUS.md) for the current limits.

## Contributing

Start a short-lived branch from an up-to-date `main`. Include the relevant tests and regenerated resources. The [contribution guide](CONTRIBUTING.md) covers reviews, reporting issues and protecting profile data.

## License

ROOTED is released under the [MIT + NO CLAUDE License (MITNC-1.0)](LICENSE). It permits commercial use, modification and redistribution subject to its notice requirements and the Anthropic exclusion in Section 2. Third-party components retain their own terms.

We encourage you to respect user privacy and build tools that benefit people. Fork it, experiment with it and make it your own.
