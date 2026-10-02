> **АРХИВ — было, но не актуально.** Причина: ТЗ Module API v2 — выполнено. Актуальный справочник — app/docs/MODULE-API.md.
> Актуальное: [`PROJECT-GUIDE.md`](../../../PROJECT-GUIDE.md) и [`docs/PROJECT-STATUS.md`](../../PROJECT-STATUS.md). Прежний путь: `app/docs/TZ-MODULE-API-V2.md`.

# ТЗ: Module API v2 + расширение Automation API — «полный программный доступ» (SenoOS/ROOTED)

База: phase6-final (все 4 стадии Ф6 приняты владельцем). Всё ниже — согласованные требования владельца.
Главный принцип v2: **модуль может всё, что умеет сам браузер**, но всё его влияние на браузер
живёт в **Override Registry** и привязано к жизни модуля: выключил/крашнулся/удалил — браузер
автоматически откатился к пользовательскому состоянию. Ничего из v2 не пишет в персистентные
данные пользователя (design.json, settings, закладки) — только override-слой.

---

## 0. Архитектурный фундамент (сначала это, всё остальное на нём)

### 0.1 Override Registry (ядро v2)
- В браузерном процессе (рядом с modules.cc): реестр `module_id → список override-записей`
  (in-memory, НЕ персистится).
- Запись: `{type, target, payload, order}`. Типы: `ui.mount`, `design.patch`, `chrome.layout`,
  `nav.intercept`, `event.tap`, `ai.pref`.
- Жизненный цикл: при `modules.unload(id)` / краше / disable / удалении → `Registry.Remove(id)`
  → браузер применяет откат (перегенерировать затронутые страницы/Layout, откатить design overlay).
- Несколько модулей меняют одно и то же → применяется в порядке загрузки модулей (order),
  последний побеждает; в rooted://modules видно, КТО чем владеет (колонка «Overrides»).
- Лог: каждая запись/откат → modules.log.

### 0.2 Канал исполнения
- Всё через существующий приватный WS (module_host ↔ automation.cc RPC-диспетчер). Новые методы
  v2 добавляются в RootedModulesRpc (модули) и опционально дублируются в Automation API v2
  (внешние клиенты, если владелец включит «расширенные права внешних клиентов» — по умолчанию OFF).
- JS-код модулей по-прежнему исполняется ТОЛЬКО в rooted_module_host.exe. Браузер отдаёт
  модулю данные и выполняет декларативные инструкции (mount/intercept/design patch) —
  произвольный JS модуля в браузерном процессе не исполняется никогда. Это сохраняет
  crash-изоляцию, которую мы уже имеем.

### 0.3 Разделение документации (обязательное)
- `docs/MODULE-API.md` — всё для модулей (v2 поверх v1, v1-методы помечены как v1).
- `docs/AUTOMATION-API.md` — внешний WS/JSON-RPC (v1 + помеченные v2-методы с правами).
- `docs/DESIGN-API.md` — уже есть, дополнить разделом «Module scoped overrides».
- `docs/EVENTS.md` — ЕДИНЫЙ каталог событий (сейчас события размазаны): источник, payload,
  фильтры, кто может подписаться. Каждое событие с примером payload.
- Требование качества — как в Стадии 4 ТЗ Ф6 (примеры прогнаны, раздел «известные ограничения»,
  troubleshooting). Доки доступны из rooted://automation / rooted://modules / rooted://design.

---

## 1. ui.* v2 — монтирование во внутренние страницы (закрывает «newtab.registerWidget»)

### 1.1 Механика (как это работает внутри)
- Модуль декларативно регистрирует маунт: `ui.mount(page, slot, payload)`.
- Браузер держит Registry-запись; при загрузке внутренней страницы после DOMContentLoaded
  инжектит одним вызовом CefFrame::ExecuteJavaScript: контейнер
  `<div data-rooted-module="<id>" data-slot="...">` + HTML + `<style scoped>` + опциональный JS.
- Выгрузка модуля → браузер инжектит скрипт удаления всех `[data-rooted-module="<id>"]`
  на открытых страницах; новые загрузки страниц маунт не получают.
