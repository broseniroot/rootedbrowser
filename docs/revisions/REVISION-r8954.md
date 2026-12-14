# REVISION r8954 — пикер без мерцания, добивка мигания темы, углы листа, крестики

API revision: `api-5eaf093ca076053dc6b4` (26 permissions, 109 methods, 21 help topics).
Предыдущая ревизия документа: `REVISION-r8953.md` (`api-f4901605745a50b3f567`).
Контракт, permissions, методы и главы справки не менялись: в сгенерированных
артефактах сменились только строки revision (предсуществующий дрейф `api/` —
билд его легализовал, содержательного diff нет).

Основание: `docs/archive/reports/BUGS-r8953-owner-2026-09-18.md` (коммит 8374868).
Не тронуто/не сломано из подтверждённого списка: access-чип «Full access»
(`!important`-цепочка), sticky-подсайдбар, scrollspy, наложения Design,
фильтр истории по датам (тесты `flash_chips_r8952`, `history_filter` зелёные).

## 1. Пикер моделей (§1) — один механизм вместо двойного пути

Корень закрытия-мерцания: тоггл читал `.hidden`, а во время fade-out (110 мс)
`hidden` ещё `false` — клик во время затухания трактовался как «открыт» и
перезапускал закрытие (исчезает → появляется → пропадает). Открытие выглядело
мгновенным: `reveal()` снимал `hidden` без reflow, transition/анимация входа
не стартовала.

- `ui-source/model-picker.js`: единственный источник истины — класс
  `popover-open` (`isOpen()`), отложенное скрытие — один `_closeTimer` на
  попап. `close()` во время fade только перевооружает таймер, анимацию не
  трогает; `reveal()` гасит таймер, делает reflow (`void offsetWidth`) между
  unhide и классом. Тогглы `#modelChip`/`#effortChip`, Escape и
  pointerdown-outside читают `isOpen()`.
- `ui-source/ai.css`: `:not([hidden])`-анимации и `popover-closing` удалены;
  вместо них `opacity/transform .14s` transition на `popover-open`
  (открытие и закрытие одним механизмом, как требовал репорт). `[hidden]`
  ставится только в таймере 150 мс (покрывает transition). Гейты
  `prefers-reduced-motion` / `data-motion=none` сохранены.
- Живой тест автомата: `app/tests/bugs_r8953_picker_offline.mjs` (7 кейсов:
  тоггл, reopen-during-fade, double-close, Escape, outside-click, effort,
  reduced-motion) — зелёный.

## 2. Мигание темы (§2) — разбор, а не повтор правки

1. `EnsureWindowClass` вызывается из `CreateRootedWindow` после
   `SetDataDir`/`CefInitialize`, `RootedDesignJson()` делает `Load()` —
   кисть themed-браша посчитана по загруженным токенам, гипотеза про «класс
   раньше токенов» не подтвердилась. Настоящая дыра: `WM_ERASEBKGND` в
   `rooted_main.cc` красил `RGB(20,27,23)` хардкодом на каждый ресайз/показ
   (тест r8952 искал вариант с пробелами и его не видел) — теперь
   `RootedThemeSurfaceArgb()`.
2. `InjectThemeBoot` (`scheme.cc`) клал `<style id="rooted-boot">` ПЕРЕД
   `</head>` — парсер ждал конца head со всеми стилями/скриптами. Теперь
   boot — ПЕРВЫМ в `<head>` (сразу после `<head...>`), до инлайн-стилей и
   `<link>`; каскад держится на `!important` (уже был), fallback перед
   `</head>` оставлен.
3. Scope-расхождения boot vs `design-api.js detectScope()`:
   `/error.html` падал в `internal` (error-слой из `appearance.cc` никогда не
   применялся) → scope `error`; стабы `history.html`/`bookmarks.html` →
   свои скопы; `/data.html` — query-aware (`?tab=bookmarks` → `bookmarks`,
   иначе `history`), query пробрасывается из `CefURLParts`.
   Между native brush и первым кадром остаётся неустранимый зазор в один
   кадр, но обе стороны теперь красят один и тот же themed-цвет, а фон
   newtab из background-изображения подгружается поверх flat-заливки темы
   (вспышки *дефолтной* темы больше нет; `url()` в boot-лист по-прежнему
   не пускаем — см. `BootValueSafe`). Пункт держать открытым до
   подтверждения владельцем на старте/служебных/newtab.

## 3. Лист сессии (§3) — выбран вариант (a): регион только в покое

Оценка вариантов из репорта: (b) прозрачный `bs.background_color` с альфой —
ненадёжен в Alloy child (windowed); (c) в чистом виде недостаточен — уши
показывают flat-цвет окна поверх живого контента вкладки, а не фон профиля.
Выбран (a) с усилением частью (c):

- Натив (`shell.cc`/`shell.h`): флаг `session_region_applied_` +
  идемпотентный `RootedSyncSessionRegion`. Слайд — прямоугольным окном
  (регион снят в `BeginSessionMotion`), регион совпадающего радиуса 16px —
  только в покое (`TickSessionMotion` по окончании + `Layout` при
  `progress>=1`, с пересозданием под ресайз/DPI). Сброс флага в
  `AttachSession`/`OnSessionClosed`. Жёсткие пиксели по дуге при зуме
  остаются теоретическим минусом региона — он виден только в покое и
  совпадает с CSS-радиусом 16px, который страница красит сама.
- Веб (`common.css`): `#rooted-design-background` на листе — `absolute`
  внутри скруглённого `body` вместо `fixed` на вьюпорт (fixed сбегал из-под
  `border-radius`/`overflow` — отсюда квадратные уши с фоном-изображением);
  во время слайда уши показывают flat-цвет диалога, в покое их режет регион.

## 4. Крестики (§4) — правка была не для тех селекторов

r8951–r8952 правили только `#settingsSearch`; поиск истории (`#q`,
`rooted://history`), горячих клавиш (`#hotkeySearch`) и drawer диалогов ИИ
(`#chatSearch`) остались с дефолтным крупным крестом без анимации.

- `common.css`: одно правило на все четыре `::-webkit-search-cancel-button`
  (app.css включает common.css — drawer ИИ покрыт; у newtab своего common.css
  нет, его `display:none` не тронут): бокс 12px (заметно меньше дефолта),
  hover/active `opacity/transform` 130 мс + press-scale. Появление/исчезновение
  при вводе — нативное (UA не даёт transition на появление cancel-кнопки),
  поэтому fade появления нет — только отклик нажатия, как и просил репорт
  для нажатия (120–140 мс). Гейты reduced-motion/data-motion покрывают все 4.

## Проверки

- `bugs_r8953_offline.py`: 36/36; `bugs_r8953_picker_offline.mjs`: 7/7.
- Старые наборы не сломаны: `flash_chips_r8952_offline.py` 28/28 (проверки §3
  и крестика обновлены под новую схему намеренно),
  `bugfix_r8948_offline.py` 103/103 (scope-таблица + query-aware data.html),
  `history_filter_offline.mjs` 5/5, `generated_resources_offline.py` PASS.
- `python3 app/ui-source/build.py app` — 65 ресурсов, whitelist OK.
- MSVC-сборка C++ (`rooted_main.cc`, `scheme.cc`, `shell.cc/h`) — ручной гейт.
