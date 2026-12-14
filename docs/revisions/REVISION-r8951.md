# REVISION r8951 — sticky под-сайдбара: `overflow-x:hidden` → `clip` на `.page-inner`

API revision: `api-71ba460da7cd210d7662` (26 permissions, 109 methods, 21 help topics).
Предыдущая ревизия документа: `REVISION-r8950.md` (та же API-ревизия).
Контракт не менялся.

Основание: `docs/archive/reports/BUGS-r8950-subnav-sticky-2026-09-18.md` — под-сайдбар настроек
уезжал со страницей вместо того, чтобы липнуть.

## Причина

`.page-inner{overflow-x:hidden}` (`ui-source/common.css`): по спецификации `hidden`
по одной оси вычисляет вторую в `auto` — предок становился скролл-контейнером, и
`position:sticky` сабнава прилипал к нему, а не к скроллу страницы (body). Диагноз
из репорта подтверждён чтением кода; от скролла `.page-inner` ничего не зависит
(проверены `ui-source/*.js`, `src/*.cc`: только Design-селектор фона и
`scrollIntoView` групп, которому нужен как раз оконный скролл).

## Фикс

- `ui-source/common.css`: `.page-inner{…overflow-x:hidden}` → `overflow-x:clip`.
  `clip` режет горизонтальное переполнение один-в-один, но скролл-контейнер не
  создаёт — sticky снова работает. Комбинация `clip` + `visible` валидна,
  Chromium 90+ (CEF 144) поддерживает. Замена глобальная: визуальное отсечение
  идентично, скроллом `.page-inner` никто не пользовался.
- Мобилка (<900px) не тронута: там сабнав статичен (`position:static`).
- `prefers-reduced-motion` не затрагивается (фикс не про анимации).

## Регрессия

В `tests/settings_design_r8949_offline.py` добавлен блок BUGS-r8950 (5 проверок):
у `.page-inner` нет `overflow-x:hidden`, есть `overflow-x:clip`, `.settings-subnav`
остаётся `position:sticky`, ниже 900px — `position:static`.

| Прогон | Результат |
| --- | --- |
| `python3 app/ui-source/build.py app` | 65 drop-in + preview.html, whitelist OK |
| `tests/settings_design_r8949_offline.py` | 24/24 |
| `tests/settings_spy_offline.mjs` | 5/5 |
| `tests/phase6_static.py` | 838/838 |
| `tests/phase6_deep_static.py` | 145/145 |
| `tests/bugfix_r8948_offline.py` | 98/98 |
| `tests/generated_resources_offline.py` | PASS |

Живое подтверждение (сабнав виден у «Опасной зоны», отсутствие горизонтальной
полосы) — за владельцем на Windows-сборке.
