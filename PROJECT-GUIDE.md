# ROOTED — как устроен проект, как собирать, как работать с работником

## Что это

Браузер на CEF (Chromium Embedded Framework) 144, Windows x64, C++ + MSVC 2022. Своя оболочка (HTML/CSS/JS) поверх Chromium, без стандартного UI Chrome.

---

## СТАТУС-СНАПШОТ 2026-09-16 (читать первым)

### Кто такие «работник» и «интегратор»
- **Работник** — внешний ИИ-разработчик (GLM, Linux-песочница). Пишет фичи/фиксы, присылает архив
  ПОЛНОГО проекта (не диф) в `newdesign/senoos-rXXXX*.zip`. НЕ имеет Windows: собрать и запустить
  браузер не может, свои правки проверяет тестами и логикой.
- **Интегратор** (эта машина, владелец) — ставит архив работника, собирает MSVC, гоняет тесты,
  проверяет вживую, чинит интеграционные баги, пакует отчёты и review-архивы обратно.
- Правила обмена: архив работника ставится полной заменой `app/`; перед установкой — бэкап
  текущих исходников в `backups/`; ревизии нумеруются rXXXX.

### История последних ревизий
- **r8933–r8937** (работник) — архитектура менеджера паролей (page-agent, IPC, тулбар/ПКМ/подсказка).
  Не работало ничего: агент никогда не регистрировался (причина найдена в r8938).
- **r8938** (интегратор) — корневая причина: `ExecuteFunction` молча падал на границе C++→V8 при вызове
  фабрики агента с нативным аргументом. Фикс: нативный колбэк на `window.__rnmNativeSave` +
  самовызывающийся агент. Убраны кнопка паролей в тулбаре и пункт ПКМ; компактная подсказка
  (только для пустых полей). Отчёт: `newdesign/REPORT-PASSWORD-FILL-ROOTCAUSE-2026-09-15.md`.
- **r8939** (интегратор) — v20 App-Bound ЗАКОМЛЕНО: `app/src/app_bound.cc` в дереве, тихо деградирует,
  UAC из импорта убран. Решение владельца: обход проверки пути elevation-сервиса не делать.
- **r8940** (интегратор) — визуал импорта: настоящие иконки браузеров (App Paths → WIC → PNG data URI),
  причины ошибок строкой-примечанием вместо вертикальных столбиков, русский отчёт импорта,
  автоповтор скана при возврате на вкладку.
- **r8941–r8942** (работник) — реальные поисковые подсказки омнибокса (Google/Bing/DuckDuckGo),
  компактный попап подсказки, лист сессии без обрезки регионом, вкладка «Пароли» в дизайне,
  `OnBeforePopup` переписан (`AdoptPopupTab`): ссылки перестали уходить в новые вкладки без причины,
  `window.open` работает.
- **r8944** (работник) — summary больше не убивает чат: локальные checkpoint'ы без провайдера,
  3 попытки, salvage обрезанных ответов. Тест `agent_summary_offline.mjs` 13/13.
- **r8943** (работник) — «Спросить ИИ» по клику мыши: гейт `ChromeFocused` заменён на grace-механику
  `OmniboxAskAllowed(..., kChooseGraceMs)` (фокус уходит в нативное окно подсказки). В дереве с r8946.
- **r8946** (работник) — анимация сворачивания подсказки омнибокса (`OmniboxEaseClose`/`fold`),
  глава `manifest.settings` в справке Module API (109 методов), фиксы офлайн-регрессий
  (common.js без DOM, telegram-тест на новый контракт). Интегрировано + 2 MSVC-фикса интегратора:
  enum `CopyImage` конфликтовал с WinAPI (переименован в `CopyPicture`), отсутствовала forward-decl
  `systemValue`. Тесты: syntax 60/60, phase6_static 838/0, cc-фикстуры omnibox_policy/
  ai_panel_geometry/bookmark_html/password_csv/telegram_media/save_flow/security — PASS через cl.

### Известные проблемы (актуальные)
1. Шесть offline-тестов устарели после r8938 (ожидают тулбар/ПКМ/`password-fill.js`, которых больше
   нет): обновить сами тесты, код трогать не нужно.
2. GLM-провайдер: `HTTP 400 — credit insufficient balance` (баланс владельца) → чат падает на
   deepseek-v4-flash — именно под такие модели заточен r8944.
3. v20 App-Bound прямая расшифровка отложена; штатный путь — расширение + CSV (работает, проверено).
4. На этой машине: `BraveElevationService` Disabled; Edge ротирует CLSID (текущий …9767);
   Firefox-профиль без установленного firefox.exe → буква «F» вместо иконки (норма).

