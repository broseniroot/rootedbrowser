# ROOTED Module API v2

Generated from `api/rooted-api.source.json` and checked against native dispatch. API revision: `api-99aa049d87bd4001f2ea`.

## Inspect the current contract

Use `rooted.system.list()` or `rooted.call("system.list", {})` for methods, permissions, required parameters and availability. AI tools use `apiSchema` with `surface: "module"`. External clients use `app.apiSchema`. The legacy `vars` field remains available. A listed method still requires the appropriate grants. Check its status before calling it. Unavailable methods are placeholders, limited methods are partial implementations and experimental methods have additional restrictions.

From `app`, run `python ui-source/api_contract.py --check` to validate the contract without writing files. After updating native handlers and the source contract, regenerate with `python ui-source/api_contract.py --write` and run `python ui-source/build.py .`. Edit browser help in `docs/browser-help.source.json`. The build checks both directions of dispatch coverage, permissions and help topics.

## Manifest, trust and SDK

Required fields are `id`, `name`, `version`, `entry` and `permissions`. Optional fields include `minApi`, `description` and `settings`. The manifest does not accept hooks or mounts. New and modified modules require user confirmation. Windows JScript runs ES5 CommonJS synchronously in a separate host. This isolates process crashes but provides no security boundary between modules. RPC calls via `rooted.call(name, params)` return a JSON object or throw. Use `rooted.memory` for local memory operations.

## Settings descriptor (`manifest.settings`)

A module can declare up to 64 controls. Unknown fields cause installation to fail.

| Field | Required | Rules |
|---|---|---|
| `key` | Yes | Unique within the module, matching `[A-Za-z0-9][A-Za-z0-9._-]{0,79}` |
| `type` | Yes | One of `bool`, `string`, `number`, `select`, `color` |
| `label` | Yes | Nonempty, up to 160 bytes |
| `description` | No | Up to 1000 bytes |
| `options` | Only for `select` | 1..64 unique nonempty strings of up to 160 bytes each. Other types reject this field. |
| `default` | No | Must match the type and options |

Defaults are false, zero, the first option, `#5e9fe8` or an empty string for boolean, number, select, color and string controls respectively. The same rules apply to defaults and `settings.set`. Strings and colors allow up to 2048 bytes. Colors must match `#RRGGBB` or `#RRGGBBAA`. Numbers can include fractions. A selection must be one of the declared options.

Settings apply to the entire module. A change emits `modules.changed` with `reason=settings`. Read the new value immediately with `settings.get`. Existing mounts receive the updated `api.settings` on the next application.

```json
"settings": [
  {"key": "text", "type": "string", "label": "Badge text", "default": "Sample item"},
  {"key": "accent", "type": "color", "label": "Accent", "default": "#5e9fe8"},
  {"key": "corner", "type": "select", "label": "Corner", "options": ["top", "bottom"]}
]
```

Validation errors include `unknown settings field: <name>`, `invalid or duplicate settings key/type`, `settings label is required and limited to 160 bytes`, `settings description must be a string up to 1000 bytes`, `select setting requires 1..64 options`, `select options must be unique non-empty strings up to 160 bytes`, `settings options are only valid for select controls`, `setting default does not match its type/options`.

## Permissions

<!-- generated:permissions -->
| Permission | Purpose |
|---|---|
| `tabs` | Tabs |
| `nav` | Navigation |
| `dom` | DOM access |
| `page.read` | Page reading |
| `net.read` | Network observation |
| `net.write` | Request interception |
| `cookies` | Cookies |
| `events` | Event subscription |
| `storage` | Own storage |
| `settings` | Own settings |
| `ui` | Badges, notifications and mounts |
| `devtools` | DevTools bridge |
| `logs` | Logs |
| `crash` | Crash records |
| `ai` | AI read/draft API |
| `internal` | Reserved internal-page capability (no independent API) |
| `memory` | Experimental host process memory; separate grant |
| `ai.control` | AI control requests |
| `ai.raw` | Raw provider API (currently unavailable) |
| `design.scoped` | Ephemeral scoped design overlays only |
| `chrome` | Native chrome/window API |
| `media` | HTML audio/video elements |
| `hooks` | Declarative hooks |
| `hooks.modify` | Request modification hooks (with hooks) |
| `hotkeys.write` | Hotkeys |
| `downloads` | Downloads |
| `page.observe` | Page activity observation: clicks, input, forms, resources, element changes |
| `shields.override` | Override Shields (blocker) decisions |
| `popups` | Popup interception and routing |
| `notify.remote` | Notifications to Telegram/Discord |
<!-- /generated:permissions -->

Base methods require no additional permission. Neither `base` nor `design` is a valid manifest permission.

## Scoped design

Use `design.scopedApply`, `design.scopedList` and `design.scopedRevert` with `design.scoped`. Supply the exact `scope`. Use string values in the `css` property map and CSS variables in `vars`. Target a `selector` or `elementId` inside the scope, or omit both to target its root. Global themes, profiles and network CSS are excluded.

The Override Registry keeps overlays separate from design.json and the theme cache. Module overlays take priority over user settings and defaults. The most recent overlay wins. Native cleanup removes overlays on unload, crash, disable or host restart without a JavaScript callback. A module can revert only its own overlays. See `examples/modules/newtab-night/manifest.json` and `main.js`. Modules cannot access the full internal RootedDesign v1 API.

## Methods in this build

