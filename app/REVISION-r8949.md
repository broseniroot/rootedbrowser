# REVISION r8949 — настройки, вариант C: категории с под-сайдбаром, поиск-фильтр, табы каналов уведомлений

API revision: `api-71ba460da7cd210d7662` (26 permissions, 109 methods, 21 help topics).
Предыдущая ревизия документа: `REVISION-r8948.md` (`api-e0171d02879832304dc6`).
Контракт, permissions, методы и главы справки не менялись. Ревизия сдвинулась потому, что
`ui-source/api_contract.py:283-284` включает в хеш digest'ы нативных исходников из списка `CODE`,
а в нём есть `ui-source/build.py`, который эта ревизия правит. Содержательный diff
`docs/MODULE-API.md` и `api/rooted-api.catalog.json` — только строка revision.

Основание: запрос владельца — сделать вкладки настроек дружелюбнее (вариант C из предложенных),
без смены логики: `setSetting`/`settingsData`/`notificationsSave`/`moduleSettingSet` не тронуты.

## 0. Что сделано

Страница `rooted://settings` была одной простынёй из 10+ `section-title` подряд: дубли
навигации (ссылки на разделы, уже лежащие в сайдбаре), тяжёлые абзацы описаний, опасная зона
без визуального отделения, блок уведомлений после футера. Стало 5 групп-якорей с липким
под-сайдбаром, поиском-фильтром и табами Telegram/Discord. Все `id`, тексты и обработчики
сохранены побайтово — меняются только порядок и обёртки.

## 1. Группировка (`ui-source/build.py`)

- После сборки `settings` режется по 10 маркерам-заголовкам на фрагменты и собирается заново:
  `s-main` (Личное + Поиск + Ошибки), `s-appearance` (Оформление + Design API),
  `s-ai` (ИИ-помощник + Автоматизация/Модули + настройки модулей + Уведомления),
  `s-browser` (Загрузки и данные), `s-danger` (Данные браузера + О программе).
- Маркер `moduleSettingsRoot` едет внутри фрагмента `auto`, `footer.about` — внутри `danger`,
  якорь `#browser-data` сохранён.
- Под-сайдбар (`settings_subnav`): поле `settingsSearch`, 5 ссылок `data-snav`, подпись
  «Настройки сохраняются сразу», пустое состояние `settingsEmpty`.
- Длинные пояснения свёрнуты в `details.setting-more` (подсказки поиска, режимы лого);
  короткий смысл виден сразу, полный текст не удалён.
- Группы — обычный скролл с якорями, а не `display:none`-табы: `#moduleSettingsRoot`
  видим по умолчанию, инвариант `phase6_visual_qa.mjs` не ломается.

## 2. Каналы уведомлений (`ui-source/notification-settings.html`)

- Два `details.notification-service` заменены таб-панелью: `notify-tab-telegram` /
  `notify-tab-discord` (`role=tab`, стрелки ←/→) и `notify-panel-telegram` /
  `notify-panel-discord` (`role=tabpanel`).
- Все `id`, используемые `notifications.js` (`notify-telegram-target`, `notify-discord-token`,
  `notificationSave`, `notificationStatus`, `notify-preview-*` и остальные — 33 штуки,
  проверены скриптом), на месте; сам `notifications.js` не менялся.
- Кнопка переименована в «Сохранить уведомления», чтобы не путать с глобальным сейвом.

## 3. Стили (`ui-source/common.css`, `ui-source/notifications.css`)

- `.settings-layout`: сетка `236px + 1fr`, сабнав `position:sticky`; ниже 900px — одна колонка,
  категории горизонтальной сеткой.
- `.setting-more`, `.row-tick`/`.flash`, красная рамка `#s-danger .panel`.
- `.notify-tabs`: сетка 2 колонки (1 на узких), активное состояние акцентом.

## 4. Навигация (`ui-source/pages.js`, блок `page === "settings"`)

Только навигация/фильтр, значений настроек код не меняет:

- Scrollspy через `IntersectionObserver` + плавный скролл + `history.replaceState` хэша.
- Поиск-фильтр (debounce 160 мс, `ё→е`): прячет строки, пустые панели и группы, диммит
  ссылки сабнава, показывает `settingsEmpty`.
- Глубокие ссылки `#s-main … #s-danger`, `#notifications-telegram` / `#notifications-discord`.
- Выбор таба каналов запоминается в `localStorage rooted.notify.tab.v1`.
- Отметка `✓` на строке при `change` (подтверждение сохранения — прежние тосты/статусы).
- Per-row reset не делался сознательно: дефолты знает только натив; остался секционный
  `resetAppearance`. Для per-row нужен `defaults` в `settingsData` на стороне C++.

## 5. Тесты

| Прогон | Результат |
| --- | --- |
| `python3 app/ui-source/build.py app` | 65 drop-in + preview.html, whitelist OK |
| `python3 app/tests/phase6_static.py` | 838/838 |
| `python3 app/tests/phase6_deep_static.py` | 145/145 |
| `python3 app/tests/bugfix_r8948_offline.py` | 98/98 |
| `python3 app/tests/generated_resources_offline.py` | PASS (whitelist + CSP) |
| `python3 app/tests/phase7_round3_static.py` … `round7_ui.py` | PASS |
| `node --test app/tests/theme_tabs_offline.mjs` | 42 pass, 0 fail |
| `node --test app/tests/telegram_offline.mjs` | 47 pass, 0 fail |
| `node --check` `pages.js`, `notifications.js`, `common.js` | OK |

Дополнительно скриптом проверены: порядок групп, присутствие всех 33 `id` уведомлений и
всех контролов настроек в собранном `ui/settings.html`, отсутствие старых
`details.notification-service`.

## 6. Что нельзя проверить в этом окружении

Живой вид (под-сайдбар, табы, scrollspy) — только в сборке MSVC + CEF или Playwright
`tests/phase6_visual_qa.mjs`, которого здесь нет. Здесь доказательства статические:
разметка, стили, синтаксис JS и инварианты, которые проверяет визуальный тест
(`moduleSettingsRoot` видим, карточки модулей на месте).