### Планы
- Установщик: Inno Setup 6 по ТЗ `newdesign/TZ-INSTALLER-2026-09-16.md` (per-user, ~110 МБ,
  uninstaller, галочки desktop/дефолт-браузер, подписи не будет).
- Обновить 6 устаревших offline-тестов под r8938-архитектуру.
- Отложено: v20 путь «а» (после решения владельца), автообновление, AppMutex в `wWinMain` (3 строки).

---


## Структура проекта

```
C:\Users\tobol\Desktop\SenoOS\
├── app/                    ← ВЕСЬ исходный код браузера
│   ├── CMakeLists.txt      ← CMake-конфиг (все .cc файлы перечислены здесь)
│   ├── rooted.rc           ← Ресурсы (иконка)
│   ├── rooted.ico          ← Иконка exe
│   ├── src/                ← C++ исходники (43 файла)
│   │   ├── rooted_main.cc        ← точка входа (wWinMain)
│   │   ├── shell.cc / shell.h    ← главное окно, вкладки, тулбар, все хендлеры
│   │   ├── storage.cc / .h       ← история, закладки, настройки (JSON в профиле)
│   │   ├── scheme.cc             ← rooted:// схема (whitelist всех HTML/ресурсов)
│   │   ├── ai.cc / .h            ← ИИ-ядро: провайдеры, стриминг, инструменты агента
│   │   ├── panels.cc             ← AI-панель, загрузки, контекстное меню
│   │   ├── context_menu.cc       ← ПКМ-меню
│   │   ├── tab_drag.cc / .h      ← drag-and-drop вкладок
│   │   ├── process_lifecycle.cc/h← жизненный цикл процессов, Job Object
│   │   ├── automation.cc / .h    ← WS-сервер Automation API
│   │   ├── modules.cc / .h       ← Module API (система модулей)
│   │   ├── module_api_v2.cc/h    ← Module API v2 (mount, scoped, registry)
│   │   ├── module_host_main.cc   ← отдельный exe для изоляции модулей
│   │   ├── design.cc / .h        ← Design API (темы, пресеты, профили)
│   │   ├── appearance.cc         ← оформление (имя, анимации)
│   │   ├── chat_store.cc         ← хранилище чата (DPAPI)
│   │   ├── ai_usage.cc           ← счётчик токенов
│   │   ├── hotkeys.cc / .h       ← хоткей-менеджер
│   │   ├── import_wizard.cc / .h ← импорт из других браузеров
│   │   ├── devtools.cc / .h      ← DevTools-окно
│   │   ├── desktop_services.cc/h ← уведомления (Windows/TG/Discord)
│   │   ├── filter/               ← Ф4 блокировщик (Shields)
│   │   ├── memory_store.cc/h     ← память агента (DPAPI)
│   │   ├── private_store.h       ← DPAPI-хелпер
│   │   └── *.generated.h         ← автогенерируемые (каталог, справка, DOM-скрипт)
│   ├── ui/                 ← ГОТОВЫЙ HTML/CSS/JS (копия ui-source после build.py)
│   ├── ui-source/          ← ИСХОДНИКИ интерфейса (редактировать здесь)
│   │   ├── build.py        ← генератор: ui-source → ui (ОБЯЗАТЕЛЬНО запускать после правок)
│   │   ├── common.css      ← общие стили (токены, палитра, сайдбар, футер)
│   │   ├── app.css         ← стили тулбара/вкладок
│   │   ├── chrome.css      ← стили chrome (тулбар, кнопки, бейдж щита)
│   │   ├── newtab-base.html← база новой вкладки (инлайн, self-contained)
│   │   ├── ai.css / ai.html / ai.js ← ИИ-панель
│   │   ├── design.css / design.html / design-page.js ← Design Center
│   │   ├── common.js / app.js ← общая логика, тулбар, вкладки
│   │   ├── dom-tools.js    ← DOM-инструменты (инжектится в страницы)
│   │   ├── chat-view.js / ai-core.js / ai-state.js ← рендер чата
│   │   ├── model-catalog.js / model-picker.js ← каталог моделей
│   │   ├── providers.js / providers.html / providers.css ← провайдеры
│   │   ├── greeting.js     ← приветствие (время суток + имя)
│   │   ├── markdown-it.min.js ← markdown-рендер
│   │   ├── drilldown.js / lightbox.js ← drill-down и зум фото
│   │   ├── assets/         ← логотипы
│   │   └── vendor/         ← markdown-it лицензия
│   ├── docs/               ← документация API + схемы + примеры
│   ├── api/                ← JSON-каталог методов
│   ├── examples/           ← примеры модулей + клиенты (Node/Python)
│   ├── tests/              ← тесты (Playwright, static checks)
│   └── tools/              ← утилиты (генератор каталога, build-review)
├── cef_engine/             ← CEF SDK (не трогать)
├── build/                  ← сборка (не в git)
├── backups/                ← бэкапы + ТЗ + отчёты
└── newdesign/              ← архивы работника (последние)
```

