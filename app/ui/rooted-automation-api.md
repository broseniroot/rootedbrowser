# ROOTED Automation API v1

> Ниже сохранено руководство по базовому v1. Текущая сборка поддерживает v2: точный список методов, required-параметров, ограничений и событий возвращает `app.apiSchema` (params `{}`). В ответе есть `apiRevision`. Для модульного контракта передайте `{"surface":"module"}`; тот же контракт возвращает `system.list`.
>
> Единственный машинный источник — `api/rooted-api.source.json`; из него с проверкой native dispatch генерируются `api/rooted-api.catalog.json`, `rooted://app/rooted-api.catalog.json`, OpenAPI и справка. Старые текстовые примеры ниже не являются источником списка методов v2. OpenAPI описывает JSON-RPC в расширении `x-rooted-methods`, не обещает HTTP POST endpoint. Модульные permissions не требуются внешнему аутентифицированному клиенту; для расширенного чтения v2 отдельно нужны advanced external rights.

## Оглавление

1. [Архитектура и модель угроз](#1-архитектура-и-модель-угроз)
2. [Включение, порт и токен](#2-включение-порт-и-токен)
3. [Быстрый старт: JavaScript и Python](#3-быстрый-старт-javascript-и-python)
4. [Соединение и аутентификация](#4-соединение-и-аутентификация)
5. [JSON-RPC 2.0](#5-json-rpc-20)
6. [Справочник методов](#6-справочник-методов)
7. [Push-события и фильтры](#7-push-события-и-фильтры)
8. [CDP / Playwright](#8-cdp--playwright)
9. [Надёжность и жизненный цикл](#9-надёжность-и-жизненный-цикл)
10. [Troubleshooting](#10-troubleshooting)
11. [Известные ограничения](#11-известные-ограничения)

## 1. Архитектура и модель угроз

```text
external script ── WebSocket/JSON-RPC ──> 127.0.0.1:19377+ ──> ROOTED UI-thread dispatcher ──> tab/DOM/network/AI tools
rooted_module_host.exe ── token + private nonce ────────────────┘
```

Сервер bind'ится только на IPv4 loopback и проверяет peer address. Это не удалённый API. Но любой процесс текущего компьютера, получивший Automation token, может управлять web-вкладками, cookies и DOM. Храните токен как пароль, не пишите его в репозиторий и меняйте после подозрения на утечку.

Automation выключен по умолчанию. Аутентификация и тумблер — разные проверки: валидный token устанавливает личность клиента, а выключенный тумблер возвращает `-32001` для внешнего вызова. Внутренний module transport дополнительно требует одноразовый nonce, который UI и модульный JS не видят.

## 2. Включение, порт и токен

1. Откройте `rooted://automation` или Настройки → Automation API.
2. Включите WebSocket-сервер и сохраните. Изменение preferred port применяется после перезапуска ROOTED.
3. Нажмите **Показать** только когда копируете token. Страница не получает token до этого действия.
4. Используйте фактический endpoint из карточки статуса. Если preferred port занят, ROOTED пробует до 256 следующих портов и сохраняет выбранный `port` в DPAPI-защищённый `%LOCALAPPDATA%\Rooted\automation.json`.

Кнопка **Сменить токен** атомарно сохраняет новый token и закрывает все внешние клиенты close-frame `1008`; внутренний host продолжает работать только с актуальной конфигурацией текущего запуска.

## 3. Быстрый старт: JavaScript и Python

### JavaScript (Node 22+)

Сохраните как `quickstart.mjs`, задайте `ROOTED_TOKEN`, затем `node quickstart.mjs`. Код использует first-message auth, поэтому ему не нужен нестандартный WebSocket header.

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

Полная версия с timeout, push-events и корректным close: `examples/automation/node-jsonrpc.mjs`.

### Python 3.11+ без внешних пакетов

Файл `rooted_rpc.py` реализует handshake, masking, ping/pong, close и лимит 8 МиБ стандартной библиотекой. Сценарий использования:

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

Запускайте из `examples/automation`: `python rooted_rpc.py` выполняет собственный smoke scenario.

## 4. Соединение и аутентификация

- Endpoint: `ws://127.0.0.1:{port}`; protocol: `WebSocket + JSON-RPC 2.0`.
- Одновременно не более 4 внешних соединений. Пятый HTTP Upgrade отклоняется статусом `429 Too Many Requests`.
- Максимальный text message: 8388608 bytes. Fragmentation и binary messages в v1 не поддерживаются.
- Вариант A: отправьте `X-Rooted-Token` в HTTP Upgrade header. Вариант B: первым text frame отправьте `auth` не позже 3000 мс.
- Неверный/пропущенный token: JSON-RPC `-32002`, затем close `1008`. Partial frame также ограничен auth deadline.
- Клиентские frames обязаны быть masked, FIN=1, RSV=0. Сервер отвечает unmasked frames, поддерживает ping/pong и close. После auth idle-соединение остаётся открытым, но недописанный frame ограничен 10 секундами.
- Reconnect не автоматический: перечитайте фактический port, используйте exponential backoff и повторите auth. Не повторяйте mutating call автоматически без собственного idempotency guard.

Header-аутентификация (например, пакет `ws`):

```javascript
import WebSocket from 'ws';
const ws = new WebSocket('ws://127.0.0.1:19377', {headers:{'X-Rooted-Token':process.env.ROOTED_TOKEN}});
```

First-message auth:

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

Запрос содержит `jsonrpc: "2.0"`, уникальный для соединения string/integer `id`, method и object `params`. `params` другого типа даёт `-32602`. Batch arrays не поддерживаются. Вызов без `id` — notification: операция выполняется, ответ не отправляется.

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

```json
{
  "jsonrpc": "2.0",
  "id": 42,
  "result": {
    "activated": true
  }
}
```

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

| Код | Имя | Типовые причины |
|---:|---|---|
| -32601 | `METHOD_NOT_FOUND` | метод отсутствует в API v1 |
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Malformed envelope получает стандартный `-32600 INVALID_REQUEST`. Это transport-level дополнение к согласованным пяти API error codes.

## 6. Справочник методов

| Метод | Назначение |
|---|---|
| [`ping`](#ping) | Проверить доступность API. |
| [`app.info`](#appinfo) | Получить версию приложения, API и активные порты. |
| [`tabs.list`](#tabslist) | Получить HTTP(S)-вкладки всех окон без внутренних страниц. |
| [`tabs.open`](#tabsopen) | Открыть HTTP(S)-вкладку; по умолчанию в фоне. |
| [`tabs.close`](#tabsclose) | Закрыть вкладку по устойчивому tabId. |
| [`tabs.activate`](#tabsactivate) | Активировать вкладку и её окно. |
| [`nav.navigate`](#navnavigate) | Перейти на HTTP(S)-адрес в указанной вкладке. |
| [`nav.back`](#navback) | Перейти назад. |
| [`nav.forward`](#navforward) | Перейти вперёд. |
| [`nav.reload`](#navreload) | Перезагрузить вкладку. |
| [`dom.snapshot`](#domsnapshot) | Получить безопасный снимок DOM, текста и ID элементов. |
| [`dom.query`](#domquery) | Найти элементы CSS-селектором с пагинацией. |
| [`dom.inspect`](#dominspect) | Прочитать один элемент и его безопасное состояние. |
| [`dom.findText`](#domfindText) | Найти буквальный текст в документе. |
| [`dom.waitFor`](#domwaitFor) | Ждать selector/text/state локально до 6000 мс. |
| [`dom.click`](#domclick) | Нажать существующий элемент. |
| [`dom.fill`](#domfill) | Заполнить обычное текстовое поле; password/file запрещены. |
| [`dom.select`](#domselect) | Выбрать значение native select. |
| [`dom.scroll`](#domscroll) | Прокрутить документ или элемент не более чем на 3000 px за вызов. |
| [`page.extract`](#pageextract) | Извлечь текст элемента с пагинацией. |
| [`page.source`](#pagesource) | Прочитать live HTML без password-значений. |
| [`page.screenshot`](#pagescreenshot) | Снять редактированный viewport; поля и iframe замаскированы. |
| [`net.start`](#netstart) | Начать ограниченный мониторинг сети/console/scripts. |
| [`net.log`](#netlog) | Прочитать события сети, полученные после net.start. |
| [`net.responseBody`](#netresponseBody) | Прочитать тело уже захваченного ответа. |
| [`cookies.list`](#cookieslist) | Прочитать cookies текущего URL, включая HttpOnly. |
| [`cookies.set`](#cookiesset) | Установить cookie в области текущего URL. |
| [`cookies.delete`](#cookiesdelete) | Удалить cookie текущего URL. |
| [`ai.chat`](#aichat) | Открыть ROOTED AI и подставить текст без автоматической отправки. |
| [`ai.status`](#aistatus) | Получить состояние панели/задачи AI без содержимого диалога. |
| [`events.subscribe`](#eventssubscribe) | Подписаться на push-события текущего WebSocket. |
| [`events.unsubscribe`](#eventsunsubscribe) | Отменить подписку текущего WebSocket. |

### `ping`

Проверить доступность API.

Сигнатура: `ping(params) -> result`.

Параметры: пустой объект `{}`. Другой тип `params` возвращает `-32602`.

Запрос:

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "ping",
  "params": {}
}
```

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Не обращается к вкладкам; доступен после auth и проверки тумблера Automation.

### `app.info`

Получить версию приложения, API и активные порты.

Сигнатура: `app.info(params) -> result`.

Параметры: пустой объект `{}`. Другой тип `params` возвращает `-32602`.

Запрос:

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "method": "app.info",
  "params": {}
}
```

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Не раскрывает токен, nonce или содержимое профиля.

### `tabs.list`

Получить HTTP(S)-вкладки всех окон без внутренних страниц.

Сигнатура: `tabs.list(params) -> result`.

Параметры: пустой объект `{}`. Другой тип `params` возвращает `-32602`.

Запрос:

```json
{
  "jsonrpc": "2.0",
  "id": 3,
  "method": "tabs.list",
  "params": {}
}
```

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Возвращает только web-вкладки; `rooted://`, `chrome://`, `file://` и служебные поверхности исключены.

### `tabs.open`

Открыть HTTP(S)-вкладку; по умолчанию в фоне.

Сигнатура: `tabs.open(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `url` | string | да | — | regex `^https?://` |
| `background` | boolean | нет | `true` | — |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 4,
  "result": {
    "tabId": 18
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Только HTTP(S), без username/password в URL.
- Если `background` не передан, Automation v1 принудительно использует `true`; навигация асинхронна.

### `tabs.close`

Закрыть вкладку по устойчивому tabId.

Сигнатура: `tabs.close(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 5,
  "result": {
    "closed": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- `tabId` должен существовать; stale/закрытая вкладка даёт `INVALID_PARAMS`.

### `tabs.activate`

Активировать вкладку и её окно.

Сигнатура: `tabs.activate(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 6,
  "result": {
    "activated": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Активируется окно-владелец; внутренние вкладки не адресуются API.

### `nav.navigate`

Перейти на HTTP(S)-адрес в указанной вкладке.

Сигнатура: `nav.navigate(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `url` | string | да | — | regex `^https?://` |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 7,
  "result": {
    "navigated": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Только HTTP(S) без credentials; внутренние схемы и `file://` отклоняются.

### `nav.back`

Перейти назад.

Сигнатура: `nav.back(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 8,
  "result": {
    "navigated": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- История должна принадлежать указанной web-вкладке.

### `nav.forward`

Перейти вперёд.

Сигнатура: `nav.forward(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 9,
  "result": {
    "navigated": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Возвращает `INVALID_PARAMS`, если `tabId` закрыт или не является web-вкладкой.

### `nav.reload`

Перезагрузить вкладку.

Сигнатура: `nav.reload(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 10,
  "result": {
    "reloaded": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Не подменяет `tabId` активной вкладкой при закрытии цели.

### `dom.snapshot`

Получить безопасный снимок DOM, текста и ID элементов.

Сигнатура: `dom.snapshot(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `offset` | integer | нет | `0` | — |
| `limit` | integer | нет | `18000` | — |
| `elementOffset` | integer | нет | `0` | — |
| `elementsLimit` | integer | нет | `100` | — |
| `includeHTML` | boolean | нет | `true` | — |
| `htmlOffset` | integer | нет | `0` | — |
| `htmlLimit` | integer | нет | `16000` | — |
| `frameId` | string | нет | не задан | — |

Запрос:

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

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Credential/file-поля редактируются; скрытые секретные узлы не сериализуются.
- Результаты пагинируются; HTML и элементы имеют отдельные offsets/limits.

### `dom.query`

Найти элементы CSS-селектором с пагинацией.

Сигнатура: `dom.query(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `selector` | string | да | — | — |
| `offset` | integer | нет | `0` | — |
| `limit` | integer | нет | `20` | — |
| `frameId` | string | нет | не задан | — |

Запрос:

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

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- CSS selector исполняется внутри выбранного frame; результат ограничен и содержит transient element IDs.

### `dom.inspect`

Прочитать один элемент и его безопасное состояние.

Сигнатура: `dom.inspect(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `id` | integer | да | — | — |
| `includeValue` | boolean | нет | `false` | — |
| `offset` | integer | нет | `0` | — |
| `limit` | integer | нет | `6000` | — |
| `frameId` | string | нет | не задан | — |

Запрос:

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

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Element ID действителен только для текущего документа; после навигации получите новый snapshot/query.
- Значение password/file никогда не возвращается.

### `dom.findText`

Найти буквальный текст в документе.

Сигнатура: `dom.findText(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `text` | string | да | — | — |
| `caseSensitive` | boolean | нет | `false` | — |
| `offset` | integer | нет | `0` | — |
| `limit` | integer | нет | `20` | — |
| `frameId` | string | нет | не задан | — |

Запрос:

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

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Ищется буквальный текст, не регулярное выражение; выдача пагинируется.

### `dom.waitFor`

Ждать selector/text/state локально до 6000 мс.

Сигнатура: `dom.waitFor(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `selector` | string | нет | не задан | — |
| `text` | string | нет | не задан | — |
| `state` | enum(visible, hidden, present, absent, ready) | нет | не задан | одно из: `visible`, `hidden`, `present`, `absent`, `ready` |
| `timeoutMs` | integer | нет | `4000` | ≥ 0; ≤ 6000 |
| `frameId` | string | нет | не задан | — |

Запрос:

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

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Локальный таймаут жёстко ограничен 6000 мс; один из selector/text/state должен задавать условие.

### `dom.click`

Нажать существующий элемент.

Сигнатура: `dom.click(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `id` | integer | да | — | — |
| `frameId` | string | нет | не задан | — |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 16,
  "result": {
    "clicked": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Stale element и опасные служебные поверхности отклоняются; действие не ретаргетится автоматически.

### `dom.fill`

Заполнить обычное текстовое поле; password/file запрещены.

Сигнатура: `dom.fill(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `id` | integer | да | — | — |
| `value` | string | да | — | — |
| `frameId` | string | нет | не задан | — |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 17,
  "result": {
    "filled": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- `password` и `file` запрещены; только обычный редактируемый text-like control.
- После навигации element ID считается stale.

### `dom.select`

Выбрать значение native select.

Сигнатура: `dom.select(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `id` | integer | да | — | — |
| `value` | string | да | — | — |
| `frameId` | string | нет | не задан | — |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 18,
  "result": {
    "selected": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Только native `<select>` и существующее значение option.

### `dom.scroll`

Прокрутить документ или элемент не более чем на 3000 px за вызов.

Сигнатура: `dom.scroll(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `id` | integer | нет | не задан | — |
| `y` | integer | да | — | — |
| `frameId` | string | нет | не задан | — |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 19,
  "result": {
    "scrolled": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Один вызов ограничивается 3000 px; `id` опционально задаёт контейнер.

### `page.extract`

Извлечь текст элемента с пагинацией.

Сигнатура: `page.extract(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `id` | integer | да | — | — |
| `offset` | integer | нет | `0` | — |
| `limit` | integer | нет | `6000` | — |
| `frameId` | string | нет | не задан | — |

Запрос:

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

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Текст ограничен и пагинируется; credential-значения не входят в результат.

### `page.source`

Прочитать live HTML без password-значений.

Сигнатура: `page.source(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `id` | integer | нет | не задан | — |
| `offset` | integer | нет | `0` | — |
| `limit` | integer | нет | `16000` | — |
| `frameId` | string | нет | не задан | — |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 21,
  "result": {
    "html": "<!doctype html>..."
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Только live HTML web-вкладки; secret/password/file данные удаляются или редактируются.

### `page.screenshot`

Снять редактированный viewport; поля и iframe замаскированы.

Сигнатура: `page.screenshot(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |

Запрос:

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

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Только viewport; text inputs и iframe маскируются перед захватом.
- Ответ может быть бинарным callback и нормализуется в base64 JSON.

### `net.start`

Начать ограниченный мониторинг сети/console/scripts.

Сигнатура: `net.start(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 23,
  "result": {
    "started": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Наблюдение начинается только после вызова; прошлый трафик не восстанавливается.

### `net.log`

Прочитать события сети, полученные после net.start.

Сигнатура: `net.log(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `offset` | integer | нет | `0` | — |
| `limit` | integer | нет | не задан | — |

Запрос:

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

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Только события, захваченные после `net.start`; объём ответа ограничен.

### `net.responseBody`

Прочитать тело уже захваченного ответа.

Сигнатура: `net.responseBody(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `requestId` | string | да | — | — |
| `offset` | integer | нет | `0` | — |
| `limit` | integer | нет | не задан | — |

Запрос:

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

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Только уже захваченный `requestId`; нет произвольного сетевого запроса или чтения ФС.

### `cookies.list`

Прочитать cookies текущего URL, включая HttpOnly.

Сигнатура: `cookies.list(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 26,
  "result": {
    "cookies": []
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Область — URL выбранной web-вкладки; токены Automation/DPAPI не связаны с этим методом.

### `cookies.set`

Установить cookie в области текущего URL.

Сигнатура: `cookies.set(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `name` | string | да | — | — |
| `value` | string | да | — | — |
| `path` | string | нет | не задан | — |
| `secure` | boolean | нет | `false` | — |
| `httpOnly` | boolean | нет | `false` | — |
| `sameSite` | enum(Strict, Lax, None) | нет | не задан | одно из: `Strict`, `Lax`, `None` |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 27,
  "result": {
    "set": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Cookie ограничивается origin/URL вкладки; недопустимые SameSite/secure комбинации отклоняются Chromium.

### `cookies.delete`

Удалить cookie текущего URL.

Сигнатура: `cookies.delete(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `tabId` | integer | да | — | ≥ 1 |
| `name` | string | да | — | — |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 28,
  "result": {
    "deleted": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Удаляется имя cookie в области текущего URL, не весь профиль.

### `ai.chat`

Открыть ROOTED AI и подставить текст без автоматической отправки.

Сигнатура: `ai.chat(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `text` | string | да | — | длина 0…16000 |

Запрос:

```json
{
  "jsonrpc": "2.0",
  "id": 29,
  "method": "ai.chat",
  "params": {
    "text": "Сравни открытые вкладки и составь краткий итог"
  }
}
```

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Текст до 16000 байт только помещается в composer; автоматической отправки нет.

### `ai.status`

Получить состояние панели/задачи AI без содержимого диалога.

Сигнатура: `ai.status(params) -> result`.

Параметры: пустой объект `{}`. Другой тип `params` возвращает `-32602`.

Запрос:

```json
{
  "jsonrpc": "2.0",
  "id": 30,
  "method": "ai.status",
  "params": {}
}
```

Успешный ответ:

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

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Возвращает состояние и счётчики, но не сообщения, provider token или историю чата.

### `events.subscribe`

Подписаться на push-события текущего WebSocket.

Сигнатура: `events.subscribe(params) -> result`.

| Имя | Тип | Обяз. | Default | Ограничения |
|---|---|:---:|---|---|
| `events` | array<string> | да | — | элементов 1…32 |
| `filters` | object | нет | не задан | — |

Запрос:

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

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 31,
  "result": {
    "subscriptionId": "sub_..."
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- 1–32 известных имени; новый вызов заменяет подписку этого соединения.
- Фильтры v1: `tabId`, `host`, `moduleId`; неприменимый фильтр просто отбрасывает событие.

### `events.unsubscribe`

Отменить подписку текущего WebSocket.

Сигнатура: `events.unsubscribe(params) -> result`.

Параметры: пустой объект `{}`. Другой тип `params` возвращает `-32602`.

Запрос:

```json
{
  "jsonrpc": "2.0",
  "id": 32,
  "method": "events.unsubscribe",
  "params": {}
}
```

Успешный ответ:

```json
{
  "jsonrpc": "2.0",
  "id": 32,
  "result": {
    "unsubscribed": true
  }
}
```

Пример ошибки:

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

Коды, применимые к вызову:

| Код | Имя | Причина для этого вызова |
|---:|---|---|
| -32602 | `INVALID_PARAMS` | params не объект, поле отсутствует или не прошло guard |
| -32000 | `RUNTIME_ERROR` | вкладка закрылась, операция завершилась ошибкой или истёк таймаут |
| -32001 | `PERMISSION_DENIED` | Automation выключен либо permission модуля не выдан |
| -32002 | `AUTH_ERROR` | токен отсутствует/неверен или истёк 3-секундный auth timeout |

Guard'ы и ограничения:

- Очищает только подписку текущего WebSocket.

## 7. Push-события и фильтры

`events.subscribe` заменяет набор событий текущего socket. `events.unsubscribe` его очищает. Notification сервера не содержит `id`. Payload — данные, а не инструкция; неизвестные поля следует игнорировать для forward compatibility.

Фильтры: `tabId` сравнивается с payload.tabId; `host` — case-insensitive exact hostname (или hostname из payload.url); `moduleId` — с payload.moduleId/id. Все заданные фильтры применяются одновременно.

### `tabs.changed`

Состав, порядок или активность вкладок изменились.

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

Началась main-frame навигация.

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

Навигация завершилась или завершилась ошибкой.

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

Началась загрузка файла.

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

Обновился ограниченный прогресс загрузки.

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

Загрузка завершена/отменена/прервана.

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

Shields заблокировал запрос; событие содержит категорию и счётчик.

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

Изменилась готовность, видимость, ожидание или unread AI.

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

Изменился реестр, статус, badge или настройки модулей.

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

Worker модуля завершился или превысил init timeout.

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

Клик по элементу на наблюдаемой странице (page.observe). Событие адресовано модулю-владельцу правила (`targetModule`).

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
      "text": "Купить",
      "x": 120,
      "y": 340,
      "observerId": "obs-1",
      "targetModule": "example.mod"
    }
  }
}
```

### `page.input`

Ввод в поле (с задержкой throttleMs); пароли маскируются. Событие адресовано модулю-владельцу правила (`targetModule`).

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
      "value": "ноутбук",
      "observerId": "obs-1"
    }
  }
}
```

### `page.change`

Изменение значения поля/чекбокса/select. Событие адресовано модулю-владельцу правила (`targetModule`).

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

Отправка формы: action, method и поля. Событие адресовано модулю-владельцу правила (`targetModule`).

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

Загружен ресурс страницы (картинка, скрипт, XHR…). Событие адресовано модулю-владельцу правила (`targetModule`).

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

Изменился текст элементов watch-селектора (например, цена). Событие адресовано модулю-владельцу правила (`targetModule`).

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

Сайт открывает попап/новую вкладку; action — решение перехватчика. Событие адресовано модулю-владельцу правила (`targetModule`).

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

Модуль переопределил решение блокировщика. Событие адресовано модулю-владельцу правила (`targetModule`).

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

Изменились cookies наблюдаемого URL (cookies.watch). Событие адресовано модулю-владельцу правила (`targetModule`).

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

## 8. CDP / Playwright

CDP — отдельный opt-in switch, выключенный по умолчанию. ROOTED выбирает свободный `9222+`, добавляет `--remote-debugging-address=127.0.0.1` и применяет изменение только после перезапуска. **На CDP нет Automation token: локальный клиент получает полный DevTools-доступ.**

```javascript
import { chromium } from 'playwright';
const port = Number(process.env.ROOTED_CDP_PORT || 9222);
const browser = await chromium.connectOverCDP(`http://127.0.0.1:${port}`);
for (const context of browser.contexts())
  for (const page of context.pages()) console.log(await page.title(), page.url());
// Не вызывайте browser.close(): это может закрыть пользовательский браузер.
// Завершение процесса отключает только этот CDP client.
process.exit(0);
```

Поставляемый `examples/automation/playwright-cdp.mjs` отключается от CDP без уничтожения ROOTED и имеет finite timeout.

## 9. Надёжность и жизненный цикл

### Startup

Порядок: конфигурация/DPAPI → loopback WS thread → browser UI → scan модулей → `rooted_module_host.exe`. При занятом port bind пробует до 256 последовательных значений. Если ни один не доступен, runtime port остаётся `0`, UI показывает сервер как недоступный, браузер продолжает работу.

### Выполняющийся вызов

Network client thread ждёт UI callback не более 60 секунд. Закрытый/stale tab возвращает ошибку и никогда автоматически не подменяется активной вкладкой. DOM `waitFor` дополнительно ограничен 6000 мс. При разрыве socket работа уже поставленного mutating вызова может завершиться; поэтому reconnect не должен безусловно повторять его.

### Shutdown и token rotation

При закрытии ROOTED все WebSocket clients получают close `1001 Browser shutdown`; listener закрывается, server thread join'ится, client threads получают до 3 секунд на завершение. Module host останавливается раньше WS: named graceful-stop event, ожидание 2 секунды, затем `TerminateProcess`; Job Object с `KILL_ON_JOB_CLOSE` не оставляет host после браузера.

### Module timeout / crash и WS failure

JScript worker, не завершивший init за 5000 мс, получает crashed+disabled state, а browser и другие worker'ы продолжают работать. Зависший STA окончательно уничтожается вместе с host process. Если host аварийно завершается, browser watchdog не может надёжно назвать виновный worker, поэтому безопасно помечает все выполнявшиеся модули crashed+disabled, пишет `modules.log` и оставляет browser живым.

Если Automation server/socket прекращает работу, external clients получают EOF/close; module host теряет broker connection и завершается. Browser watchdog фиксирует это как host failure. Автоматического reconnect модулей в v1 нет: нажмите «Пересканировать»/перезапустите ROOTED после устранения причины.

### Персистентность

Automation config — DPAPI blob. Module state и storage пишутся через temporary file + atomic replace; storage одного moduleId ≤4 МиБ. `modules.log` ротируется при 1 МиБ. Ни один API response не возвращает Automation token, module nonce или DPAPI plaintext.

## 10. Troubleshooting

| Симптом | Проверка | Решение |
|---|---|---|
| `ECONNREFUSED` | Фактический endpoint и `port != 0` на `rooted://automation` | Включите API; используйте выбранный auto-port; проверьте локальный firewall |
| Close `1008` | Token, первый frame и 3 s deadline | Скопируйте token заново; не добавляйте пробелы; выполните auth первым сообщением |
| HTTP `429` при Upgrade | Уже четыре external sockets | Закройте забытый REPL/watch process |
| `-32001` | API выключен или module permission отсутствует | Включите API либо исправьте manifest и заново подтвердите модуль |
| `-32602` tab | `tabs.list` не содержит id | Получите свежий tabId; не используйте id после закрытия/перезапуска |
| DOM stale | Была navigation/reload | Выполните новый snapshot/query и используйте новые element IDs |
| CDP не подключается | CDP port применяется после restart | Сохраните switch, перезапустите ROOTED, возьмите фактический port |
| Port занят | В UI другой фактический port | Подключайтесь к фактическому port либо освободите preferred |

## 11. Известные ограничения

- Только Windows x64, IPv4 loopback, JSON-RPC v1; remote access/TLS/batches отсутствуют.
- Client frames без fragmentation; text payload до 8 МиБ; один call timeout 60 секунд.
- Element IDs transient; frame selection требует явного `frameId` и same-session document.
- Network log начинается после `net.start`, не является HAR и не перехватывает прошлый трафик.
- Screenshot — viewport, не full-page; credential controls и iframe маскируются.
- Module host v1 не reconnect'ится к перезапущенному WS автоматически.
- CDP deliberately не sandboxed и не защищён Automation token.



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
