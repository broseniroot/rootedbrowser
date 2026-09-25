# REVISION r8948 — сборка под MSVC, тема в первом кадре, медиа в уточнении, сворачивание подсказки, две правки вёрстки

API revision: `api-e0171d02879832304dc6` (26 permissions, 109 methods, 21 help topics).
Предыдущая ревизия документа: `REVISION-r8946.md` (`api-b9d4a52d176150e46510`).
Контракт, permissions, методы и главы справки не менялись. Ревизия сдвинулась потому, что
`ui-source/api_contract.py:283-284` включает в хеш digest'ы нативных исходников из списка `CODE`,
а §0–§3 их правят. Содержательный diff `docs/MODULE-API.md` и `api/rooted-api.catalog.json` —
только строка revision.

Основание: отчёт `BUGS-after-r8946-2026-09-16.md` (пункты §0–§5).

## 0. Блокеры сборки MSVC

- `src/context_menu.cc`: элемент перечисления `CopyImage` конфликтовал с макросом `CopyImage` из
  `winuser.h`. Переименован в `CopyPicture` (объявление и два использования); `CopyImageAddress`
  сохранён как отдельная команда.
- `src/module_api_v2.cc`: `knownSystemVar` вызывает `systemValue`, определённую ниже. Добавлена
  forward-декларация `std::string systemValue(const std::string& n);` перед первым использованием.

Оба места закрыты статическими проверками, чтобы имя `CopyImage` не вернулось.

## 1. Мигание дефолтной темы при старте (§1)

Pre-paint инжект уже существовал (`src/scheme.cc` + `RootedThemeBootStyle`), но выдавал только
глобальные токены. Страницы, у которых тема живёт в scope, получали первый кадр с дефолтной
палитрой — то есть FOUC оставался на настройках, попапах, меню и внутренних разделах.

- `src/appearance.cc`: `RootedThemeBootStyle(const std::string& scope)` повторяет порядок слоёв
  `effective()` из `ui-source/design-api.js`: глобальные токены → фон `newtab` для внутренних
  страниц без своего фона → `internal` → `error` для `error*` → `shields`/`downloads` для попапов →
  сам scope. Добавлены помощники `BootLayerApply`, `BootLayer`, `BootTokens`, `BootBackground`,
  `BootPageBackground`, `BootHasBackground`, `BootCss`, `BootCssSafe`, `BootScope`.
- В первый кадр теперь попадают `color-scheme`, `customCSS` (scope-версия заменяет глобальную) и
  токен `bg` как `background-color` элемента `html`, то есть фон страницы не мигает даже до `:root`.
- `BootCssSafe`: лимит 65536 байт, запрещены `<` и `@import`; комбинатор `>` разрешён, он легален в
  CSS. Значения и имена по-прежнему просеиваются `BootNameSafe`/`BootValueSafe`.
- `src/scheme.cc`: `InjectThemeBoot(std::string* body, const std::string& scope)` и таблица
  `BootScopeFor(path)`, повторяющая `detectScope()` рантайма: `/index.html` и `/omnibox-popup.html`
  → `chrome`, `/downloads-popup.html` → `downloadsPopup`, `/shields-popup.html` → `shieldsPopup`,
  `/password-manager.html` → `passwords`, `/data.html` → `history`, `/newtab.html` → `newtab`,
  остальные внутренние страницы → `internal`. Для `error.html` scope сознательно не заводится:
  рантайм на первом кадре тоже отдаёт `internal`, а `errorX` ставит скрипт позже — паритет важнее.
- `src/shell.cc`: окно меню создаётся с `bs.background_color=RootedThemeSurfaceArgb()` вместо
  фиксированного тёмного цвета, поэтому светлая тема не показывает тёмную вспышку.
- `desktop_services.h`: у параметра есть значение по умолчанию, старые вызовы не затронуты.

Снятие загрузочного листа не менялось: `design-api.js` удаляет `#rooted-boot` уже после
применения темы.

## 2. Фото в уточнении ИИ не доходило до модели (§2)

Вопреки отчёту, `ui-source/agent-runtime.js:18` — не основной путь (он обслуживает суммаризацию и
сабагента). Пиксели терялись в `ui-source/ai.js`: ответ на уточнение дописывал изображения в
сообщение начала хода (`w.item.images`), а `windowFor` считает бюджет группами по `turnStart` —
старый ход выпадал из окна вместе с картинкой, и модель видела только метаданные.

- `ui-source/ai.js`: результат инструмента остаётся текстовым и честно сообщает, где пиксели
  (`images`, `imagesDelivery`); сразу за ним пушится собственный пользовательский ход с
  `clarificationFor` и копиями вложений — без `turnStart`, поэтому он входит в последнюю группу
  окна и переживает компакцию и рестарт.
