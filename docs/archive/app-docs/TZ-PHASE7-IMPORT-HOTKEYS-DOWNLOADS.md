> **АРХИВ — было, но не актуально.** Причина: ТЗ фазы 7 — выполнено; импорт, загрузки и логотип с тех пор переделаны (r8940, r8955).
> Актуальное: [`PROJECT-GUIDE.md`](../../../PROJECT-GUIDE.md) и [`docs/PROJECT-STATUS.md`](../../PROJECT-STATUS.md). Прежний путь: `app/docs/TZ-PHASE7-IMPORT-HOTKEYS-DOWNLOADS.md`.

# ТЗ: Фаза 7 — Импорт из браузеров + Хоткей-менеджер + Загрузки v2 + Динамическое лого + GPU-fix

База: senoos-rfx2-final-integration-for-review-2026-09-10.zip (Ф6-v2 + все фиксы zcode). Все исправления zcode сохранены. CEF 144.0.34, Windows x64, MSVC.

---

## БЛОК 1 — Импорт настроек из других браузеров (`rooted://import`)

### 1.1 Сканирование установленных браузеров
При открытии `rooted://import` сканировать стандартные пути профилей:
- **Chrome**: `%LOCALAPPDATA%\Google\Chrome\User Data\Default\` (+ Profile 1, Profile 2...)
- **Edge**: `%LOCALAPPDATA%\Microsoft\Edge\User Data\Default\`
- **Brave**: `%LOCALAPPDATA%\BraveSoftware\Brave-Browser\User Data\Default\`
- **Opera**: `%APPDATA%\Opera Software\Opera Stable\`
- **Firefox**: `%APPDATA%\Mozilla\Firefox\Profiles\<profile>\`
- **Vivaldi**: `%LOCALAPPDATA%\Vivaldi\User Data\Default\`

Для каждого найденного браузера показать: имя, число закладок/истории/куки/паролей/автозаполнения (счётчики из файлов), чекбоксы выбора.

### 1.2 Закладки — 🟢 просто
- Chrome/Edge/Brave/Opera/Vivaldi: JSON-файл `Bookmarks` в профиле. Структура: `{roots: {bookmark_bar: {children: [...]}, other: {...}}}` — рекурсивный обход, узлы `{type:"url", url, name}`.
- Firefox: экспорт HTML или `places.sqlite` (таблица `moz_bookmarks` + `moz_places`). Для v1 — только экспорт HTML (Firefox → Показать все закладки → Экспорт в HTML), парсер HTML-закладок тривиален.
- Запись в RootedStorage::bookmarks (existing). Папки → плоский список с сохранением имён, или с папками если ROOTED их поддерживает.

### 1.3 История — 🟡 средне
- Chrome/Edge/Brave/Opera/Vivaldi: SQLite `History` файл, таблица `urls` (id, url, title, visit_count, last_visit_time) + `visits`.
- **Chrome time format**: микросекунды с 1601-01-01 (Windows FILETIME) → конвертация в unix epoch.
- **Reader**: sqlite3.c amalgamation (public domain, 1 файл ~9 МБ) или лёгкий read-only парсер. Скопировать файл БД во временный путь перед чтением (SQLite блокирует при живом браузере).
- Firefox: `places.sqlite`, таблицы `moz_places` + `moz_historyvisits`. Формат другой (URL в `moz_places`, визиты в `moz_historyvisits` по FK).
- Запись в RootedStorage::history (existing: Visit{url, title, visit_count, last_visit, fav}).
- **Дедупликация**: если URL уже в истории ROOTED — слить visit_count, взять max(last_visit).

### 1.4 Cookies — 🟡 средне, но решаемо
- **Chrome <127**: AES-256-GCM, ключ в `Local State` JSON → `os_crypt.encrypted_key` → base64 → DPAPI Unprotect (тот же юзер) → AES-ключ. Cookie values в SQLite `Cookies` таблица, поле `encrypted_value` (AES-GCM, nonce = первые 12 байт).
- **Chrome 127+**: App-Bound Encryption (IElevator COM service) — ключ защищён. Обход: запустить `chrome.exe --type=decrypt` недокументированным флагом (хрупко), ИЛИ использовать известный подход: читать через DPAPI RegularUnprotect для старых записей, для новых — документировать ограничение в UI («Chrome 127+ требует закрыть Chrome или использовать экспорт расширением»).
- **Firefox**: `cookies.sqlite` + ключ из `key4.db` (3DES-CBC или AES-256-CBC, пароль обычно пустой). NSS-библиотека или собственная реализация расшифровки.
- **Запись**: CefCookieManager::GetManager(nullptr)->SetCookie(url, CefCookie{...}) — уже доступна в CEF.
- Включая HttpOnly флаг (SetCookie поддерживает).
- **Дешифровка = код, исполняемый на машине юзера для данных юзера** — это легитимный импорт-визард (как в Edge/Brave), не стилер.

### 1.5 Пароли — 🟡 средне (нужен приёмник)
- ROOTED пока НЕ имеет менеджера паролей. **Стадия 1**: импорт в зашифрованное хранилище DPAPI (`passwords.dpapi`) — пары {url, username, password}.
- Chrome: `Login Data` SQLite, таблица `logins` — origin_url, username_value, password_value (encrypted). Дешифровка та же DPAPI+AES-GCM. Chrome 127+: App-Bound (сложнее, может требовать запуска от оригинального бинарника).
- Firefox: `logins.json` + ключ из `key4.db` (3DES-CBC).
- **Стадия 2** (отдельная фаза): менеджер паролей в ROOTED — хранилище DPAPI, автозаполнение через CEF JS-инжект (по формам), мастер-пароль.
- **Автозаполнение в v1 не делаем** — нет движка форм в ROOTED, только хранилище.

### 1.6 UI мастера импорта
- Страница `rooted://import`:
  1. Список найденных браузеров с чекбоксами по типам данных (закладки ✓ / история ✓ / куки ✓ / пароли ✓ / автозаполнение ✗)
  2. Прогресс-бар импорта (по каждому типу)
  3. Итог: «Импортировано: 156 закладок, 3 420 записей истории, 89 куки, 12 паролей»
  4. Кнопка «Импортировать из HTML-файла» (универсальный fallback для любого браузера)
