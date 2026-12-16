# ROOTED Automation API

This guide preserves the v1 examples. For current v2 methods, limits, events and required parameters, call `app.apiSchema` with `{}` and inspect `apiRevision`. Pass `{"surface":"module"}` for the module contract exposed by `system.list`.

The build checks `api/rooted-api.source.json` against native dispatch and generates the catalog, help and OpenAPI. The catalog is available at `rooted://app/rooted-api.catalog.json`. The OpenAPI extension `x-rooted-methods` describes JSON-RPC over WebSocket. There is no HTTP POST endpoint. External clients do not use module permissions. Extended v2 reads require advanced external rights.

## Contents

1. [Architecture and threat model](#1-architecture-and-threat-model)
2. [Port and token](#2-port-and-token)
3. [Quick start](#3-quick-start)
4. [Connection and authentication](#4-connection-and-authentication)
5. [JSON-RPC 2.0](#5-json-rpc-20)
6. [Method reference](#6-method-reference)
7. [Push events](#7-push-events)
8. [CDP / Playwright](#8-cdp--playwright)
9. [Reliability and lifecycle](#9-reliability-and-lifecycle)
10. [Troubleshooting](#10-troubleshooting)
11. [Known limitations](#11-known-limitations)

## 1. Architecture and threat model

```text
external script ── WebSocket/JSON-RPC ──> 127.0.0.1:19377+ ──> ROOTED UI-thread dispatcher ──> tab/DOM/network/AI tools
rooted_module_host.exe ── token + private nonce ────────────────┘
```

The server binds to IPv4 loopback and checks the peer address. Any local process holding the token can control web tabs, cookies and the DOM. Keep it out of source control and rotate it if exposed. Automation defaults to off. A valid token authenticates a client but disabled Automation still returns `-32001`. The internal module transport also requires a one-time nonce hidden from UI and module scripts.

## 2. Port and token

Open `rooted://automation`, enable the WebSocket server and save. Restart after changing the preferred port. Read the actual endpoint from the status card. If needed, ROOTED tries up to 256 additional ports and stores the selected port in the DPAPI-protected automation.json under the local Rooted profile.

Use **Show** only when copying the token. Rotation saves a replacement atomically and closes external connections with code 1008.

## 3. Quick start

### JavaScript

Set ROOTED_TOKEN, save as quickstart.mjs and run `node quickstart.mjs`. First-message authentication works without a custom header.

```javascript
const port = Number(process.env.ROOTED_PORT || 19377);
const token = process.env.ROOTED_TOKEN;
if (!token) throw new Error('Set ROOTED_TOKEN');
const ws = new WebSocket(`ws://127.0.0.1:${port}`);
let id = 0; const pending = new Map();
ws.onmessage = ({data}) => { const m=JSON.parse(data); pending.get(m.id)?.(m); };
const call = (method, params={}) => new Promise((resolve,reject) => {
  const n=++id; pending.set(n,m=>{pending.delete(n);m.error?reject(Error(m.error.message)):resolve(m.result);});
  ws.send(JSON.stringify({jsonrpc:'2.0',id:n,method,params}));
});
await new Promise((resolve,reject)=>{ws.onopen=resolve;ws.onerror=reject;});
await call('auth',{token});
console.log(await call('tabs.list'));
ws.close();
```

For timeouts, push events and orderly shutdown, see `examples/automation/node-jsonrpc.mjs`.

### Python 3.11+

The standard-library client in `examples/automation/rooted_rpc.py` handles the handshake, masking, ping/pong, close and the 8 MiB limit. Run `python rooted_rpc.py` in its directory for a smoke test.

```python
import os
from rooted_rpc import RootedRpc

token = os.environ['ROOTED_TOKEN']
port = int(os.getenv('ROOTED_PORT', '19377'))
with RootedRpc('127.0.0.1', port, token, timeout=10) as rooted:
    info = rooted.call('app.info')
    tabs = rooted.call('tabs.list')
    print(info)
    for tab in tabs['tabs']:
        print(tab['id'], tab['title'], tab['url'])
```

## 4. Connection and authentication

Allow up to four external connections. A fifth upgrade receives HTTP 429. Supply X-Rooted-Token during upgrade or send auth as the first text frame within 3000 ms. Invalid or missing credentials return -32002 followed by close code 1008. Partial frames share the authentication deadline.

```javascript
import WebSocket from 'ws';
const ws = new WebSocket('ws://127.0.0.1:19377', {headers:{'X-Rooted-Token':process.env.ROOTED_TOKEN}});
```

Client frames must be masked with FIN=1 and RSV=0. Server replies are unmasked. Ping, pong and close are supported. Authenticated idle sockets may stay open, but incomplete frames time out after ten seconds. On disconnect, reread the endpoint, use exponential backoff and authenticate again. Reconcile state before retrying writes.

### Authentication in the first message

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "auth",
  "params": {
    "token": "<secret>"
  }
}
```

## 5. JSON-RPC 2.0

Supply `jsonrpc: "2.0"`, a string or integer ID unique on this connection, a method and an object for params. Omitting the ID sends a notification with no reply. Malformed envelopes return -32600 INVALID_REQUEST.

| Code | Name | Cause |
|---:|---|---|
| -32601 | `METHOD_NOT_FOUND` | Unknown method |
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

### Request and possible replies

Request

```json
{
  "jsonrpc": "2.0",
  "id": 42,
  "method": "tabs.activate",
  "params": {
    "tabId": 17
  }
}
```

Success

```json
{
  "jsonrpc": "2.0",
  "id": 42,
  "result": {
    "activated": true
  }
}
```

Invalid parameters

```json
{
  "jsonrpc": "2.0",
  "id": 42,
  "error": {
    "code": -32602,
    "message": "Unknown web tabId"
  }
}
```

## 6. Method reference

| Method | Purpose |
|---|---|
| [`ping`](#ping) | Check API availability. |
| [`app.info`](#appinfo) | Read the browser version, API version and active ports. |
| [`tabs.list`](#tabslist) | List HTTP and HTTPS tabs across windows, excluding internal pages. |
| [`tabs.open`](#tabsopen) | Open an HTTP or HTTPS tab in the background by default. |
| [`tabs.close`](#tabsclose) | Close a tab by stable tabId. |
| [`tabs.activate`](#tabsactivate) | Activate a tab and its window. |
| [`nav.navigate`](#navnavigate) | Navigate a specific tab to an HTTP or HTTPS URL. |
| [`nav.back`](#navback) | Go back. |
| [`nav.forward`](#navforward) | Go forward. |
| [`nav.reload`](#navreload) | Reload a tab. |
| [`dom.snapshot`](#domsnapshot) | Read a filtered snapshot of DOM content, text and element IDs. |
| [`dom.query`](#domquery) | Query a CSS selector with pagination. |
| [`dom.inspect`](#dominspect) | Read one element and its safe state. |
| [`dom.findText`](#domfindText) | Find literal text in a document. |
| [`dom.waitFor`](#domwaitFor) | Wait locally for a selector, text or state for up to 6000 ms. |
| [`dom.click`](#domclick) | Click an existing element. |
| [`dom.fill`](#domfill) | Fill a regular text field. Password and file inputs are excluded. |
| [`dom.select`](#domselect) | Select a value in a native select control. |
| [`dom.scroll`](#domscroll) | Scroll the document or an element by up to 3000 pixels per call. |
| [`page.extract`](#pageextract) | Extract element text with pagination. |
| [`page.source`](#pagesource) | Read live HTML with password values removed. |
| [`page.screenshot`](#pagescreenshot) | Capture the viewport with fields and frames masked. |
| [`net.start`](#netstart) | Start bounded network, console and script monitoring. |
| [`net.log`](#netlog) | Read network events recorded since net.start. |
| [`net.responseBody`](#netresponseBody) | Read the body of a previously captured response. |
| [`cookies.list`](#cookieslist) | Read cookies for the current URL, including HttpOnly cookies. |
| [`cookies.set`](#cookiesset) | Set a cookie within the current URL's scope. |
| [`cookies.delete`](#cookiesdelete) | Delete a cookie for the current URL. |
| [`ai.chat`](#aichat) | Open ROOTED AI with a draft without sending it. |
| [`ai.status`](#aistatus) | Read panel and task status without conversation content. |
| [`events.subscribe`](#eventssubscribe) | Subscribe to events on this socket. |
| [`events.unsubscribe`](#eventsunsubscribe) | Unsubscribe on this WebSocket connection. |

### `ping`

Check API availability.

Signature: `ping(params) -> result`.

Parameters: empty object `{}`. Non-object params return `-32602`.

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "ping",
  "params": {}
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "pong": true,
    "time": 0
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "error": {
    "code": -32001,
    "message": "PERMISSION_DENIED"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Requires authentication and enabled Automation. No tab access.

### `app.info`

Read the browser version, API version and active ports.

Signature: `app.info(params) -> result`.

Parameters: empty object `{}`. Non-object params return `-32602`.

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "method": "app.info",
  "params": {}
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "result": {
    "name": "ROOTED",
    "version": "0.6.0",
    "apiVersion": 1,
    "port": 19377,
    "cdpPort": 0
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "error": {
    "code": -32001,
    "message": "PERMISSION_DENIED"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Excludes tokens, nonces and profile data.

### `tabs.list`

List HTTP and HTTPS tabs across windows, excluding internal pages.

Signature: `tabs.list(params) -> result`.

Parameters: empty object `{}`. Non-object params return `-32602`.

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 3,
  "method": "tabs.list",
  "params": {}
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 3,
  "result": {
    "active": 17,
    "tabs": [
      {
        "id": 17,
        "title": "Example",
        "url": "https://example.com/",
        "active": true
      }
    ]
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 3,
  "error": {
    "code": -32001,
    "message": "PERMISSION_DENIED"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Web tabs only. Internal, file and service pages are excluded.

### `tabs.open`

Open an HTTP or HTTPS tab in the background by default.

Signature: `tabs.open(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `url` | string | Yes | — | regex `^https?://` |
| `background` | boolean | No | `true` | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 4,
  "method": "tabs.open",
  "params": {
    "url": "https://example.com/",
    "background": true
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 4,
  "result": {
    "tabId": 18
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 4,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- HTTP(S) only. Omit credentials from URLs.
- Omitting background selects true in v1.

### `tabs.close`

Close a tab by stable tabId.

Signature: `tabs.close(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 5,
  "method": "tabs.close",
  "params": {
    "tabId": 17
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 5,
  "result": {
    "closed": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 5,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- A closed or stale tabId returns INVALID_PARAMS.

### `tabs.activate`

Activate a tab and its window.

Signature: `tabs.activate(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 6,
  "method": "tabs.activate",
  "params": {
    "tabId": 17
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 6,
  "result": {
    "activated": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 6,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Activates the owning window. Internal tabs are excluded.

### `nav.navigate`

Navigate a specific tab to an HTTP or HTTPS URL.

Signature: `nav.navigate(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `url` | string | Yes | — | regex `^https?://` |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 7,
  "method": "nav.navigate",
  "params": {
    "tabId": 17,
    "url": "https://example.com/docs"
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 7,
  "result": {
    "navigated": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 7,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- HTTP(S) without credentials only. Internal schemes and file URLs are rejected.

### `nav.back`

Go back.

Signature: `nav.back(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 8,
  "method": "nav.back",
  "params": {
    "tabId": 17
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 8,
  "result": {
    "navigated": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 8,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- History belongs to the specified web tab.

### `nav.forward`

Go forward.

Signature: `nav.forward(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 9,
  "method": "nav.forward",
  "params": {
    "tabId": 17
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 9,
  "result": {
    "navigated": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 9,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Closed or non-web tabs return INVALID_PARAMS.

### `nav.reload`

Reload a tab.

Signature: `nav.reload(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 10,
  "method": "nav.reload",
  "params": {
    "tabId": 17
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 10,
  "result": {
    "reloaded": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 10,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Closing the target never redirects this operation to the active tab.

### `dom.snapshot`

Read a filtered snapshot of DOM content, text and element IDs.

Signature: `dom.snapshot(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `offset` | integer | No | `0` | — |
| `limit` | integer | No | `18000` | — |
| `elementOffset` | integer | No | `0` | — |
| `elementsLimit` | integer | No | `100` | — |
| `includeHTML` | boolean | No | `true` | — |
| `htmlOffset` | integer | No | `0` | — |
| `htmlLimit` | integer | No | `16000` | — |
| `frameId` | string | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 11,
  "method": "dom.snapshot",
  "params": {
    "tabId": 17,
    "limit": 18000,
    "elementsLimit": 100,
    "includeHTML": true
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 11,
  "result": {
    "url": "https://example.com/",
    "text": "Example Domain",
    "elements": []
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 11,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Credential and file fields are redacted. Hidden secret nodes are omitted.
- HTML and elements have independent offsets and limits.

### `dom.query`

Query a CSS selector with pagination.

Signature: `dom.query(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `selector` | string | Yes | — | — |
| `offset` | integer | No | `0` | — |
| `limit` | integer | No | `20` | — |
| `frameId` | string | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 12,
  "method": "dom.query",
  "params": {
    "tabId": 17,
    "selector": "main a",
    "offset": 0,
    "limit": 20
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 12,
  "result": {
    "elements": [],
    "totalElements": 0
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 12,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- CSS selectors run inside the selected frame with bounded results and transient IDs.

### `dom.inspect`

Read one element and its safe state.

Signature: `dom.inspect(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `id` | integer | Yes | — | — |
| `includeValue` | boolean | No | `false` | — |
| `offset` | integer | No | `0` | — |
| `limit` | integer | No | `6000` | — |
| `frameId` | string | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 13,
  "method": "dom.inspect",
  "params": {
    "tabId": 17,
    "id": 42,
    "includeValue": false
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 13,
  "result": {
    "id": 1,
    "tag": "button",
    "text": "Continue"
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 13,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Refresh the snapshot or query after navigation. IDs belong to one document.
- Password and file values are never returned.

### `dom.findText`

Find literal text in a document.

Signature: `dom.findText(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `text` | string | Yes | — | — |
| `caseSensitive` | boolean | No | `false` | — |
| `offset` | integer | No | `0` | — |
| `limit` | integer | No | `20` | — |
| `frameId` | string | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 14,
  "method": "dom.findText",
  "params": {
    "tabId": 17,
    "text": "Example Domain",
    "caseSensitive": false
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 14,
  "result": {
    "matches": [],
    "totalMatches": 0
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 14,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Literal text search with pagination. Regular expressions are unsupported.

### `dom.waitFor`

Wait locally for a selector, text or state for up to 6000 ms.

Signature: `dom.waitFor(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `selector` | string | No | unset | — |
| `text` | string | No | unset | — |
| `state` | enum(visible, hidden, present, absent, ready) | No | unset | one of: `visible`, `hidden`, `present`, `absent`, `ready` |
| `timeoutMs` | integer | No | `4000` | ≥ 0; ≤ 6000 |
| `frameId` | string | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 15,
  "method": "dom.waitFor",
  "params": {
    "tabId": 17,
    "selector": "main",
    "state": "visible",
    "timeoutMs": 4000
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 15,
  "result": {
    "matched": true,
    "timedOut": false
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 15,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Specify a selector, text or state. The local timeout cannot exceed 6000 ms.

### `dom.click`

Click an existing element.

Signature: `dom.click(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `id` | integer | Yes | — | — |
| `frameId` | string | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 16,
  "method": "dom.click",
  "params": {
    "tabId": 17,
    "id": 42
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 16,
  "result": {
    "clicked": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 16,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Stale elements and protected surfaces are rejected without retargeting the action.

### `dom.fill`

Fill a regular text field. Password and file inputs are excluded.

Signature: `dom.fill(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `id` | integer | Yes | — | — |
| `value` | string | Yes | — | — |
| `frameId` | string | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 17,
  "method": "dom.fill",
  "params": {
    "tabId": 17,
    "id": 43,
    "value": "ROOTED"
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 17,
  "result": {
    "filled": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 17,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Only editable text controls are supported. Password and file fields are excluded.
- Navigation invalidates element IDs.

### `dom.select`

Select a value in a native select control.

Signature: `dom.select(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `id` | integer | Yes | — | — |
| `value` | string | Yes | — | — |
| `frameId` | string | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 18,
  "method": "dom.select",
  "params": {
    "tabId": 17,
    "id": 44,
    "value": "medium"
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 18,
  "result": {
    "selected": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 18,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Choose an existing option in a native select control.

### `dom.scroll`

Scroll the document or an element by up to 3000 pixels per call.

Signature: `dom.scroll(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `id` | integer | No | unset | — |
| `y` | integer | Yes | — | — |
| `frameId` | string | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 19,
  "method": "dom.scroll",
  "params": {
    "tabId": 17,
    "y": 800
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 19,
  "result": {
    "scrolled": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 19,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Limit each call to 3000 px. An optional id selects the container.

### `page.extract`

Extract element text with pagination.

Signature: `page.extract(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `id` | integer | Yes | — | — |
| `offset` | integer | No | `0` | — |
| `limit` | integer | No | `6000` | — |
| `frameId` | string | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 20,
  "method": "page.extract",
  "params": {
    "tabId": 17,
    "id": 1,
    "offset": 0,
    "limit": 6000
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 20,
  "result": {
    "text": "...",
    "nextOffset": null
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 20,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Text is bounded and paginated. Credential values are excluded.

### `page.source`

Read live HTML with password values removed.

Signature: `page.source(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `id` | integer | No | unset | — |
| `offset` | integer | No | `0` | — |
| `limit` | integer | No | `16000` | — |
| `frameId` | string | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 21,
  "method": "page.source",
  "params": {
    "tabId": 17,
    "offset": 0,
    "limit": 16000
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 21,
  "result": {
    "html": "<!doctype html>..."
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 21,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Live web tab HTML only. Sensitive values are removed or masked.

### `page.screenshot`

Capture the viewport with fields and frames masked.

Signature: `page.screenshot(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 22,
  "method": "page.screenshot",
  "params": {
    "tabId": 17
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 22,
  "result": {
    "mime": "image/jpeg",
    "image": "<base64>"
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 22,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Viewport only. Text inputs and frames are masked before capture.
- Binary callback data is encoded as base64 in JSON.

### `net.start`

Start bounded network, console and script monitoring.

Signature: `net.start(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 23,
  "method": "net.start",
  "params": {
    "tabId": 17
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 23,
  "result": {
    "started": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 23,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Monitoring starts on request. Earlier traffic is unavailable.

### `net.log`

Read network events recorded since net.start.

Signature: `net.log(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `offset` | integer | No | `0` | — |
| `limit` | integer | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 24,
  "method": "net.log",
  "params": {
    "tabId": 17,
    "offset": 0,
    "limit": 100
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 24,
  "result": {
    "entries": [],
    "nextOffset": null
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 24,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Only bounded events recorded after net.start are available.

### `net.responseBody`

Read the body of a previously captured response.

Signature: `net.responseBody(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `requestId` | string | Yes | — | — |
| `offset` | integer | No | `0` | — |
| `limit` | integer | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 25,
  "method": "net.responseBody",
  "params": {
    "tabId": 17,
    "requestId": "1234.56",
    "offset": 0,
    "limit": 60000
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 25,
  "result": {
    "body": "...",
    "base64Encoded": false
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 25,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Supply a captured requestId. The method cannot fetch arbitrary resources or files.

### `cookies.list`

Read cookies for the current URL, including HttpOnly cookies.

Signature: `cookies.list(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 26,
  "method": "cookies.list",
  "params": {
    "tabId": 17
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 26,
  "result": {
    "cookies": []
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 26,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Scope is the selected web tab URL. Automation tokens and DPAPI data are excluded.

### `cookies.set`

Set a cookie within the current URL's scope.

Signature: `cookies.set(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `name` | string | Yes | — | — |
| `value` | string | Yes | — | — |
| `path` | string | No | unset | — |
| `secure` | boolean | No | `false` | — |
| `httpOnly` | boolean | No | `false` | — |
| `sameSite` | enum(Strict, Lax, None) | No | unset | one of: `Strict`, `Lax`, `None` |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 27,
  "method": "cookies.set",
  "params": {
    "tabId": 17,
    "name": "demo",
    "value": "1",
    "path": "/",
    "secure": true,
    "sameSite": "Lax"
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 27,
  "result": {
    "set": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 27,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Chromium enforces tab URL scope and rejects invalid SameSite and Secure combinations.

### `cookies.delete`

Delete a cookie for the current URL.

Signature: `cookies.delete(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `tabId` | integer | Yes | — | ≥ 1 |
| `name` | string | Yes | — | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 28,
  "method": "cookies.delete",
  "params": {
    "tabId": 17,
    "name": "demo"
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 28,
  "result": {
    "deleted": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 28,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Deletes the named cookie within the current URL scope.

### `ai.chat`

Open ROOTED AI with a draft without sending it.

Signature: `ai.chat(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `text` | string | Yes | — | length 0…16000 |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 29,
  "method": "ai.chat",
  "params": {
    "text": "Compare the open tabs and summarize them."
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 29,
  "result": {
    "composed": true,
    "submitted": false
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 29,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Inserts up to 16000 bytes into the composer without sending.

### `ai.status`

Read panel and task status without conversation content.

Signature: `ai.status(params) -> result`.

Parameters: empty object `{}`. Non-object params return `-32602`.

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 30,
  "method": "ai.status",
  "params": {}
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 30,
  "result": {
    "visible": false,
    "ready": true,
    "unread": 0
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 30,
  "error": {
    "code": -32001,
    "message": "PERMISSION_DENIED"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Returns state and counters without messages, provider tokens or chat history.

### `events.subscribe`

Subscribe to events on this socket.

Signature: `events.subscribe(params) -> result`.

| Name | Type | Required | Default | Constraints |
|---|---|:---:|---|---|
| `events` | array<string> | Yes | — | entries 1…32 |
| `filters` | object | No | unset | — |

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 31,
  "method": "events.subscribe",
  "params": {
    "events": [
      "nav.completed",
      "shields.blocked"
    ],
    "filters": {
      "tabId": 17
    }
  }
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 31,
  "result": {
    "subscriptionId": "sub_..."
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 31,
  "error": {
    "code": -32602,
    "message": "INVALID_PARAMS"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Supply 1–32 recognized names. Each call replaces the connection's subscriptions.
- v1 filters by tabId, host and moduleId. Nonmatching events are dropped.

### `events.unsubscribe`

Unsubscribe on this WebSocket connection.

Signature: `events.unsubscribe(params) -> result`.

Parameters: empty object `{}`. Non-object params return `-32602`.

Request:

```json
{
  "jsonrpc": "2.0",
  "id": 32,
  "method": "events.unsubscribe",
  "params": {}
}
```

Success response:

```json
{
  "jsonrpc": "2.0",
  "id": 32,
  "result": {
    "unsubscribed": true
  }
}
```

Error example:

```json
{
  "jsonrpc": "2.0",
  "id": 32,
  "error": {
    "code": -32001,
    "message": "PERMISSION_DENIED"
  }
}
```

Applicable errors:

| Code | Name | Cause |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | Invalid parameter object, missing field or failed validation |
| -32000 | `RUNTIME_ERROR` | Tab closed, operation failed or timeout expired |
| -32001 | `PERMISSION_DENIED` | Automation disabled or permission missing |
| -32002 | `AUTH_ERROR` | Invalid token or authentication deadline exceeded |

Guards and limits:

- Clears subscriptions only for this WebSocket.

## 7. Push events

`events.subscribe` replaces this socket's subscriptions. `events.unsubscribe` clears them. Server notifications omit the ID. Treat payloads as data and ignore unknown fields. All filters must match. Compare tabId with payload.tabId, host with the exact case-insensitive hostname or the host from payload.url, and moduleId with payload.moduleId or id.

### `tabs.changed`

The tab list, order or selection changed.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "tabs.changed",
    "payload": {
      "active": 17,
      "windowId": 1,
      "reason": "activated"
    }
  }
}
```

### `nav.started`

Main-frame navigation started.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "nav.started",
    "payload": {
      "tabId": 17,
      "url": "https://example.com/docs",
      "host": "example.com",
      "mainFrame": true
    }
  }
}
```

### `nav.completed`

Navigation finished or failed.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "nav.completed",
    "payload": {
      "tabId": 17,
      "url": "https://example.com/docs",
      "host": "example.com",
      "httpStatus": 200,
      "errorCode": 0
    }
  }
}
```

### `download.started`

A download started.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "download.started",
    "payload": {
      "id": 9,
      "url": "https://example.com/file.zip",
      "suggestedName": "file.zip"
    }
  }
}
```

### `download.progress`

Download progress changed.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "download.progress",
    "payload": {
      "id": 9,
      "receivedBytes": 524288,
      "totalBytes": 1048576,
      "percent": 50
    }
  }
}
```

### `download.finished`

A download completed, was canceled or was interrupted.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "download.finished",
    "payload": {
      "id": 9,
      "state": "complete",
      "fullPath": "C:\\Users\\…\\Downloads\\RootedBrowser\\file.zip"
    }
  }
}
```

### `shields.blocked`

Shields blocked a request. The payload includes a category and count.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "shields.blocked",
    "payload": {
      "tabId": 17,
      "url": "https://tracker.example/pixel",
      "host": "tracker.example",
      "category": "tracker",
      "siteCount": 4
    }
  }
}
```

### `ai.state`

AI readiness, visibility, waiting or unread state changed.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "ai.state",
    "payload": {
      "visible": true,
      "ready": true,
      "running": false,
      "waiting": false,
      "unread": 0
    }
  }
}
```

### `modules.changed`

The module registry, status, badge or settings changed.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "modules.changed",
    "payload": {
      "revision": 12,
      "reason": "settings",
      "moduleId": "example.counter"
    }
  }
}
```

### `module.crashed`

A module worker exited or exceeded its initialization timeout.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "module.crashed",
    "payload": {
      "moduleId": "example.counter",
      "reason": "init-timeout",
      "timeoutMs": 5000
    }
  }
}
```

### `page.click`

The observing module received a click on a monitored page.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "page.click",
    "payload": {
      "tabId": 17,
      "url": "https://shop.example/item",
      "selector": "#buy",
      "tag": "button",
      "text": "Buy",
      "x": 120,
      "y": 340,
      "observerId": "obs-1",
      "targetModule": "example.mod"
    }
  }
}
```

### `page.input`

The observing module received throttled input. Passwords are masked.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "page.input",
    "payload": {
      "tabId": 17,
      "selector": "input[name=q]",
      "name": "q",
      "value": "laptop",
      "observerId": "obs-1"
    }
  }
}
```

### `page.change`

The observing module received a field, checkbox or selection change.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "page.change",
    "payload": {
      "tabId": 17,
      "selector": "#agree",
      "value": true
    }
  }
}
```

### `page.submit`

The observing module received a form action, method and fields.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "page.submit",
    "payload": {
      "tabId": 17,
      "action": "https://shop.example/login",
      "method": "post",
      "fields": [
        {
          "name": "login",
          "value": "user"
        }
      ]
    }
  }
}
```

### `page.resource`

The observing module received a resource load event.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "page.resource",
    "payload": {
      "tabId": 17,
      "url": "https://cdn.example/a.png",
      "type": "image",
      "status": 200,
      "mimeType": "image/png",
      "bytes": 1024
    }
  }
}
```

### `page.mutation`

Text matching a watched selector changed, such as a displayed price.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "page.mutation",
    "payload": {
      "tabId": 17,
      "selector": ".price",
      "texts": [
        "1 990 ₽"
      ],
      "previous": [
        "2 490 ₽"
      ]
    }
  }
}
```

### `popup.opened`

A site requested a popup or tab. The action records the interceptor decision.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "popup.opened",
    "payload": {
      "openerTabId": 17,
      "openerUrl": "https://site.example",
      "url": "https://accounts.example/login",
      "disposition": "popup",
      "action": "tab"
    }
  }
}
```

### `shields.overridden`

The owning module overrode a blocker decision.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "shields.overridden",
    "payload": {
      "url": "https://ads.example/a.js",
      "host": "site.example",
      "decision": "respond",
      "category": "ads"
    }
  }
}
```

### `cookies.changed`

Cookies changed for a URL tracked with cookies.watch.

```json
{
  "jsonrpc": "2.0",
  "method": "event",
  "params": {
    "name": "cookies.changed",
    "payload": {
      "url": "https://site.example",
      "added": [
        {
          "name": "sid",
          "value": "…"
        }
      ],
      "removed": [],
      "changed": []
    }
  }
}
```

### `tab.opened`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "tab.opened", "payload": {}, "ts": 0}}`.


### `tab.closed`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "tab.closed", "payload": {}, "ts": 0}}`.


### `tab.activated`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "tab.activated", "payload": {}, "ts": 0}}`.


### `tab.moved`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "tab.moved", "payload": {}, "ts": 0}}`.


### `chrome.layout.changed`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "chrome.layout.changed", "payload": {}, "ts": 0}}`.


### `chrome.window.state`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "chrome.window.state", "payload": {}, "ts": 0}}`.


### `chrome.focus`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "chrome.focus", "payload": {}, "ts": 0}}`.


### `system.changed`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "system.changed", "payload": {}, "ts": 0}}`.


### `ai.request.started`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.request.started", "payload": {}, "ts": 0}}`.


### `ai.request.user`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.request.user", "payload": {}, "ts": 0}}`.


### `ai.thinking.delta`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.thinking.delta", "payload": {}, "ts": 0}}`.


### `ai.thinking.final`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.thinking.final", "payload": {}, "ts": 0}}`.


### `ai.tool.call`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.tool.call", "payload": {}, "ts": 0}}`.


### `ai.tool.result`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.tool.result", "payload": {}, "ts": 0}}`.


### `ai.answer.delta`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.answer.delta", "payload": {}, "ts": 0}}`.


### `ai.answer.final`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.answer.final", "payload": {}, "ts": 0}}`.


### `ai.error`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.error", "payload": {}, "ts": 0}}`.


### `ai.summary.started`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.summary.started", "payload": {}, "ts": 0}}`.


### `ai.summary.completed`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.summary.completed", "payload": {}, "ts": 0}}`.


### `ai.subagent.started`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.subagent.started", "payload": {}, "ts": 0}}`.


### `ai.subagent.finished`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "ai.subagent.finished", "payload": {}, "ts": 0}}`.


### `media.play`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "media.play", "payload": {}, "ts": 0}}`.


### `media.pause`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "media.pause", "payload": {}, "ts": 0}}`.


### `media.ended`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "media.ended", "payload": {}, "ts": 0}}`.


### `media.seeked`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "media.seeked", "payload": {}, "ts": 0}}`.


### `widget.event`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "widget.event", "payload": {}, "ts": 0}}`.


### `design.changed`

Push payload: `{"jsonrpc": "2.0", "method": "event", "params": {"name": "design.changed", "payload": {}, "ts": 0}}`.

## 8. CDP / Playwright

Enable CDP separately and restart. ROOTED selects an available port starting at 9222 on 127.0.0.1. CDP grants local DevTools access without the Automation token. Disable it after testing.

```javascript
import { chromium } from 'playwright';
const port = Number(process.env.ROOTED_CDP_PORT || 9222);
const browser = await chromium.connectOverCDP(`http://127.0.0.1:${port}`);
for (const context of browser.contexts())
  for (const page of context.pages()) console.log(await page.title(), page.url());
// Calling browser.close() may close the user browser.
// Exit the client process to disconnect this session only.
process.exit(0);
```

## 9. Reliability and lifecycle

At startup ROOTED loads protected configuration, starts the loopback server and UI, scans modules and launches rooted_module_host.exe. Port zero signals a failed bind. The browser remains usable.

The network thread waits up to 60 seconds for UI callbacks. DOM waitFor has a 6000 ms limit. Stale targets fail without fallback to the active tab. Queued writes may complete after disconnect.

Shutdown closes clients with code 1001 and allows three seconds for client threads to finish. The module host receives a graceful stop first, followed by forced termination after 2000 ms if necessary. A Windows job object prevents orphan processes.

A worker exceeding 5000 ms during initialization is marked crashed and disabled. A host crash can disable all running modules when attribution is uncertain. After a broker failure, fix the cause and rescan or restart. The v1 host does not reconnect automatically.

State and storage use temporary files and atomic replacement. Storage is limited to 4 MiB per module. modules.log rotates at 1 MiB. Responses exclude the Automation token, host nonce and DPAPI plaintext.

## 10. Troubleshooting

| Symptom | Action |
|---|---|
| Connection refused | Check the enabled switch, actual nonzero port and local firewall. |
| Close 1008 | Check token whitespace and send authentication within three seconds. |
| HTTP 429 | Close unused WebSocket clients. |
| Invalid element | Refresh the snapshot after navigation and check the frame ID. |
| No events | Review the current subscription and filters. |
| Missing module host | Check modules.log, then rescan after resolving the error. |

## 11. Known limitations

The Windows x64 v1 transport supports IPv4 loopback only. No remote access, TLS, batches, fragmented frames or binary messages. Text payloads are limited to 8388608 bytes. Element IDs expire on navigation. Select frames within the same document session. Network monitoring begins at net.start and does not restore prior traffic. Screenshots cover the viewport with sensitive controls and frames masked.