- JS виджета исполняется В КОНТЕКСТЕ страницы rooted://app (trusted). Чтобы модуль мог
  реагировать на клики: его JS получает мини-мост `rootedModule.emit(eventName, data)` →
  событие в хост модуля (обратно по WS). Произвольный fetch/XHR внутри виджета — ЗАПРЕЩЁН
  (CSP rooted://app уже блокирует; это документируем как фичу: сеть только через модульный API).

### 1.2 Слоты (фиксированный список v2, расширяемый)
`newtab.top`, `newtab.hero.after`, `newtab.search.before/after`, `newtab.quickaccess.before/after`,
`newtab.footer.before`, `sidebar.bottom`, `page.header.after`, `page.footer.before`,
`settings.section.after:<sectionId>`, `history.row.menu`, `downloads.row.menu`,
`ai.composer.before/after`, `ai.panel.footer` — все существующие внутренние страницы:
newtab, settings, design, automation, modules, history, bookmarks, downloads, shields.

### 1.3 Методы
- `ui.mount({page, slot, html, css, js})` → mountId. Лимиты: html/css/js ≤ 256 КиБ суммарно.
- `ui.unmount(mountId)` / `ui.unmountAll()` (свой).
- `newtab.registerWidget({slot, title, html, js, settings})` — сахар: то же mount + авто-рамка
  карточки в стиле ROOTED + регистрация settings-секции виджета.
- Важно: HTML вставляется как trusted-разметка (модуль доверенный — это его право), НО
  `<script src>`/`@import`/сетевые URL внутри вырезаются (сеть только через модульный API),
  inline `<script>` исполняется. Пароли/file-input в виджетах запрещены (фильтр на инжекте).

### 1.4 Ограничения (честно в доки)
- Виджет не получает доступ к DOM страницы вне своего контейнера (изолирован data-атрибутом
  и тем, что инжект не даёт root-селекторов).
- Виджет не может читать значения полей страницы (в т.ч. omnibox) — это только через
  dom.* методов своего permission, и никогда для password.

---

## 2. system.* — системные переменные (закрывает «name и подобное, кроме ключей»)

### 2.1 Каталог (system.list возвращает описания; всё read-only)
`app.version`, `app.apiVersion`, `profile.path` (без содержимого), `user.name` (настройка
«Как к вам обращаться»), `theme.current`, `theme.accent`, `chrome.position` (top/left/right),
`tabs.count`, `tabs.active`, `window.size`, `window.state`, `language`, `motion`,
`shields.enabled`, `shields.blockedTotal`, `automation.enabled/port/clients`, `modules.loaded`,
`ai.model`, `ai.effort`, `ai.mode`, `ai.provider` (имя, БЕЗ ключа), `ai.usage` (счётчики),
`downloads.count`, `history.count`, `bookmarks.count`.

### 2.2 Правила
- `system.get(name)`; неизвестное имя → -32602 с подсказкой «см. system.list».
- Запрещены к выдаче в system.* (auto-deny): имена переменных, содержащие
  token/key/secret/password — это ключи провайдеров и токен Automation API. Список —
  статический, не эвристика.
- ВАЖНО, чтобы не путать: cookies.* методы (list/set/delete, включая HttpOnly) это НЕ
  касается — полный доступ остаётся, как и было. Ограничение только про каталог системных
  переменных system.get/system.list, а не про работу с куки.
- Нейтральные системные переменные (имя пользователя, тема, счётчики и т.д.) — открыты полностью.
- `system.watch(name)` → событие `system.changed` при изменении переменной.

---

## 3. ai.* v2 — полный контроль ИИ-чата

### 3.1 Управление (модуль может менять UI-состояние чата)
- `ai.chat.send({text, attachments?, model?, effort?, autoSend:true})` — вставить И сразу
  отправить (сейчас есть только ai.chat с подстановкой). `autoSend:false` → черновик.
- `ai.model.list()` — все настроенные подключения+модели (id, имя, формат API, vision/tools/
  reasoning/лимиты — БЕЗ ключей и БЕЗ base URL, если там секрет; base URL можно, он не секрет
  для локальных, но маскировать путь), `ai.model.set({providerId, modelId})`,
  `ai.effort.set(level)` (только из допустимых для модели), `ai.mode.get/set` (read/confirm/full).
- Scoped: если модуль выгрузился — модель/effort/mode возвращаются к пользовательскому выбору
  (Override Registry хранит previous).

### 3.2 Подписка на события чата (закрывает «подписаться на вызовы, размышления, ответы»)
События (уже существуют внутри PushEventTo(ai_browser_) — просто прокинуть в модульный стрим):
- `ai.request.started` {tabId, requestId, model, effort}
- `ai.request.user` {text} (текст пользователя)
- `ai.thinking.delta` {text} / `ai.thinking.final`
- `ai.tool.call` {name, args} / `ai.tool.result` {name, ok, duration, resultShort}
- `ai.answer.delta` {text} / `ai.answer.final` {text, usage}
- `ai.error` {code, message}
- `ai.summary.started/completed`, `ai.subagent.started/finished`
Всё уже течёт через AiEvent(Json) → добавить ветку: продублировать в модульный стрим с
фильтром по подписке. Секреты (ключи) в эти события не попадают по построению — проверить.

### 3.3 Прямые запросы к модели (без ленты чата)
- `ai.raw.complete({providerId?, modelId, messages[], maxTokens?, effort?})` — синхронный
  вызов провайдера через существующий Stream(), ответ целиком в result. Лимит: 1 одновременный
  на модуль, суммарный дневной счётчик в ai_usage. Использование попадает в usage-счётчик.
- Запрещено: raw-запросы с провайдером, у которого не настроен ключ (очевидно), и доступ
  к ключу — ключ никогда не возвращается.

---

## 4. browser.* — оформление окна и chrome (закрывает «перенести системные кнопки»)

### 4.1 Что даём (всё через scoped override, откат при выгрузке)
- `browser.chrome.getConfig()` / `browser.chrome.setConfig({windowControlsPosition: "right"|"left",
  toolbarOrder: ["back","forward","reload","omnibox","shields","downloads","ai"],
  tabsPosition: "top"|"left"|"right", omniboxStyle: ...})`
- Реализация: это ДЕКЛАРАТИВНЫЙ override поверх существующей механики — в shell.cc уже есть
  Layout() с расчётом ректов и Design API с положением chrome (top/left/right уже умеет).
  Добавить в Layout() чтение chrome-override из Registry (приоритет: user design.json →
  module override → default). Window controls: отрисовка кнопок уже в HTML-оболочке тулбара
  (min/max/close в tabstrip) — перенос = CSS order/flex-direction в тулбаре, нативные хитбоксы
  двигаются вместе (кнопки — HTML, не Win32).
- `browser.toolbar.getOrder()/setOrder([...])` — уже есть механика порядка в Design API,
  expose её модулю scoped.
- `browser.window.getTitle()/setTitle()` (временный суффикс/префикс), `browser.window.restore()`.
- Ограничение честно в доки: window controls — часть HTML-оболочки; таскание окна за пустые
  места остаётся; нельзя убрать кнопку закрытия.

### 4.2 События
`chrome.layout.changed`, `chrome.window.state` (max/min/restore/fullscreen), `chrome.focus.gained/lost`.

---

## 5. media.* — медиа-информация и события (закрывает «кодек видео»)

### 5.1 v2 даёт (реалистично, без ffmpeg-магии)
- `media.list(tabId)` — активные `<video>/<audio>` вкладки: состояние (play/pause), длительность,
  позиция, громкость, muted, разрешение, **кодек** (из MediaCapabilities/`video.canPlayType` через
  инжект-запрос — стандартно), bitrate если доступен.
- События: `media.play/pause/ended/seek` (детект через инжект-листенеры в HTTP(S)-вкладках,
  аналогично существующим media-листенерам для mute-индикатора — там уже есть детект playing).
- `net.intercept` (v1) уже позволяет block/redirect/headers — для «перехватить и конвертировать
  на лету»: модуль может перенаправить видео-URL на свой локальный сервис/прокси (redirect),
  читать манифесты (HLS/DASH-плейлисты через net.responseBody), НО **транскодинг внутри
  браузера не делается и не обещается** — честная граница, конвертация = внешний инструмент модуля.

### 5.2 EME/DRM — что честно невозможно, что открыто для разрабов
- В ЯДРЕ браузера Widevine CDM отсутствует (официальный CEF его не содержит), EME-запросы
  сайтов (Netflix и т.п.) не могут расшифроваться на уровне content-слоя C++. Это ограничение
  C++/content-слоя, НЕ Module API: JS-модуль физически не может добавить CDM — это не запрет
  ТЗ, а устройство Chromium.
- ЧТО МОЖЕТ МОДУЛЬ (и это документируем как возможности, не ограничения):
  - детект EME-запроса/неиграющего видео (media.* события) и реакция: перенаправить на
    внешний плеер (mpv/PotPlayer через automation), скачать исходник через net.responseBody,
    показать пользователю понятную плашку «DRM-контент: откройте в поддерживающем плеере»;
  - redirect видео-URL через interceptor на свой источник/прокси;
  - интеграция сторонних CEF-сборок с CDM/кодеками остаётся вне запрета: полный доступ
    out-of-process позволяет разработчику сообщества реализовать что угодно на свой риск —
    ТЗ это НЕ запрещает, просто не решает средствами v2.
- Формулировка в доках: «EME/DRM в ядре не поддерживается; модуль может обнаружить ситуацию
  и предложить обходной путь; добавление CDM в ядро — вне Module API (уровень C++)».

---

## 6. hooks.* — hook method API (точки перехвата браузера)

### 6.1 Механика
`hooks.register({point, handler, priority, once})` — handler вызывается хостом как обычное
событие, но для точек с `modify:true` модуль ВОЗВРАЩАЕТ решение (по WS, с таймаутом 500 мс,
default = продолжить без изменения при таймауте).

### 6.2 Точки v2 (только где есть нативные точки)
- `request.before` (modify: block/redirect/headers — общий с interceptor, единый механизм)
- `nav.before` (block для вложенных; top-level никогда — как у щитов)
- `download.started` (observe), `download.finished` (observe)
- `tab.opened/closed/activated/moved` (observe)
- `ai.*` (все события п.3, observe)
- `media.*` (observe)
- `design.changed` (observe)
- `system.changed` (observe)
`hooks.list()` возвращает каталог с пометкой observe/modify. ВСЕ точки логируются.

---

## 7. internal.* — доступ к внутренним страницам (по отдельному permission)

### 7.1 Permission `internal` (по умолчанию ВЫКЛ, галка на rooted://modules с жёлтым
предупреждением «модуль сможет читать и менять служебные страницы ROOTED»)
- `tabs.list` начинает включать rooted://-вкладки (отдельным флагом `internal:true`).
- `dom.snapshot/query/click/fill/evaluate` на rooted://-вкладках.
- `page.screenshot` внутренних страниц.
- Внутренние страницы — trusted: guard «user-only» для automation/modules/settings-команд
  ДОЛЖЕН остаться (UI-команды управления по-прежнему только руками пользователя). Инструменты
  dom.* не дают права звать management-команды — это разные ветки диспетчера, не смешивать.

