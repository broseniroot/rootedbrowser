<p align="center">
  <img src="docs/assets/rooted-logo.png" width="112" height="112" alt="ROOTED logo">
</p>

<h1 align="center">ROOTED Browser</h1>
<p align="center"><strong>Your browser. Your rules. Your AI. Your freedom.</strong></p>
<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-9bdcb6" alt="MIT license"></a>
  <img src="https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-2463a3" alt="Windows 10 and 11 x64">
  <img src="https://img.shields.io/badge/CEF-144-585172" alt="CEF 144">
</p>

**Current version [8.9.10.19](app/src/version.h) · [main](https://github.com/broseniroot/rootedbrowser/tree/main)** · [Source code](app/) · [Build on Windows](#building-from-source) · [Try the Linux pilot](#linux-pilot)

[Getting started](#getting-started) · [Tabs and search](#everyday-browsing) · [Privacy and data](#privacy-and-local-data) · [Design](#design-your-workspace) · [Media](#sound-and-video) · [AI](#work-with-an-agent)

[Modules](#local-modules) · [MCP](#mcp-servers) · [Automation](#connect-a-local-client) · [Design API](#preview-a-layout) · [Testing](#development-and-testing) · [Documentation](#documentation) · [License](#license)

ROOTED is a Chromium-based browser for Windows, with an experimental Linux pilot. On Windows, give a research project a wide vertical tab list, keep a compact toolbar for writing, and switch between them with saved design profiles. Change them in the editor, in code, or by asking an AI agent.

[Browse the English screenshot gallery](https://github.com/broseniroot/rootedbrowser/blob/b8f6fad01fa411ec3fb6fc40994ecbc38d746b54/docs/screenshots/en/README.md) for setup, design, modules, MCP and AI. The gallery uses the bundled interface preview with sample data, separate from the native builds.

## Getting started

The steps below are for Windows. For an x86-64 build from this branch, see the [Linux pilot](#linux-pilot).

1. The default branch contains the current source. [Build from source](#building-from-source) on Windows 10 or 11 x64. Contributors with repository access can also use the **installer** artifact from a successful [Windows workflow](.github/workflows/installer.yml) for the intended commit.
2. For an installer, compare `Get-FileHash .\RootedSetup-8.9.10.19.exe -Algorithm SHA256` with the matching `.sha256` file before running it. The installer is unsigned. Windows SmartScreen may warn you.
3. In the Windows installer, choose **English** or **Russian**. For a new installation, **English** is selected by default. If Setup finds an earlier installation, it can reuse the previous installer language. This choice does not change the language saved in your browser profile.
4. The first regular launch with a new profile starts in English. Choose **English** or **Russian**, then select **Continue**. Choose **Dark**, **Light** or **System** and select **Continue**.
5. **Choose data** only opens the import page. To transfer data from a browser profile, review the selected profiles and data types, then confirm with **Start import**. **Skip** opens a new tab without importing anything. You can return to `rooted://import` later.

**Change the language.** Press `Ctrl+L`, enter `rooted://settings` and go to **Settings → General → Interface language**. ROOTED applies the saved language before drawing its pages. Existing profiles without a language choice keep Russian and skip setup. This changes browser controls, not websites. System dialogs, native errors and some less common screens may still appear in another language. The labels below follow the English interface.

**Try the wizard locally.** Run `python app/ui-source/build.py app` from the repository root and open `app/preview.html` in a desktop browser. Append `?page=welcome` to the address in the browser, so it ends in `app/preview.html?page=welcome`. Do not rename the file. The Chromium preview uses sample data and a simulated native bridge. It does not verify Windows startup, module execution or service connections. Reloading the preview restarts the wizard; the installed browser remembers when you’ve finished setup.

Normal browsing requires no AI model, module or MCP server.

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



See the [Design screenshots](https://github.com/broseniroot/rootedbrowser/blob/b8f6fad01fa411ec3fb6fc40994ecbc38d746b54/docs/screenshots/en/README.md) for profiles, presets and layout controls on Windows.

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



The [AI screenshots](https://github.com/broseniroot/rootedbrowser/blob/b8f6fad01fa411ec3fb6fc40994ecbc38d746b54/docs/screenshots/en/README.md) use sample data. No provider was contacted.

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

A module is a local script, not a Chrome extension or a chat skill. It can subscribe to events, update a badge, store its own settings or add a temporary style, depending on its permissions. **Only enable code you trust.** The separate `rooted_module_host.exe` helps isolate crashes. It is not a security sandbox.

**Try a reversible example.**

1. Review the [newtab-night files](app/examples/modules/newtab-night/). Open `rooted://modules` → **Open folder** and copy the entire `newtab-night` directory directly into `%LOCALAPPDATA%\Rooted\modules`. The two files should be `newtab-night\manifest.json` and `newtab-night\main.js`.
2. Choose **Rescan**. This reloads modules and can restart their shared host. **Refresh** only refreshes status. New or changed code, including AI-generated code, starts disabled pending review.
3. Check the ID, version, script and permission list on the card and in the files. This example only needs `design.scoped`. If you trust the code, switch it on and confirm the risk acknowledgment. Never grant extra access just to dismiss a warning.
4. Open a new tab. Its colors should change while the module is active. Disable the module to remove the temporary style without changing the saved theme. **Delete** asks to move the module to the Recycle Bin.

**What the manifest means.** The [example manifest](app/examples/modules/newtab-night/manifest.json) names the entry point and requests one permission:

```json
{
  "id": "newtab-night",
  "name": "Newtab night (scoped only)",
  "version": "1.0.0",
  "minApi": 2,
  "entry": "main.js",
  "description": "Temporary newtab colors. Disable to restore your unchanged theme.",
  "permissions": ["design.scoped"]
}
```

- Required: `id`, `name`, `version`, `entry` and `permissions`. Use a unique ID. Optional: `minApi`, `description` and `settings`. Prefer a folder with explicit permissions to a standalone `.js` file, which receives a generated manifest.
- The host uses **synchronous Windows JScript (ES5/CommonJS)**, not Node.js. Use `rooted.system.list()` for the installed method catalog and `rooted.call(name, params)` to invoke a permitted method. Check its required inputs and status: `limited`, `experimental` and `unavailable` are not promises of full support. Browser memory access requires a separate grant.
- Study [hello-world](app/examples/modules/hello-world/) for navigation events and a badge, [page-title-badge](app/examples/modules/page-title-badge/) for a configurable limit or [settings-counter](app/examples/modules/settings-counter/) for `bool`, `string`, `number`, `select` and `color` controls. Settings appear on the module card and under **AI and modules** when declared. Values apply to the module, not just one page.
- **No change?** Check folder depth, entry filename, minimum API and the card’s error message. Inspect host status and the last 200 lines of `modules.log` on the modules page. Logs can contain URLs. See the [Module API v2 manual](app/docs/MODULE-API.md), [manifest schema](app/docs/rooted-module-manifest.schema.json) and [examples](app/examples/).

### MCP servers

**Model Context Protocol (MCP)** lets a tool-capable chat model use tools advertised by another program. ROOTED is the **MCP client for AI chat**. It includes two service-specific servers, not a general-purpose MCP endpoint for controlling the browser. External browser clients should use [Automation](#connect-a-local-client).

| Preset | How it works | Example use |
| --- | --- | --- |
| GitHub | Remote Streamable HTTP | Review an issue or pull request. |
| Gmail, Mail.ru | Local Node.js package via `npx` | Find a message or prepare a draft. |
| Telegram, Discord | Local packages via `npx` | Work with a Telegram account or a Discord bot, respectively. |
| [Steam](app/mcp/steam-mcp.mjs) | Included Node.js server over standard input/output (`stdio`) | Inspect installed games or downloads. Some tools need the Steam client or a web service. |
| [ZCode](app/mcp/zcode-mcp.mjs) | Included Node.js bridge from MCP to ACP | Delegate a coding task to a separately installed, configured ZCode agent. It can run commands and modify files in the chosen folder. |

These are connection options, not preconnected accounts. A local process can still contact external services. Check the required software, account rights and service policies first.

1. **Choose a server.** Go to `rooted://settings` → **MCP servers**. Select a preset or **Custom server**. For `stdio`, review the command, one argument per line and any environment settings. It runs under your Windows account. For Streamable HTTP, check the endpoint and any required headers. Keep private values in the settings form, not in chat or examples.
2. **Choose a confirmation policy.** Start with **For all calls** (all calls). **For actions that make changes** relies on how the server labels read-only tools. **Don’t ask** skips the MCP prompt. Review any launch consent separately. An AI setup suggestion is not permission to run a server.
3. **Test only when ready.** **Save and test** starts the local process or contacts the endpoint immediately. An `npx` preset may download a package on first use. Check connection status, tool count and names. If no tools appear, check that the server is enabled, Node.js is available where required and the selected model supports tools. Use **Edit** and **Test** after corrections.
4. **Pick the account.** Use **+ Account** for additional accounts. The active one is used by chat. Letting the AI switch accounts is a separate option.
5. **Review calls.** For a first question, try *“Which MCP servers are configured? Report their status only. Do not run any service actions.”* Before allowing an action, check the server, active account, tool and arguments. Granting permission for the current task covers that server and tool, potentially with other arguments. Decline the request if unsure.
6. **Stop access.** Turn the server off or remove its saved configuration. This does not undo a completed action or revoke permissions at the service. Windows DPAPI protects stored secret fields, not data you authorize a tool to send.

### Preview a layout

On a trusted internal page exposing `RootedDesign`, this [Design API](app/docs/ROOTED-DESIGN-API.md) example previews a layout without saving the profile. The native browser controls window geometry.

```js
const before = RootedDesign.get();
RootedDesign.patch({
  layout: { tabsPosition: "left" },
  metrics: { chromeWidth: 286, tabHeight: 42 },
  elements: { "chrome.toolbar": { style: { "background-color": "#191722" } } }
});
```

Run `RootedDesign.apply(before)` in the same context to restore the preview. For custom themes, see the [theme schema](app/docs/rooted-design-theme.schema.json), [CSS recipes](app/docs/examples/design-recipes.css) and [sample themes](app/docs/examples/).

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

The [experimental Linux x86-64 browser](docs/linux-pilot.md) uses the shared ROOTED 8.9.10.19 interface and CEF 144. This branch contains the Linux pilot. The Windows features described above are not all available on Linux.

- Open `rooted://design` for Dark, Light or System, four accents, and top, bottom, left or right tab-and-toolbar placement. Copy or apply the small Linux design JSON there. Full Windows theme files, custom CSS and background editors are not supported.
- Right-click an HTTP(S) link to open it in a new tab or a separate private window. Open an HTTP(S) image in a new tab or explicitly search the selected page text from the same menu. The desktop launcher can open one HTTP(S) link in a new temporary window without changing the default browser.
- `--browse --manual-chat` opens the opt-in OpenAI text panel. Each request requires native confirmation, a model ID and a key entered for that request. Reasoning can be left at the model default or set per request, including `xhigh` and `max` if that model supports them.

Browsing is temporary. `--browse --local-profile` explicitly saves settings, history, bookmarks and supported appearance preferences in separate local files. The [browser guide](docs/linux-browse.md) covers storage and limits. [See the parity matrix and verified checks](docs/linux-parity.md) for what still needs native testing. The Windows module host, MCP, custom AI providers, chat tools, Shields, and the full Design Editor are not part of this Linux pilot.

On an ordinary Linux account with the [listed dependencies](docs/linux-pilot.md), build into a fresh directory:

```sh
work=$(mktemp -d)
bash app/platform/linux/build_linux.sh "$work/rooted"
pilot="$work/rooted/stage/usr/bin/rooted-linux-pilot"
"$pilot" --check-host
# On a compatible desktop:
"$pilot" --browse --locale=en-US
```

The unsigned portable archive in `$work/rooted/dist` includes `./Rooted` and an optional local installer with rollback. The desktop shortcut opens a temporary browser window. To open one explicit link from a shell, use `"$pilot" --browse -- https://example.org/`. Running the CLI with no options still opens the offline New Tab page. `--setup`, `--tabs` and `--browse` are separate modes. Do not enter personal data or disable the Chromium sandbox. A successful build or host check is not a renderer test.

## Development and testing

These commands check the shared source on Linux. For the experimental native browser, use the separate build above. Run these commands from the repository root on Linux with Python 3.12, Node.js 22+, npm, g++, FFmpeg and ffprobe available. Install the libvpx and Opus development packages for the local media tests (`libvpx-dev` and `libopus-dev` on Debian or Ubuntu). Use a Python virtual environment.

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

For details beyond this overview, browse the [built-in help topics](app/docs/browser-help.source.json) and the [generated API catalog](app/api/rooted-api.catalog.json). The [project guide](PROJECT-GUIDE.md) maps the codebase. See [project status](docs/PROJECT-STATUS.md), [branch and rollback policy](docs/BRANCHES.md), [rendering notes](docs/OSR-PLAN.md) and [installer design](docs/INSTALLER-PLAN.md) for implementation details. Most technical notes are in Russian.

## Roadmap

Next priorities include checking native popup behavior across Windows display scales, exercising real provider integrations and reviewing the remaining release requirements. Code signing and automatic updates are future work. See [project status](docs/PROJECT-STATUS.md) for the current limits.

## Contributing

Start a short-lived branch from an up-to-date `main`. Include the relevant tests and regenerated resources. The [contribution guide](CONTRIBUTING.md) covers reviews, reporting issues and protecting profile data.

## License

ROOTED is released under the [MIT License](LICENSE). You may use, modify, distribute and build on it, including commercially, under the terms of that license. Third-party components retain their own terms.

We encourage you to respect user privacy and build tools that benefit people. Fork it, experiment with it and make it your own.
