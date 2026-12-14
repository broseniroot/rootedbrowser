# ROOTED

Браузер для Windows 10/11 x64 на CEF 144 (Chromium 144). Ядро на C++17/MSVC, своя оболочка на HTML/CSS/JS по схеме `rooted://`.
Внутри: ИИ-агент с инструментами для страниц, вкладок и MCP-серверов, менеджер паролей, импорт из других браузеров, блокировщик (Shields), модули, Design API и Automation API.

**Начинать с [`PROJECT-GUIDE.md`](PROJECT-GUIDE.md)** — это проводник по проекту: как устроен, как собирать и тестировать, где что лежит, правила.

| Что | Где |
|---|---|
| Проводник: устройство, сборка, тесты, правила | [`PROJECT-GUIDE.md`](PROJECT-GUIDE.md) |
| Состояние: что сделано, что работает, что дальше | [`docs/PROJECT-STATUS.md`](docs/PROJECT-STATUS.md) |
| Ветки: какая для чего, куда коммитить, как сливать | [`docs/BRANCHES.md`](docs/BRANCHES.md) |
| Установщик: план и как он устроен | [`docs/INSTALLER-PLAN.md`](docs/INSTALLER-PLAN.md) |
| Ветки: какая для чего | [`docs/BRANCHES.md`](docs/BRANCHES.md) |
| Текущие замечания владельца (не исправлены) | [`docs/PROJECT-STATUS.md`](docs/PROJECT-STATUS.md) §0, [`docs/feedback/8.9.9.9/`](docs/feedback/8.9.9.9/) |
| Виды ИИ-чата: референсы и требования к переделке | [`docs/AI-CHAT-STYLES-PLAN.md`](docs/AI-CHAT-STYLES-PLAN.md) §9 |
| Старые баг-репорты (закрыты) | [`reports/`](reports/), [`docs/BUGS-8.9.9.8.md`](docs/BUGS-8.9.9.8.md) |
| API для модулей и интеграций | [`app/docs/`](app/docs/) |
| Старое и неактуальное | [`docs/archive/`](docs/archive/) |

## Быстрые команды

```bash
python app/ui-source/build.py app                         # ui-source → app/ui + generated-файлы
python app/tests/run_revision_checks.py --group syntax
python app/tests/run_revision_checks.py --group offline
python app/tests/run_revision_checks.py --group browser   # нужен npm ci в app/tests
```

Сборка на Windows: [`PROJECT-GUIDE.md` §3](PROJECT-GUIDE.md#3-сборка-и-запуск-windows). Владелец сам не собирает: сборки для него делает CI (артефакт `installer` по черновому PR #4). Актуальная ветка — `feature/media-codecs` (8.9.9.9), в `main` — 8.9.9.6.

## Установщик

```powershell
cmake --build build --config Release -- /m
powershell -ExecutionPolicy Bypass -File tools\build_installer.ps1 -Build build\Release -DownloadNode
# → dist\RootedSetup-<версия>.exe и dist\RootedSetup-<версия>.exe.sha256 (нужен Inno Setup 6.7+)
```

Установщик полный и офлайн (Node.js для MCP внутри), по умолчанию ставит «только для меня» без прав администратора; данные пользователя (`%LOCALAPPDATA%\Rooted`) при удалении по умолчанию сохраняются.

**Установщик пока без цифровой подписи.** При первом запуске Windows SmartScreen покажет «Система Windows защитила ваш компьютер» → нажмите **«Подробнее»** → **«Выполнить в любом случае»**. Перед этим проверьте, что файл не подменён — SHA-256 должен совпасть с `.sha256` рядом с установщиком:

```powershell
certutil -hashfile RootedSetup-8.9.9.9.exe SHA256
# или: (Get-FileHash RootedSetup-8.9.9.9.exe).Hash
```

Тихая установка/удаление: `RootedSetup-<версия>.exe /VERYSILENT` (параметры — [`docs/INSTALLER-PLAN.md` §13](docs/INSTALLER-PLAN.md#13-реализация-как-сделано)).
