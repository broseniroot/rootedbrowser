> **АРХИВ — было, но не актуально.** Причина: первоначальный план по фазам Ф0–Ф8 (чекбоксы не обновлялись с Ф3). Актуальное состояние — docs/PROJECT-STATUS.md.
> Актуальное: [`PROJECT-GUIDE.md`](../../PROJECT-GUIDE.md) и [`docs/PROJECT-STATUS.md`](../PROJECT-STATUS.md). Прежний путь: `TODO.md`.

# ROOTED — план реализации браузера

Браузер на **нативном CEF (C++)**, Windows x64. Движок: CEF 144.0.34 (Chromium 144.0.7559.261), бинарники в `cef_engine/`. Тулчейн: VS 2022 + CMake 4.2 ✅

**Имя:** `rooted.exe` · схема `rooted://` · профиль `%LOCALAPPDATA%\Rooted` · бренд ROOTED
*(root.exe занят CERN ROOT и старыми AV-сигнатурами — конфликт)*

## Архитектура

```
rooted.exe (Win32 frameless окно)
 └─ UI-слой: rooted://app — HTML/CSS/TS оболочка (вкладки, омнибокс, сайдбар, темы)
     │  JS↔C++ мост: CefMessageRouter (IPC)
     └─ Child CEF-браузеры = вкладки (HWND-дети)
C++ ядро:
  BrowserManager  — окна, вкладки, профили, сессии        (src/browser/)
  FilterEngine    — EasyList/EasyPrivacy + Yandex-телеметрия (src/filter/)
  AIService       — мультипровайдер + инструменты над страницей (src/ai/)
  AutomationAPI   — локальный WS JSON-RPC + CDP-тумблер   (src/automation/)
  Storage         — SQLite: история, закладки, пароли-DPAPI (src/storage/)
  WebUI           — rooted://settings|history|bookmarks|downloads|shields
```

## Четыре ключевые фичи

### 1. Блокировка Yandex-телеметрии
- Curated-лист: `mc.yandex.ru/metrika/*`, `an.yandex.ru`, `adfox`, `yandex.ru/clck/*`, AppMetrica, `yastat.net`, редиректы-трекеры + EasyPrivacy
- Механизм: `CefRequestHandler::GetResourceRequestHandler` → блок/пропуск/переписывание
- Счётчики заблокированного, тумблеры глобально/по-сайту (Shields-панель)
- Сервисы Яндекса открываются — режется только телеметрия/трекинг

### 2. AI-слой
- Подключения в настройках: {имя, стиль API: openai / anthropic / custom-совместимый, BaseURL, token (DPAPI), модели[] + переключатель, context length}
- **Сканирование страниц**: JS-экстракция контента (readability: текст, заголовки, ссылки, таблицы) → сжатый JSON → анализ в сайд-панели: пересказ, вопросы, подсказки, извлечение данных
- **Изменение страниц**: агент с tool-calling — `query/click/fill/extract/injectCSS/scroll/screenshot` через `CefFrame::ExecuteJavaScript`; режимы «спрашивать» / «авто»; аудит-лог
- Авто-тримминг HTML под context length

### 3. Automation API
- Локальный WebSocket (127.0.0.1, токен из профиля): JSON-RPC `tabs.*`, `navigate`, `dom.eval`, `dom.snapshot`, `screenshot`, `cookies.*`, `ai.chat`, `ai.act`
- CDP-тумблер (`remote-debugging-port`) → Playwright/Puppeteer-совместимость бесплатно
- Макросы/скрипты в `rooted://automations`

### 4. Кастомизация (Zen/Arc/Vivaldi-уровень)
- Тема-движок: CSS-переменные, палитры, акценты, импорт тем, живой предпросмотр; тёмная — дефолт
- Вертикальные/горизонтальные вкладки, воркспейсы, split view, compact mode, плотность
- Userstyles (per-site CSS/JS), ремап горячих клавиш, command palette Ctrl+Shift+P

## Фазы

