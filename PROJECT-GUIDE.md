# ROOTED — проводник по проекту

**Это главный документ.** С него начинать любую работу, его обновлять, когда что-то меняется.
Если другой файл с ним расходится, прав этот (или код). Всё устаревшее лежит в [`docs/archive/`](docs/archive/) с пометкой «было, но не актуально».

| Нужно | Где |
|---|---|
| Что готово, что нет, что дальше | [`docs/PROJECT-STATUS.md`](docs/PROJECT-STATUS.md) |
| Ветки: какая для чего, куда коммитить, как сливать | [`docs/BRANCHES.md`](docs/BRANCHES.md) |
| OSR (всплывающие окна без окна Chromium) и нативные анимации: как устроено, план, проверка | [`docs/OSR-PLAN.md`](docs/OSR-PLAN.md), эталоны анимаций — [`docs/osr-demos/`](docs/osr-demos/README.md) |
| План установщика | [`docs/INSTALLER-PLAN.md`](docs/INSTALLER-PLAN.md) |
| **Где проект сейчас, что тестировать** | [`docs/PROJECT-STATUS.md`](docs/PROJECT-STATUS.md) — состояние и приёмка на Windows |
| Замечания владельца | [Проверка 8.9.10.19](docs/feedback/8.9.10.19/NOTES.md) и [история замечаний](docs/feedback/) |
| Виды ИИ-чата: референсы и требования к переделке (§9) | [`docs/AI-CHAT-STYLES-PLAN.md`](docs/AI-CHAT-STYLES-PLAN.md) |
| Редизайн служебных страниц | [`docs/SYSTEM-PAGES-REDESIGN-PLAN.md`](docs/SYSTEM-PAGES-REDESIGN-PLAN.md) |
| Документы по темам (открывать, когда берёшься за тему) | кодеки — [`docs/MEDIA-CODECS-PLAN.md`](docs/MEDIA-CODECS-PLAN.md), загрузки — [`docs/DOWNLOADS-STALL-ANALYSIS.md`](docs/DOWNLOADS-STALL-ANALYSIS.md), память — [`docs/MEMORY-USAGE-ANALYSIS.md`](docs/MEMORY-USAGE-ANALYSIS.md), модули — [`docs/MODULES-FREEDOM-PLAN.md`](docs/MODULES-FREEDOM-PLAN.md), визуализатор — [`docs/AUDIO-VISUALIZER-API.md`](docs/AUDIO-VISUALIZER-API.md) |
| Закрытые баг-репорты | [`docs/BUGS-8.9.9.8.md`](docs/BUGS-8.9.9.8.md) (исправлено в 8.9.9.9), [`reports/`](reports/) (r8949–r8955) |
| Справочники API для модулей и интеграций | [`app/docs/MODULE-API.md`](app/docs/MODULE-API.md), [`app/docs/AUTOMATION-API.md`](app/docs/AUTOMATION-API.md), [`app/docs/ROOTED-DESIGN-API.md`](app/docs/ROOTED-DESIGN-API.md) |
| Примеры модулей и клиентов | [`app/examples/`](app/examples/) |
| Старые ТЗ, отчёты, планы | [`docs/archive/`](docs/archive/) |

---

## 1. Что это за проект

ROOTED — браузер для **Windows 10/11 x64** на **CEF 144.0.34** (Chromium 144.0.7559.261). Ядро на C++17 (MSVC 2022, CMake).
Интерфейса Chrome нет: вкладки, омнибокс, меню, панели и все служебные страницы — свой HTML/CSS/JS, который отдаётся схемой `rooted://`.

- Имя exe: `rooted.exe` (не `root.exe`: оно занято CERN ROOT и старыми сигнатурами антивирусов).
- Бренд: **ROOTED**, продукт **ROOTED Browser**, AppUserModelID `Rooted.Browser`.
- Профиль: `%LOCALAPPDATA%\Rooted`.
- Версия **8.9.10.19** берётся из [app/src/version.h](app/src/version.h). Уборка репозитория версию не меняет.
- Номера ревизий `rXXXX` использовались до r8955 (8.9.5.5); теперь — только номер версии.

---

## 2. Как идёт работа