| Method | Permissions (all required) | Required params | Transport | Status |
|---|---|---|---|---|
| `ai.chat` | `ai` | `text` | rpc | available |
| `ai.chat.send` | `ai.control` | `text` | rpc | available |
| `ai.effort.list` | `ai` | — | rpc | available |
| `ai.effort.set` | `ai.control` | `level` | rpc | limited |
| `ai.mode.get` | `ai` | — | rpc | limited |
| `ai.mode.set` | `ai.control` | `mode` | rpc | limited |
| `ai.model.list` | `ai` | — | rpc | available |
| `ai.model.set` | `ai.control` | `modelId` | rpc | limited |
| `ai.raw.complete` | `ai.raw` | `messages` | rpc | unavailable |
| `ai.skills.list` | `ai` | — | rpc | available |
| `ai.skills.run` | `ai.control` | `id` | rpc | unavailable |
| `ai.status` | `ai` | — | rpc | available |
| `ai.subagent.spawn` | `ai.control` | `task` | rpc | unavailable |
| `app.apiSchema` | — | — | rpc | available |
| `app.info` | — | — | rpc | available |
| `browser.chrome.getConfig` | `chrome` | — | rpc | available |
| `browser.chrome.setConfig` | `chrome` | — | rpc | limited |
| `browser.window.getState` | `chrome` | — | rpc | available |
| `browser.window.getTitle` | `chrome` | — | rpc | available |
| `browser.window.minimize` | `chrome` | — | rpc | available |
| `browser.window.restore` | `chrome` | — | rpc | available |
| `browser.window.setTitle` | `chrome` | `title` | rpc | available |
| `cookies.delete` | `cookies` | `tabId`, `name` | rpc | available |
| `cookies.list` | `cookies` | `tabId` | rpc | available |
| `cookies.set` | `cookies` | `tabId`, `name`, `value` | rpc | available |
| `crash.list` | `crash` | — | rpc | available |
| `design.elements` | — | — | rpc | available |
| `design.scopedApply` | `design.scoped` | `scope` | rpc | available |
| `design.scopedList` | `design.scoped` | — | rpc | available |
| `design.scopedRevert` | `design.scoped` | — | rpc | available |
| `design.scopes` | — | — | rpc | available |
| `design.validate` | — | — | rpc | available |
| `devtools.attach` | `devtools` | `tabId` | rpc | available |
| `devtools.send` | `devtools` | `method` | rpc | available |
| `dom.click` | `dom` | `tabId`, `id` | rpc | available |
| `dom.fill` | `dom` | `tabId`, `id`, `value` | rpc | available |
| `dom.findText` | `dom` | `tabId`, `text` | rpc | available |
| `dom.inspect` | `dom` | `tabId`, `id` | rpc | available |
| `dom.query` | `dom` | `tabId`, `selector` | rpc | available |
| `dom.scroll` | `dom` | `tabId`, `y` | rpc | available |
| `dom.select` | `dom` | `tabId`, `id`, `value` | rpc | available |
| `dom.snapshot` | `dom` | `tabId` | rpc | available |
| `dom.waitFor` | `dom` | `tabId` | rpc | available |
| `downloads.cancel` | `downloads` | `id` | rpc | available |
| `downloads.list` | `downloads` | — | rpc | available |
| `downloads.open` | `downloads` | `id` | rpc | available |
| `downloads.remove` | `downloads` | `id` | rpc | available |
| `events.subscribe` | `events` | `events` | rpc | available |
| `events.unsubscribe` | `events` | — | rpc | available |
| `hooks.list` | `hooks` | — | rpc | available |
| `hooks.register` | `hooks`, `hooks.modify` | `point`, `action` | rpc | available |
| `hooks.unregister` | `hooks` | `hookId` | rpc | available |
| `hotkeys.add` | `hotkeys.write` | `action`, `keys` | rpc | available |
| `hotkeys.list` | `hotkeys.write` | — | rpc | available |
| `hotkeys.rebind` | `hotkeys.write` | `action`, `keys` | rpc | available |
| `hotkeys.reset` | `hotkeys.write` | — | rpc | available |
| `hotkeys.trigger` | `hotkeys.write` | `action` | rpc | available |
| `interceptor.register` | `net.write` | `patterns` | rpc | available |
| `logs.read` | `logs` | `source` | rpc | available |
| `media.control` | `media` | `index`, `action` | rpc | available |
| `media.get` | `media` | `index` | rpc | available |
| `media.list` | `media` | — | rpc | available |
| `memory.modules` | `memory` | — | host-memory | experimental |
| `memory.read` | `memory` | `address`, `size` | host-memory | experimental |
| `memory.scan` | `memory` | `address`, `size`, `pattern` | host-memory | experimental |
| `memory.write` | `memory` | `address`, `data` | host-memory | experimental |
| `nav.back` | `nav` | `tabId` | rpc | available |
| `nav.forward` | `nav` | `tabId` | rpc | available |
| `nav.navigate` | `nav` | `tabId`, `url` | rpc | available |
| `nav.reload` | `nav` | `tabId` | rpc | available |
| `net.log` | `net.read` | `tabId` | rpc | available |
| `net.responseBody` | `net.read` | `tabId`, `requestId` | rpc | available |
| `net.start` | `net.read` | `tabId` | rpc | available |
| `newtab.registerWidget` | `ui` | `html` | rpc | limited |
| `page.extract` | `page.read` | `tabId`, `id` | rpc | available |
| `page.screenshot` | `page.read` | `tabId` | rpc | available |
| `page.source` | `page.read` | `tabId` | rpc | available |
| `ping` | — | — | rpc | available |
| `registry.list` | — | — | rpc | available |
| `registry.own` | — | — | rpc | available |
| `registry.revert` | — | — | rpc | available |
| `settings.get` | `settings` | — | rpc | available |
| `settings.register` | `settings` | — | rpc | available |
| `settings.set` | `settings` | `key`, `value` | rpc | available |
| `storage.delete` | `storage` | `key` | rpc | available |
| `storage.get` | `storage` | `key` | rpc | available |
| `storage.list` | `storage` | — | rpc | available |
| `storage.set` | `storage` | `key`, `value` | rpc | available |
| `system.get` | — | `name` | rpc | available |
| `system.list` | — | — | rpc | available |
| `system.unwatch` | — | `watchId` | rpc | available |
| `system.watch` | — | `names` | rpc | available |
| `tabs.activate` | `tabs` | `tabId` | rpc | available |
| `tabs.close` | `tabs` | `tabId` | rpc | available |
| `tabs.list` | `tabs` | — | rpc | available |
| `tabs.open` | `tabs` | `url` | rpc | available |
| `ui.badge` | `ui` | `text` | rpc | available |
| `ui.mount` | `ui` | `page`, `html` | rpc | available |
| `ui.notify` | `ui` | `title`, `text` | rpc | available |
| `ui.pages` | `ui` | — | rpc | available |
| `ui.snapshot` | `ui` | `page` | rpc | available |
| `ui.unmount` | `ui` | `mountId` | rpc | available |
| `ui.unmountAll` | `ui` | — | rpc | available |
| `ui.update` | `ui` | `mountId` | rpc | available |
| `page.observe` | `page.observe`, `events` | `events` | rpc | available |
| `page.unobserve` | `page.observe` | — | rpc | available |
| `page.observers` | `page.observe` | — | rpc | available |
| `shields.override` | `shields.override` | `match`, `decision` | rpc | available |
| `shields.overrides` | `shields.override` | — | rpc | available |
| `shields.clearOverride` | `shields.override` | — | rpc | available |
| `popups.intercept` | `popups` | — | rpc | available |
| `popups.list` | `popups` | — | rpc | available |
| `popups.unintercept` | `popups` | — | rpc | available |
| `cookies.watch` | `cookies`, `events` | `url` | rpc | available |
| `cookies.unwatch` | `cookies` | — | rpc | available |
| `notify.remote` | `notify.remote` | `text` | rpc | available |
<!-- /generated:methods -->