### 7.2 Запреты, которые остаются даже с internal
- rooted://automation и rooted://modules НЕ управляются через dom.* (клик по их кнопкам — можно,
  вызов их внутренних management-команд cefQuery — нет: ветки диспетчера разделены).
- Пароли/file-поля — как раньше.

---

## 8. design.* — scoped-дизайн (по требованию владельца)

- `design.scopedApply({selector/elementId, css, hidden, order, ...})` — патч в Override Registry
  (поверх design.json, не пишется в него). Приоритет: module scoped > user design.json > default.
- `design.scopedReset(module_id?)` — откат своих (или всех модульных).
- Автооткат: unload/crash/disable → Registry.Remove → мгновенное применение базового вида.
- Несколько модулей: порядок загрузки; в rooted://design показывать бейдж «N активных
  модульных override» со списком.
- Дока: отдельный раздел в DESIGN-API.md «Module scoped overrides» с примером
  (модуль «ночной режим для newtab» в 20 строк).

---

## 9. automation.* v2 (расширение внешнего API)
- Те же новые методы v2 доступны внешним WS-клиентам при включённой настройке
  «Расширенные права внешних клиентов» (OFF по умолчанию), КАЖДЫЙ вызов логируется.
- Исключения для внешних: ui.mount/html — запрещён (только observe-методы, tabs, nav, media.read,
  system.read, design.read). Скоупед-мутации — только модулям. Это граница «скрипт снаружи ≠
  установленный модуль».