Основной репозиторий [broseniroot/rootedbrowser](https://github.com/broseniroot/rootedbrowser). Общая база разработки — `main`. Для задачи создаём короткоживущую ветку от свежей `origin/main`. Порядок слияния и возврата к 8.9.10.12 описан в [правилах веток](docs/BRANCHES.md). Старые решения и номера PR сохранены в [архиве](docs/archive/README.md).

1. Воспроизвести проблему на тестовых данных и добавить проверку. Не прикладывать реальные профили, переписку и ключи.
2. После правок `app/ui-source/` запускать `python app/ui-source/build.py app` из корня. Отслеживаемые результаты коммитить вместе с исходниками. После повторной генерации `git status --short` должен быть пустым.
3. Менять контракт в `app/api/rooted-api.source.json` вместе с диспетчером и справкой `app/docs/browser-help.source.json`. Команда `python app/ui-source/build.py app --update-api` обновит каталог и lock. Проверить diff.
4. Прогнать проверки ниже. В PR указать ревизию, результаты и отдельно то, что требует проверки на Windows. Версию поднимать при подготовке новой сборки для обновления.

---

## 3. Сборка и запуск (Windows)

Нужно один раз: Visual Studio 2022 (Desktop C++), CMake ≥ 3.21, Python 3, CEF SDK в `cef_engine/cef_binary_144.0.34+g8fc21c8+chromium-144.0.7559.261_windows64_minimal/` (в git не входит).

```powershell
python app\ui-source\build.py app                      # 1. UI и generated-файлы из исходников
cmake -S app -B build -G "Visual Studio 17 2022" -A x64  # 2. конфигурация (раз или после правки CMakeLists / логотипа)
cmake --build build --config Release -- /m             # 3. сборка (закрыть запущенный ROOTED, иначе LNK1104)
build\Release\rooted.exe                                # 4. запуск; ui\ и mcp\ копируются рядом с exe
```

- Шаг 2 раскодирует логотип `app/icons/rooted-logo.ico.b64` → `app/rooted-logo.ico` (только стандартная библиотека Python).
- Шаг 3 перед компиляцией сам запускает `build.py` (цель `rooted_resources`) и копирует CEF-файлы, `ui\` и `mcp\` в `build\Release`.
- `LNK4199` в выводе безвреден. В Git Bash писать `-- -m`, а не `/m`.
- Установщик есть (`installer/`, Inno Setup 6.7) и собирается в CI на Windows вместе с `rooted.exe` — так владелец и получает сборки. Подробно — [`docs/INSTALLER-PLAN.md`](docs/INSTALLER-PLAN.md) §13.

---

## 4. Тесты

Команды для Linux из корня проекта. Нужны Python 3.12, Node.js 22+, npm, g++, FFmpeg, ffprobe и заголовки libvpx и Opus (`libvpx-dev`, `libopus-dev` в Debian и Ubuntu).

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

- Отчёты лежат в `app/verification/<группа>/results.json`. Во время прогона не менять файлы приложения. Список `known_failures.txt` пуст. При падении сверить контракт и код до правки теста.
- [Linux CI](.github/workflows/checks.yml) проверяет генерацию и три группы при PR и обновлении main. В офлайн-группе компилируются отдельные C++ модули и тестовые программы. Браузерные проверки используют Chromium с имитацией нативных служб.
- `node app/tests/workspace_edge_browser.mjs` запускает установленный Edge на Windows и Chromium из Playwright на Linux. Для явного выбора задайте `ROOTED_TEST_BROWSER` с путём к исполняемому файлу.
- [Windows CI](.github/workflows/installer.yml) проверяет Release, Edge, сборку установщика, контрольную сумму, установку, запуск и удаление. Условия запуска указаны в [BRANCHES.md](docs/BRANCHES.md). Интерактивная приёмка на Windows описана в [замечаниях](docs/feedback/8.9.10.19/NOTES.md).

---

## 5. Карта репозитория

```
/
├── PROJECT-GUIDE.md        ← этот проводник
├── README.md               ← короткая витрина + ссылки
├── docs/
│   ├── PROJECT-STATUS.md   ← состояние: сделано / работает / дальше
│   ├── BRANCHES.md         ← ветки: какая для чего, куда коммитить, как сливать
│   ├── OSR-PLAN.md, osr-demos/ ← OSR и нативные анимации; HTML-эталоны анимаций
│   ├── INSTALLER-PLAN.md   ← установщик (Inno Setup 6)
│   ├── AI-CHAT-STYLES-PLAN.md, SYSTEM-PAGES-REDESIGN-PLAN.md, *-PLAN.md, *-ANALYSIS.md ← планы и разборы по темам
│   ├── BUGS-8.9.9.8.md     ← прошлый баг-репорт (закрыт в 8.9.9.9)
│   ├── feedback/<версия>/  ← замечания владельца по сборке + скриншоты (.svg с картинкой внутри)
│   ├── archive/            ← «было, но не актуально» (в т.ч. записи по версиям 8.9.6.0–8.9.9.8)
│   └── revisions/, notes/, drafts/ ← старьё r8933–r8955 (на него ссылаются комментарии в коде и тестах; не опираться)
├── reports/                ← отчёт r8955 и снимки, более ранние отчёты в docs/archive/reports/
├── installer/              ← установщик Inno Setup: rooted.iss, code/*.pas, lang/, tests/
├── tools/                  ← build_installer.ps1, stage_installer.py, installer_paths.py, installer-runtime.json, make_icons.py, patch_history.py;
│                             ci/ (шаги CI), codec/ (кодеки), stt/ (распознавание речи), windows/ (PowerShell-утилиты)
├── .github/workflows/      ← CI: checks.yml, installer.yml
└── app/                    ← весь браузер
    ├── CMakeLists.txt  rooted.rc  rooted.manifest  rooted.ico (исходный рисунок лого)
    ├── icons/              ← rooted-logo.ico.b64 (кастомный логотип текстом)
    ├── src/                ← C++ ядро (§6)
    ├── ui-source/          ← исходники интерфейса — ПРАВИТЬ ЗДЕСЬ (§7)
    ├── ui/                 ← сгенерированный интерфейс (build.py), в git; руками не править
    ├── mcp/                ← свои MCP-серверы (steam-mcp.mjs, zcode-mcp.mjs)
    ├── stt/                ← rooted_stt.exe (whisper.cpp) — локальная расшифровка голосового ввода
    ├── transfer-extension/ ← расширение переноса cookies/паролей для Chrome/Edge/Яндекса
    ├── api/                ← контракт API: rooted-api.source.json (правится) → catalog + lock (генерируются)
    ├── docs/               ← справочники Module/Automation/Design API, browser-help, JSON-схемы, примеры тем
    ├── examples/           ← примеры модулей и клиентов Automation API (Node, Python, Playwright)
    ├── tests/              ← тесты (§4)
    ├── tools/              ← generate_phase6_artifacts.py, phase6_docs.py (артефакты документации API)
    └── verification/       ← результаты прогонов тестов
```

В git не входят: `build/`, `cef_engine/`, `backups/`, `newdesign/`, `demos/`, `app/preview.html` (генерируется), `app/rooted-logo.ico` (генерируется). Архивы `app/ui/*.zip` генерирует `build.py`: в песочнице они меняются при каждой сборке, но не коммитятся — CI и CMake пересобирают их сами.

---

## 6. C++ ядро (`app/src/`): что где

| Область | Файлы | Что внутри |
|---|---|---|
| Вход и процесс | `rooted_main.cc`, `rooted_app.cc/.h`, `process_lifecycle.*` | `wWinMain`, ранние ключи (`--rnm-appbound`, `--rooted-uninstall-prepare`), один экземпляр (mutex + `WM_COPYDATA`: `url\|`, `tab\|`, `private\|`), динамическая иконка окна, CEF-инициализация, job object для дочерних процессов |
| OSR (8.9.10.12+) | `osr_surface.*` (общий класс: окно без Chromium-окна, vsync, ввод), `osr_popup.*` (меню/загрузки/щиты/confirm), `osr_motion.*` (нативный движок анимаций), `osr_ai.*` (снимки ИИ-чата), `osr_crt.*` (CRT при закрытии), `session_osr.*` (полоса сессии) | всё, что рисуется вне окон Chromium; выключатели `%LOCALAPPDATA%\Rooted\osr-*-off` — `docs/OSR-PLAN.md` §10 |
| Окно и вкладки | `shell.cc/.h` (самый большой), `panels.cc`, `tab_drag.*`, `context_menu.cc`, `omnibox.*` + `omnibox_policy.h` | окно без рамки, вкладки, раскладки, **диспетчер всех команд UI** (`UiCommandHandler::OnQuery`: проверка, с какой страницы пришла команда), попапы (DWM-скругление), ПКМ, перетаскивание вкладок, окно подсказок омнибокса |
| Схема `rooted://` | `scheme.cc/.h`, `appearance.cc` | белый список файлов, канонические адреса без `.html`, вшивание темы в `<head>` (без мигания) |
| Данные | `storage.cc/.h`, `private_store.h`, `chat_store.cc`, `memory_store.*`, `bookmark_html.h` | история, закладки, настройки, загрузки (JSON), DPAPI-хранилища |
| ИИ | `ai.cc/.h`, `ai_usage.cc`, `ai_panel_geometry.h`, `devtools.*`, `dom_tools.generated.h` | мост провайдеров и инструментов агента (основная логика агента — в JS, §7), токены, DevTools-инструменты |
| MCP | `mcp.cc/.h` | клиент stdio/HTTP, пресеты (GitHub, Gmail, Mail.ru, Telegram, Discord, Steam, ZCode), аккаунты, QR-вход, файлы и архивы, Node (свой из `runtime\node`, затем `PATH`) |
| Уведомления | `desktop_services.*`, `telegram_media.*` | Windows-уведомления, Telegram/Discord, управление чатом из Telegram |
| Блокировщик | `shields.*`, `filter/` | EasyList-движок, встроенные списки (реклама, трекеры, телеметрия Яндекса), состояние и счётчики |
| Automation / модули | `automation.*`, `modules.*`, `module_api_v2.*`, `module_ext.*`, `module_host_main.cc` (отдельный exe) | WS JSON-RPC + CDP, модули v1/v2, Override Registry, хуки, `page.observe`, `shields.override`, `popups` |
| Дизайн | `design.*`, `design_catalog.inc` | Design API: документ темы, профили, пресеты |
| Импорт и пароли | `import_wizard.*`, `import_transfer.inc`, `app_bound.*` (v20 — заморожено), `password_*.{cc,h}`, `device_auth.*` | импорт из браузеров, файл переноса, менеджер паролей, Windows Hello |
| Оболочка Windows | `jumplist.*`, `external_protocol.*`, `hotkeys.*`, `installer_integration.*`, `version.h` | jump list и ярлык «Пуск», внешние протоколы, хоткеи, интеграция с установщиком (аргумент `"%1"`, маркер профиля, ключ `Setup`, «браузер по умолчанию», иконки ярлыков) |
| Генерируемое | `*.generated.h` | **не править руками**, их пишет `build.py` / `api_contract.py` |

Все `.cc` должны быть перечислены в `app/CMakeLists.txt`.

**Ловушки C++** (каждую уже ловили):
1. В `base::BindOnce` — только лямбды без захвата `[]`, состояние передавать аргументами.
2. Строковые литералы > 16K символов MSVC не берёт — резать на куски.
3. `std::min/max` с `LONG` и `int` — нужен `static_cast<int>`.
4. У `Callback` реализовывать все чистые методы, включая `Success(const void*, size_t)`.
5. Forward-декларации — в глобальной области, не в анонимном namespace.
6. `storage.h` включать до первого использования `RootedStorage`.
7. Имена вроде `CopyImage` конфликтуют с WinAPI-макросами — переименовывать.
8. Исходники в UTF-8 без BOM (`/utf-8` в CMake), иначе кириллица превратится в кракозябры.
9. CEF 144: окна браузеров — `CEF_RUNTIME_STYLE_ALLOY`. `Content-Type` для HTML — голый `text/html`, без charset. `CloseBrowser` вкладки посреди сессии роняет процесс — закрытые вкладки обрабатываются особым путём (`shell.cc`).
10. `rooted.rc` прогоняется через препроцессор rc.exe: в подключаемых заголовках — include guard, не `#pragma once`.

---

## 7. Интерфейс (`app/ui-source/` → `app/ui/`)

`build.py` склеивает CSS/JS, собирает служебные страницы (меню, разделы настроек — прямо в `build.py`), проверяет контракт API и белый список ресурсов, генерирует `app/ui/*`, `app/src/*.generated.h` и `app/preview.html` (автономный предпросмотр с подменой нативного слоя через `preview.js`).

| Что | Файлы |
|---|---|
| Оболочка (вкладки, тулбар, омнибокс, закладки) | `app.js`, `chrome.css`, `omnibox*.js/css`, `omnibox-worker.js`, `omnibox-popup.*` |
| Общее для всех страниц | `common.js` (мост `R.json`/`R.query` к C++, **набор SVG-иконок** `paths`, тема), `common.css`, `module-design.js`, `design-api.js` (тема до первого кадра) |
| Служебные страницы | `pages.js` (логика всех `rooted://` разделов), разметка — в `build.py` (`SECTIONS`, `settings=…`), `phase6.*`, `workspace.css`, `notifications.*`, `notification-settings.html`, `mcp-settings.js`, `providers.*`, `password-manager.*`, `downloads*.{js,html}`, `shields*.{js,html}`, `design.*`, `design-page.js` |
| ИИ-панель | `ai.html/.css/.js` (основной агент), `ai-core.js`, `ai-runtime.js`, `agent-runtime.js` (подагенты), `ai-state.js`, `chat-view.js`, `model-catalog.js`, `model-picker.js`, `markdown-worker.js`, `drilldown.js`, `lightbox.js`, `greeting.js` |
| Страницы сайтов | `dom-tools.js` (инструменты агента внутри страниц), `password-fill.js`, `password-page-agent.js` |
| Новая вкладка | `newtab-base.html`, концепты — `newtab-concepts/` |
| Контракт API | `api_contract.py`, `api-contract.generated.js` |

**Правила UI:**
- Никаких эмодзи в интерфейсе: только линейные SVG из `common.js` (`paths`, `currentColor`). Новая иконка добавляется туда же.
- У вкладок `rooted://` своя иконка раздела (`app.js` `systemPageIcon`), у сайтов — их фавикон, пока страница грузится — спиннер.
- Новую нативную команду UI добавлять в `shell.cc` (с проверкой страницы-источника: «только из настроек», «не из ИИ») и заглушку — в `preview.js`.
- Новый файл в `app/ui/` добавлять в белый список `scheme.cc`, иначе `build.py` упадёт.
- Пункт навигации служебных страниц — в одном месте: `SECTIONS` в `build.py`.
- Тексты интерфейса — на русском.

---

## 8. Профиль (`%LOCALAPPDATA%\Rooted`)

| Файл/папка | Что |
|---|---|
| `history.json`, `bookmarks.json`, `settings.json`, `downloads.json`, `session.json` | история, закладки, настройки, загрузки, сессия |
| `design.json`, `design-profiles.json`, `boot-surface.txt` | активный дизайн, профили, цвет первого кадра |
| `ai-config.dpapi`, `ai-usage.dpapi`, `AIChats/`, `AIMemory/` | ключи провайдеров, токены, чаты, память агента (DPAPI) |
| `passwords.dpapi`, `notifications.dpapi` | пароли; токены Telegram/Discord (DPAPI) |
| `mcp.dat`, `mcp\<id>\`, `mcp\npm-cache\` | MCP: конфиг и секреты (DPAPI), рабочие папки, кэш npm |
| `modules/`, `modules-state.json`, `module-host-launch.dpapi`, `automation.json` | модули и Automation API |
| `filters/` (`ads.txt`, `trackers.txt`, `telemetry.txt`, `custom.txt`) | списки блокировщика |
| `dynamic-icons/` | иконки логотипа под текущую тему (для окна, ярлыков, jump list) |
| `.rooted-profile` | маркер профиля для установщика |
| кэш CEF, `debug.log` | данные Chromium, журнал |

DPAPI привязан к пользователю Windows: на другом ПК или под другим пользователем пароли и ключи не читаются.

---

## 9. Установщик (кратко)

Inno Setup 6, один полный офлайн-установщик со своим Node.js. По умолчанию «только для меня» (`%LOCALAPPDATA%\Programs\Rooted`, HKCU). При удалении данные по умолчанию сохраняются; удаляются только файлы из манифеста. Подписи кода нет.
- **Реализация** в `installer/rooted.iss`, режимы повторного запуска, безопасное удаление, сборка в CI на Windows (`.github/workflows/installer.yml` → `tools/ci/installer-ci.ps1`).

Подробно — [установщик](docs/INSTALLER-PLAN.md) и [состав лицензий](docs/THIRD-PARTY.md).

---

## 10. Решения владельца (не переигрывать без него)

- App-Bound v20 (новые Chrome/Edge): прямую расшифровку и обход проверки пути elevation-сервиса **не делаем**. Перенос — расширение + CSV.
- Подписи кода пока нет.
- Установщик — Inno Setup 6, per-user по умолчанию, данные при удалении сохраняются.
- Логотип везде кастомный (динамическая иконка), стандартного больше нет.
- Интерфейс без эмодзи.

---

## 11. Как обновлять документы

- Что-то сделали → правка `docs/PROJECT-STATUS.md` (сводка и ссылка на проверку версии).
- Поменялось устройство (новый файл, правило, команда сборки) → правка этого проводника.
- Документ устарел → переносим в `docs/archive/` с плашкой «было, но не актуально» и строкой в `docs/archive/README.md`. Не удаляем молча и не оставляем рядом с актуальными.
- Новые замечания владельца → пункт в `docs/PROJECT-STATUS.md` и подробно в `docs/feedback/<версия>/` (скриншоты рядом); большой список — отдельный `docs/BUGS-<версия>.md`.

