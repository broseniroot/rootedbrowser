# ROOTED

Браузер на CEF 144 (Chromium 144) для Windows x64: C++17/MSVC-ядро и собственная
оболочка на HTML/CSS/JS, которая отдаётся схемой `rooted://`. Внутри ИИ-агент с
инструментами для работы со страницей, менеджер паролей, импорт из других браузеров,
блокировщик (Shields), система модулей, Design API и Automation API.

| Что | Где |
|---|---|
| Устройство проекта, статус, правила | [`PROJECT-GUIDE.md`](PROJECT-GUIDE.md) |
| Сборка и интеграция ревизий | [`BUILD-MANUAL.md`](BUILD-MANUAL.md) |
| План по фазам | [`TODO.md`](TODO.md) |
| История ревизий (`REVISION-rXXXX.md`) | [`docs/revisions/`](docs/revisions/) |
| Баг-репорты владельца | [`docs/reports/`](docs/reports/) |
| API-документация (Module/Automation/Design) | [`app/docs/`](app/docs/) |
| Утилиты Windows (скриншоты, иконка) | [`tools/windows/`](tools/windows/) |

## Структура

```
app/
  src/          C++ (CEF-клиент, вкладки, ИИ, пароли, импорт, модули, схема rooted://)
  ui-source/    исходники интерфейса — править здесь
  ui/           сгенерированная поставка интерфейса (build.py), в гите
  tests/        offline/syntax/browser-проверки (Python, Node, Playwright)
  verification/ последние результаты прогонов
docs/           ревизии, баг-репорты, заметки
tools/          вспомогательные скрипты
```

## Быстрые команды

```bash
python app/ui-source/build.py          # ui-source → app/ui, app/src/*.generated.h, app/preview.html
cd app/tests && npm ci                 # Playwright для browser-группы
python app/tests/run_revision_checks.py --group syntax
python app/tests/run_revision_checks.py --group offline
python app/tests/run_revision_checks.py --group browser
```

Устаревшие тесты, которые ещё не обновлены, перечислены в
[`app/tests/known_failures.txt`](app/tests/known_failures.txt): они запускаются и
попадают в отчёт, но группа падает только на новых ошибках. Те же три группы гоняет
CI (`.github/workflows/checks.yml`); MSVC-сборка и живая проверка — на Windows по
`BUILD-MANUAL.md`.
