<p align="center">
  <img src="app/ui-source/assets/logo-round.png" width="96" height="96" alt="ROOTED logo">
</p>

<h1 align="center">ROOTED Browser</h1>
<p align="center"><strong>Your browser. Your rules. Your AI.</strong></p>
<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-9bdcb6" alt="MIT license"></a>
  <img src="https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-2463a3" alt="Windows 10 and 11 x64">
  <img src="https://img.shields.io/badge/CEF-144-585172" alt="CEF 144">
</p>

**Current version [8.9.10.19](app/src/version.h) · [main](https://github.com/broseniroot/rootedbrowser/tree/main)** · [Source code](app/) · [Build on Windows](#building-from-source)

[Getting started](#getting-started) · [Design](#design-your-workspace) · [AI](#work-with-an-agent) · [APIs](#extend-rooted) · [Testing](#development-and-testing) · [Documentation](#documentation) · [License](#license)

ROOTED is a Chromium-based browser for Windows. Give a research project a wide vertical tab list, keep a compact toolbar for writing, and switch between the two with saved design profiles. You can make these changes in the editor, in code, or by asking an AI agent.

![New Tab with the Vertical Arc theme, tabs and bookmarks on the left](docs/images/tabs.png)

*UI preview · [Vertical Arc](app/docs/examples/vertical-arc.rooted-theme.json) with sample tabs and bookmarks. The interface is in Russian. All images on this page use the local preview with simulated browser data.*

## Getting started

1. The default branch contains the current source. [Build from source](#building-from-source) on Windows 10 or 11 x64. Contributors with repository access can also use the **installer** artifact from a successful [Windows workflow](.github/workflows/installer.yml) for the intended commit.
2. For an installer, compare `Get-FileHash .\RootedSetup-8.9.10.19.exe -Algorithm SHA256` with the matching `.sha256` file before running it. The installer is unsigned. Windows SmartScreen may warn you.
3. Open `rooted://design` in the address bar. Save your current design as a profile before trying a preset. AI setup is optional.

To explore the interface without a Windows build, run `python app/ui-source/build.py app` from the repository root and open `app/preview.html` in a desktop browser. The preview runs with sample data and a simulated native bridge.

## Design your workspace

| Goal | Try this in `rooted://design` |
| --- | --- |
| Read long page titles | Move tabs to the left or right, then adjust the sidebar width. Top and bottom layouts keep more space for page content. |
| Keep common actions nearby | Reorder navigation, address bar, Shields, Downloads and AI. Change icon size, tab height and density. |
| Make a distinct workspace | Choose a palette, fonts, corner radii, backgrounds and animations. Fine-tune individual elements with CSS. |
| Reuse a design | Save a named profile, switch profiles or export a theme as JSON. Import a [sample theme](app/docs/examples/) to see how it works. |

![Design editor with saved profiles, theme controls and color presets](docs/images/design.png)

*UI preview · The Design page, including the profile controls and preset library.*

## Work with an agent

Open `rooted://providers`, configure a provider and select a model in the AI panel. Choose a model with tool support to change the browser. Attach a selection for a focused question, summarize the active page or compare information across tabs.

**Read only** is for inspection. **Ask first** lets the agent propose changes and requests confirmation. **Full access** allows supported changes without the usual confirmation step. Try this in **Ask first** and review the design change and profile save.

> Move my tabs to the left, give the toolbar a darker background, and save this layout as ‘Focus’.

![AI panel beside a new tab with an unsent design request in Ask first mode](docs/images/assistant.png)

*UI preview · An unsent request in Ask first mode. No provider was contacted.*

Skills package reusable instructions. Optional subagents can split independent work across up to five concurrent tasks. They start disabled, with a default limit of 150 steps per task, adjustable from 1 to 500. Connect selected MCP servers in Settings to make additional tools available. Page content, selections and tool results may go to the configured provider or connected services. Review their data policies and grant only the access you need.

## Extend ROOTED

| Interface | Where it runs | Example |
| --- | --- | --- |
| [Design API](app/docs/ROOTED-DESIGN-API.md) | Trusted ROOTED internal pages | Preview a layout, validate theme JSON and save a profile. |
| [Module API](app/docs/MODULE-API.md) | Permissioned JavaScript modules | [Show a badge](app/examples/modules/hello-world/) or [apply a temporary new-tab style](app/examples/modules/newtab-night/). |
| [Automation API](app/docs/AUTOMATION-API.md) | External programs over an authenticated local WebSocket | Inspect open tabs or subscribe to navigation events with [Node.js or Python](app/examples/automation/). |

### Preview a layout

Run this in a trusted internal page that exposes `RootedDesign`. The preview changes that page without saving the profile. The native browser controls the window geometry.

```js
const before = RootedDesign.get();
await RootedDesign.patch({
  layout: { tabsPosition: "left" },
  metrics: { chromeWidth: 286, tabHeight: 42 },
  elements: { "chrome.toolbar": { style: { "background-color": "#191722" } } }
});
// Restore the original preview when finished with RootedDesign.apply(before).
```

### Connect a local client

Enable the WebSocket API in `rooted://automation`. Supply the displayed port and token to your client through `ROOTED_PORT` and `ROOTED_TOKEN`. Keep the token out of code and logs. The [Node.js example](app/examples/automation/node-jsonrpc.mjs) handles authentication and sends JSON-RPC requests such as this one.

```json
{"jsonrpc":"2.0","id":1,"method":"tabs.list","params":{}}
```

Run `node app/examples/automation/node-jsonrpc.mjs` with Node.js 22+ and a running instance of ROOTED. See the [client and module examples](app/examples/) for setup and permissions.

### Everyday browsing

Shields filters ads and trackers. The browser includes a password manager, data import, downloads, bookmarks, history, customizable hotkeys and session restore. The tab audio visualizer shows which pages are playing sound. Media compatibility depends on the build and Windows decoders. Chrome Web Store extensions and Widevine playback are unsupported.

## Building from source

The native shell uses **C++17**, MSVC and **CEF 144.0.34** with Chromium **144.0.7559.261**. Internal `rooted://` pages use HTML, CSS and JavaScript.

Start from the default branch.

```powershell
git clone https://github.com/broseniroot/rootedbrowser.git
cd rootedbrowser
```

Install Visual Studio 2022 with **Desktop development with C++**, CMake 3.21+ and Python 3.12. From a Windows x64 checkout, fetch the matching minimal CEF SDK with the repository script, or extract it under `cef_engine/` using the directory name in [CMakeLists.txt](app/CMakeLists.txt).

```powershell
.\tools\ci\installer-ci.ps1 -Step cef
python app/ui-source/build.py app
cmake -S app -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
.\build\Release\rooted.exe
```

Close any running copy before rebuilding. Optional components include the codec host (libvpx and Opus via vcpkg) and local voice transcription (whisper.cpp). See the [Windows build steps](tools/ci/installer-ci.ps1) for the installer configuration.

## Development and testing

Run these commands from the root in Linux with Python 3.12, Node.js 22+, npm, g++, FFmpeg and ffprobe available. Install the libvpx and Opus development packages for the local media tests (`libvpx-dev` and `libopus-dev` on Debian or Ubuntu). Use a Python virtual environment.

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

The [project guide](PROJECT-GUIDE.md) maps the codebase. See [project status](docs/PROJECT-STATUS.md), [branch and rollback policy](docs/BRANCHES.md), [rendering notes](docs/OSR-PLAN.md) and [installer design](docs/INSTALLER-PLAN.md) for implementation details. Most technical notes are in Russian.

## Roadmap

Next priorities include checking native popup behavior across Windows display scales, exercising real provider integrations and reviewing the remaining release requirements. Code signing and automatic updates are future work. See [project status](docs/PROJECT-STATUS.md) for the current limits.

## Contributing

Start a short-lived branch from an up-to-date `main`. Include the relevant tests and regenerated resources. The [contribution guide](CONTRIBUTING.md) covers reviews, reporting issues and protecting profile data.

## License

ROOTED is released under the [MIT License](LICENSE). You may use, modify, distribute and build on it, including commercially, under the terms of that license. Third-party components retain their own terms.

We encourage you to respect user privacy and build tools that benefit people. Fork it, experiment with it and make it your own.
