> **АРХИВ — было, но не актуально.** Причина: отчёт интеграции архива rfx2 (2026-09-10).
> Актуальное: [`PROJECT-GUIDE.md`](../../../PROJECT-GUIDE.md) и [`docs/PROJECT-STATUS.md`](../../PROJECT-STATUS.md). Прежний путь: `app/docs/ZCODE-RFX2-FINAL-REPORT.md`.

# Отчёт zcode: сборка Module API v2 real-fixes (rfx, 2026-09-10)

## Результат
Чистая установка rfx-состояния (полная замена src/ui-source/ui/docs/api/examples из его архива, без смешивания). Собрано, запущено, работает. Все заявленные исправления подтверждены в коде ДО установки.

## Проверка заявлений работника (по коду, не на слово)
- media.list/get — реальный скан активных <video>/<audio> через инжект ✓
- media.control — play/pause/seek/volume/mute через инжект ✓
- memory.read/write/scan — ReadProcessMemory/WriteProcessMemory/VirtualProtectEx/scan в module_host_main.cc:815-817 ✓ (opt-in красная галка)
- hooks.modify request.before — RootedModuleV2BeforeRequest подключён к request-флоу (block/redirect/setHeaders/removeHeaders, glob-паттерны, лимиты, запрет Host/Content-Length) ✓
- Тема одним событием без запоздалого designGet ✓
- ROOTED$9 → Rooted ✓ (0 остатков)
- AI-панель не вытесняет вкладки: min_content 320px в shell.cc:1114 ✓
- Резервный MessageBox при несработавшем TaskDialog ✓ (modules.cc:716-717)
- Скилл-кнопка в композере ✓ (живьём)

## Сборка
- Чисто (только LNK4199). rooted.exe 2.51 МБ + rooted_module_host.exe.
- ui 48 ресурсов, whitelist OK, docs/schema/examples/api восстановлены полностью.
- Запуск живьём: сессия восстановилась, rooted://modules рендерится, журнал modules.log виден (история сканов с 09:13), «Модель доверия» плашка на месте, бренд Rooted.

## Замечено при живой установке (мелочи)
- ui-source в поставке rfx2 НЕ содержал assets/ (logo-round/strip.png) — build.py падал, вылечено копированием ассетов из текущего ui. Работнику: включить assets/ в архив или генерировать заглушки.
- rooted://modules показал «ХОСТ НЕ ЗАПУЩЕН» и 0 модулей — корректно: папка modules пуста, хост спавнится только при наличии модулей (fail-closed подтверждён).

## Смок-лист владельцу (по PHASE6-WINDOWS-ACCEPTANCE)
1. Подложить example-модули (hello-world и др.) → Пересканировать → хост спавнится, статус running.
2. Краш-модуль (сломать main.js) → браузер жив, crashed, кнопка включения.
3. media.list/control на живом YouTube.
4. memory.*: красная галка → read/write/scan.
5. hooks request.before на живом сайте (блок/redirect/headers).
6. ai.raw.complete и ai.subagent.spawn — ожидаем явный отказ (осознанно не сделано).
7. Закрытие браузера: rooted_module_host.exe исчезает из процессов.