---

### 5.3 memory.* — экспериментальный доступ к памяти браузера (opt-in, полная ответственность)
- Отдельное разрешение `memory` (галка на rooted://modules с красным предупреждением:
  «Низкоуровневый доступ. Может дестабилизировать браузер и триггерить антивирусы»).
- Механика: модуль-хост (свой процесс) делает Read/WriteProcessMemory на процесс браузера —
  краш браузера при ошибке записи возможен, это документированный риск; изоляция процессов
  здесь не спасает, это осознанный opt-in.
- Методы: `memory.modules()` — список загруженных модулей CEF с базовыми адресами;
  `memory.read(module, offset, size)`; `memory.write(module, offset, bytes)`;
  `memory.scan(module, pattern, mask)` — сигнатурный поиск (как CE).
- Честные предупреждения в доки: смещения меняются с каждой сборкой CEF/Chromium (ASLR,
  оптимизации) — это хрупкий инструмент для энтузиастов (моды, исследования, отладка),
  антивирусы могут флагать браузер; signature-сканы ломаются между версиями.
- Исполнитель вправе заменить на более удобный контракт (basename+offset по symbol map),
  требование одно: opt-in, изолированный процесс, полная ответственность пользователя.

## 5a. Design API — доработки по замечаниям владельца (вместе с Module API v2)
- **Баг-фикс (критично)**: применение одного профиля дизайна перезаписывает/затирает остальные
  профили (воспроизведено владельцем). Требование: профили — независимые записи; применение
  профиля активирует ЕГО документ, не трогая другие; «Сохранить как» создаёт запись, а не
  перезаписывает соседнюю. Добавить в тесты: создать 3 профиля, применить каждый, проверить
  изоляцию после перезапуска.
