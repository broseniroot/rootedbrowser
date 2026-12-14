# REVISION r8953 — чипы композера, кисть окна под тему, анимация пикера, фильтр истории

API revision: `api-f4901605745a50b3f567` (26 permissions, 109 methods, 21 help topics).
Предыдущая ревизия документа: `REVISION-r8952.md` (`api-f9443d287e33a7bba0bc`).
Контракт, permissions, методы и главы справки не менялись. Ревизия сдвинулась потому, что
`ui-source/api_contract.py` включает в хеш digest `ui-source/build.py` (список `CODE`),
а эта ревизия правит его (фильтр истории). Содержательный diff — только строка revision.

Основание: `docs/archive/reports/BUGS-r8952-flash-chips-2026-09-18.md` + два допа владельца
(крестик поиска, фильтр истории по дате/времени).

## 1. Мигание темы (§1) — найден и закрыт зазор в нативе

Аудит поверхностей: `BootScopeFor` покрывает `/index.html`→chrome и `/ai.html`→ai,
инжект `InjectThemeBoot` на месте, ВСЕ `CreateBrowser` (shell, panels, omnibox,
devtools, session/menu/confirm/error) получают themed `background_color`.
Единственная нетимированная pre-paint поверхность — фон главного окна Win32:
`rooted_main.cc` ставил `CreateSolidBrush(RGB(20, 27, 23))` — тёмный кадр при
светлой теме/кастомных токенах до первой отрисовки CEF.

- `EnsureWindowClass`: кисть из `RootedThemeSurfaceArgb()` (тема + системный режим +
  Design-токены). Вызов после `CefInitialize`, загрузка — файл/реестр, безопасно;
  регистрация однократная, стартового кадра достаточно (дальше клиентскую область
  полностью перекрывает CEF с `WS_CLIPCHILDREN`).
- MSVC-сборка остаётся ручным гейтом; контракт — только static-тест ниже.

## 2. Чипы композера (§2)

Правка r8948 целилась в `.ai-foot .rooted-select-trigger` — такого DOM нет.
Фактика (`ai.html`): `.composer-settings .model-bar > #modelChip.model-chip /
#effortChip`, плюс `.model-chip{flex:1}` растягивал чип.

- Новое правило на фактических классах: `flex:0 1 auto; width:max-content;
  max-width:100%; gap:6px`, `#effortLabel` — эллипсис, бар — `flex-start`.
  Правило r8948 для `.ai-foot` оставлено (другой DOM, используется).
  Мобильный кэп `max-width:calc(100% - 90px)` продублирован тем же селектором.

## 3. Анимация выбора модели (§3)

- Открытие попапов: fade+scale (.98→1) 140 мс; строки — hover 120 мс; смена модели —
  подсветка чипа 150 мс (только при реальном изменении текста).
- Закрытие — fade 100 мс: `model-picker.js close()` ставит `.popover-closing` и прячет
  через 110 мс; `closeSeq` защищает от hide поверх повторного открытия;
  при reduced-motion/`data-motion=none` — мгновенно. Открытие идёт через
  `reveal()` (гасит pending-close).
- Только transform/opacity (+paint background); гейты — в тех же файлах.

## Допы владельца

- Крестик `settingsSearch`: 18px → 14px, крест тоньше (46%/54%).
- История: фильтр по дню (`<input type=date>`) и часу (`<input type=time`, точный час
  HH:00–HH:59, работает и без даты). Строка видна только на вкладке истории
  (у закладок нет меток; в загрузки не утекла). Чистая функция
  `rootedHistoryMatch` с маркерами; пустой результат по дате — отдельный текст
  «За этот период ничего нет»; крестик сброса возвращает всё.

## Регрессия

Новые: `tests/flash_chips_r8952_offline.py` (26/26), `tests/history_filter_offline.mjs`
(5/5 — гоняет shipped-функцию из `pages.js`).

| Прогон | Результат |
| --- | --- |
| `python3 app/ui-source/build.py app` | 65 drop-in + preview.html, whitelist OK |
| `tests/flash_chips_r8952_offline.py` | 26/26 |
| `tests/history_filter_offline.mjs` | 5/5 |
| `tests/settings_design_r8949_offline.py` | 33/33 |
| `tests/settings_spy_offline.mjs` | 5/5 |
| `tests/phase6_static.py` | 838/838 |
| `tests/phase6_deep_static.py` | 145/145 |
| `tests/bugfix_r8948_offline.py` | 98/98 |
| `tests/generated_resources_offline.py` | PASS |
| `node tests/theme_tabs_offline.mjs` | 42/42 |
| `node tests/telegram_offline.mjs` | 47/47 |

Живое подтверждение (вспышка, чипы, пикер, фильтр) — за владельцем на Windows-сборке.
Пункт §1 не считать закрытым до подтверждения на всех поверхностях из репорта.
