> **АРХИВ — было, но не актуально.** Причина: чек-лист приёмки фазы 6 (Automation/модули). Фаза принята; текущий список ручных проверок — docs/PROJECT-STATUS.md §5.
> Актуальное: [`PROJECT-GUIDE.md`](../../../PROJECT-GUIDE.md) и [`docs/PROJECT-STATUS.md`](../../PROJECT-STATUS.md). Прежний путь: `app/docs/PHASE6-WINDOWS-ACCEPTANCE.md`.

# ROOTED Phase 6 — Windows/MSVC/CEF acceptance

Этот чек-лист обязателен перед release sign-off. Он дополняет уже пройденные static, generated, security и Chromium preview проверки, но не заменяется ими.

## 1. Требования

- Windows 10/11 x64;
- Visual Studio 2022 с workload **Desktop development with C++**;
- CMake 3.21+;
- Windows 10/11 SDK;
- CEF `144.0.34+g8fc21c8+chromium-144.0.7559.261_windows64_minimal`;
- Python 3.10+ и Node.js 22+ для acceptance scripts.

Ожидаемая структура по умолчанию:

```text
work\
├─ senoos-phase6\
└─ cef_engine\
   └─ cef_binary_144.0.34+g8fc21c8+chromium-144.0.7559.261_windows64_minimal\
```

Если CEF расположен иначе, передайте абсолютный `-DCEF_ROOT=...`.

## 2. Чистая сборка

В **Developer PowerShell for VS 2022**:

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

При нестандартном пути CEF:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCEF_ROOT="C:\absolute\path\to\cef_binary_144..._windows64_minimal"
```

Acceptance criteria:

- конфигурация CMake завершается без error;
- `rooted` и `rooted_module_host` собираются;
- нет compiler/linker errors;
- рядом с `rooted.exe` присутствуют `rooted_module_host.exe`, CEF DLL/resources/locales и папка `ui`;
- warning, затрагивающий ABI, entry point, ignored libraries или CEF callback signature, фиксируется до продолжения.

Запишите commit и hashes:

```powershell
git rev-parse HEAD
Get-FileHash .\build\Release\rooted.exe -Algorithm SHA256
Get-FileHash .\build\Release\rooted_module_host.exe -Algorithm SHA256
```

## 3. Базовый запуск

1. Создайте резервную копию `%LOCALAPPDATA%\Rooted` или используйте отдельный Windows account/test profile.
2. Запустите `build\Release\rooted.exe`.
3. Убедитесь, что окно и обычная вкладка открываются без crash.
4. Откройте `rooted://automation`, `rooted://modules`, `rooted://settings`.
5. Проверьте DevTools console этих страниц: нет uncaught errors.
6. Перезапустите браузер и убедитесь, что настройки не повреждены.

## 4. Automation API

### UI и persistence

- по умолчанию внешний WebSocket выключен;
- token скрыт до явного действия пользователя;
- reveal/copy работают только в trusted UI;
- rotate token немедленно отключает старые clients;
- preferred port и фактический port отображаются корректно;
- изменение WS/CDP settings показывает корректный `restartRequired`;
- после restart настройки сохраняются.

### WebSocket

Включите внешний API и получите token только из `rooted://automation`:

```powershell
$env:ROOTED_PORT = "<actual port>"
$env:ROOTED_TOKEN = "<token from rooted://automation>"
python .\examples\automation\rooted_rpc.py
node .\examples\automation\node-jsonrpc.mjs
```

Проверьте:

- bind только на `127.0.0.1`;
- корректный Upgrade без token допустим, но первый JSON-RPC message обязан быть `auth`;
- неверный token и метод до auth приводят к policy close;
- auth позднее 3 секунд отклоняется;
- пятый внешний client получает HTTP 429;
- unmasked client frame, fragmented frame, RSV bits, non-canonical length и message >8 MiB отклоняются;
- authenticated idle connection не закрывается только из-за отсутствия трафика;
- incomplete frame закрывается примерно через 10 секунд;
- `events.subscribe`, filters, `events.unsubscribe` и push notifications работают;
- token отсутствует в logs, command line и crash text.

### CDP

После включения CDP и restart:

```powershell
$env:ROOTED_CDP_PORT = "<actual CDP port>"
node .\examples\automation\playwright-cdp.mjs
```

Проверьте подключение к существующим вкладкам. Скрипт не должен закрывать сам ROOTED. После выключения CDP и restart endpoint должен исчезнуть.

## 5. Modules

Скопируйте примеры в профиль:

```powershell
$modules = Join-Path $env:LOCALAPPDATA "Rooted\modules"
New-Item -ItemType Directory -Force $modules | Out-Null
Copy-Item -Recurse -Force .\examples\modules\hello-world $modules
Copy-Item -Recurse -Force .\examples\modules\settings-counter $modules
Copy-Item -Recurse -Force .\examples\modules\privacy-headers $modules
```

### Scan, trust и fingerprint

- все manifests сканируются без error;
- новый модуль disabled/untrusted;
- enable требует native warning и отдельный verification checkbox;
- Cancel не включает модуль;
- после подтверждения fingerprint сохраняется и модуль запускается;
- измените один byte в `main.js`, выполните rescan: trust и enabled должны сброситься;
- duplicate id и invalid/unknown fields показывают manifest error;
- entry, выходящий из module folder, отклоняется;
- duplicate permission/setting/select option отклоняется.

### Host lifecycle

Через Process Explorer/Task Manager убедитесь:

- untrusted JS не выполняется внутри `rooted.exe`;
- запускается отдельный `rooted_module_host.exe`;
- host находится в Job Object и завершается вместе с browser;
- остановка host не оставляет orphan process;
- runtime error/init timeout помечает модуль crashed и отключает его;
- browser остаётся жив после crash host;
- restart modules host восстанавливает только разрешённые runnable modules.

### Restricted runtime и broker

- `ActiveXObject`, `GetObject` и `WScript` недоступны module code;
- разрешённые synchronous ES5 object-param SDK calls работают;
- запрещённый permission возвращает error и не выполняет действие;
- events доставляются только подписанному модулю;
- storage изолирован по module id и ограничен 4 MiB;
- badge/notifications/settings/logs работают;
- `privacy-headers` меняет только разрешённые headers;
- `Host`, `Content-Length`, `Connection`, `Cookie` и другие защищённые headers не переписываются;
- Shields block имеет приоритет над module interceptor.

### Settings и persistence failure

Проверьте все controls `settings-counter` в `rooted://settings`:

- bool, select, number, color, string корректно рендерятся;
- значения сохраняются после restart;
- invalid select/color/type отклоняется;
- при read-only/недоступном profile state UI получает ошибку, а in-memory value, badge и enabled state откатываются.

### Delete

- Delete использует Recycle Bin;
- Cancel/ошибка не удаляет запись;
- после успешного перемещения module folder исчезает из UI;
- восстановление из Recycle Bin возможно.

## 6. AI skills и subagents

- skills menu загружает skills без duplicates;
- выбор skill добавляет корректный prompt/tools context;
- `modulesList`, `modulesReadCode`, `modulesAnalyzeCode` работают read-only;
- AI staging/write/create не включает и не доверяет модуль;
- существующие файлы восстанавливаются при частичном write failure;
- subagents по умолчанию выключены;
- max steps по умолчанию 20 и ограничен UI/runtime;
- child tool allowlist не шире parent allowlist;
- depth/children limits соблюдаются;
- Stop прекращает child work;
- child result возвращается родителю, но не получает скрытого доступа к token/host control.

## 7. Завершение и критерий GO

Сохраните:

- Windows version;
- VS/MSVC/CMake versions;
- CEF exact version;
- commit hash;
- hashes обоих EXE;
- build log;
- Automation Python/Node/CDP outputs;
- screenshots трёх Phase 6 страниц;
- описание любых отклонений.

**GO** разрешён только если:

- оба EXE собраны из final commit;
- native startup/shutdown прошёл без crash/orphan;
- Automation auth/framing/CDP smoke tests пройдены;
- module trust/fingerprint/host/settings/delete tests пройдены;
- критических/высоких дефектов нет.

До заполнения этого чек-листа допустимый статус: **source complete, Windows acceptance pending**.