- **Доп. пресеты**: расширить набор (минимум: Glass, Amber, Crimson, Mono, Teal, Solarized),
  каждый — полная палитра; пресеты остаются полностью редактируемыми.
- **Пользовательские объекты**: создание своих CSS/HTML-объектов в Design API (переиспользовать
  механику ui.mount v2 + design scoped): пользователь сохраняет «объект» (HTML+CSS+точка
  монтирования) как часть темы; объекты экспортируются/импортируются вместе с темой.
- **Дизайн для служебных вкладок**: Design API должен работать на ВСЕХ rooted:// страницах
  (settings, history, bookmarks, downloads, modules, automation, shields, design) — сейчас
  токены Design API покрывают не все страницы; добить element ID для каждой (sidebar, карточки,
  таблицы, кнопки). Служебные вкладки — не «исключённые», а полноценные цели дизайна.
- **Element ID для модульных виджетов**: виджеты ui.mount автоматически получают element ID
  `module.<id>.<slot>` — доступны Design API наравне со встроенными.

## 10. Стадии работ (для планирования, каждая собирается отдельно)

- **Стадия A (ядро)**: Override Registry + выгрузка/откат + ui.mount (HTML/CSS, без JS виджетов)
  + system.* + события ai.*/tabs.* в модульный стрим + доки EVENTS.md. Приёмка: виджет-модуль
  «часы на newtab» переживает перезапуск только пока включён.
- **Стадия B (управление)**: JS-виджеты с emit-мостом + ai.* v2 (send/autoSend, model/effort/mode
  set+scoped, raw complete, события) + browser.chrome.* + internal permission. Приёмка: модуль
  «пейнборд-мини» (рисовалка в виджете) + модуль, переключающий модель на ночную.
- **Стадия C (media+hooks)**: media.*, hooks.register (observe + modify для request.before),
  automation v2-расширение. Приёмка: модуль-статистика YouTube (кодек/время), модуль,
  блокирующий автоплей.
- **Стадия D (доки+полировка)**: 4 документа, примеры по каждому методу, матрица прав,
  troubleshooting, обновление rooted://modules (вкладка Overrides), rooted://automation (v2-методы
  с пометками прав).

## 11. Неизменные запреты v2 (не обсуждаемые)
- DPAPI-файлы (ai-config.dpapi, notifications.dpapi, automation.json с токеном), nonce,
  пароли из менеджера паролей (когда появится) — never для system.* каталога переменных.
  cookies.* методы модулей — полный доступ сохраняется (решение владельца).
- Произвольный JS модуля в браузерном процессе — never (только декларативные инструкции).
- Automation management-команды (настройки сервера) — только пользователь руками.
- RootedModulesDevToolsTab/Attach — не для чужих вкладок без internal-права... (уточнить: CDP
  attach остаётся на HTTP(S)-вкладках, разрешённых модулю).

## 12. Известные ловушки MSVC/CEF (проверять ДО отправки архива)
- Bind capturing-лямбды запрещены (cef_bind_guard.py).
- Строковые литералы >16 384 символов — сегментировать (raw-string chunks ≤2048 Unicode).
- Наследники CefMessageRouterBrowserSide::Callback реализуют ВСЕ чистые методы, включая
  бинарный Success(const void*, size_t).
- LONG/int в std::min/max — static_cast.
- Forward-декларации функций, используемых до определения, — в глобальной области, не в
  anonymous namespace.
- enum-члены ПКМ — добавлять в enum, а не только в AddItem.
- ui/ HTML-страницы: новая навигация добавляется И в build.py-генератор, И в рукописные
  самодостаточные страницы (design.html и будущие) — или централизовать сайдбар в build.py.