- [x] **Ф0. Скелет** — CMake-проект `app/`, окно + вкладка, subprocess, мост UI↔C++
- [x] **Ф1. HTML-оболочка** — вкладки, омнибокс, IPC, схема rooted://, favicon, DevTools (F12), drag вкладок (+между окнами), восстановление сессии с промптом, TLS-индикатор в омнибоксе, DPI-aware тулбар
- [~] **Ф2. Данные** — готово: `RootedStorage` (JSON в %LOCALAPPDATA%\Rooted: история/закладки/настройки), история по Chromium-модели (снапшот в OnBeforeBrowse + запись на конец загрузки, redirect-цепочки схлопываются по TT-флагам, seed-вкладки не пишутся), закладки (★ в омнибоксе + панель), `rooted://history|bookmarks` (разделы-пилюли, поиск, удаление), `rooted://settings` (поисковик, тумблер панели, очистка), карточные модалки (сессия/подтверждение, без затемнения), no-cache для rooted://, newtab (статистика, топ-сайты с favicon, адаптив без скроллбара). Осталось: **загрузки (CefDownloadHandler + rooted://downloads)**, приватные окна, пароли DPAPI, топ по домену, перенос на SQLite
- [~] **Ф3. AI-ядро** (поменяны местами с FilterEngine) — провайдеры + SSE-стриминг, экстракция страниц, сайд-панель, инструменты/агент. Реализовано v1–v4: 3 протокола (OpenAI Chat/Responses, Anthropic), DPAPI-ключи и история чата, 34 браузерных инструмента (DOM/CDP/сеть/cookies), markdown, каталог 300 моделей, ПКМ «в чат ИИ», async WinHTTP, job-объект. Осталось: смоук-тесты Windows на реальных провайдерах, подтверждение crash-фикса сохранения
- [ ] **Ф4. FilterEngine + Shields** — парсер EasyList-синтаксиса, cosmetic-фильтры, Yandex-лист, HTTPS-only, зачистка utm/fbclid, referrer, панель Shields
- [ ] **Ф5. Кастомизация** — тема-движок, вертикальные вкладки, воркспейсы, split view, userstyles, command palette, AI-режим омнибокса (перенесён из Ф3: ответ ИИ плашкой под омнибоксом, без своей поисковой системы; решено — не приоритет)
- [ ] **Ф6. Automation API** — WS-сервер, JSON-RPC, CDP, макросы, доки API
- [ ] **Ф7. Безопасность/медиа** — sandbox, Crashpad, решение по H.264/AAC (в офиц. CEF нет; VP9/AV1 ок), автообновление, код-подпись
- [ ] **Ф8. Релиз** — NSIS/Inno + portable, CI (GitHub Actions), брендинг, лицензии, privacy policy

Между фазами не забыть: мультиокна, drag вкладок, печать, поиск по странице, контекстные меню, локализация RU/EN, звук/mute вкладок.

## Подводные камни CEF 144 (найдены при отладке)
1. **Оконные браузеры по умолчанию Chrome style** (с родным таб-стрипом Хрома). Для своей оболочки: `window_info.runtime_style = CEF_RUNTIME_STYLE_ALLOY`.
2. **Content-Type с charset ломает рендер**: «text/html; charset=utf-8» → Chromium показывает исходник как текст (`<pre>`-документ). Только голый `text/html`, charset через `<meta>`.
3. **MessageRouter не инжектит `window.cefQuery`** без проброса `OnContextCreated`/`OnContextReleased` в `CefRenderProcessHandler`.
4. **WM_NCCALCSIZE при создании окна приходит с wparam=FALSE** — трюк снятия рамки не работает без `SetWindowPos(SWP_FRAMECHANGED)` после `CreateWindowExW`, и окно надо явно вписывать в рабочую область (иначе перекрывает таскбар).
5. **GPU-процесс может падать** на AMD direct composition — Chromium сам откатывается в софтверный рендер (см. Ф7).
6. Git Bash: `cmake --build -- -m` (не `/m` — MSYS съедает слэш); `ADD_LOGICAL_TARGET(target, DEBUG, RELEASE)` — именно такой порядок.
7. **Process singleton + chrome runtime**: второй запуск exe при живом инстансе передаёт управление первому, и тот открывает chrome-окно «без клиента» (NTP, баннеры). Фикс: named mutex + `WM_COPYDATA` handoff («openwindow» / «url|…») + `GetDefaultClient`-путь закрыт перехватом `OnBeforePopup` (попапы → вкладки) и `Ctrl+N` → новая вкладка.
9. **История: визиты вооружаются ТОЛЬКО в `OnBeforeBrowse` c `is_redirect=false`.** Он срабатывает и на серверных редиректах (флаг `is_redirect=true`) — запись по окончаниям загрузок или по редиректам плодит клоны («?q=…» и «?q=…&ia=web») и перетаскивает даты восстановленных вкладок на «сейчас» при каждом восстановлении сессии. Заголовки (OnTitle) вообще не участвуют — YouTube дёргает title вживую.
8. **CEF 144 крашится при разрушении браузера mid-session** (`Check failed: observers_.empty()` в observer_list.h) — любое `CloseBrowser` вкладки во время работы валит процесс. Воркараунд: закрытые вкладки **паркуются** (скрытый пул до 3 браузеров) и переиспользуются для новых вкладок; разрушение — только при выходе. Следить за фиксом в новых CEF.

## Ограничения (честно)
- Chrome-расширения Web Store — нет в CEF → userstyles + Automation API
- Fingerprint-защита — не уровень Brave (они патчат движок)
- Widevine/DRM — не в v1.0
- H.264/AAC — нет в официальных бинарниках CEF (YouTube ок через VP9/AV1)

## Сроки
MVP (Ф0–Ф1): ~1.5–2 мес · AI + Shields + кастомка: +2–3 мес · v1.0 (все фазы): 6–12 мес
