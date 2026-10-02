# ROOTED

Браузер для Windows 10/11 x64 на CEF 144 (Chromium 144). Ядро на C++17/MSVC, своя оболочка на HTML/CSS/JS по схеме `rooted://`.
Внутри: ИИ-агент с инструментами для страниц, вкладок и MCP-серверов, менеджер паролей, импорт из других браузеров, блокировщик (Shields), модули, Design API и Automation API.

**Начинать с [`PROJECT-GUIDE.md`](PROJECT-GUIDE.md)** — это проводник по проекту: как устроен, как собирать и тестировать, где что лежит, правила.

| Что | Где |
|---|---|
| Проводник: устройство, сборка, тесты, правила | [`PROJECT-GUIDE.md`](PROJECT-GUIDE.md) |
| Состояние: что сделано, что работает, что дальше | [`docs/PROJECT-STATUS.md`](docs/PROJECT-STATUS.md) |
| План установщика | [`docs/INSTALLER-PLAN.md`](docs/INSTALLER-PLAN.md) |
| Текущий баг-репорт и исправления | [`reports/`](reports/) |
| API для модулей и интеграций | [`app/docs/`](app/docs/) |
| Старое и неактуальное | [`docs/archive/`](docs/archive/) |

## Быстрые команды

```bash
python app/ui-source/build.py app                         # ui-source → app/ui + generated-файлы
python app/tests/run_revision_checks.py --group syntax
python app/tests/run_revision_checks.py --group offline
python app/tests/run_revision_checks.py --group browser   # нужен npm ci в app/tests
```

Сборка на Windows: [`PROJECT-GUIDE.md` §3](PROJECT-GUIDE.md#3-сборка-и-запуск-windows).