- Предупреждение перед импортом паролей: «Пароли будут расшифрованы и сохранены в зашифрованном хранилище ROOTED (DPAPI)».

### 1.7 Нативная реализация
- Новый файл `src/import_wizard.cc/h` — вся логика (сканирование, парсинг, дешифровка, запись).
- SQLite reader: sqlite3.c amalgamation (public domain) в src/import/sqlite3.c — только read-only открытие.
- AES-GCM расшифровка: Windows CNG (BCryptDecrypt) или DPAPI + CryptDecrypt — стандартный WinAPI.
- Не тянуть сторонние библиотеки.

---

## БЛОК 2 — Хоткей-менеджер + Hotkeys API

### 2.1 Рефактор HandleGlobalKey → таблица действий
Сейчас: if-чейн по windows_key_code в shell.cc HandleGlobalKey(). Это не расширяется.
**Новая архитектура**:
```cpp
struct HotkeyBinding {
  std::string action;      // "close_tab", "new_tab", "reopen_tab", "toggle_ai", ...
  UINT modifier;           // MK_CONTROL | MK_SHIFT | MK_ALT (комбинация)
  UINT key_code;           // VK_*
  bool enabled;
};
std::vector<HotkeyBinding> g_hotkeys;  // загружается из настроек
```
- Дефолтные биндинги: полный аудит стандартных браузерных хоткеев:
  - Ctrl+T (new tab), Ctrl+W / Ctrl+F4 (close tab), Ctrl+Shift+T (**reopen closed tab — добавить!**), Ctrl+N (new window), Ctrl+Shift+N (incognito — когда появится), Ctrl+Tab / Ctrl+Shift+Tab (cycle tabs), Ctrl+1..9 (jump to tab N), Ctrl+L (focus omnibox), Ctrl+D (bookmark), Ctrl+H (history page), Ctrl+J (downloads page), F5 / Ctrl+R (reload), F11 (fullscreen), F12 / Ctrl+Shift+I (devtools), Ctrl+Shift+A (AI panel), Ctrl+Shift+Delete (clear data), Alt+Home (homepage), Alt+←/→ (back/forward)
  - Дефолты Chrome — полный аудит в ТЗ приложении.
- Каждое действие — строковый идентификатор: `"close_tab"`, `"new_tab"`, `"focus_omnibox"` и т.д.
- Обработчик: lookup по (modifier, key_code) → action → dispatch(action). Расширяемо: новое действие = новая строка в dispatch, не новый if.