---

## Профиль браузера

```
%LOCALAPPDATA%\Rooted\
├── history.json           ← история
├── bookmarks.json         ← закладки
├── settings.json          ← настройки
├── session.json           ← сессия (вкладки)
├── ai-config.dpapi        ← ключи ИИ-провайдеров (DPAPI)
├── ai-usage.dpapi         ← счётчик токенов (DPAPI)
├── passwords.dpapi        ← пароли (DPAPI, если реализовано)
├── notifications.dpapi    ← токены TG/Discord (DPAPI)
├── AIChats/               ← история чата (DPAPI)
├── AIMemory/              ← память агента (DPAPI)
├── modules/               ← загруженные модули
├── filters/               ← пользовательские списки блокировщика
├── design-profiles.json   ← профили Design API
└── design.json            ← активный дизайн
```

---

## Сборка

```powershell
# 1. Генерация UI из исходников (после КАЖДОЙ правки ui-source)
python app\ui-source\build.py app

# 2. Конфигурация (один раз или после смены CMakeLists)
cmake -S app -B build -G "Visual Studio 17 2022" -A x64

# 3. Сборка
cmake --build build --config Release

# 4. Запуск (exe ищет ui/ рядом с собой)
build\Release\rooted.exe
```

**CEF SDK**: `cef_engine/cef_binary_144.0.34+g8fc21c8...minimal/` В КОРНЕ репозитория — не трогать.
**LNK4199** в выводе — безвредно, игнорировать.

---

## Важные правила (чтобы не ломать)

### C++ ловушки (все уже раз ловили)
1. **Capturing-лямбды в base::Bind запрещены** — только пустые `[]`. State через аргументы.
2. **Строковые литералы >16K символов** — сегментировать (raw-string chunks ≤2048 Unicode).
3. **LONG vs int в std::min/max** — static_cast<int>.
4. **Все чистые методы Callback** — включая бинарный `Success(const void*, size_t)`.
5. **Forward-декларации** — в глобальной области, НЕ в anonymous namespace.
6. **storage.h** — включать ДО первого использования RootedStorage.

### UI-правила
1. **build.py запускается после КАЖДОЙ правки ui-source** — иначе ui/ не обновится.
2. **Новые навигационные ссылки** — добавлять в ОДНОМ месте (build.py sidebar() ИЛИ все самодостаточные страницы). Сейчас два места — это已知 баг.
3. **browser-help.json обновлять вместе с фичей** — иначе ИИ отвечает «не знаю».
4. **Архив работнику** = src + ui-source + ui + docs + api + examples + tests + tools + include CEF + ТЗ + отчёт. Без exe/dll/куки/профиля.

### Процесс работы с работником
1. Ты тестируешь → находишь баг → описываешь → я собираю gap-отчёт → пакуешь архив → отправляешь.
2. Работник присылает архив с фиксами → я ставлю, собираю, тестирую → если баги, чиню → пакую обратно.
3. Каждый архив работника — ПОЛНЫЙ проект (не диф), устанавливается полной заменой src/ui-source/ui/docs.

---

## Фазы проекта (текущий статус)

| Фаза | Статус | Что осталось |
|---|---|---|
| Ф0-Ф1 | ✅ | — |
| Ф2 Данные | 🟡 ~80% | приватные окна, пароли DPAPI, SQLite |
| Ф3 AI-ядро | 🟢 ~95% | живые смоуки провайдеров |
| Ф4 Shields | ✅ | автозагрузка EasyList |
| Ф5 Кастомизация | ✅ | — |
| Ф6 Автономность | 🟢 ~90% | живые тесты media/memory/hooks |
| Ф7 Импорт+Хоткеи+Загрузки | ✅ | — |
| Ф7 Безопасность | 🔴 | sandbox, Crashpad, H.264 |
| Ф8 Релиз | 🔴 | установщик — Inno Setup 6, ТЗ готово (newdesign/TZ-INSTALLER-2026-09-16.md); CI; подписи не будет (решение владельца) |

---

## Известные баги (не исправлены)

1. **Мигание темы** — chrome-фрейм применяет тему после рендера (FOUC). Решение: inline-тема в `<head>`.
2. **Вкладки уезжают при AI-панели** — tabstrip overflow при узком окне.
3. **Скроллбар на newtab при низкой высоте** — нужны компактные тире до 480px.
4. **ai.raw.complete / subagent.spawn** — незавершённые (нужен provider bridge).