## Contracts and limits

### `ai.chat`

Open ROOTED AI with a draft without sending it.

```json
{
  "type": "object",
  "properties": {
    "text": {
      "type": "string",
      "maxLength": 16000
    }
  },
  "required": [
    "text"
  ],
  "additionalProperties": false
}
```

### `ai.chat.send`

Send a draft/prompt to the AI panel; autoSend defaults to true.

```json
{
  "type": "object",
  "properties": {
    "text": {
      "type": "string"
    },
    "autoSend": {
      "type": "boolean"
    }
  },
  "required": [
    "text"
  ],
  "additionalProperties": false
}
```

### `ai.effort.list`

Returns supported effort labels; actual provider support may differ.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `ai.effort.set`

Writes an AI setting only; runtime and automatic restoration are not implemented.

```json
{
  "type": "object",
  "properties": {
    "level": {
      "type": "string",
      "enum": [
        "default",
        "none",
        "low",
        "medium",
        "high",
        "xhigh"
      ]
    }
  },
  "required": [
    "level"
  ],
  "additionalProperties": false
}
```

### `ai.mode.get`

Reads the stored AI setting, not a guarantee of panel state.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `ai.mode.set`

Writes an AI setting only; runtime access mode is controlled by the user.

```json
{
  "type": "object",
  "properties": {
    "mode": {
      "type": "string",
      "enum": [
        "read",
        "confirm",
        "full"
      ]
    }
  },
  "required": [
    "mode"
  ],
  "additionalProperties": false
}
```

### `ai.model.list`

Models of the AI providers configured in this profile (empty array while no provider is configured).

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `ai.model.set`

Writes an AI setting only; live model selection and automatic restoration are not implemented.

```json
{
  "type": "object",
  "properties": {
    "modelId": {
      "type": "string"
    }
  },
  "required": [
    "modelId"
  ],
  "additionalProperties": false
}
```

### `ai.raw.complete`

Not implemented: native provider bridge is absent.

```json
{
  "type": "object",
  "properties": {
    "messages": {
      "type": "array",
      "items": {
        "type": "object",
        "additionalProperties": true
      }
    },
    "modelId": {
      "type": "string"
    },
    "providerId": {
      "type": "string"
    }
  },
  "required": [
    "messages"
  ],
  "additionalProperties": false
}
```

### `ai.skills.list`

Read the local skill inventory.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `ai.skills.run`

