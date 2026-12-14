# Архив: было, но не актуально

Здесь лежат документы, которые описывали проект раньше. Код с тех пор ушёл вперёд: **не опираться на них**.
Актуальное — [`PROJECT-GUIDE.md`](../../PROJECT-GUIDE.md) (проводник) и [`docs/PROJECT-STATUS.md`](../PROJECT-STATUS.md) (состояние).

В [сводке за октябрь](PROJECT-STATUS-2026-10-13.md) сохранены устройство проекта, прежние проверки и решения для 8.9.10.1–8.9.10.19. [История веток](BRANCHES-2026-10-13.md) описывает цепочку до интеграции. Номера PR из этих документов исторические.

В начале каждого файла — плашка с причиной и прежним путём.

| Файл | Прежний путь | Почему не актуально |
|---|---|---|
| [`BUILD-MANUAL-worker-archives.md`](BUILD-MANUAL-worker-archives.md) | `BUILD-MANUAL.md` | мануал интеграции полных архивов работника (newdesign/*.zip, бэкапы, review-архивы). Так больше не работаем: источник правды — main на GitHub. Сборка и тесты — PROJECT-GUIDE.md §3–4. |
| [`TODO-phases-plan.md`](TODO-phases-plan.md) | `TODO.md` | первоначальный план по фазам Ф0–Ф8 (чекбоксы не обновлялись с Ф3). Актуальное состояние — docs/PROJECT-STATUS.md. |
| [`app-docs/OMNIBOX-ACCEPTANCE-r8935.md`](app-docs/OMNIBOX-ACCEPTANCE-r8935.md) | `app/docs/OMNIBOX-ACCEPTANCE.md` | приёмка подсказок омнибокса r8935; поведение с тех пор менялось (r8941–r8955). Актуальная проверка — app/tests/omnibox_browser.mjs. |
| [`app-docs/PHASE6-WINDOWS-ACCEPTANCE.md`](app-docs/PHASE6-WINDOWS-ACCEPTANCE.md) | `app/docs/PHASE6-WINDOWS-ACCEPTANCE.md` | чек-лист приёмки фазы 6 (Automation/модули). Фаза принята; текущий список ручных проверок — docs/PROJECT-STATUS.md §5. |
| [`app-docs/PHASE7-IMPLEMENTATION.md`](app-docs/PHASE7-IMPLEMENTATION.md) | `app/docs/PHASE7-IMPLEMENTATION.md` | заметка о реализации фазы 7 (импорт, хоткеи, загрузки). Реализовано и с тех пор переделано. |
| [`app-docs/ROUND8-UI-FIXES-2026-09-11.md`](app-docs/ROUND8-UI-FIXES-2026-09-11.md) | `app/docs/ROUND8-UI-FIXES.md` | «раунд 8» сентября 2026-09-11 (ещё до r8955) — не путать с раундом 8 в reports/FIXES-r8955. Все пункты давно в коде. |
| [`app-docs/TESTING-r8936.md`](app-docs/TESTING-r8936.md) | `app/docs/TESTING-r8936.md` | результаты прогона тестов r8936. Текущие цифры — PROJECT-GUIDE.md §4. |
| [`app-docs/TZ-MODULE-API-V2.md`](app-docs/TZ-MODULE-API-V2.md) | `app/docs/TZ-MODULE-API-V2.md` | ТЗ Module API v2 — выполнено. Актуальный справочник — app/docs/MODULE-API.md. |
| [`app-docs/TZ-PHASE6-AUTOMATION-MODULES.md`](app-docs/TZ-PHASE6-AUTOMATION-MODULES.md) | `app/docs/TZ-PHASE6-AUTOMATION-MODULES.md` | ТЗ фазы 6 — выполнено. Справочники — app/docs/AUTOMATION-API.md, app/docs/MODULE-API.md. |
| [`app-docs/TZ-PHASE7-IMPORT-HOTKEYS-DOWNLOADS.md`](app-docs/TZ-PHASE7-IMPORT-HOTKEYS-DOWNLOADS.md) | `app/docs/TZ-PHASE7-IMPORT-HOTKEYS-DOWNLOADS.md` | ТЗ фазы 7 — выполнено; импорт, загрузки и логотип с тех пор переделаны (r8940, r8955). |
| [`app-docs/ZCODE-RFX2-FINAL-REPORT.md`](app-docs/ZCODE-RFX2-FINAL-REPORT.md) | `app/docs/ZCODE-RFX2-FINAL-REPORT.md` | отчёт интеграции архива rfx2 (2026-09-10). |
| [`reports/BUGS-r8949-settings-design-2026-09-18.md`](reports/BUGS-r8949-settings-design-2026-09-18.md) | `reports/BUGS-r8949-settings-design-2026-09-18.md` | баг-репорт закрыт в своей ревизии (r8949–r8954). Текущий — reports/BUGS-r8955-owner-2026-09-26.md. |
| [`reports/BUGS-r8950-subnav-sticky-2026-09-18.md`](reports/BUGS-r8950-subnav-sticky-2026-09-18.md) | `reports/BUGS-r8950-subnav-sticky-2026-09-18.md` | баг-репорт закрыт в своей ревизии (r8949–r8954). Текущий — reports/BUGS-r8955-owner-2026-09-26.md. |
| [`reports/BUGS-r8951-search-danger-2026-09-18.md`](reports/BUGS-r8951-search-danger-2026-09-18.md) | `reports/BUGS-r8951-search-danger-2026-09-18.md` | баг-репорт закрыт в своей ревизии (r8949–r8954). Текущий — reports/BUGS-r8955-owner-2026-09-26.md. |
| [`reports/BUGS-r8952-flash-chips-2026-09-18.md`](reports/BUGS-r8952-flash-chips-2026-09-18.md) | `reports/BUGS-r8952-flash-chips-2026-09-18.md` | баг-репорт закрыт в своей ревизии (r8949–r8954). Текущий — reports/BUGS-r8955-owner-2026-09-26.md. |
| [`reports/BUGS-r8953-owner-2026-09-18.md`](reports/BUGS-r8953-owner-2026-09-18.md) | `reports/BUGS-r8953-owner-2026-09-18.md` | баг-репорт закрыт в своей ревизии (r8949–r8954). Текущий — reports/BUGS-r8955-owner-2026-09-26.md. |
| [`reports/BUGS-r8954-session-corners-2026-09-19.md`](reports/BUGS-r8954-session-corners-2026-09-19.md) | `reports/BUGS-r8954-session-corners-2026-09-19.md` | баг-репорт закрыт в своей ревизии (r8949–r8954). Текущий — reports/BUGS-r8955-owner-2026-09-26.md. |
| [`reports/TODO-coder-gaps-r8955-2026-09-26.md`](reports/TODO-coder-gaps-r8955-2026-09-26.md) | `reports/TODO-coder-gaps-r8955-2026-09-26.md` | остаток задачи кодера. Пункт «буквы вместо фавиконов» неверен: фавиконы сайтов на вкладках работают, у rooted:// страниц теперь свои SVG-иконки. Остальное — в docs/PROJECT-STATUS.md. |

## Удалено без архива (дубли и мёртвые копии)

- `app/docs/TODO.md` — точная копия корневого `TODO.md` (он сам в архиве как `TODO-phases-plan.md`).
- `app/docs/examples/examples/*` — побайтовые дубли `app/docs/examples/*` (в архив документации Design API не входили).
- `app/tests/tests/*` — «исторические копии» старых проверок из исходного архива работника. Их собственный README запрещал их запускать; актуальные версии — в `app/tests/`.

В git-истории всё это сохраняется: `git log --all -- <путь>`.
