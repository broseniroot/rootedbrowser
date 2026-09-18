# REVISION r8942 — клик по подсказке и адресация ссылок

Продолжение r8941. Два запроса: (1) выбор подсказки мышью, (2) ссылки не должны
уезжать в новую вкладку.

## 1. Клик по подсказке ничего не делал (работал только Enter)

### Причина
Карточка подсказок — отдельное нативное дочернее окно (`src/omnibox.cc`,
`wi.SetAsChild(...)`, Alloy). Нажатие мышью переносит нативный фокус на это окно,
из-за чего адресная строка теряет фокус: DOM-событие `blur` (потеря фокуса,
не визуальное размытие) вызывает `close(true)` → нативный `omniboxHide`
немедленно. Итог:

* окно скрыто раньше, чем браузер успевает отправить `click`, поэтому событие
  выбора не приходило вовсе;
* даже если приходило, его отбрасывали два гейта: нативный (`!s->visible`,
  `model != model_id`) и страничный (`open === false`).

Enter работал потому, что фокус остаётся в поле и попап не закрывается.

### Исправление (три слоя, чтобы не зависеть от гонки фокуса)
1. `ui-source/omnibox-popup.js` — выбор отправляется на `pointerdown` для кнопок
   0 и 1, а пришедшие позже `click`/`auxclick` по той же строке гасятся счётчиком
   `pressed` (одно нажатие = один запрос). `pressed` сбрасывается при новой
   отрисовке и на `omniboxHidden`. Правая кнопка по-прежнему игнорируется.
2. `src/omnibox.cc` — в `State` добавлены `pending`, `pending_id`, `pending_tab`,
   `pending_at`; `Hide()` перекладывает модель в этот слот перед очисткой.
   Обработчик `omniboxChoose` принимает нажатие по уже закрывшейся модели в
   течение `kChooseGraceMs = 700` мс (один раз: `pending` сбрасывается). Проверки
   активной вкладки и принадлежности к окну ROOTED сохранены; `omniboxHover`
   в grace-слот не допускается.
3. `ui-source/omnibox.js` — `close()` сохраняет снимок `{model, rows, at}`;
   `omniboxChoose` обслуживается либо из живых строк, либо из снимка не старше
   2000 мс, после чего снимок обнуляется. Возврат фокуса в поле (`focus`) снимок
   чистит, поэтому устаревший выбор навигацию не вызывает.

`choose()` не требует `editing`, а нативная команда `navigate` не проверяет фокус
chrome (`src/shell.cc`, `cmd == "navigate"`), поэтому переход после потери фокуса
проходит.

## 2. Ссылки открывались в новой вкладке

### Причина
Chromium разделяет два пути:

* `OnOpenURLFromTab` — открытия, на которые у страницы не остаётся ссылки
  (обычный клик по `target=_blank rel=noopener`, Ctrl/среднее/Shift + клик);
* `OnBeforePopup` — то, чем страница может управлять (`window.open`,
  `target=_blank` с opener).

`OnOpenURLFromTab` в проекте отсутствовал, поэтому первый класс обрабатывал
дефолт CEF Alloy: часть кликов превращалась в новые вкладки, часть не открывалась.

### Исправление
`ContentClient::OnOpenURLFromTab` (объявление `src/shell.h`, реализация
`src/shell.cc`):

| Disposition | Поведение |
| --- | --- |
| `CURRENT_TAB`, `SINGLETON_TAB`, `SWITCH_TO_TAB` | `return false` — переход штатно, в текущей вкладке |
| `NEW_FOREGROUND_TAB` (обычный клик по ссылке) | `LoadURL` в текущей вкладке |
| `NEW_BACKGROUND_TAB` (Ctrl / средняя кнопка) | новая фоновая вкладка |
| `NEW_WINDOW`, `NEW_POPUP` (Shift, окно-попап) | новая вкладка на переднем плане |
| `SAVE_TO_DISK`, `IGNORE_ACTION` | игнорируется |
| внешние протоколы | прежний запрос подтверждения (`RootedRequestExternalProtocol`) |

`OnBeforePopup` по сути не тронут: `window.open` по-прежнему получает живое окно,
поэтому сайты не пишут «browser is blocking popups», и авторизация типа Google
продолжает работать и сама закрывается. Изменена одна строка: `foreground`
теперь требует ещё и `user_gesture`, то есть скриптовый `window.open` без жеста
пользователя открывается в фоне и не забирает вкладку, которую читает
пользователь.

## Тесты

| Проверка | Результат |
| --- | --- |
| `tests/omnibox_browser.mjs` | 34/34, включая новые «Popup press commits once and survives the hide it triggers» и «Choose after the click blur still navigates, stale model ignored» |
| `tests/omnibox_core_offline.mjs` | 16/16 |
| `tests/ai_dsml_offline.mjs` | all checks passed |
| `tests/omnibox_policy_offline.py` (C++) | PASS |
| `--group syntax` | 59/59 |
| `--group offline` | 32/38 — те же шесть падений, что и до правки (`generated_resources`, `import_cookies`, `import_metadata`, `password_registration`, `frame_and_navigation_contract`, `password_manager`) |
| `ui-source/build.py` | «Built 65 drop-in resources and preview.html; whitelist OK» |

## Что здесь проверить нельзя

* Компиляция C++: в песочнице нет заголовков CEF и Windows SDK, поэтому
  `OnOpenURLFromTab`, `CEF_WOD_*` и grace-слот в `src/omnibox.cc` проверены только
  чтением и тестом политики, но не сборкой.
* Реальный порядок нативных сообщений (фокус дочернего окна, `WM_MOUSEACTIVATE`)
  воспроизведён двойниками в Chromium-тесте, а не Windows.
* Фактические `WindowOpenDisposition`, которые Chromium выдаёт конкретным сайтам,
  зависят от разметки страницы; классификация по таблице выше — ожидаемая.