Not implemented: no task runtime bridge in this dispatcher.

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "string"
    },
    "input": {
      "type": "string"
    }
  },
  "required": [
    "id"
  ],
  "additionalProperties": false
}
```

### `ai.status`

Read panel and task status without conversation content.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `ai.subagent.spawn`

Not implemented: no subagent runtime bridge in this dispatcher.

```json
{
  "type": "object",
  "properties": {
    "task": {
      "type": "string"
    }
  },
  "required": [
    "task"
  ],
  "additionalProperties": false
}
```

### `app.apiSchema`

Self-description from the compiled contract; defaults to the automation surface.

```json
{
  "type": "object",
  "properties": {
    "surface": {
      "type": "string",
      "enum": [
        "automation",
        "module",
        "ai"
      ]
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `app.info`

Read the browser version, API version and active ports.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `browser.chrome.getConfig`

Current chrome layout (windowControls, tabsPosition, omniboxWidth) read from the design document.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `browser.chrome.setConfig`

Writes windowControls/tabsPosition/omniboxWidth into the design layout and applies it to open chrome; other chrome properties are not covered.

```json
{
  "type": "object",
  "properties": {
    "windowControls": {
      "type": "string"
    },
    "tabsPosition": {
      "type": "string"
    },
    "omniboxWidth": {
      "type": "string"
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `browser.window.getState`

Live window state (normal/minimized/maximized/fullscreen), focus flag and outer size.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `browser.window.getTitle`

Read the current native window title.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `browser.window.minimize`

Minimize the primary native browser window.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `browser.window.restore`

Restore the primary native browser window.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `browser.window.setTitle`

Applies a window title to the live browser window and records a revertable override.

```json
{
  "type": "object",
  "properties": {
    "title": {
      "type": "string"
    }
  },
  "required": [
    "title"
  ],
  "additionalProperties": false
}
```

### `cookies.delete`

Delete a cookie for the current URL.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "name": {
      "type": "string"
    }
  },
  "required": [
    "tabId",
    "name"
  ],
  "additionalProperties": false
}
```

### `cookies.list`

Read cookies for the current URL, including HttpOnly cookies.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `cookies.set`

Set a cookie within the current URL's scope.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "name": {
      "type": "string"
    },
    "value": {
      "type": "string"
    },
    "path": {
      "type": "string"
    },
    "secure": {
      "type": "boolean"
    },
    "httpOnly": {
      "type": "boolean"
    },
    "sameSite": {
      "type": "string",
      "enum": [
        "Strict",
        "Lax",
        "None"
      ]
    }
  },
  "required": [
    "tabId",
    "name",
    "value"
  ],
  "additionalProperties": false
}
```

### `crash.list`

List local crash files without reading their contents.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `design.elements`

Read-only catalog of design element ids and their CSS selectors. Element ids are the keys of the "elements" object in a design document; values are CSS property objects.

```json
{
  "type": "object",
  "properties": {
    "prefix": {
      "type": "string",
      "maxLength": 160
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `design.scopedApply`

Ephemeral CSS/variables overlay in one internal scope. No theme writes; last applied module wins. Auto-reverts on unload/crash/disable.

```json
{
  "type": "object",
  "properties": {
    "scope": {
      "type": "string",
      "enum": [
        "chrome",
        "newtab",
        "settings",
        "design",
        "data",
        "downloads",
        "shields",
        "ai",
        "providers",
        "import",
        "hotkeys",
        "automation",
        "modules",
        "history",
        "bookmarks",
        "menu",
        "downloadsPopup",
        "shieldsPopup",
        "confirm",
        "session",
        "error",
        "errorOffline",
        "errorDns",
        "errorTimeout",
        "errorTls",
        "errorConnection",
        "errorBlocked",
        "errorHttp",
        "errorOther"
      ]
    },
    "selector": {
      "type": "string",
      "maxLength": 512
    },
    "elementId": {
      "type": "string",
      "maxLength": 160
    },
    "css": {
      "type": "object",
      "maxProperties": 64,
      "additionalProperties": {
        "type": "string",
        "maxLength": 2048
      }
    },
    "vars": {
      "type": "object",
      "maxProperties": 64,
      "additionalProperties": {
        "type": "string",
        "maxLength": 2048
      }
    },
    "hidden": {
      "type": "boolean"
    },
    "order": {
      "type": "integer"
    }
  },
  "required": [
    "scope"
  ],
  "additionalProperties": false
}
```

### `design.scopedList`

List only the caller's design overlays (external clients have none).

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `design.scopedRevert`

Revert an owned design overlay, or all owned design overlays if ID omitted. Cannot remove another module's override or a non-design entry.

```json
{
  "type": "object",
  "properties": {
    "overrideId": {
      "type": "string"
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `design.scopes`

Read-only list of valid design scope names for scoped overrides and design.scopedApply.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `design.validate`

Dry-run validation of a full design document or of a partial patch. Returns valid, the current revision and a specific error; nothing is written.

```json
{
  "type": "object",
  "properties": {
    "design": {
      "type": "object"
    },
    "patch": {
      "type": "object"
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `devtools.attach`

Attach to a web tab for restricted CDP calls.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `devtools.send`

Call an allowed CDP method on the attached tab.

```json
{
  "type": "object",
  "properties": {
    "method": {
      "type": "string"
    },
    "params": {
      "type": "object",
      "additionalProperties": true
    }
  },
  "required": [
    "method"
  ],
  "additionalProperties": false
}
```

### `dom.click`

Click an existing element.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "id": {
      "type": "integer"
    },
    "frameId": {
      "type": "string"
    }
  },
  "required": [
    "tabId",
    "id"
  ],
  "additionalProperties": false
}
```

### `dom.fill`

Fill a regular text field. Password and file inputs are excluded.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "id": {
      "type": "integer"
    },
    "value": {
      "type": "string"
    },
    "frameId": {
      "type": "string"
    }
  },
  "required": [
    "tabId",
    "id",
    "value"
  ],
  "additionalProperties": false
}
```

### `dom.findText`

Find literal text in a document.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "text": {
      "type": "string"
    },
    "caseSensitive": {
      "type": "boolean"
    },
    "offset": {
      "type": "integer"
    },
    "limit": {
      "type": "integer"
    },
    "frameId": {
      "type": "string"
    }
  },
  "required": [
    "tabId",
    "text"
  ],
  "additionalProperties": false
}
```

### `dom.inspect`

Read one element and its safe state.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "id": {
      "type": "integer"
    },
    "includeValue": {
      "type": "boolean"
    },
    "offset": {
      "type": "integer"
    },
    "limit": {
      "type": "integer"
    },
    "frameId": {
      "type": "string"
    }
  },
  "required": [
    "tabId",
    "id"
  ],
  "additionalProperties": false
}
```

### `dom.query`

Query a CSS selector with pagination.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "selector": {
      "type": "string"
    },
    "offset": {
      "type": "integer"
    },
    "limit": {
      "type": "integer"
    },
    "frameId": {
      "type": "string"
    }
  },
  "required": [
    "tabId",
    "selector"
  ],
  "additionalProperties": false
}
```

### `dom.scroll`

Scroll the document or an element by up to 3000 pixels per call.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "id": {
      "type": "integer"
    },
    "y": {
      "type": "integer"
    },
    "frameId": {
      "type": "string"
    }
  },
  "required": [
    "tabId",
    "y"
  ],
  "additionalProperties": false
}
```

