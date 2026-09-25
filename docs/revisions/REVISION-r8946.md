# REVISION r8946 — сворачивание подсказки омнибокса, контракт settings, регрессии офлайн-тестов

API revision: `api-b9d4a52d176150e46510` (26 permissions, 109 methods, 21 help topics).
Предыдущая ревизия документа: `REVISION-r8944.md` (`api-927b4706f4a373f5807b`).
Ревизия контракта изменилась только из-за новой главы справки: методы, permissions и схемы не трогались.

## 1. Анимация подсказки омнибокса

Потеря фокуса раньше гасила карточку тем же обрывом, что и переход по строке. Теперь
сворачивание — отдельное состояние с собственной кривой и длительностью.

- `src/omnibox_policy.h`: `OmniboxEaseClose` (smoothstep), `OmniboxEaseDirected(t, opening)`,
  `OmniboxMotionDuration(base, opening)` — одна CSS-длительность даёт два ощущения
  (×1.2 на раскрытие, ×0.78 на сворачивание), результат зажат в 40..1500 мс, `0` по-прежнему
  означает «без анимации».
- `src/omnibox.cc`: в `State` добавлены `opening` и `motion`; `Animate()` выбирает направление,
  `Hide()` перед стартом анимации шлёт попапу `{"type":"omniboxClosing","duration":<ms>}`,
  `RootedOmniboxTick` считает прогресс по `motion` и `OmniboxEaseDirected`.
- `ui-source/omnibox.js`: `blur`, `Tab` и клик мимо строки закрывают карточку анимацией
  (`close(false)`). Мгновенное скрытие сохранено там, где начинается переход: выбор строки,
  Enter, AI-запрос, `compositionstart`, смена вкладки, `omniboxDismiss`/`omniboxUnavailable`.
- `ui-source/omnibox-popup.js`: состояние `folded`, функция `fold(duration)`, каскад строк при
  повторном раскрытии, сброс по `omniboxHidden`; измерение не запускается, пока карточка свёрнута.
- `ui-source/omnibox.css`: `#suggestion-card.folding` (opacity + сдвиг за `--rooted-fold-duration`),
  `.opening` с покадровой задержкой строк `--row` и проявлением подвала;
  `prefers-reduced-motion` полностью отключает и переход, и обе keyframes-анимации.

## 2. Контракт `manifest.settings` в справке

Формат дескриптора настроек ранее приходилось угадывать. Глава добавлена в источник генератора
(`ui-source/api_contract.py`, константа `SETTINGS_DESCRIPTOR_DOC`), поэтому она попадает и в
`docs/MODULE-API.md`, и в `ui/rooted-module-api.md` при каждой сборке.

Описаны: допустимые поля (`key`, `type`, `label`, `description`, `default`, `options`), маска ключа,
пять типов, лимиты (64 контрола, 160/1000/2048 байт, 1..64 опции), автоподстановка `default`,
правила проверки значений (в том числе `#RRGGBB`/`#RRGGBBAA`), глобальная область видимости и
событие `modules.changed (reason=settings)`, плюс полный список текстов ошибок. Значения сверены с
`ValidateSettings` в `src/modules.cc`.

## 3. Починенные регрессии офлайн-тестов

- `ui-source/common.js`: блок кастом-дропдауна V5 выполнялся на верхнем уровне и падал
  (`ReferenceError: HTMLSelectElement is not defined`) там, где файл грузят без DOM. Добавлен тихий
  выход, если нет `HTMLSelectElement`/`document` или у прототипа нет нужных дескрипторов. Исключение
  обрывало загрузку всего файла, то есть ломало и остальные помощники. Чинит `theme_tabs_offline.mjs`.
- `tests/telegram_offline.mjs`: тест всё ещё требовал старого поведения («уточнение отклоняет
  вложения»), хотя отправка фото и фрагментов при уточнении уже реализована. Кейс переписан на
  актуальный контракт: ответ уходит вместе с картинкой и фрагментом, композер очищается.
- `tests/omnibox_policy_offline.cc`: добавлены проверки новой кривой и длительностей — границы,
  монотонность, `EaseClose` медленнее на старте, эквивалентность `EaseDirected`, поведение нуля,
  клампы и `180 → 216/140`. Маленькие базы упираются в пол 40 мс, поэтому строгое `up > down`
  проверяется только от 60 мс.

## 4. Проверено без изменений

- Кастом-дропдаун: все 18 собранных страниц с `<select>` получают `common.js` (инлайном или внешним
  подключением), то есть нативных списков без анимации не осталось. Оставшиеся `<details>`
  (предпросмотр уведомления, управление токеном, endpoint, расширенное управление щитов) —
  аккордеоны, а не выпадающие меню.
- Контекстное меню: присутствуют «Открыть ссылку в новой вкладке/в новом окне/в фоновой вкладке»,
  «Сохранить ссылку», «Сохранить изображение», «Копировать адрес ссылки/изображения/видео/аудио»,
  «Исследовать элемент», работа с кадрами и медиа, поиск выделения и пункты ИИ.
- `cefQuery`: инъекции в обычные страницы обёрнуты в `typeof window.cefQuery === 'function'`.
- Мигание темы: boot-sheet с `RootedThemeSurfaceArgb()` ставится инлайном в доверенной странице.
- Отправка медиа при уточнении в ИИ-чате реализована в рантайме (`answerWaiting` переносит
  `answerImages`/`answerContext` в возобновляемый ход).

## 5. Тесты

| Прогон | Результат |
|---|---|
| `python3 ui-source/build.py .` | `api-b9d4a52d176150e46510`, 65 ресурсов, whitelist OK |
| `tests/run_revision_checks.py --group syntax` | 60/60 |
| `tests/run_revision_checks.py --group offline` | 34/39 |
| `python3 tests/regression_api_contract.py` | 28 тестов, OK |
| `python3 tests/omnibox_policy_offline.py` | PASS |
| `node tests/omnibox_core_offline.mjs` | 16/16 |
| `node tests/telegram_offline.mjs` | 47/47 |
| `node tests/theme_tabs_offline.mjs` | 42/42 |

Оставшиеся 5 падений офлайн-группы предсуществующие и требуют Windows/CEF либо тулчейна, которого
нет в этом окружении: `frame_and_navigation_contract_offline.mjs`, `password_manager_offline.mjs`,
`import_cookies_offline.py`, `import_metadata_offline.py` (`-Werror` на фикстуре),
`password_registration_offline.py` (то же на `bridge.cc`).

## 6. Что осталось за рамками ревизии

Пункты исходного ТЗ, требующие Windows/CEF-сборки для проверки: фактическое отсутствие мигания при
старте браузера и переключении вкладок, живое поведение контекстного меню, реальный прогон
`ui.mount.js` в браузере. Код для них есть, проверить в этом окружении нечем.