### 2.2 Действия, которых НЕТ в ROOTED (добавить в dispatch)
- **reopen_closed_tab** — стек закрытых вкладок (deque, pop при вызове). Данные уже могут быть в session.json.
- **jump_to_tab_N** (Ctrl+1..9) — прямая активация по индексу.
- **cycle_tabs** (Ctrl+Tab / Ctrl+Shift+Tab) — следующая/предыдущая вкладка.
- **toggle_bookmarks_bar** — показать/скрыть панель закладок.
- **clear_browsing_data** — открыть диалог очистки (существующий).
- **focus_search** (на newtab) — фокус в поисковую строку.

### 2.3 Персистентность
- `RootedStorage::GetHotkeys() / SetHotkeys()` — JSON в настройках профиля.
- Дефолт при отсутствии пользовательских — стандартный набор Chrome.
- Сброс: кнопка «Сбросить к стандартным» на странице хоткеев.

### 2.4 Страница `rooted://hotkeys`
- Таблица: Действие | Комбинация | Статус
- Клик по комбинации → режим записи (нажми новую комбинацию) → валидация (конфликты подсветить) → сохранить
- Кнопка сброса на каждой строке
- Поиск по названию действия
- Работает в реальном времени: изменил → сразу применилось (SettingsChanged → обновить таблицу)

### 2.5 Hotkeys API (Automation + Module)
- Automation API: `hotkeys.list()`, `hotkeys.rebind({action, keys})`, `hotkeys.reset(action)`, `hotkeys.trigger(action)` — программный вызов действия (эквивалент нажатия).
- Module API: то же самое, но rebind/trigger требуют разрешения `hotkeys.write` в манифесте (по умолчанию OFF). `hotkeys.list/trigger` — read-only, разрешены.
- Валидация: конфликт с системными хоткеями (Win+*, Ctrl+Alt+Del) — отклонить.
- Персистентность пользовательских ребайндов — в настройках профиля.

---

## БЛОК 3 — Загрузки v2 (полная переделка)

### 3.1 Дедупликация
- Перед сохранением: если файл с таким именем существует в папке загрузок —
  (а) автоименование `file (1).ext`, `file (2).ext` (как Chrome)
  (б) опция в настройках: «Спрашивать» / «Автоименовать» / «Перезаписать»
- Проверка ДО начала загрузки (CefDownloadHandler::OnBeforeDownload).

### 3.2 Прогресс в реальном времени
- CefDownloadHandler::OnDownloadUpdated вызывается CEF постоянно (~1/sec).
- Данные: received_bytes, total_bytes, speed (вычислить из дельты), percent, remaining_time.
- UI: rooted://downloads — карточка с прогресс-баром (обновляется в реальном времени), скорость МБ/с, «5 МБ из 540 МБ».
- Бейдж на кнопке загрузок в тулбаре — количество активных загрузок.
- Toast при завершении: «Файл сохранён: имя (путь)».

### 3.3 Выбор папки
- CefDownloadHandler::OnBeforeDownload: callback->Continue(path, false) → показать диалог выбора папки/имени (IFileDialog).
- Настройка: «Всегда спрашивать» / «Сохранять в %USERPROFILE%\Downloads» (дефолт).
- Запомнить выбор папки (не спрашивать для этой сессии — чекбокс в диалоге).

### 3.4 Список загрузок — полный CRUD
- `rooted://downloads` — существующая страница, дополнить:
  - **Удалить из списка** (крестик) — из массива загрузок, файл не трогаем
  - **Удалить файл** (с подтверждением) — из списка И с диска
  - **Очистить все** (с подтверждением)
  - **Открыть папку** (ShellExecute на папку загрузок)
  - **Копировать путь** (clipboard)
- Хранение: RootedStorage::downloads (уже есть) — добавить статус (completed/cancelled/failed/interrupted) + путь к файлу.

### 3.5 Управление через API
- Automation API: `downloads.list()` (полный), `downloads.cancel(id)`, `downloads.open(id)`, `downloads.remove(id, deleteFile)` — для модулей и внешних клиентов.
- Module API: то же самое через RPC с permission `downloads`.

---

## БЛОК 4 — Динамическое лого

### 4.1 Что меняется
Бренд-марка («R» в рамке) и/или wordmark («Rooted») в сайдбаре и на newtab становится **динамическим**:
- **По времени суток**: рассвет/день/закат/ночь — цвет и/или иконка меняются (как приветствие).
- **По теме**: цвет следует за accent текущей темы (уже частично работает через var(--accent)).
- **По состоянию браузера**: загрузка → прогресс, ИИ работает → пульсация, уведомление → бейдж.
- **По сезону/празднику** (опционально, настройки).