## 13. Приёмка (владелец, Windows) — итоговые сценарии
- [ ] Модуль-виджет на newtab: появляется/исчезает при включении-выключении модуля.
- [ ] Модуль меняет модель ИИ → выгрузка → модель вернулась к пользовательской.
- [ ] Модуль двигает системные кнопки влево → выгрузка → дефолт.
- [ ] Модуль с scoped-дизайном → выгрузка → базовый вид мгновенно.
- [ ] Модуль подписан на ai.answer.final → лог получает финальные ответы.
- [ ] media.list на YouTube: состояние/кодек; событие play/pause.
- [ ] hooks request.before: модуль блокирует свой паттерн, топ-левел навигация не блокируется.
- [ ] internal-модуль делает dom.snapshot rooted://settings (с включённым internal).
- [ ] Два модуля с конфликтными override → порядок в rooted://modules управляет итогом.
- [ ] Все 4 доки полные, примеры прогнаны.
- [ ] Профили дизайна: 3 профиля → применить каждый → ни один другой не затёрт; перезапуск сохраняет.
- [ ] cookies.list модуля возвращает полные куки (включая HttpOnly) — без маскирования.
- [ ] memory.*: opt-in галка, read/scan работают, предупреждение показано один раз.
- [ ] Дизайн применяется ко всем служебным вкладкам (element ID на rooted://settings и т.д.).


---

# ПРИЛОЖЕНИЕ A — Полный справочник методов v2 (контракты)

Формат: `метод(параметры) → результат`. Типы: string/bool/int/float/array/object/bytes(b64).
Общие ошибки: -32600..-32603 (конверт), -32000 runtime, -32001 permission denied (выключенное
разрешение/дефолт-OFF), -32002 превышение лимита, -32003 модуль disabled/crashed.

## A.1 Override Registry
- `registry.list() → {overrides:[{id, moduleId, type, target, order, since}]}`
- `registry.own() → {overrides:[...]}` — только свои записи.
- `registry.revert({overrideId?}) → {}` — откат своей записи (без id — все свои).
- Внутренний контракт (C++, не экспортируется): запись = {module_id, type ∈ {ui_mount,
  design_patch, chrome_layout, ai_pref, event_tap}, target, payload, order=counter++}.
  Откат по типу: ui_mount → инжект удаления `[data-rooted-module=id]` на живых страницах +
  исключение из будущих инжектов; design_patch → пересборка overlay; chrome_layout → Layout();
  ai_pref → восстановление previous. Лимит записей: 512/модуль.

## A.2 ui.*
- `ui.mount({page, slot, html, css?, js?}) → {mountId}`
  page ∈ {newtab, settings, design, automation, modules, history, bookmarks, downloads, shields};
  slot — из Приложения E.1. Лимиты: html+css+js ≤ 256 КиБ; ≤ 32 маунтов/модуль.
  Ошибки -32602: неизвестный page/slot; script[src]/@import/сетевой URL в разметке;
  input[type=password]/file в разметке.
- `ui.unmount({mountId}) → {}`
- `ui.update({mountId, html?, css?, js?}) → {}` — атомарная замена содержимого.
- `newtab.registerWidget({slot?, title, html, css?, js?, settings?}) → {mountId, settingsSectionId}`
  — карточка в стиле ROOTED + секция настроек (settings.register v1) + element ID
  `module.<id>.<slot>` в Design API.
- Мост виджета (JS в контексте страницы): `rootedModule.emit(name, data)` → событие
  `widget.event {moduleId, mountId, name, data}` хосту; `rootedModule.settings.get()`.
  Лимит: 50 событий/сек/виджет (превышение — drop + warning в modules.log).

## A.3 system.*
- `system.list() → {vars:[{name, type, description}]}`
- `system.get({name}) → {value, type}` — авто-deny по статическому списку E.3.
- `system.watch({name}) → {}` / `system.unwatch({name}) → {}`

## A.4 ai.*
- `ai.chat.send({text, attachments?, model?, effort?, autoSend=true}) → {requestId}`
  (autoSend=false → черновик в поле ввода).
- `ai.model.list() → {models:[{providerId, modelId, name, format, vision, tools, reasoning,
  contextLimit, outputLimit}]}` — БЕЗ ключей и base URL.
- `ai.model.set({providerId, modelId}) → {previous}` — scoped.
- `ai.effort.list() → {levels:[string]}` / `ai.effort.set({level}) → {previous}` — scoped.
- `ai.mode.get() → {mode}` / `ai.mode.set({mode:"read"|"confirm"|"full"}) → {previous}` — scoped.
- `ai.raw.complete({providerId?, modelId, messages, maxTokens?, effort?, temperature?})
  → {text, usage:{in,out}, requestId}` — 1 конкурентный/модуль; таймаут 120 с; тело ≤ 1 МиБ;
  usage в общем счётчике.
- `ai.skills.list() / ai.skills.run({name, input})` — если скиллы выключены → -32001.
- `ai.subagent.spawn({task, tools?, maxSteps≤20}) → {result, steps, usage}` — только при
  включённом пользователем «Разрешить под-агентов»; из под-агента spawn → -32001.

## A.5 browser.*
- `browser.chrome.getConfig() → {windowControls:"left"|"right", toolbarOrder:[...],
  tabsPosition:"top"|"left"|"right", omniboxWidth:"normal"|"wide"}`
- `browser.chrome.setConfig({частичный объект}) → {previous}` — scoped, применяется к живому
  окну немедленно (Layout()). Запрещено: убрать close из toolbarOrder (-32602).
- `browser.window.getTitle() / setTitle({title}) → {previous}` — scoped.
- `browser.window.getState() → {state:"normal"|"min"|"max"|"fullscreen", bounds}`
- `browser.window.restore() / minimize()` — действия (не scoped).

## A.6 media.*
- `media.list({tabId?}) → {items:[{tabId, index, kind:"video"|"audio", state, duration,
  position, volume, muted, width, height, codec?, bitrate?}]}` — codec из canPlayType/MSE;
  null при EME.
- `media.get({tabId, index}) → {item}`
- `media.control({tabId, index, action:"play"|"pause"|"seek"|"volume", value?}) → {}`
- События: media.play/pause/ended/seeked {tabId, index, codec?}.

## A.7 hooks.*
- `hooks.register({point, priority=100, once=false}) → {hookId}` — точки из E.4.
  modify-точка request.before: модуль получает {url, headers, type, tabId}, за 500 мс отвечает
  {action:"continue"|"block"|"redirect", redirectUrl?, setHeaders?, removeHeaders?};
  нет ответа — continue (fail-open по умолчанию, fail-closed для manifest-правила).
- `hooks.unregister({hookId}) / hooks.list()` — лимит 64 хука/модуль; всё логируется.

## A.8 memory.* (экспериментальное; permission memory, красная галка)
- `memory.modules() → {items:[{name, base, size}]}`
- `memory.read({module, offset, size≤65536}) → {bytes:b64}`
- `memory.write({module, offset, bytes}) → {}` — перед первым write в сессию один нативный
  MessageBox-предупреждение.
- `memory.scan({module, pattern:hex, mask:"xx??"}) → {addresses:[int]}` — ≤1000 результатов.
- Риски в доки: смещения нестабильны между сборками CEF; AV-реакция; невалидная write может
  уронить браузер (браузер перезапускается, модуль → crashed как обычно).

## A.9 design.* (scoped)
- `design.scopedApply({elementId?, selector?, css?, hidden?, order?, vars?}) → {overrideId}`
  — НЕ пишет design.json; приоритет scoped > user doc > default; конфликты модулей — по order.
- `design.scopedList() / design.scopedRevert({overrideId?})`
- В rooted://design: плашка «N модульных override» + пользовательская кнопка «Откатить все».

## A.10 internal (permission internal, жёлтая галка, OFF по умолчанию)
- Включает: tabs.list с internal:true; dom.* на rooted://-вкладках; page.screenshot internal.
- НЕ включает: management-ветки диспетчера (automation*/modules*/settingsSet) — ветки
  физически разделены, dom.* не является путём к их вызову.

---

# ПРИЛОЖЕНИЕ B — Каталог событий v2 (payload-схемы)

Подписка: events.subscribe({names:[...], filter?:{tabId?, host?, moduleId?}}). Все события
содержат ts (ms epoch).

## Вкладки/навигация/окно/система (v1 уточнение + v2)
tabs.changed {tabs} · tab.opened {tabId,url} · tab.closed {tabId} · tab.activated {tabId}
· tab.moved {tabId,from,to} · nav.started {tabId,url,isMain} · nav.completed {tabId,url,httpStatus}
· download.started/finished {id,name/path,ok} · shields.blocked {tabId,host,category,count}
· chrome.layout.changed {config} · chrome.window.state {state} · chrome.focus {gained}
· system.changed {name,value}

## ИИ (v2 — проксируется из AiEvent-потока)
ai.request.started {requestId,model,effort,tabId} · ai.request.user {requestId,text}
· ai.thinking.delta/final {requestId,text} · ai.tool.call {requestId,name,args}
· ai.tool.result {requestId,name,ok,durationMs,result} · ai.answer.delta {requestId,text}
· ai.answer.final {requestId,text,usage:{in,out}} · ai.error {requestId,code,message}
· ai.summary.started/completed {requestId,chars} · ai.subagent.started/finished {requestId,steps}
· ai.state {visible,panelOpen,ready,unread} (v1)

## Медиа/виджеты (v2)
media.play/pause/ended/seeked {tabId,index,codec?} · widget.event {moduleId,mountId,name,data}

---

# ПРИЛОЖЕНИЕ C — Матрица прав v2

| Разрешение | Открывает | Дефолт | Где |
|---|---|---|---|
| базовое | v1-методы (tabs/nav/dom HTTPS/page/net/cookies/storage/settings.register/ui.badge/notify/events/interceptor/logs/crash) | ON с модулем | rooted://modules |
| internal | dom/tabs/screenshot на rooted:// | OFF, жёлтая | rooted://modules |
| memory | memory.* | OFF, красная | rooted://modules |
| ai.control | ai.model/effort/mode.set, ai.chat.send | OFF | + подтверждение |
| ai.raw | ai.raw.complete | OFF | rooted://modules |
| design.scoped | design.scopedApply | ON | — |
| chrome | browser.chrome.setConfig, setTitle | ON | — |
| media | media.* | ON | — |
| hooks (observe) | hooks.register observe | ON | — |
| hooks.modify | modify-точки (request.before, download.before) | manifest | manifest permissions |
| Внешние клиенты Automation | v1 observe + tabs/nav/media.read/system.read/design.read | OFF | rooted://automation |

Манифест v2: permissions — расширенный список; неизвестное разрешение → модуль не грузится
(лог -32602). Слоты монтирования заявляются: mounts:["newtab:*"] — незаявленный слот → -32001.

---

# ПРИЛОЖЕНИЕ D — Обязательные примеры (в доках, прогнаны)

1. Виджет «часы» на newtab (mount + emit + settings-секция).
2. «Ночная модель»: ai.model.set по времени, scoped-откат утром.
3. «Mute всех видео»: media.list + media.control + media.play событие.
4. «YouTube-статистика»: media.* + net + виджет с цифрами.
5. «Авто-тёмный дизайн»: design.scopedApply по времени; выгрузка → мгновенный откат.
6. Python-скрипт: подписка ai.answer.final + ai.tool.call → консоль.
7. memory.scan пример в libcef.dll (с красным предупреждением).
8. hooks request.before: блок *.doubleclick.net из модуля.

---

# ПРИЛОЖЕНИЕ E — Точные списки

## E.1 Слоты ui.mount v2 (расширение — только минорными версиями)
newtab: top, hero.after, greeting.after, search.before, search.after, quickaccess.before,
quickaccess.after, footer.before · settings/design: section.after:&lt;id&gt;, bottom ·
automation/modules/shields: bottom · history/bookmarks: header.after, row.menu, bottom ·
downloads: row.menu, bottom · ai-панель: composer.before, composer.after, panel.footer ·
глобально: sidebar.bottom, page.header.after, page.footer.before

## E.2 Стартовый каталог системных переменных
app.version, app.apiVersion, profile.path, user.name, theme.current, theme.accent,
chrome.position, chrome.toolbarOrder, tabs.count, tabs.activeId, window.state, window.bounds,
language, motion, shields.enabled, shields.blockedSession, shields.blockedTotal,
automation.enabled, automation.port, automation.clients, modules.loaded, modules.overrides,
ai.provider, ai.model, ai.effort, ai.mode, ai.usage.day, ai.usage.session, downloads.active,
history.count, bookmarks.count, skills.count

## E.3 Статический auto-deny (для имён системных переменных)
подстроки: token, key, secret, password, credential, auth, dpapi, nonce, cookie.
Переменных с такими именами в каталоге нет; добавление — только через ревью кода.

## E.4 Точки hooks v2
observe: tab.*, nav.*, download.started/finished, shields.blocked, ai.* (все из B), media.*,
design.changed, system.changed, chrome.*
modify (manifest hooks.modify): request.before (block/redirect/headers), nav.before (только
вложенные; top-level никогда), download.before (cancel)