- Форматы запроса не переписывались: `toWire` отдаёт `input_image` (responses), `image.source`
  base64 (anthropic) или `image_url` (chat) через `RootedAIRuntime.imageContent`.
- Приватный гейт не тронут: ответ через Telegram по-прежнему не поднимает локальные вложения, а
  модель без Vision получает явную ошибку вместо тихого удаления картинки.

## 3. Сворачивание подсказки омнибокса не было видно (§3)

Дело не в поле 40 мс и не в `ShowWindow`: фокус, уходящий в страницу, доходил до
`ContentClient::OnGotFocus` и вызывал скрытие с `immediate=true`, обрывая уже начатый фолд.

- `src/omnibox.cc`: в `State` добавлен `closing`; фолд его выставляет, повторное раскрытие,
  мгновенное схлопывание и финал анимации — снимают. Мгновенное скрытие поверх живого фолда
  понижается до анимированного (кроме fullscreen).
- `src/shell.cc`: `OnGotFocus` вызывает `RootedOmniboxHide(shell_, false)`.
- Математика анимации не менялась: `180 мс → 216` на раскрытие и `140` на сворачивание.

## 4. Обрезанный комбобокс в «Настройки → Поиск» (§4)

`ui-source/common.css`, блок с маркером `r8948: settings rows` (после базового правила, чтобы
перебивать его): строка переносится (`flex-wrap:wrap; row-gap:12px`), описание сжимается
(`flex:1 1 300px`, `overflow-wrap:anywhere`), контрол не шире колонки
(`flex:0 1 auto; min-width:0; max-width:100%`), подпись внутри кастомного селекта обрезается
эллипсисом. Строки-переключатели (`.switch-row`) остаются в одну строку. Правило общее для всех
страниц с `.setting-row`, а не только для раздела «Поиск».

## 5. Стрелка в селекторе доступа ИИ-чата (§5)

`ui-source/ai.css`, блок `r8948: access selector`: у селекторов в подвале композера ширина по
содержимому (`width:max-content`), уменьшены зазор и внутренние отступы, длинная подпись
обрезается. `ai.css` подключается после `app.css`, поэтому переопределение работает.

## 6. Тесты

Добавлены две регрессии (обе подхватываются группой offline автоматически):

- `tests/bugfix_r8948_offline.py` — 98 статических проверок §0–§5, включая сверку таблицы
  `BootScopeFor` с `kRootedDesignScopeNames` и с ветками `detectScope()`, запрет имени `CopyImage`
  и порядок CSS-переопределений.
- `tests/ai_clarification_media_offline.mjs` — прогон настоящих `ai-runtime.js` и `ai-state.js` в
  голом контексте: три формата изображения, честная ошибка на модели без Vision, выживание фото при
  компакции окна и при рестарте.

`tests/telegram_offline.mjs` требовал прежней (ошибочной) привязки пикселей к началу хода. Кейс
переписан на актуальный контракт: изображение несёт отдельный пользовательский ход с
`clarificationFor`, фрагмент — возобновлённый, результат инструмента остаётся текстовым.

| Прогон | Результат |
| --- | --- |
| `python3 ui-source/build.py .` | 65 drop-in + preview.html, whitelist OK |
| `tests/run_revision_checks.py --group syntax` | 60/60 |
| `tests/run_revision_checks.py --group offline` | 36/41 |
| `python3 tests/bugfix_r8948_offline.py` | 98/98 |
| `node tests/ai_clarification_media_offline.mjs` | 7/7 |
| `node tests/telegram_offline.mjs` | 47/47 |
| `node tests/theme_tabs_offline.mjs` | 42/42 |
| `python3 tests/regression_api_contract.py` | 28 тестов, OK |
| `python3 tests/omnibox_policy_offline.py` | PASS |

Оставшиеся 5 падений офлайн-группы предсуществующие и требуют Windows/CEF либо отсутствующего
тулчейна: `frame_and_navigation_contract_offline.mjs`, `password_manager_offline.mjs`,
`import_cookies_offline.py`, `import_metadata_offline.py` и `password_registration_offline.py`
(последние три — `-Werror` на фикстурах).

## 7. Что нельзя проверить в этом окружении

§1 и §3 — это поведение нативного слоя: отсутствие мигания на первом кадре и плавность фолда
подтверждаются только на живой сборке MSVC + CEF. Здесь доказательства статические: код, паритет
таблицы scope с рантаймом и проверки состояния анимации. §0 по той же причине проверен только
чтением: компилятора MSVC в окружении нет.