### 4.2 Реализация
- Лого в сайдбаре — текст+CSS (`.brand-mark` styled R). Анимация через CSS transition/keyframes (уже поддерживаются Design API motion).
- Лого на newtab — текст+CSS (`.wordmark`).
- Иконка таскбара — rooted.ico, смена через WM_SETICON с предзаготовленными вариантами (штатная/загрузка/уведомление).
- Механизм: настройка `logoMode: "static"|"timeOfDay"|"state"` — JS-логика выбирает CSS-класс/иконку/цвет по условию.
- Нативная смена иконки таскбара — SendMessage(WM_SETICON) с HICON из ресурса.

### 4.3 Ограничения
- Физическая замена .ico файла exe на лету — нельзя (иконка в ресурсах). Только WM_SETICON для окна.
- Не анимировать без учтённого reduced-motion.

---

## БЛОК 5 — GPU-фикс (отрисовка при ресайзе)

### 5.1 Проблема
При ресайзе окна CEF не перерисовывает контент в реальном времени (в отличие от других браузеров). Причина: GPU-процесс CEF может падать или работать в software-режиме, OnPaint не срабатывает при resize.

### 5.2 Диагностика (первый шаг)
1. Проверить: `--disable-gpu` vs `--enable-gpu` vs default — что происходит при ресайзе?
2. Лог: `--enable-logging --v=1` → GPU-инициализация, ошибки.
3. `chrome://gpu` в ROOTED — статус GPU acceleration.
4. Проверить OnPaint/OnAcceleratedPaint в CefRenderHandler — вызываются ли при resize?

### 5.3 Возможные фиксы (по результатам диагностики)
1. **OnPaint не вызывается при resize** → добавить `::RedrawWindow` / `InvalidateRect` в WM_SIZE хендлер (shell.cc).
2. **GPU-процесс падает** → `--disable-gpu-compositing` как fallback, или `--use-angle=d3d11` вместо default.
3. **DirectComposition** → CEF 144 поддерживает shared texture (OnAcceleratedPaint) — включить если GPU работает.
4. **AlwaysOnPaint** — CEF имеет `window.rendering_config` — проверить настройки.
5. **Проверить**: `SharedTextureEnabled` в CefBrowserSettings / `CefWindowInfo.shared_texture_enabled`.

### 5.4 Тест
1. Развернуть окно → контент перерисовался мгновенно (не чёрный/замороженный).
2. Ресайз → плавная перерисовка, не белые полосы.
3. DPI-смена монитора → масштаб корректный.
4. Виртуальный монитор → то же.

---

## БЛОК 6 — Адаптация newtab к любому экрану

### 6.1 Проблема
При высоте окна < ~640px появляется вертикальный скроллбар и футер (История/Закладки/Настройки + Ctrl-подсказки) уходит за нижний край до прокрутки.

### 6.2 Фикс — компактные тире по высоте
Существуют tiers: max-height:760px, max-width:640+max-height:650. Добавить:
- **max-height:620px**: h1 30px, search min-height 52px, favorites margin-top 12px, tile min-height 80px, mini margin-top 12px
- **max-height:540px**: h1 26px, search min-height 44px, hero margin-bottom 12px, foot padding 6px 20px 8px, stats gap 6px, tile min-height 72px
- **max-height:480px**: hero скрыт (только поиск + быстрый доступ), stats компактно

### 6.3 Горизонтальный overflow
- Все min-width в контенте → min-width:0 (flex/grid children)
- Быстрый доступ: grid auto-fill вместо фиксированных колонок
- overflow-x: hidden на body (контент не должен скроллиться горизонтально)

---

## Приёмка (владелец, Windows)
- [ ] Импорт из Chrome: закладки + история + куки + пароли → все в ROOTED
- [ ] Импорт из Firefox: bookmarks HTML + places.sqlite
- [ ] Chrome 127+ куки: честное ограничение или обход
- [ ] Хоткеи: таблица полная, ребайнд работает, перезапуск сохраняет
- [ ] hotkeys.trigger из Automation API работает
- [ ] Загрузки: прогресс в реал-тайме, дедупликация, удаление, выбор папки
- [ ] Лого: меняется по времени суток, бейдж при событиях
- [ ] Ресайз окна: контент перерисовывается мгновенно
- [ ] Newtab при 480px высоты: всё видно, футер на месте, без скроллбара
