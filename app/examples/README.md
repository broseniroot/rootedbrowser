# ROOTED Phase 6 examples

Все примеры входят в полный архив исходников и рассчитаны на Windows-сборку ROOTED с CEF 144.

## Automation API

1. Откройте `rooted://automation`, включите WebSocket API и скопируйте фактический порт/токен.
2. Не передавайте токен в аргументах командной строки или git.
3. Задайте переменные среды:

```powershell
$env:ROOTED_PORT = "19377"
$env:ROOTED_TOKEN = "<token from rooted://automation>"
```

### Node.js 22+

```powershell
node .\automation\node-jsonrpc.mjs
```

Сценарий проходит first-message auth, вызывает `app.info`, `tabs.list`, подписывается на два события и через 10 секунд отправляет нормальный close.

### Python 3.10+ без пакетов

```powershell
python .\automation\rooted_rpc.py
```

Клиент вручную проверяет WebSocket handshake/Sec-WebSocket-Accept, masking, frame limits, ping/pong и JSON-RPC errors. Класс `RootedRpc` можно импортировать в собственный сценарий.

### Playwright через CDP

Сначала включите CDP на `rooted://automation`, сохраните и перезапустите ROOTED. Возьмите фактический порт:

```powershell
$env:ROOTED_CDP_PORT = "9222"
node .\automation\playwright-cdp.mjs
```

Пример перечисляет страницы и завершает только CDP-клиент. Он намеренно не вызывает `browser.close()`, чтобы не закрыть пользовательский браузер.

## Модули

Скопируйте одну папку из `examples/modules` в `%LOCALAPPDATA%\Rooted\modules\`, откройте `rooted://modules`, нажмите **Пересканировать**, изучите permissions и включите модуль через native warning.

- `hello-world` — минимальный manifest + entry; пишет lifecycle в `modules.log` и показывает notification после main-frame navigation.
- `settings-counter` — обязательный settings demo: все пять типов controls, DOM snapshot, events, 4 MiB storage namespace и badge со счётчиком символов.
- `page-title-badge` — дополнительный пример чтения заголовка страницы.
- `privacy-headers` — дополнительный декларативный interceptor; native Shields всегда имеют приоритет.
- `newtab-night` — 20 строк ES5, только permission `design.scoped`: временный ночной фон новой вкладки. Отключение/краш/выгрузка снимают native-оверлей; пользовательский design.json не меняется. `module.exports.revert()` — необязательный ручной helper, не unload hook.

Новый или изменённый ИИ модуль остаётся disabled/untrusted. Включение возможно только пользователем.

## Offline validation

Из корня проекта:

```powershell
python ui-source\api_contract.py --check
python tests\regression_api_contract.py
node tests\regression_api_contract.mjs
node tests\regression_jscript_runtime.mjs
```

Для runtime-приёмки на Windows используйте `PHASE6-WINDOWS-ACCEPTANCE.md`.

## Runtime compatibility

Module entry files run in Windows JScript 5.8. Examples intentionally use ES5 syntax: `var`, classic functions, and no trailing commas. The Rooted bootstrap provides its own key enumeration and does not depend on `Object.keys`.
