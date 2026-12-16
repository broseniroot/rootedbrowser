# Phase 6 Windows acceptance

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/archive/app-docs/PHASE6-WINDOWS-ACCEPTANCE.md) for the exact revision, evidence and earlier instructions.

Use a clean Windows x64 test environment with matching MSVC, CEF and a disposable profile. Build the browser and module host from the same commit. Check packaging before exercising any integration.

## Startup and automation

Start ROOTED with default settings. Verify ordinary navigation before enabling Automation. Read the actual loopback endpoint. Exercise authenticated application information, tab listing and event delivery. Check disabled behavior, invalid credentials, token rotation and orderly client shutdown. Use the [Automation reference](../../../app/docs/AUTOMATION-API.md) for the current format.

## Modules and AI

Install an example, review permissions and approve activation. Check settings, scoped storage, event callbacks and cleanup. Exercise an invalid module separately. The browser should remain responsive and explain the module state. Check that an AI-generated module remains disabled until approval. Verify cancellation and the configured limits on delegated work.

## Exit criteria

Close all windows and confirm that the helper exits. Repeat startup with the same test profile and inspect retained settings. Record the build and results, including checks that required a provider or native dialog. An offline pass alone does not establish Windows acceptance.

## Original examples

```text
work\
├─ senoos-phase6\
└─ cef_engine\
   └─ cef_binary_144.0.34+g8fc21c8+chromium-144.0.7559.261_windows64_minimal\
```

```powershell
cd C:\path\to\senoos-phase6
Remove-Item -Recurse -Force build -ErrorAction SilentlyContinue
python .\tools\generate_phase6_artifacts.py
python .\ui-source\build.py .
python .\tests\phase6_static.py
python .\tests\phase6_deep_static.py
python .\tests\phase6_release_audit.py
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release -- /m
```

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCEF_ROOT="C:\absolute\path\to\cef_binary_144..._windows64_minimal"
```

```powershell
git rev-parse HEAD
Get-FileHash .\build\Release\rooted.exe -Algorithm SHA256
Get-FileHash .\build\Release\rooted_module_host.exe -Algorithm SHA256
```

```powershell
$env:ROOTED_PORT = "<actual port>"
$env:ROOTED_TOKEN = "<token from rooted://automation>"
python .\examples\automation\rooted_rpc.py
node .\examples\automation\node-jsonrpc.mjs
```

```powershell
$env:ROOTED_CDP_PORT = "<actual CDP port>"
node .\examples\automation\playwright-cdp.mjs
```

```powershell
$modules = Join-Path $env:LOCALAPPDATA "Rooted\modules"
New-Item -ItemType Directory -Force $modules | Out-Null
Copy-Item -Recurse -Force .\examples\modules\hello-world $modules
Copy-Item -Recurse -Force .\examples\modules\settings-counter $modules
Copy-Item -Recurse -Force .\examples\modules\privacy-headers $modules
```
