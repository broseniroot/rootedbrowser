# REVISION r8950 — фиксы баг-репорта r8949: наложения Design, scrollspy, микроанимации

API revision: `api-71ba460da7cd210d7662` (26 permissions, 109 methods, 21 help topics).
Предыдущая ревизия документа: `REVISION-r8949.md` (та же API-ревизия).
Контракт, permissions, методы и главы справки не менялись. `ui-source/build.py` правился,
но только settings-Layout часть (§0 из r8949), которая не входит в `CODE`-доказательства
контракта — ревизия не сдвинулась.

Основание: `docs/archive/reports/BUGS-r8949-settings-design-2026-09-18.md` — живая проверка r8949
владельцем (Windows, MSVC). Приоритет из репорта: §2 scrollspy, §1 Design, §3 анимации.

## 1. Наложения контролов Design-страницы (§1)

Механика бага: кастомный селект (`common.js`, `upgrade()/measure()`) ставит триггеру
инлайн `min-width` до 360px и сам является `inline-flex` с `min-width:auto`. В узкой
ячейке `.design-row` (минимумы колонок 140+180+gap) триггер вылезал за ячейку и накрывал
соседей в закрытом состоянии: «Системное» → «Пример», «swap», «ROOTED Custom».

- `ui-source/design.css`, блок `r8949`: `.rooted-select` в design-контекстах —
  `min-width:0; max-width:100%`; триггер — `min-width:0!important` (авторское правило
  бьёт инлайн от `measure()`), подпись и так обрезается эллипсисом
  (`.rooted-select-label`); дети `.design-control`, `.profile-controls`,
  `.motion-fields`, `.gradient-stop` — `min-width:0; max-width:100%`.
- `.design-control` переносится (`flex-wrap:wrap`); `.file-button` не шире ячейки.
- Ряды схлопываются в одну колонку ниже 1100px окна (сетка карточек не тронута,
  двухколоночный вид на широких экранах сохранён). `measure()` в `common.js` не
  менялся — CSS-перекрытия достаточно, риск минимален.

## 2. Scrollspy (§2)

Старый `IntersectionObserver` с `rootMargin -30%/-55%` помечал ПОСЛЕДНЮЮ пересекающуюся
группу из батча — длинные группы пересекали полосу по несколько сразу, подсветка
скакала, а клик (`mark()` до скролла) перебивался спаем.

- `ui-source/pages.js`: чистая функция `rootedSettingsPick(tops, y)` (маркеры
  `r8949-spy-pick-start/end`) — активна группа с верхом ближе всего ВЫШЕ линии-анкера
  (верх вьюпорта + 120px). Не зависит от DOM.
- Scroll/resize через `requestAnimationFrame`-троттлинг; координаты — раз на кадр
  (`getBoundingClientRect().top + scrollY`), скрытые фильтром группы пропускаются.
- Клик ставит `spyLockUntil = now + 900мс` и подсвечивает сразу; спай в это время
  молчит, после — подтверждает по rect (сходится, т.к. скролл пришёл к цели).
- Наблюдатель удалён полностью (`rootMargin` в `pages.js` больше нет).

## 3. Микроанимации (§3)

Только transform/opacity для появлений и paint-only background для ховеров, 140–160 мс,
кривая `cubic-bezier(.22,1,.36,1)` — easeOutCubic, как `OmniboxEase`
(`src/omnibox_policy.h:65`, `1-(1-t)^3`). Длительности >200 мс не тронуты.

- Сабнав и строки: переходы ховера 140 мс; табы Telegram/Discord: рамка/фон/тень 140 мс
  + лёгкий `:active scale(.985)`; панели табов и `settingsEmpty` — enter-fade
  (`r8949-fade-in`, translateY 5px → 0, 150 мс); `:target`-группа — мягкий flash 160 мс.
- Отключение двойное: `@media(prefers-reduced-motion:reduce)` и `html[data-motion=none]`
  (помимо уже существующего глобального правила).

## 4. Тесты

Добавлены два offline-регресса (просил репорт):

- `tests/settings_spy_offline.mjs` (5/5) — извлекает `rootedSettingsPick` из shipped
  `pages.js` по маркерам и гоняет: якорь внутри длинной группы, скролл за конец,
  позиция выше первой, пустой список, «не перескок на последнюю пересекающуюся».
- `tests/settings_design_r8949_offline.py` (19/19) — CSS-инварианты §1 (shrink,
  `!important`-кэп, эллипсис, wrap, схлопывание 1100px), маркеры спая §2
  (чистая функция, rAF, лок, отсутствие observer), §3 (длительности новых правил
  120–200 мс, единая кривая, табы/панели/empty, оба гейта отключения),
  плюс присутствие сабнава и табов в собранном `ui/settings.html`.

| Прогон | Результат |
| --- | --- |
| `python3 app/ui-source/build.py app` | 65 drop-in + preview.html, whitelist OK |
| `tests/settings_spy_offline.mjs` | 5/5 |
| `tests/settings_design_r8949_offline.py` | 19/19 |
| `tests/phase6_static.py` | 838/838 |
| `tests/phase6_deep_static.py` | 145/145 |
| `tests/bugfix_r8948_offline.py` | 98/98 |
| `tests/generated_resources_offline.py` | PASS |
| `node tests/theme_tabs_offline.mjs` | 42/42 |
| `node tests/telegram_offline.mjs` | 47/47 |

## 5. Что нельзя проверить в этом окружении

Живой вид на 1280/1024/900, следование подсветки за колесом и плавность — только
Windows-сборка MSVC + CEF. Здесь доказательства статические и алгоритмические.
`phase6_visual_qa.mjs` (Playwright) в этом окружении отсутствует.