### `dom.select`

Select a value in a native select control.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "id": {
      "type": "integer"
    },
    "value": {
      "type": "string"
    },
    "frameId": {
      "type": "string"
    }
  },
  "required": [
    "tabId",
    "id",
    "value"
  ],
  "additionalProperties": false
}
```

### `dom.snapshot`

Read a filtered snapshot of DOM content, text and element IDs.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "offset": {
      "type": "integer"
    },
    "limit": {
      "type": "integer"
    },
    "elementOffset": {
      "type": "integer"
    },
    "elementsLimit": {
      "type": "integer"
    },
    "includeHTML": {
      "type": "boolean"
    },
    "htmlOffset": {
      "type": "integer"
    },
    "htmlLimit": {
      "type": "integer"
    },
    "frameId": {
      "type": "string"
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `dom.waitFor`

Wait locally for a selector, text or state for up to 6000 ms.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "selector": {
      "type": "string"
    },
    "text": {
      "type": "string"
    },
    "state": {
      "type": "string",
      "enum": [
        "visible",
        "hidden",
        "present",
        "absent",
        "ready"
      ]
    },
    "timeoutMs": {
      "type": "integer",
      "minimum": 0,
      "maximum": 6000
    },
    "frameId": {
      "type": "string"
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `downloads.cancel`

downloads.cancel

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "integer"
    }
  },
  "required": [
    "id"
  ],
  "additionalProperties": false
}
```

### `downloads.list`

downloads.list

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `downloads.open`

downloads.open

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "integer"
    }
  },
  "required": [
    "id"
  ],
  "additionalProperties": false
}
```

### `downloads.remove`

downloads.remove

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "integer"
    },
    "deleteFile": {
      "type": "boolean"
    }
  },
  "required": [
    "id"
  ],
  "additionalProperties": false
}
```

### `events.subscribe`

Replace this connection's subscription set; module SDK maintains the union for the host.

```json
{
  "type": "object",
  "properties": {
    "events": {
      "type": "array",
      "minItems": 1,
      "maxItems": 32,
      "items": {
        "type": "string"
      }
    },
    "filters": {
      "type": "object",
      "additionalProperties": true
    }
  },
  "required": [
    "events"
  ],
  "additionalProperties": false
}
```

### `events.unsubscribe`

Unsubscribe on this WebSocket connection.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `hooks.list`

List hooks owned by this module.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `hooks.register`

