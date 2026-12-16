# ROOTED examples

These examples target the Windows build with CEF 144. Run the client commands from `app/examples` in a disposable profile.

## Automation API

Enable the WebSocket API at `rooted://automation`. Use the displayed port and token. Keep the token out of command arguments, shell history, screenshots and Git. Set the environment in a private session. The values below are placeholders.

```powershell
$env:ROOTED_PORT = "19377"
$env:ROOTED_TOKEN = "<token from rooted://automation>"
```

### Node.js 22+

```powershell
node .\automation\node-jsonrpc.mjs
```

The client authenticates in the first message, calls `app.info` and `tabs.list`, subscribes to two events and closes normally after ten seconds.

### Python 3.10+ with the standard library

```powershell
python .\automation\rooted_rpc.py
```

Import `RootedRpc` to reuse the client. It checks the WebSocket handshake and accept value, masking, frame limits, ping/pong and JSON-RPC errors.

### Playwright over CDP

Enable CDP at `rooted://automation`, save and restart ROOTED. Replace the sample port with the active one.

```powershell
$env:ROOTED_CDP_PORT = "9222"
node .\automation\playwright-cdp.mjs
```

The script lists pages and disconnects the client. It avoids `browser.close()` so the desktop browser stays open.

## Modules

Copy one directory from [modules](modules/) to `%LOCALAPPDATA%\Rooted\modules\`. Open `rooted://modules`, rescan, inspect the requested permissions and confirm activation in the native prompt. New or modified AI modules remain disabled and untrusted until the user enables them.

| Directory | Behavior |
| --- | --- |
| `hello-world` | Logs lifecycle events to `modules.log` and shows a notification after main-frame navigation. |
| `settings-counter` | Demonstrates five setting types, DOM snapshots, events, 4 MiB of storage and a character count badge. |
| `page-title-badge` | Reads the current page title. |
| `privacy-headers` | Demonstrates declarative interception. Native Shields take precedence. |
| `newtab-night` | Uses only `design.scoped` to apply a temporary New Tab background. Disable, crash or unload removes the overlay without changing `design.json`. The optional `module.exports.revert()` helper is not an unload hook. |
| `tab-budget` | Displays the current web tab count against a configurable limit. |
| `session-checklist` | Mounts a temporary checklist on New Tab. |

## Offline validation

Run from the `app` directory.

```powershell
python ui-source\api_contract.py --check
python tests\regression_api_contract.py
node tests\regression_api_contract.mjs
node tests\regression_jscript_runtime.mjs
```

See the [Windows acceptance checklist](../../docs/archive/app-docs/PHASE6-WINDOWS-ACCEPTANCE.md) for historical runtime checks.

## Runtime compatibility

Module entry files run in Windows JScript 5.8. Examples intentionally use ES5 syntax: `var`, classic functions, and no trailing commas. The Rooted bootstrap provides its own key enumeration and does not depend on `Object.keys`.
