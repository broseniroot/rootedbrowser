> **АРХИВ — было, но не актуально.** Причина: мануал интеграции полных архивов работника (newdesign/*.zip, бэкапы, review-архивы). Так больше не работаем: источник правды — main на GitHub. Сборка и тесты — PROJECT-GUIDE.md §3–4.
> Актуальное: [`PROJECT-GUIDE.md`](../../PROJECT-GUIDE.md) и [`docs/PROJECT-STATUS.md`](../PROJECT-STATUS.md). Прежний путь: `BUILD-MANUAL.md`.

# МАНУАЛ: сборка ROOTED от А до Я

Пошаговый процесс интеграции: от получения архива работника до собранного и проверенного exe.
Все команды проверены на реальной машине (Windows 11 x64, Git Bash, MSVC 2022, CMake, Python 3, Node 18+).
О проекте в целом — читай `PROJECT-GUIDE.md`. Про установщик — `newdesign/TZ-INSTALLER-2026-09-16.md`.

---

## 0. Среда (проверить один раз)

| Компонент | Как проверить | Примечание |
|---|---|---|
| Windows 10/11 x64 | — | только x64 |
| Visual Studio 2022 + C++ workload + Win SDK | `cl` в Developer Command Prompt | нужен для MSVC |
| CMake | `cmake --version` | 3.27+ |
| Python 3 | `python --version` | только stdlib для build.py |
| Node.js 18+ | `node --version` | для `.mjs`-тестов |
| Git Bash | — | все команды ниже в его синтаксисе |

В примерах ниже используйте путь к корню вашей копии ROOTED. В Git Bash сначала задайте переменную, например: `export ROOTED_WORKSPACE="/c/path/to/rootedbrowser"` (подставьте свой путь).
```bash
cd "${ROOTED_WORKSPACE:?Укажите путь к локальной копии ROOTED}"
```

---

## 1. Получение архива работника

Архив приходит в `newdesign/senoos-rXXXX-*.zip`. Он содержит **весь** `app/` (не диф) и
`app/REVISION-rXXXX.md` с описанием изменений. После установки перенести его в
`docs/revisions/` (с r8955 история ревизий живёт там, а не в `app/`).

Осмотреть до установки:
```bash
unzip -l newdesign/senoos-r8944-summary.zip | head -12     # структура: всё внутри app/
unzip -l newdesign/senoos-r8944-summary.zip | grep REVISION # какие ревизии внутри
```

---

## 2. БЭКАП текущих исходников (ОБЯЗАТЕЛЬНО перед установкой)

```bash
cd "${ROOTED_WORKSPACE:?Укажите путь к локальной копии ROOTED}" && python - <<'EOF'
import zipfile, os, hashlib
FULL='backups/app-KNOWN-GOOD-PRE-<метка>-2026-09-16.zip'   # имя с причиной, напр. PRE-r8944
with zipfile.ZipFile(FULL,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as zf:
    for root,dirs,files in os.walk('app'):
        for f in files:
            p=os.path.join(root,f); zf.write(p,p)
h=hashlib.sha256(open(FULL,'rb').read()).hexdigest()
print(f"{FULL}  {os.path.getsize(FULL)/1e6:.2f} MB  sha256={h[:16]}…")
EOF
```
Записать sha256 в чат/заметку. Откат = распаковать этот zip поверх репо и пересобрать (шаг 8).

---

## 3. Закрыть браузер (иначе LNK1104 на линковке)

```bash
taskkill //F //IM rooted.exe
```
В Git Bash слэши двойные: `//F //IM`. Если процессов нет — команда вернёт ошибку, это нормально.

---

## 4. Установить архив работника (полная замена app/)

```bash
unzip -o -q newdesign/senoos-r8944-summary.zip -d . && echo INSTALLED
```

Проверить, что обещанные ревизией изменения реально в дереве (grep по маркерам из REVISION):
```bash
grep -c "AdoptPopupTab" app/src/shell.cc        # пример для r8941+
grep -c "markupLikely"  app/ui-source/ai-core.js # пример для r8940+
ls app/tests/ai_dsml_offline.mjs
```

---

## 5. Пересобрать UI (build.py = генератор ui-source → ui)

```bash
python app/ui-source/build.py        # без аргумента пишет в app/ (ui/, src/*.generated.h, preview.html)
```
Ожидаемый хвост:
```
API contract: api-XXXXXXXXXX… 26 permissions, 104 methods, 21 help topics checked
Built 65 drop-in resources and preview.html; whitelist OK
```
- Смена хеша `api-…` между сборками — НОРМА (это содержательный хеш контракта).
- `AssertionError: rooted:// whitelist missing` — в HTML/JS появился `src=`/`href=`, которого нет в
  белом списке scheme.cc. Лечится: не использовать литеральный `src="..."` для runtime-значений
  (см. `data-icon` паттерн в pages.js) или добавить файл в whitelist scheme.cc осознанно.
- Ошибка про transfer-extension — отсутствуют файлы `app/transfer-extension/` (manifest.json и др.).

Примечание: CMake дергает build.py сам как шаг сборки, так что шаг 6 можно пропустить и сразу
идти в шаг 7 — но запуск руками раньше даёт раннюю диагностику whitelist'а.

---

## 6. Сборка MSVC

```bash
cmake --build build --config Release
```
- Занимает 2–5 минут (codegen → C++ → link).
- Ожидаемый хвост: `rooted.vcxproj -> ...\build\Release\rooted.exe`.
- **LNK4199 … игнорируется** — безвредные предупреждения про /DELAYLOAD, их ~10 штук, норма.
- **LNK1104: не удается открыть файл rooted.exe** — браузер запущен. `taskkill //F //IM rooted.exe`, повторить.
- **error C2039/C2664/…** — правки работника не компилируются MSVC (у него Linux, он проверить не мог).
  Чинить по месту; если правка принципиально чужая и сомнительная — откат файла к бэкапу и запись в
  отчёт работнику.

Холодная сборка с нуля (пустой/удалённый build/):
```bash
cmake -S app -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```
(CEF SDK уже в репо — `cef_engine/`; качать ничего не нужно. Первая холодная сборка ~10–20 мин.)

---

## 7. Тесты

Из `app/tests`. **Интерпретаторы: `.py` → python, `.mjs` → node** (не перепутать — python на .mjs
падает с SyntaxError и это не баг теста).

```bash
cd app/tests
python run_revision_checks.py --group syntax   # ожидание: 60/60
python run_revision_checks.py --group offline  # ожидание: 0 FAIL (KNOWN — см. known_failures.txt)
npm ci && python run_revision_checks.py --group browser  # Playwright; тот же принцип
node ai_dsml_offline.mjs                        # AI-восстановление разметки: all checks passed
node agent_summary_offline.mjs                  # summary: 13/13
node omnibox_core_offline.mjs                   # омнибокс
python telegram_offline.py                      # телеграм
```

**Известные падения** (с r8955) ведутся в `app/tests/known_failures.txt`: такие тесты
запускаются и помечаются `KNOWN`, группа падает только на **новых** ошибках (так же в CI,
`.github/workflows/checks.yml`). Починили тест — удалите строку из списка (раннер подскажет:
`PASS (listed in known_failures.txt — remove it)`).

---

## 8. Запуск и живая проверка

```bash
cd build/Release && (./rooted.exe &)
```
- Лог: `%LOCALAPPDATA%/Rooted/debug.log` (пишутся WARNING и ERROR; INFO не пишет).
  Полезно: `grep -E "rooted/password-manager|ERROR" "$LOCALAPPDATA/Rooted/debug.log" | tail`
- Живые проверки — по содержимому REVISION ревизии: что обещано, то и проверять
  (омнибокс-подсказки, вкладки, чат, импорт, подсказка паролей и т.д.).
- Профиль браузера НЕ в build/ — в `%LOCALAPPDATA%/Rooted/`, переживает пересборку.
- Если браузер ведёт себя странно после установки архива — сначала попробовать закрыть и запустить
  заново (восстановление сессии могло подхватить старое состояние).

---

## 9. Финальный архив для работника (review)

```bash
cd "${ROOTED_WORKSPACE:?Укажите путь к локальной копии ROOTED}" && python - <<'EOF'
import zipfile, os, hashlib
OUT='backups/senoos-rXXXX-integration-for-review-YYYY-MM-DD.zip'
with zipfile.ZipFile(OUT,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as zf:
    for root,dirs,files in os.walk('app'):
        # зависимости тестов (npm ci), кэши Python и старая копия generated не нужны работнику
        dirs[:]=[d for d in dirs if d not in ('node_modules','__pycache__','generated')]
        for f in files:
            if f=='preview.html': continue
            p=os.path.join(root,f); zf.write(p,p)
h=hashlib.sha256(open(OUT,'rb').read()).hexdigest()
print(f"{OUT}  {os.path.getsize(OUT)/1e6:.2f} MB  sha256={h[:16]}…")
EOF
```
(исключаются `node_modules/`, `__pycache__/`, `generated/` и `preview.html`; exe/dll внутрь не класть — работник всё равно не соберёт).
Сопровождать отчётом: что ставилось, что проверено, что сломано, что передано работнику
(шаблон — `newdesign/REPORT-*.md`, `ZCODE-*-INTEGRATION-REPORT*`).

---

## 10. Откат (если раунд провалился)

```bash
taskkill //F //IM rooted.exe
unzip -o -q backups/app-KNOWN-GOOD-PRE-<метка>.zip -d .    # поверх репо
cmake --build build --config Release
```
Данные пользователя (`%LOCALAPPDATA%/Rooted`) бэкапы не трогают — они вне app/.

---

## 11. Известные грабли (сводка)

| Симптом | Причина | Действие |
|---|---|---|
| LNK1104 rooted.exe | браузер запущен | taskkill, пересборка |
| LNK4199 /DELAYLOAD… | норма | игнорировать |
| whitelist missing: … | litеральный src/href в HTML | data-паттерн или whitelist scheme.cc |
| python на .mjs → SyntaxError | не тот интерпретатор | node |
| offline 23/38 | устаревшие тесты (см. §7) | сверить со списком известных |
| окно пустое/белое после установки | restore сессии подхватил старое | перезапуск браузера |
| chrome://gpu «Software only» | нет (если случилось) | проверь vk_swiftshader_icd.json + libEGL.dll на месте |