Declarative request.before rules: block, redirect, headers or respond (serve the module's own response instead of the network).

```json
{
  "type": "object",
  "properties": {
    "point": {
      "type": "string",
      "enum": [
        "request.before"
      ]
    },
    "action": {
      "type": "string",
      "enum": [
        "block",
        "redirect",
        "headers",
        "respond"
      ]
    },
    "match": {
      "type": "string"
    },
    "redirectUrl": {
      "type": "string"
    },
    "setHeaders": {
      "type": "object",
      "additionalProperties": true
    },
    "removeHeaders": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "response": {
      "type": "object",
      "properties": {
        "status": {
          "type": "integer",
          "minimum": 100,
          "maximum": 599
        },
        "statusText": {
          "type": "string",
          "maxLength": 120
        },
        "contentType": {
          "type": "string",
          "maxLength": 200
        },
        "headers": {
          "type": "object",
          "additionalProperties": true
        },
        "body": {
          "type": "string"
        },
        "bodyBase64": {
          "type": "string"
        }
      },
      "additionalProperties": false
    }
  },
  "required": [
    "point",
    "action"
  ],
  "additionalProperties": false
}
```

### `hooks.unregister`

Remove a hook owned by this module.

```json
{
  "type": "object",
  "properties": {
    "hookId": {
      "type": "string"
    }
  },
  "required": [
    "hookId"
  ],
  "additionalProperties": false
}
```

### `hotkeys.add`

hotkeys.add

```json
{
  "type": "object",
  "properties": {
    "action": {
      "type": "string"
    },
    "keys": {
      "type": "string"
    }
  },
  "required": [
    "action",
    "keys"
  ],
  "additionalProperties": false
}
```

### `hotkeys.list`

hotkeys.list

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `hotkeys.rebind`

hotkeys.rebind

```json
{
  "type": "object",
  "properties": {
    "action": {
      "type": "string"
    },
    "keys": {
      "type": "string"
    }
  },
  "required": [
    "action",
    "keys"
  ],
  "additionalProperties": false
}
```

### `hotkeys.reset`

hotkeys.reset

```json
{
  "type": "object",
  "properties": {
    "action": {
      "type": "string"
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `hotkeys.trigger`

hotkeys.trigger

```json
{
  "type": "object",
  "properties": {
    "action": {
      "type": "string"
    }
  },
  "required": [
    "action"
  ],
  "additionalProperties": false
}
```

### `interceptor.register`

Register declarative rules to observe, modify or block requests after native filtering.

```json
{
  "type": "object",
  "properties": {
    "patterns": {
      "type": "array",
      "maxItems": 128,
      "items": {
        "oneOf": [
          {
            "type": "string"
          },
          {
            "type": "object",
            "additionalProperties": true
          }
        ]
      }
    }
  },
  "required": [
    "patterns"
  ],
  "additionalProperties": false
}
```

### `logs.read`

Read the end of debug.log or modules.log. Arbitrary paths are unavailable.

```json
{
  "type": "object",
  "properties": {
    "source": {
      "type": "string",
      "enum": [
        "debug",
        "modules"
      ]
    },
    "tail": {
      "type": "integer",
      "minimum": 1,
      "maximum": 2000
    }
  },
  "required": [
    "source"
  ],
  "additionalProperties": false
}
```

### `media.control`

Control an HTML media element, not the browser tab's mute flag.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer"
    },
    "index": {
      "type": "integer"
    },
    "action": {
      "type": "string",
      "enum": [
        "play",
        "pause",
        "seek",
        "volume",
        "mute"
      ]
    },
    "value": {}
  },
  "required": [
    "index",
    "action"
  ],
  "additionalProperties": false
}
```

### `media.get`

Read a reported audio/video item; no tab-level mute control.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer"
    },
    "index": {
      "type": "integer"
    }
  },
  "required": [
    "index"
  ],
  "additionalProperties": false
}
```

### `media.list`

Last reported media snapshot. Defaults to attached tab for modules.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer"
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `memory.modules`

Experimental native process memory, NOT AI conversation memory. Host-local transport only; requires separate user memory grant.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `memory.read`

Experimental native process memory, NOT AI conversation memory. Host-local transport only; requires separate user memory grant.

```json
{
  "type": "object",
  "properties": {
    "address": {
      "type": "string"
    },
    "size": {
      "type": "integer"
    }
  },
  "required": [
    "address",
    "size"
  ],
  "additionalProperties": false
}
```

### `memory.scan`

Experimental native process memory, NOT AI conversation memory. Host-local transport only; requires separate user memory grant.

```json
{
  "type": "object",
  "properties": {
    "address": {
      "type": "string"
    },
    "size": {
      "type": "integer"
    },
    "pattern": {
      "type": "string"
    }
  },
  "required": [
    "address",
    "size",
    "pattern"
  ],
  "additionalProperties": false
}
```

### `memory.write`

Experimental native process memory, NOT AI conversation memory. Host-local transport only; requires separate user memory grant.

```json
{
  "type": "object",
  "properties": {
    "address": {
      "type": "string"
    },
    "data": {
      "type": "string"
    }
  },
  "required": [
    "address",
    "data"
  ],
  "additionalProperties": false
}
```

### `nav.back`

Go back.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `nav.forward`

Go forward.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `nav.navigate`

Navigate a specific tab to an HTTP or HTTPS URL.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "url": {
      "type": "string",
      "pattern": "^https?://"
    }
  },
  "required": [
    "tabId",
    "url"
  ],
  "additionalProperties": false
}
```

### `nav.reload`

Reload a tab.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `net.log`

Read network events recorded since net.start.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "offset": {
      "type": "integer"
    },
    "limit": {
      "type": "integer"
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `net.responseBody`

Read the body of a previously captured response.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "requestId": {
      "type": "string"
    },
    "offset": {
      "type": "integer"
    },
    "limit": {
      "type": "integer"
    }
  },
  "required": [
    "tabId",
    "requestId"
  ],
  "additionalProperties": false
}
```

### `net.start`

Start bounded network, console and script monitoring.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `newtab.registerWidget`

Alias for a newtab mount; no settings-section creation in this build.

```json
{
  "type": "object",
  "properties": {
    "slot": {
      "type": "string"
    },
    "title": {
      "type": "string"
    },
    "html": {
      "type": "string"
    },
    "css": {
      "type": "string"
    },
    "js": {
      "type": "string"
    },
    "settings": {
      "type": "object",
      "additionalProperties": true
    }
  },
  "required": [
    "html"
  ],
  "additionalProperties": false
}
```

### `page.extract`

Extract element text with pagination.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "id": {
      "type": "integer"
    },
    "offset": {
      "type": "integer"
    },
    "limit": {
      "type": "integer"
    },
    "frameId": {
      "type": "string"
    }
  },
  "required": [
    "tabId",
    "id"
  ],
  "additionalProperties": false
}
```

### `page.screenshot`

Capture the viewport with fields and frames masked.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `page.source`

Read live HTML with password values removed.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    },
    "id": {
      "type": "integer"
    },
    "offset": {
      "type": "integer"
    },
    "limit": {
      "type": "integer"
    },
    "frameId": {
      "type": "string"
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `ping`

Check API availability.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `registry.list`

List all override descriptors; no persistent theme access.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `registry.own`

List this module's override descriptors.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `registry.revert`

Remove this module's override by ID, or all its overrides when omitted.

```json
{
  "type": "object",
  "properties": {
    "overrideId": {
      "type": "string"
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `settings.get`

Read the current module settings.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `settings.register`

Retrieve the validated settings schema and current values.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `settings.set`

Update one of this module's settings according to its manifest.

```json
{
  "type": "object",
  "properties": {
    "key": {
      "type": "string"
    },
    "value": {}
  },
  "required": [
    "key",
    "value"
  ],
  "additionalProperties": false
}
```

### `storage.delete`

Delete a key in this module's storage.

```json
{
  "type": "object",
  "properties": {
    "key": {
      "type": "string"
    }
  },
  "required": [
    "key"
  ],
  "additionalProperties": false
}
```

### `storage.get`

Read a value from this module's storage namespace.

```json
{
  "type": "object",
  "properties": {
    "key": {
      "type": "string"
    }
  },
  "required": [
    "key"
  ],
  "additionalProperties": false
}
```

### `storage.list`

List keys in this module's storage namespace.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `storage.set`

Store a JSON value within the total quota of 4 MiB.

```json
{
  "type": "object",
  "properties": {
    "key": {
      "type": "string"
    },
    "value": {}
  },
  "required": [
    "key",
    "value"
  ],
  "additionalProperties": false
}
```

### `system.get`

Read a public allowlisted system variable.

```json
{
  "type": "object",
  "properties": {
    "name": {
      "type": "string"
    }
  },
  "required": [
    "name"
  ],
  "additionalProperties": false
}
```

### `system.list`

Complete module method, permission, parameter and event schema, plus legacy vars.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `system.unwatch`

Removes system variables from this module’s watch set. Accepts name (string) or names (array).

```json
{
  "type": "object",
  "properties": {
    "watchId": {
      "type": "string"
    }
  },
  "required": [
    "watchId"
  ],
  "additionalProperties": false
}
```

### `system.watch`

Subscribes this module to system variables; a change emits the system.changed event with name and value. Accepts name (string) or names (array).

```json
{
  "type": "object",
  "properties": {
    "names": {
      "type": "array",
      "items": {
        "type": "string"
      }
    }
  },
  "required": [
    "names"
  ],
  "additionalProperties": false
}
```

### `tabs.activate`

Activate a tab and its window.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `tabs.close`

Close a tab by stable tabId.

```json
{
  "type": "object",
  "properties": {
    "tabId": {
      "type": "integer",
      "minimum": 1
    }
  },
  "required": [
    "tabId"
  ],
  "additionalProperties": false
}
```

### `tabs.list`

List HTTP and HTTPS tabs across windows, excluding internal pages.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `tabs.open`

Open an HTTP or HTTPS tab in the background by default.

```json
{
  "type": "object",
  "properties": {
    "url": {
      "type": "string",
      "pattern": "^https?://"
    },
    "background": {
      "type": "boolean"
    }
  },
  "required": [
    "url"
  ],
  "additionalProperties": false
}
```

### `ui.badge`

Set a short module badge.

```json
{
  "type": "object",
  "properties": {
    "text": {
      "type": "string",
      "maxLength": 24
    }
  },
  "required": [
    "text"
  ],
  "additionalProperties": false
}
```

### `ui.mount`

Mounts HTML/CSS/JS into an internal page. Applied live to already open pages and on every later load; js runs in the mount container with a small api object (root, settings, query, queryAll, readPage, measure, count, log, error). Not a security sandbox. Allowed page/slot values are listed by ui.pages.

```json
{
  "type": "object",
  "properties": {
    "page": {
      "type": "string"
    },
    "slot": {
      "type": "string"
    },
    "html": {
      "type": "string"
    },
    "css": {
      "type": "string"
    },
    "js": {
      "type": "string"
    }
  },
  "required": [
    "page",
    "html"
  ],
  "additionalProperties": false
}
```

### `ui.notify`

Show a local system notification.

```json
{
  "type": "object",
  "properties": {
    "title": {
      "type": "string"
    },
    "text": {
      "type": "string"
    }
  },
  "required": [
    "title",
    "text"
  ],
  "additionalProperties": false
}
```

### `ui.pages`

List internal pages that accept ui.mount, the allowed slot names, how many mounts this build holds per page and whether a read-only snapshot is available.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `ui.snapshot`

Read-only structural snapshot of an internal page (tags, ids, classes, text, geometry) captured on its last load. Requires the page to have been opened once.

```json
{
  "type": "object",
  "properties": {
    "page": {
      "type": "string",
      "maxLength": 64
    }
  },
  "required": [
    "page"
  ],
  "additionalProperties": false
}
```

### `ui.unmount`

Removes one owned mount registration and its live DOM container.

```json
{
  "type": "object",
  "properties": {
    "mountId": {
      "type": "string"
    }
  },
  "required": [
    "mountId"
  ],
  "additionalProperties": false
}
```

### `ui.unmountAll`

Removes every mount registration of this module and its live DOM containers.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `ui.update`

Updates html/css/js/slot of an owned mount and re-applies it live to open pages.

```json
{
  "type": "object",
  "properties": {
    "mountId": {
      "type": "string"
    },
    "html": {
      "type": "string"
    },
    "css": {
      "type": "string"
    },
    "js": {
      "type": "string"
    }
  },
  "required": [
    "mountId"
  ],
  "additionalProperties": false
}
```

### `page.observe`

Observe page activity on matching http(s) pages: clicks, input/change (values, passwords masked unless includePasswords), form submit, loaded resources (images, scripts, XHR…), text changes of watched selectors (price tracking). Delivers page.* events to this module only.

```json
{
  "type": "object",
  "properties": {
    "match": {
      "type": "string",
      "maxLength": 2048,
      "description": "URL glob of the page, * and ?; default *"
    },
    "events": {
      "type": "array",
      "items": {
        "type": "string",
        "enum": [
          "click",
          "input",
          "change",
          "submit",
          "resource",
          "mutation"
        ]
      },
      "minItems": 1
    },
    "selector": {
      "type": "string",
      "maxLength": 512,
      "description": "Only elements inside this CSS selector (click/input/change/submit)"
    },
    "watch": {
      "type": "string",
      "maxLength": 512,
      "description": "CSS selector whose text is reported by page.mutation"
    },
    "resourceMatch": {
      "type": "string",
      "maxLength": 2048
    },
    "resourceTypes": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "includeValues": {
      "type": "boolean"
    },
    "includePasswords": {
      "type": "boolean"
    },
    "throttleMs": {
      "type": "integer",
      "minimum": 100,
      "maximum": 60000
    }
  },
  "required": [
    "events"
  ],
  "additionalProperties": false
}
```

### `page.unobserve`

Remove one observer (observerId) or every observer of this module.

```json
{
  "type": "object",
  "properties": {
    "observerId": {
      "type": "string"
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `page.observers`

List observers owned by this module.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `shields.override`

Replace the blocker decision for matching requests: allow what Shields would block, block anything, or answer with the module's own response (stub script, image…). when=blocked applies only to requests Shields blocks; when=always applies to every matching request.

```json
{
  "type": "object",
  "properties": {
    "match": {
      "type": "string",
      "maxLength": 2048
    },
    "host": {
      "type": "string",
      "maxLength": 255,
      "description": "Page host glob"
    },
    "decision": {
      "type": "string",
      "enum": [
        "allow",
        "block",
        "respond"
      ]
    },
    "when": {
      "type": "string",
      "enum": [
        "blocked",
        "always"
      ]
    },
    "category": {
      "type": "string",
      "enum": [
        "any",
        "ads",
        "trackers",
        "telemetry"
      ]
    },
    "response": {
      "type": "object",
      "properties": {
        "status": {
          "type": "integer",
          "minimum": 100,
          "maximum": 599
        },
        "statusText": {
          "type": "string",
          "maxLength": 120
        },
        "contentType": {
          "type": "string",
          "maxLength": 200
        },
        "headers": {
          "type": "object",
          "additionalProperties": true
        },
        "body": {
          "type": "string"
        },
        "bodyBase64": {
          "type": "string"
        }
      },
      "additionalProperties": false
    }
  },
  "required": [
    "match",
    "decision"
  ],
  "additionalProperties": false
}
```

### `shields.overrides`

List blocker overrides owned by this module.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `shields.clearOverride`

Remove one blocker override (overrideId) or all overrides of this module.

```json
{
  "type": "object",
  "properties": {
    "overrideId": {
      "type": "string"
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `popups.intercept`

Intercept popups and new-tab opens: notify only (allow), block, open as foreground/background tab, load in the opener tab, or redirect to another URL. Every match emits popup.opened to this module.

```json
{
  "type": "object",
  "properties": {
    "match": {
      "type": "string",
      "maxLength": 2048
    },
    "opener": {
      "type": "string",
      "maxLength": 2048,
      "description": "Opener page URL glob"
    },
    "action": {
      "type": "string",
      "enum": [
        "allow",
        "block",
        "tab",
        "background",
        "current",
        "redirect"
      ]
    },
    "redirectUrl": {
      "type": "string",
      "maxLength": 4096
    },
    "userGestureOnly": {
      "type": "boolean"
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `popups.list`

List popup interceptors owned by this module.

```json
{
  "type": "object",
  "properties": {},
  "required": [],
  "additionalProperties": false
}
```

### `popups.unintercept`

Remove one popup interceptor (interceptId) or all of this module.

```json
{
  "type": "object",
  "properties": {
    "interceptId": {
      "type": "string"
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `cookies.watch`

Poll cookies of a URL and emit cookies.changed with added/removed/changed cookies.

```json
{
  "type": "object",
  "properties": {
    "url": {
      "type": "string",
      "maxLength": 4096
    },
    "intervalMs": {
      "type": "integer",
      "minimum": 1000,
      "maximum": 3600000
    }
  },
  "required": [
    "url"
  ],
  "additionalProperties": false
}
```

### `cookies.unwatch`

Stop one cookie watch (watchId) or all of this module.

```json
{
  "type": "object",
  "properties": {
    "watchId": {
      "type": "string"
    }
  },
  "required": [],
  "additionalProperties": false
}
```

### `notify.remote`

Show a system notification and forward it to Telegram/Discord through the user's notification settings.

```json
{
  "type": "object",
  "properties": {
    "title": {
      "type": "string",
      "maxLength": 200
    },
    "text": {
      "type": "string",
      "maxLength": 4000
    }
  },
  "required": [
    "text"
  ],
  "additionalProperties": false
}
```

## Events

`tabs.changed`, `tab.opened`, `tab.closed`, `tab.activated`, `tab.moved`, `nav.started`, `nav.completed`, `download.started`, `download.progress`, `download.finished`, `shields.blocked`, `chrome.layout.changed`, `chrome.window.state`, `chrome.focus`, `system.changed`, `ai.request.started`, `ai.request.user`, `ai.thinking.delta`, `ai.thinking.final`, `ai.tool.call`, `ai.tool.result`, `ai.answer.delta`, `ai.answer.final`, `ai.error`, `ai.summary.started`, `ai.summary.completed`, `ai.subagent.started`, `ai.subagent.finished`, `ai.state`, `media.play`, `media.pause`, `media.ended`, `media.seeked`, `widget.event`, `design.changed`, `modules.changed`, `module.crashed`, `page.click`, `page.input`, `page.change`, `page.submit`, `page.resource`, `page.mutation`, `popup.opened`, `shields.overridden`, `cookies.changed`.

Registered event names do not guarantee active producers. Subscriptions require `events`. The host combines subscriptions across modules.
