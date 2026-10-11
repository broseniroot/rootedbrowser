# Rooted Design API v1

> Версия контракта: `rooted.design/v1`  
> Первая реализация: ROOTED F5 · расширение motion/fonts/profiles: ROOTED F6\
> Назначение: полная кастомизация **дизайна и расположения внутренних элементов браузера** без изменения их поведения.
>
> **Граница доступа:** полный v1 ниже — API доверенных внутренних страниц. ИИ использует отдельные инструменты оформления с пользовательским режимом доступа. Модулям полный v1 и запись в design.json не предоставляются. Для них существует только разрешение `design.scoped` и временный Override Registry: контракт и актуальные методы — в сгенерированном [MODULE-API.md](MODULE-API.md), раздел «Scoped-дизайн», и `system.list`. Пример: `examples/modules/newtab-night`. Отключение, краш и выгрузка автоматически снимают оверлей, не изменяя сохранённую пользовательскую тему.

## Содержание

1. [Что это такое](#1-что-это-такое)
2. [Быстрый старт](#2-быстрый-старт)
3. [Границы и модель безопасности](#3-границы-и-модель-безопасности)
4. [Формат файла темы](#4-формат-файла-темы)
5. [JavaScript API](#5-javascript-api)
6. [Токены палитры](#6-токены-палитры)
7. [Фон и фоновые изображения](#7-фон-и-фоновые-изображения)
8. [Типографика, формы и плотность](#8-типографика-формы-и-плотность)
9. [Размеры и нативная геометрия](#9-размеры-и-нативная-геометрия)
10. [Расположение оболочки](#10-расположение-оболочки)
11. [Частичная перепись элемента](#11-частичная-перепись-элемента)
12. [Полная визуальная перепись через customCSS](#12-полная-визуальная-перепись-через-customcss)
13. [Области применения](#13-области-применения)
14. [Стабильные element ID](#14-стабильные-element-id)
15. [События](#15-события)
16. [Импорт, экспорт и ревизии](#16-импорт-экспорт-и-ревизии)
17. [Ошибки и лимиты](#17-ошибки-и-лимиты)
18. [Практические рецепты](#18-практические-рецепты)
19. [Версионирование](#19-версионирование)
20. [ИИ и Design API](#20-ии-и-design-api)
21. [Контекст элемента и управление вложениями](#21-контекст-элемента-и-управление-вложениями)

---

## 1. Что это такое

Rooted Design API — слой над внутренним HTML/CSS-интерфейсом ROOTED. Он состоит из трёх уровней:

1. **Базовые настройки** — палитра, фон, локальное фото, шрифт, масштаб, скругления, тени, плотность и размеры.
2. **Структурное расположение** — вкладки сверху/слева/справа, порядок групп панели инструментов и частей вкладки.
3. **Design API** — адресная стилизация стабильных элементов и полный пользовательский CSS.

Конфигурация хранится в `%LOCALAPPDATA%\Rooted\design.json`. Файл отделён от обычного `settings.json`: большое изображение или ошибка темы не повреждает историю, закладки и обычные настройки.

Редактор: `rooted://design`. Из окна **Оформление** на новой вкладке туда ведёт отдельная кнопка **Открыть продвинутый редактор Design API**. Именованные профили хранятся отдельно в `%LOCALAPPDATA%\Rooted\design-profiles.json`.

### Что означает «полная перепись»

Можно полностью изменить внешний вид элемента: фон, границы, шрифт, размеры, отступы, тени, opacity, transform, display, CSS Grid/Flex-позицию и порядок. Можно скрыть визуальный элемент.

Нельзя подменять JavaScript, URL команды или обработчик клика. Например, кнопку щитов можно переместить, увеличить и полностью перерисовать CSS, но она всё равно остаётся кнопкой щитов. Это намеренная граница безопасности.

---

## 2. Быстрый старт

### Через интерфейс

1. Откройте `rooted://design`.
2. Выберите основу: ROOTED, OLED, Forest, Nord, Sunset или Paper.
3. Измените палитру, фон, шрифт, motion, размеры и расположение.
4. Изменения предварительно применяются сразу и автоматически сохраняются через 550 мс.
5. Нажмите **Сохранить как**, чтобы создать быстро переключаемый профиль; активный профиль дальше синхронизируется при сохранении.
6. Нажмите **Экспорт темы**, чтобы получить `*.rooted-theme.json`.

### Минимальная тема

```json
{
  "api": "rooted.design/v1",
  "meta": {
    "name": "My Green Theme",
    "author": "me",
    "description": "Моя тема"
  },
  "appearance": { "theme": "dark", "accent": "mint" },
  "tokens": {
    "bg": "#09110d",
    "surface": "#111c16",
    "raised": "#1c2b22",
    "text": "#f1f7f3",
    "muted": "#a4b9ab",
    "line": "#31483a",
    "accent": "#73efac",
    "accentInk": "#07170e"
  }
}
```

Неуказанные поля берутся из безопасных значений по умолчанию.

### Программно

На внутренней странице ROOTED:

```js
await RootedDesign.patch({
  tokens: { accent: "#ff9e64" },
  shape: { radius: 14, tabRadius: 12 }
}, { save: true });
```

---

## 3. Границы и модель безопасности

### Где доступен API

`window.RootedDesign` создаётся только во внутренних документах схемы `rooted://`. Обычная веб-страница `https://example.com` не получает этот объект и не может читать или изменять тему.

### Что запрещено

В `customCSS` и значениях `elements.*.style` запрещены:

- `@import`;
- `javascript:` и `vbscript:`;
- `expression()`;
- `behavior:`;
- `-moz-binding`;
- `file://` и `ftp://`;
- `http://` и `https://` внутри CSS.

Это предотвращает активное содержимое и скрытые сетевые запросы из CSS. Сетевые исключения разрешены только в явных валидируемых полях: `background.image` для фона и `typography.fontUrl` для Google Fonts либо HTTPS WOFF/WOFF2/TTF/OTF. Для полностью локальной темы редактор превращает изображение в `data:image/...`, а шрифт — в `data:font/...;base64,...`.

### Что API не делает

- не внедряет CSS/JS на посещаемые сайты;
- не меняет команды кнопок;
- не читает историю, токены ИИ, cookie или содержимое страниц;
- не выполняет HTML из темы;
- не загружает произвольные ресурсы из CSS; внешний шрифт разрешён только через валидируемый `typography.fontUrl`;
- не запускает код из JSON.

### Защита от повреждённой темы

Перед записью работают две проверки:

1. JS-валидатор — даёт понятные ошибки в редакторе;
2. C++-валидатор — повторно проверяет документ, глубину, объём, CSS и изображение.

Если существующий `design.json` повреждён, ROOTED запускается с базовым дизайном, не перезаписывая историю и закладки.

---

## 4. Формат файла темы

Полный каркас:

```json
{
  "api": "rooted.design/v1",
  "revision": 0,
  "meta": {
    "name": "Theme name",
    "author": "Author",
    "description": "Description"
  },
  "appearance": {
    "theme": "dark",
    "accent": "mint"
  },
  "tokens": {},
  "background": {
    "type": "default",
    "color": "",
    "gradient": "",
    "gradientMode": "css",
    "gradientSpec": {
      "type": "linear",
      "angle": 135,
      "position": "center",
      "stops": [
        { "color": "#101915", "position": 0 },
        { "color": "#274536", "position": 100 }
      ]
    },
    "image": "",
    "fit": "cover",
    "position": "center",
    "repeat": "no-repeat",
    "blur": 0,
    "brightness": 100,
    "overlay": 0
  },
  "typography": {
    "family": "system",
    "customFamily": "",
    "fontUrl": "",
    "fontFormat": "auto",
    "fontDisplay": "swap",
    "scale": 100,
    "weight": 400,
    "lineHeight": 1.5
  },
  "motion": {
    "enabled": true,
    "defaultDuration": 180,
    "defaultEasing": "cubic-bezier(.2,.8,.2,1)",
    "reducedMotion": "respect",
    "keyframes": {}
  },
  "shape": {
    "radius": 10,
    "controlRadius": 7,
    "tabRadius": 8,
    "borderWidth": 1,
    "shadow": "soft"
  },
  "density": "comfortable",
  "metrics": {
    "tabHeight": 34,
    "toolbarHeight": 30,
    "bookmarksHeight": 26,
    "chromeWidth": 264,
    "tabMinWidth": 64,
    "tabMaxWidth": 196,
    "iconSize": 16,
    "controlHeight": 36,
    "sidebarWidth": 248,
    "pageWidth": 1120
  },
  "layout": {
    "tabsPosition": "top",
    "toolbarOrder": ["navigation", "omnibox", "shields", "downloads", "ai"],
    "tabOrder": ["favicon", "title", "audio", "close"],
    "compactLabels": false
  },
  "surfaces": {
    "opacity": 100,
    "sidebar": null,
    "cards": null,
    "search": null,
    "chrome": null,
    "ai": null,
    "blur": false
  },
  "elements": {},
  "customCSS": "",
  "scopes": {}
}
```

### `api`

Обязательная строка `rooted.design/v1`. Тема с неизвестной major-версией не применяется.

### `revision`

Служебное целое число. При импорте его можно удалить. ROOTED увеличивает ревизию после каждой успешной записи и использует её для защиты от одновременного редактирования в двух окнах.

### `meta`

| Поле | Лимит | Назначение |
|---|---:|---|
| `name` | 120 символов | имя файла и темы |
| `author` | 120 | автор |
| `description` | 600 | описание |

### `appearance`

`theme`: `dark`, `light`, `system`.  
`accent`: `mint`, `ice`, `sand`, `lilac`.

Это запасная палитра. Любой её цвет можно заменить через `tokens`.

### `surfaces` (8.9.9.9)

Прозрачность панелей поверх своего фона (цвет, градиент, фото, GIF, видео). Действует только когда у страницы не системный фон (`background.type` не `default`); `100` и `blur: false` — обычный вид.

| Поле | Значение | Что меняет |
|---|---|---|
| `opacity` | 0–100, по умолчанию 100 | общая непрозрачность панелей (100 — сплошные, 0 — полностью прозрачные) |
| `sidebar` | 0–100 или `null` | боковая панель служебных страниц |
| `cards` | 0–100 или `null` | карточки, списки, поля, сегменты и списки выбора |
| `search` | 0–100 или `null` | поиск на новой вкладке и в разделах, адресная строка |
| `chrome` | 0–100 или `null` | вкладки окна браузера |
| `ai` | 0–100 или `null` | поле ввода и сообщения пользователя в панели ИИ |
| `blur` | `true` / `false` | размытие фона под панелями (`backdrop-filter`); без поддержки панели не прозрачнее 70 % |

`null` — взять общее `opacity`. Цвет панели остаётся токеном темы (`--surface`, `--bg`, `--raised`), меняется только альфа: `color-mix(in srgb, var(--surface) N%, transparent)`. Поле работает в `scopes` (например, своя прозрачность только для `newtab`), в пресетах и модулях. В интерфейсе: «Дизайн → Фоны → Панели поверх фона». Ниже 40 % без размытия текст на светлом фото читается хуже — интерфейс об этом предупреждает.

---

## 5. JavaScript API

### Общие свойства

```js
RootedDesign.api      // "rooted.design/v1"
RootedDesign.version  // 1
```

### `get()`

Возвращает глубокую копию текущего документа.

```js
const current = RootedDesign.get();
console.log(current.meta.name, current.revision);
```

Изменение полученного объекта само по себе ничего не меняет.

### `defaults()`

Возвращает новый базовый документ.

```js
const theme = RootedDesign.defaults();
theme.meta.name = "From scratch";
```

### `load()`

Читает нативный `%LOCALAPPDATA%\Rooted\design.json` и применяет его.

```js
const current = await RootedDesign.load();
```

### `validate(theme)`

Не изменяет интерфейс. Возвращает:

```ts
{
  valid: boolean,
  errors: string[],
  warnings: string[],
  value: NormalizedTheme
}
```

Пример:

```js
const report = RootedDesign.validate(candidate);
if (!report.valid) console.error(report.errors);
if (report.warnings.length) console.warn(report.warnings);
```

### `normalize(theme)`

Добавляет значения по умолчанию, ограничивает диапазоны и удаляет неизвестные element ID. Для проверки ошибок до нормализации используйте `validate()`.

### `apply(theme)`

Применяет тему локально и обновляет кэш. Нативный файл не записывается.

```js
RootedDesign.apply(theme);
```

### `preview(theme)`

Применяет тему без записи нативного файла и без перезаписи кэша. Используется редактором для live preview.

```js
const before = RootedDesign.get();
RootedDesign.preview({ ...before, density: "compact" });
// отмена предпросмотра
RootedDesign.apply(before);
```

### `save(theme)` / `commit(theme)`

Валидирует, атомарно записывает файл, увеличивает `revision`, применяет результат и уведомляет все окна.

```js
const saved = await RootedDesign.save(theme);
console.log(saved.revision);
```

`commit` — алиас `save`.

### `patch(partial, options?)`

Глубоко объединяет частичный документ с текущим.

```js
// Только preview
RootedDesign.patch({ metrics: { tabHeight: 42 } });

// Запись
await RootedDesign.patch(
  { layout: { tabsPosition: "left" } },
  { save: true, source: "my-theme-tool" }
);
```

Массивы заменяются целиком, объекты объединяются рекурсивно.

### `replace(theme, options?)`

Полностью заменяет документ. Полезно для импорта.

```js
await RootedDesign.replace(imported, { save: true });
```

### `reset()`

Удаляет пользовательскую настройку логически: записывает свежий базовый документ с новой ревизией.

```js
await RootedDesign.reset();
```

### `import(text)`

Парсит строку JSON и возвращает отчёт валидации. Не применяет тему.

```js
const report = RootedDesign.import(fileText);
if (report.valid) await RootedDesign.save(report.value);
```

### `export(options?)`

Возвращает JSON-строку. `revision` удаляется.

```js
const json = RootedDesign.export();
const portable = RootedDesign.export({ withoutImage: true });
```

`withoutImage` полезен, если локальное фото делает файл слишком большим.

### `download(filename?)`

Создаёт загрузку `*.rooted-theme.json`.

```js
RootedDesign.download("my-oled-theme");
```

### `selector(elementId)`

Возвращает внутренний CSS-селектор, закреплённый за стабильным ID.

```js
RootedDesign.selector("chrome.omnibox");
// body.chrome #url-wrap
```

Не сохраняйте полученный селектор в теме. Сохраняйте element ID: реализация селектора может измениться внутри совместимой версии.

### `elements()`

Возвращает копию полного реестра `{ elementId: selector }`.

```js
for (const [id, selector] of Object.entries(RootedDesign.elements())) {
  console.log(id, selector);
}
```

### `inspect(elementOrPoint)`

Определяет Rooted element ID для DOM-узла или точки.

```js
RootedDesign.inspect(document.activeElement);
RootedDesign.inspect({ x: 120, y: 32 });
```

Результат содержит `tag`, `id`, `classes`, `rooted[]`, `box`.

### `subscribe(callback)`

Подписка на применение темы. Возвращает функцию отписки.

```js
const off = RootedDesign.subscribe(({ design, scope, source, warnings }) => {
  console.log("theme", design.meta.name, "scope", scope, "source", source);
});
off();
```

### `scopes()`

Возвращает список поддерживаемых областей.

### Профили дизайна

```js
const store = await RootedDesign.profiles();
await RootedDesign.saveProfile("Soft motion");
await RootedDesign.activateProfile(store.profiles[0].id);
await RootedDesign.renameProfile(store.profiles[0].id, "Night motion");
await RootedDesign.deleteProfile(store.profiles[0].id);
```

- `profiles()` возвращает только метаданные: `revision`, `active`, `profiles[{id,name,updatedAt}]`;
- `saveProfile(name, id?)` сохраняет текущий активный документ и активирует профиль;
- `activateProfile(id)` записывает дизайн профиля как новую revision;
- `renameProfile(id, name)` и `deleteProfile(id)` не меняют уже отрисованный дизайн;
- `gradientCss(background)` возвращает вычисленный CSS структурного градиента и используется редактором для точного preview.

В режиме без нативного хоста предусмотрен preview-fallback в `localStorage`; в ROOTED источником истины остаётся `design-profiles.json`.

---

## 6. Токены палитры

Токены записываются в `tokens`. Значение — корректное CSS-значение цвета: HEX, RGB, HSL, `color-mix()` и т. п.

| JSON token | CSS variable | Назначение | Dark default |
|---|---|---|---|
| `bg` | `--bg` | главный фон | `#131916` |
| `surface` | `--surface` | панели | `#1d2521` |
| `raised` | `--raised` | активные/поднятые поверхности | `#29332d` |
| `dialog` | `--dialog` | диалоги и попапы | `#1c241f` |
| `text` | `--text` | основной текст | `#edf1ec` |
| `muted` | `--muted` | вторичный текст | `#a2ada5` |
| `subtle` | `--subtle` | тихие подписи | `#99a59c` |
| `line` | `--line` | разделители | `#38433c` |
| `controlLine` | `--control-line` | границы полей | `#697b6e` |
| `accent` | `--accent` | основной акцент | `#b6e9c7` |
| `accentInk` | `--accent-ink` | текст на **сплошном** акценте | `#172d1f` |
| `accentSoft` | `--accent-soft` | едва заметная подложка | вычисляется темой |
| `accentChip` | `--accent-chip` | заметная акцентная подложка | вычисляется темой |
| `textSoft` | `--text-soft` | читаемый вторичный текст | вычисляется темой |
| `glow` | `--glow` | свечение | `#7baf8715` |
| `danger` | `--danger` | опасный текст | `#f4ab9c` |
| `dangerFill` | `--danger-fill` | сплошная опасная кнопка | `#963b33` |
| `dangerSoft` | `--danger-soft` | мягкая опасная подложка | `#f4ab9c12` |

### Контрастный контракт

- `accentInk` применяется только поверх сплошного `accent`.
- Поверх `accentSoft`/`accentChip` используйте `accent` или `text`.
- Для текста интерфейса стремитесь к WCAG AA: 4.5:1, для крупного — 3:1.

### Пользовательские токены

Неизвестный корректный ключ создаёт CSS-переменную `--rooted-<kebab-case>`.

```json
"tokens": {
  "myGlow": "#61ffb033"
}
```

Результат: `--rooted-my-glow`.

---

## 7. Фон и фоновые изображения

### Цвет

```json
"background": { "type": "color", "color": "#090c0a" }
```

### Структурный градиент с несколькими стопами

```json
"background": {
  "type": "gradient",
  "gradientMode": "stops",
  "gradientSpec": {
    "type": "radial",
    "angle": 135,
    "position": "30% 20%",
    "stops": [
      { "color": "#07130f", "position": 0 },
      { "color": "#1f6450", "position": 42 },
      { "color": "#6650a8", "position": 72 },
      { "color": "#050807", "position": 100 }
    ]
  },
  "overlay": 16
}
```

`gradientSpec.type`: `linear`, `radial`, `conic`; `angle`: −360…360; `position` задаёт центр radial/conic; `stops` содержит 2–16 точек с позицией 0…100.

### Произвольный CSS-градиент и слои

```json
"background": {
  "type": "gradient",
  "gradientMode": "css",
  "gradient": "radial-gradient(circle at 75% 10%,#284b39,transparent 48%),linear-gradient(145deg,#08110d,#16281f)"
}
```

Режимы не смешиваются: `stops` использует `gradientSpec`, `css` использует `gradient`.

### Локальная фотография

В `rooted://design` нажмите **Файл**. PNG/JPEG/WebP/GIF до 3 МБ превращается в Data URL и сохраняется внутри `design.json`. Такая тема полностью локальна и переносима.

### Удалённая фотография

```json
"background": {
  "type": "image",
  "image": "https://example.com/background.webp",
  "fit": "cover",
  "position": "center",
  "repeat": "no-repeat",
  "blur": 4,
  "brightness": 78,
  "overlay": 22
}
```

Удалённый URL запрашивается при показе внутренних страниц и раскрывает серверу IP. Для приватности импортируйте файл локально.

### Поля

| Поле | Значения |
|---|---|
| `type` | `default`, `color`, `gradient`, `image` |
| `gradientMode` | `css`, `stops` |
| `gradient` | произвольный безопасный CSS background-image, до 8192 символов |
| `gradientSpec` | структурный linear/radial/conic и 2–16 стопов |
| `fit` | `cover`, `contain`, `auto`, `100% 100%` |
| `position` | любое безопасное CSS background-position, до 80 символов |
| `repeat` | `no-repeat`, `repeat`, `repeat-x`, `repeat-y` |
| `blur` | `0…40` px |
| `brightness` | `20…180` % |
| `overlay` | `0…90` % чёрного |
| `chrome` | `always` (по умолчанию), `service`, `never` — фон в области вкладок (8.9.10.7) |
| `chromeService` | `{rooted, error, pdf, viewSource}`: `false` — без фона для этого вида страниц при `chrome: "service"` |

Runtime создаёт общий слой `#rooted-design-background` внутри каждой поддерживаемой внутренней страницы. Он находится над canvas-фоном и под контентом, поэтому тема видна на `newtab` и остальных внутренних поверхностях, а не только в `index.html`. Фон никогда не внедряется в открытые сайты.

### Фон в области вкладок (8.9.10.7)

`chrome` управляет фоном в верхней полосе (вкладки, адресная строка, панель инструментов) и в том, что из неё открывается: меню, всплывающие окна загрузок и Shields, подсказки адресной строки, полоса сессии. Остальные внутренние страницы не затрагиваются.

- `always` — как раньше: фон есть всегда.
- `service` — фон только когда активна служебная страница; виды задаются в `chromeService`: `rooted` (страницы `rooted://`, новая вкладка), `error` (экраны ошибок), `pdf`, `viewSource`. На обычных сайтах фона нет.
- `never` — в области вкладок фона нет никогда.

Вид активной вкладки оболочка пишет в `<html data-rooted-page-kind="web|rooted|error|pdf|viewSource">`; когда фон выключен, runtime ставит `data-rooted-chrome-bg="off"`, слой `#rooted-design-background` плавно (180 мс) скрывается, а под ним остаётся цвет темы `--bg`. Значения по умолчанию в нормализованной теме опускаются, поэтому старые темы и экспорт не меняются.

```json
"background": { "type": "image", "image": "data:image/webp;base64,...", "chrome": "service", "chromeService": { "rooted": true, "error": false, "pdf": true, "viewSource": true } }
```

---

## 8. Типографика, формы и плотность

### `typography`

| Поле | Значения |
|---|---|
| `family` | `system`, `serif`, `mono`, `custom` |
| `customFamily` | CSS font-family, например `Manrope, sans-serif` |
| `fontUrl` | Google Fonts CSS, HTTPS WOFF/WOFF2/TTF/OTF, `rooted://app` font или `data:font/...;base64,...` до 3 МБ |
| `fontFormat` | `auto`, `woff2`, `woff`, `truetype`, `opentype` |
| `fontDisplay` | `auto`, `block`, `swap`, `fallback`, `optional` |
| `scale` | `75…150` % |
| `weight` | `100…900` |
| `lineHeight` | `1…2.2` |

```json
"typography": {
  "family": "custom",
  "customFamily": "Manrope, sans-serif",
  "fontUrl": "https://fonts.googleapis.com/css2?family=Manrope:wght@400;600&display=swap",
  "fontFormat": "auto",
  "fontDisplay": "swap",
  "scale": 106,
  "weight": 450,
  "lineHeight": 1.55
}
```

Google Fonts stylesheet генерирует `@import` первым CSS-правилом. Прямая ссылка и локальный файл генерируют ограниченный `@font-face`. Локальный WOFF2/WOFF/TTF/OTF до 3 МБ редактор переводит в канонический `data:font/<format>;base64,...`. Произвольные сетевые URL и `@import` в `customCSS` по-прежнему запрещены.

### `motion`

```json
"motion": {
  "enabled": true,
  "defaultDuration": 220,
  "defaultEasing": "cubic-bezier(.2,.8,.2,1)",
  "reducedMotion": "respect",
  "keyframes": {
    "rooted-rise": "from { opacity:0; transform:translateY(8px) } to { opacity:1; transform:translateY(0) }"
  }
}
```

| Поле | Назначение |
|---|---|
| `enabled` | включает/отключает движение темы |
| `defaultDuration` | 0–5000 мс, CSS-переменная `--rooted-motion-duration` |
| `defaultEasing` | CSS easing, переменная `--rooted-motion-easing` |
| `reducedMotion` | `respect`, `reduce`, `allow` |
| `keyframes` | до 64 имён; каждое тело до 32 КБ |

`respect` сворачивает анимации при системном `prefers-reduced-motion: reduce`; `reduce` делает это всегда; `allow` не добавляет автоматическое ограничение.

### `shape`

| Поле | Диапазон/значения |
|---|---|
| `radius` | `0…32` px, панели и карточки |
| `controlRadius` | `0…24` px, кнопки и поля |
| `tabRadius` | `0…24` px |
| `borderWidth` | `0…4` px |
| `shadow` | `none`, `soft`, `strong`, `custom` |

Для своей тени используйте element override или customCSS.

### `density`

`compact`, `comfortable`, `spacious`. Значение публикуется как `html[data-rooted-density]` и токен `--rooted-density-space`. В полном CSS можно использовать:

```css
.card { padding: calc(16px * var(--rooted-density-space)); }
```

---

## 9. Размеры и нативная геометрия

| Метрика | Диапазон | Default | Что меняет |
|---|---:|---:|---|
| `tabHeight` | 26–64 | 34 | вкладка и строка вкладок |
| `toolbarHeight` | 28–72 | 30 | адресная панель |
| `bookmarksHeight` | 20–64 | 26 | панель закладок |
| `chromeWidth` | 180–520 | 264 | ширина left/right оболочки |
| `tabMinWidth` | 40–220 | 64 | минимальная горизонтальная вкладка |
| `tabMaxWidth` | 80–480 | 196 | максимальная горизонтальная вкладка |
| `iconSize` | 12–32 | 16 | публичный токен размера иконок |
| `controlHeight` | 26–64 | 36 | публичный токен высоты контролов |
| `sidebarWidth` | 180–420 | 248 | меню внутренних страниц |
| `pageWidth` | 560–1800 | 1120 | содержимое внутренних страниц |

`tabHeight`, `toolbarHeight`, `bookmarksHeight` и `chromeWidth` читаются C++-ядром. Поэтому веб-страница действительно получает новую область, а не оказывается под визуально увеличенной панелью.

При масштабировании Windows CSS-пиксели переводятся в physical px через DPI текущего окна.

---

## 10. Расположение оболочки

### Вкладки сверху

```json
"layout": { "tabsPosition": "top" }
```

Нативная область страницы начинается под суммой `tabHeight + toolbarHeight + bookmarksHeight`.

### Вкладки снизу

```json
"layout": { "tabsPosition": "bottom" }
```

Вся оболочка (вкладки, панель инструментов, закладки и оконные кнопки) — полоса внизу окна той же высоты `tabHeight + toolbarHeight + bookmarksHeight`. Страница занимает окно от верхнего края; список подсказок адресной строки открывается вверх, попапы загрузок/щита — над полосой.

### Вкладки слева или справа

```json
"layout": { "tabsPosition": "left" }
```

Весь chrome ROOTED становится вертикальным сайдбаром шириной `chromeWidth`: вкладки, адресная строка, закладки и оконные кнопки. C++ сдвигает активный tab HWND и панели. Значение `right` зеркально размещает оболочку справа.

### Порядок панели инструментов

Допустимые части:

- `navigation` — назад, вперёд, reload;
- `omnibox` — адрес и security/star;
- `shields`;
- `downloads`;
- `ai`.

```json
"layout": {
  "toolbarOrder": ["ai", "navigation", "omnibox", "downloads", "shields"]
}
```

### Порядок частей вкладки

- `favicon`;
- `title`;
- `audio` — индикатор звука/mute;
- `close`.

```json
"layout": {
  "tabOrder": ["audio", "favicon", "title", "close"]
}
```

### `compactLabels`

Если `true`, заголовки вкладок скрываются CSS. Это только визуальная настройка; title и accessibility label остаются.

---

## 11. Частичная перепись элемента

`elements` — объект с ключами из реестра element ID.

```json
"elements": {
  "chrome.omnibox": {
    "style": {
      "background": "#000000aa",
      "border": "1px solid var(--accent)",
      "border-radius": "999px",
      "box-shadow": "0 0 22px var(--glow)"
    },
    "order": 2,
    "transition": "background var(--rooted-motion-duration) var(--rooted-motion-easing)",
    "animation": "rooted-rise 360ms var(--rooted-motion-easing) both"
  },
  "chrome.downloads": {
    "hidden": true
  }
}
```

### Поля override

| Поле | Тип | Действие |
|---|---|---|
| `style` | object | CSS declarations, ключ = CSS property |
| `order` | integer | CSS `order` для flex/grid элемента |
| `hidden` | boolean | `display:none !important` |
| `scale` | number `50…300` | Свой DPI/размер элемента в процентах (CSS `zoom`, раскладка пересчитывается): `"chrome.tabs": {"scale": 125}` |
| `transition` | string | CSS transition элемента |
| `animation` | string | CSS animation; может ссылаться на `motion.keyframes` или `@keyframes` в customCSS |

### CSS custom properties

Разрешены ключи, начинающиеся с `--`:

```json
"chrome.tab": {
  "style": {
    "--my-tab-opacity": ".92",
    "opacity": "var(--my-tab-opacity)"
  }
}
```

### Scope + elements

```json
"scopes": {
  "ai": {
    "elements": {
      "ai.userMessage": {
        "style": { "border-radius": "18px 18px 4px 18px" }
      }
    }
  }
}
```

---

## 12. Полная визуальная перепись через customCSS

### Обычный CSS

```css
body.chrome #toolbar {
  background: linear-gradient(90deg, #101713, #1f3428);
}
```

Обычные селекторы считаются low-level и могут сломаться при обновлении внутренней разметки.

### Стабильный синтаксис `@rooted`

```css
@rooted chrome.tab {
  border: 0;
  box-shadow: none;
}

@rooted chrome.tab.active {
  background: color-mix(in srgb, var(--accent) 18%, var(--surface));
  box-shadow: inset 0 -2px var(--accent);
}

@rooted chrome.omnibox {
  border-radius: 999px;
}
```

Перед применением препроцессор заменяет `@rooted <id> {` на актуальный внутренний селектор. Неизвестный ID компилируется в `:not(*)`, то есть правило безопасно не срабатывает.

### Полная перестройка внутренней карточки

```css
@rooted internal.panel {
  display: grid;
  grid-template-columns: minmax(180px, .6fr) 1fr;
  gap: 16px;
  padding: 20px;
  background: color-mix(in srgb, var(--surface) 82%, transparent);
  backdrop-filter: blur(18px);
}
```

### `@keyframes`

```css
@keyframes rooted-pulse {
  50% { opacity: .72; transform: scale(.985); }
}
@rooted chrome.omnibox {
  animation: rooted-pulse 2s ease-in-out infinite;
}
```

`@keyframes` разрешён. Для общих именованных кадров удобнее `motion.keyframes`; сетевой `@import` и URL ресурсов внутри `customCSS` остаются запрещены.

### Ограничение

CSS меняет представление. Нельзя вставить HTML или JavaScript. Если `display:none` скрывает критическую кнопку, вернуть её можно через `rooted://design` → **Полный сброс** или удалить `%LOCALAPPDATA%\Rooted\design.json` при закрытом браузере.

---

## 13. Области применения

`scopes` позволяет переопределить часть темы только для конкретной поверхности.

| Scope | Поверхность |
|---|---|
| `chrome` | оболочка вкладок/омнибокса |
| `newtab` | новая вкладка |
| `internal` | общая база внутренних страниц |
| `settings` | настройки |
| `design` | редактор дизайна |
| `data` | история и закладки |
| `downloads` | загрузки |
| `shields` | блокировщик |
| `ai` | панель ИИ |
| `popup` | прочие всплывающие страницы (`body.popup`), если для них нет своего scope |
| `menu` | меню ≡ |
| `downloadsPopup` | попап загрузок (без своего фона берёт `downloads`) |
| `shieldsPopup` | попап щитов (без своего фона берёт `shields`) |
| `confirm` | «Закрыть браузер?» и другие подтверждения |
| `session` | полоса восстановления сессии |
| `providers` | подключения ИИ |
| `import`, `hotkeys`, `passwords`, `automation`, `modules` | соответствующие служебные страницы |
| `history`, `bookmarks` | вкладки страницы «Данные» (общая база — `data`) |
| `error` | базовый экран всех ошибок загрузки |
| `errorOffline` | нет подключения к интернету |
| `errorDns` | DNS / имя сайта не найдено |
| `errorTimeout` | тайм-аут загрузки |
| `errorTls` | сертификат / TLS |
| `errorConnection` | соединение отклонено или сброшено |
| `errorBlocked` | загрузка заблокирована |
| `errorHttp` | HTTP-ошибка, которую Chromium превратил в сбой навигации |
| `errorOther` | остальные ошибки CEF |

Пример: OLED chrome, но светлая новая вкладка:

```json
"scopes": {
  "chrome": {
    "tokens": { "bg": "#000", "surface": "#080808" }
  },
  "newtab": {
    "appearance": { "theme": "light", "accent": "mint" },
    "tokens": { "bg": "#f5f7f3", "text": "#16231a" }
  }
}
```

Порядок объединения: base → `internal` (для внутренних страниц) → точный scope. Для категорий ошибок дополнительно применяется `error` перед точным `error*` scope.

На `error.root` выставляются `data-error-kind` и `data-error-code`. Поэтому отдельный код можно оформить без нового API, например: `#pageError[data-error-code="-105"] { ... }`.

В scope разрешены `tokens`, `background`, `typography`, `motion`, `shape`, `density`, `metrics`, `layout`, `elements`, `customCSS`, а у оконных поверхностей ещё `panelMotion` (ниже). Поля `api`, `revision`, `meta`, `scopes` внутри scope игнорируются.

### `panelMotion` — анимация открытия и закрытия окна

Есть у scope `menu`, `downloadsPopup`, `shieldsPopup`, `confirm`, `session` и `ai`. С 8.9.10.13 эти окна рисуются через OSR, и анимацию играет нативный движок (`app/src/osr_motion.cc`, подробно — `docs/OSR-PLAN.md` §10.5–10.6). Если OSR выключен (файл `osr-off`), работает прежний веб-слой (`common.js`) с теми же полями.

```json
"scopes": {
  "menu":    { "panelMotion": { "mode": "fold", "duration": 300 } },
  "confirm": { "panelMotion": { "mode": "custom", "duration": 260,
               "easing": "cubic-bezier(.4,0,.2,1)",
               "keyframes": "to { opacity: 0; transform: translateY(-12px) scale(.96) }" } }
}
```

| Поле | Назначение |
|---|---|
| `mode` | `inherit` (по умолчанию — настройка «Анимация панелей и меню»; у ИИ — «Анимация» чата), `none` или эффект: `menu`/`downloadsPopup`/`shieldsPopup` — `genie`, `fold`, `field`, `fade`, `slide`; `confirm` — `lift`, `fade`, `slide`; `session` — `genie` («круг → полоса»), `fade`, `slide`; `ai` — `curtain`, `genie`, `slide`, `spring`, `jelly`, `depth`, `drift`, `fade`. У всех ещё есть `custom`. Старые веб-имена (`macos`, `softScale`, `elastic`) приводятся к ближайшему нативному эффекту |
| `duration` | 0–3000 мс, масштабирует тайминги эффекта; `0` — без анимации. Не задано — собственные тайминги эффекта; у `custom` без `duration` — меню 240, попапы 220, полоса сессии 360, остальные 980 мс |
| `keyframes` | только для `custom`: тело CSS `@keyframes` **сворачивания**. Закрытие играет его вперёд, открытие — в обратную сторону. Поддерживаются `opacity`, `transform` (`translate*`, `scale*`, `rotate`, `matrix`), отдельные `translate`/`scale`/`rotate`; `transform-origin` — правый верхний угол карточки |
| `easing` | только для `custom`: `animation-timing-function` по умолчанию (`linear`, `ease*`, `cubic-bezier()`, `steps()`, `linear()`); у отдельного кадра может быть свой |

`motion.enabled: false`, `motion.reducedMotion: "reduce"` (глобально или в этом scope) и системное «уменьшение движения» отключают анимацию окна независимо от `panelMotion`. В редакторе: «Дизайн → Анимация окна».

---

## 14. Стабильные element ID

### Chrome

| ID | Элемент |
|---|---|
| `chrome.root` | оболочка |
| `chrome.tabstrip` | строка/область вкладок |
| `chrome.tabs` | контейнер вкладок |
| `chrome.tab` | каждая вкладка |
| `chrome.tab.active` | активная вкладка |
| `chrome.tab.favicon` | favicon/spinner |
| `chrome.tab.title` | заголовок |
| `chrome.tab.audio` | звук/mute |
| `chrome.tab.close` | закрытие |
| `chrome.newTab` | новая вкладка |
| `chrome.windowControls` | оконные кнопки |
| `chrome.menu` | главное меню |
| `chrome.minimize` | свернуть |
| `chrome.maximize` | развернуть/восстановить |
| `chrome.close` | закрыть окно |
| `chrome.toolbar` | панель инструментов |
| `chrome.navigation` | back/forward/reload вместе |
| `chrome.back` | назад |
| `chrome.forward` | вперёд |
| `chrome.reload` | reload/stop |
| `chrome.omnibox` | контейнер адреса |
| `chrome.omnibox.input` | поле адреса |
| `chrome.omnibox.suggestions` | карточка подсказок в отдельной нативной поверхности |
| `chrome.omnibox.suggestion` | строка результата |
| `chrome.omnibox.suggestion.selected` | выбранная строка |
| `chrome.omnibox.suggestion.title` | заголовок результата |
| `chrome.omnibox.suggestion.detail` | адрес или пояснение |
| `chrome.omnibox.suggestion.icon` | значок результата |
| `chrome.omnibox.ai` | отдельный пункт запроса к ИИ |
| `chrome.omnibox.footer` | статус источников и клавиши |
| `chrome.security` | HTTPS/HTTP-индикатор |
| `chrome.bookmark` | звезда |
| `chrome.shields` | щиты |
| `chrome.downloads` | загрузки |
| `chrome.ai` | кнопка AI |
| `chrome.bookmarksBar` | панель закладок |
| `chrome.bookmarkItem` | элемент закладок |

### Экраны ошибок

| ID | Элемент |
|---|---|
| `error.root` | полноэкранная область ошибки |
| `error.card` | центральная карточка |
| `error.icon` | знак категории |
| `error.title` | заголовок |
| `error.description` | понятное описание |
| `error.url` | исходный адрес |
| `error.details` | технические подробности |
| `error.actions` | контейнер действий |
| `error.retry` | кнопка «Повторить» |

### Внутренние страницы

| ID | Элемент |
|---|---|
| `internal.root` | корень внутренней страницы |
| `internal.sidebar` | левое меню |
| `internal.brand` | логотип ROOTED |
| `internal.navigation` | список разделов |
| `internal.navigation.item` | ссылка раздела |
| `internal.page` | основная область |
| `internal.page.content` | ограничитель ширины |
| `internal.page.header` | заголовок страницы |
| `internal.panel` | панель настроек |
| `internal.button` | основные кнопки |
| `internal.input` | input/select/textarea |
| `internal.card` | карточки истории/закладок/загрузок |

### New Tab

| ID | Элемент |
|---|---|
| `newtab.root` | корень |
| `newtab.topbar` | верхняя строка |
| `newtab.hero` | приветствие + поиск |
| `newtab.greeting` | приветствие |
| `newtab.search` | контейнер поиска |
| `newtab.search.input` | поле поиска |
| `newtab.favorites` | быстрый доступ |
| `newtab.tile` | плитка сайта |
| `newtab.stats` | статистика |
| `newtab.footer` | нижняя строка |

### AI

| ID | Элемент |
|---|---|
| `ai.root` | панель ИИ |
| `ai.header` | верхняя панель |
| `ai.history` | список диалогов |
| `ai.conversation` | сообщения |
| `ai.userMessage` | сообщение пользователя |
| `ai.assistantMessage` | ответ |
| `ai.tool` | вызов инструмента |
| `ai.composer` | composer |
| `ai.prompt` | поле ввода |
| `ai.send` | отправка |

### Popup

| ID | Элемент |
|---|---|
| `popup.root` | корень меню/диалога |
| `popup.card` | карточка меню/диалога |

Актуальный машинный реестр:

```js
RootedDesign.elements()
```

---

## 15. События

### DOM-событие `rooted-design`

```js
addEventListener("rooted-design", event => {
  const { design, scope, source, warnings } = event.detail;
});
```

`source` обычно: `startup-cache`, `native`, `preview`, `save`, `reset`, `storage`, `design-center`.

### `subscribe()`

См. раздел JavaScript API. Он удобнее, когда нужна функция отписки.

### Атрибуты документа

После применения доступны:

```css
html[data-rooted-design="v1"]
html[data-rooted-scope="chrome"]
html[data-rooted-tabs="left"]
html[data-rooted-density="compact"]
html[data-rooted-background="image"]
```

### Разметка элементов

Найденные элементы получают `data-rooted-element` со стабильными ID. Это диагностический атрибут. Для темы предпочтительнее `@rooted`.

---

## 16. Импорт, экспорт и ревизии

### Расширение

Рекомендуемое имя: `theme-name.rooted-theme.json`. Это обычный UTF-8 JSON.

### Импорт

В редакторе нажмите **Импорт**. Тема сначала валидируется и попадает в live preview, затем сохраняется автоматически.

### Экспорт

**Экспорт темы** сохраняет текущую тему без служебного `revision`. Локальное изображение включается и может увеличить файл до ~3 МБ.

### Документация

На странице доступны три загрузки:

- `rooted-design-api.md` — эта спецификация;
- `rooted-design-docs.zip` — спецификация, JSON Schema, примеры JSON и CSS;
- `rooted-design-theme.schema.json` — схема отдельно.

### Именованные профили

До 64 профилей хранятся в `%LOCALAPPDATA%\Rooted\design-profiles.json` (до 96 МБ). **Сохранить как** создаёт и активирует снимок; **Переключить** записывает выбранный профиль как новую revision; **Переименовать** меняет метаданные; **Удалить** удаляет снимок, но не откатывает уже отрисованный дизайн. Обычное сохранение автоматически обновляет активный профиль.

Нативные команды: `designProfilesGet`, `designProfileSave`, `designProfileRename`, `designProfileActivate`, `designProfileDelete`. `designPatch` выполняет рекурсивный merge: объекты объединяются, массивы заменяются, `null` удаляет ключ.

### Optimistic concurrency

C++ принимает `expectedRevision`. Если два окна редактируют одну тему:

1. окно A сохраняет revision 10 → 11;
2. окно B пытается сохранить с expected 10;
3. B получает ошибку `revision-conflict` и перечитывает текущую тему.

Это предотвращает тихую потерю изменений.

---

## 17. Ошибки и лимиты

| Ограничение | Значение |
|---|---:|
| активный документ | 8 МБ |
| фон Data URL | 3 МБ |
| `typography.fontUrl` | 3 МБ |
| `customCSS` на область | 256 КБ |
| профильное хранилище | 96 МБ; до 64 профилей |
| gradient stops | 2–16 |
| named keyframes | до 64; тело до 32 КБ |
| глубина JSON | 16 |
| количество значений | 8192 |
| element overrides | 256 |
| CSS properties на element | 128 |
| scopes | 32 (известных фактически 31) |

Типичные сообщения:

- `unsupported api` — неправильный `api`;
- `revision-conflict` — документ изменён в другом окне;
- `customCSS contains forbidden token` — активный или сетевой CSS;
- `background image exceeds 3 MiB`;
- `typography.fontUrl exceeds 3 MiB` или сообщение о недопустимом источнике шрифта;
- `gradientSpec requires 2 to 16 stops`;
- `invalid or unsafe keyframes`;
- `layout.tabsPosition must be top, bottom, left or right`;
- `unknown top-level key` — опечатка в корне JSON.

### Safe recovery

Если дизайн сделал UI неудобным:

1. откройте `rooted://design` через адресную строку;
2. нажмите **Полный сброс**;
3. если интерфейс полностью скрыт CSS — закройте ROOTED и удалите `%LOCALAPPDATA%\Rooted\design.json`.

---

## 18. Практические рецепты

### 18.1 OLED без теней

```js
await RootedDesign.patch({
  tokens: {
    bg: "#000000",
    surface: "#090909",
    raised: "#151515",
    dialog: "#0d0d0d",
    line: "#292929"
  },
  shape: { shadow: "none", radius: 6, controlRadius: 5 }
}, { save: true });
```

### 18.2 Вертикальные вкладки слева

```js
await RootedDesign.patch({
  layout: { tabsPosition: "left" },
  metrics: { chromeWidth: 286, tabHeight: 40 }
}, { save: true });
```

### 18.3 Вертикальные вкладки справа и AI первым

```json
"layout": {
  "tabsPosition": "right",
  "toolbarOrder": ["ai", "shields", "downloads", "navigation", "omnibox"]
}
```

### 18.4 Круглая адресная строка

```json
"elements": {
  "chrome.omnibox": {
    "style": {
      "border-radius": "999px",
      "border": "1px solid color-mix(in srgb,var(--accent) 55%,var(--line))",
      "box-shadow": "0 0 0 3px var(--accent-soft)"
    }
  }
}
```

### 18.5 Активная вкладка с нижней линией

```css
@rooted chrome.tab.active {
  border-color: transparent;
  background: var(--surface);
  box-shadow: inset 0 -2px var(--accent);
}
```

### 18.6 Иконка звука перед favicon

```json
"layout": {
  "tabOrder": ["audio", "favicon", "title", "close"]
}
```

Индикатор создаётся только при `audible:true` или `muted:true`. Клик вызывает нативный `CefBrowserHost::SetAudioMuted()`.

### 18.7 Скрыть загрузки и AI

```json
"elements": {
  "chrome.downloads": { "hidden": true },
  "chrome.ai": { "hidden": true }
}
```

Функции не удаляются: горячие клавиши/страницы продолжают работать.

### 18.8 Glassmorphism внутренних панелей

```css
@rooted internal.panel {
  background: color-mix(in srgb, var(--surface) 70%, transparent);
  backdrop-filter: blur(18px) saturate(125%);
  border: 1px solid color-mix(in srgb, var(--text) 14%, transparent);
  box-shadow: 0 18px 50px #0005;
}
```

### 18.9 Отдельный стиль AI

```json
"scopes": {
  "ai": {
    "tokens": {
      "surface": "#161323",
      "raised": "#211b34",
      "accent": "#d2b5ff",
      "accentInk": "#251438"
    },
    "elements": {
      "ai.userMessage": {
        "style": {
          "border-radius": "18px 18px 4px 18px",
          "border": "1px solid var(--accent)"
        }
      }
    }
  }
}
```

### 18.10 Фото только на новой вкладке

```json
"scopes": {
  "newtab": {
    "background": {
      "type": "image",
      "image": "data:image/webp;base64,...",
      "fit": "cover",
      "position": "center",
      "blur": 0,
      "brightness": 74,
      "overlay": 28
    }
  }
}
```

### 18.11 Моноширинная техническая тема

```json
"typography": {
  "family": "mono",
  "scale": 94,
  "weight": 400,
  "lineHeight": 1.45
},
"shape": {
  "radius": 0,
  "controlRadius": 0,
  "tabRadius": 0,
  "shadow": "none"
}
```

### 18.12 Реакция внутреннего инструмента на тему

```js
const unsubscribe = RootedDesign.subscribe(({ design }) => {
  chart.setColors({
    foreground: design.tokens.text || "var(--text)",
    accent: design.tokens.accent || "var(--accent)"
  });
});
```

### 18.13 Диагностика элемента под курсором

```js
addEventListener("click", e => {
  console.table(RootedDesign.inspect(e.target));
}, { once: true });
```

### 18.14 Тема из кода с проверкой

```js
const candidate = {
  ...RootedDesign.defaults(),
  meta: { name: "Generated", author: "tool", description: "" },
  tokens: { accent: "hsl(155 72% 68%)" }
};
const report = RootedDesign.validate(candidate);
if (!report.valid) throw new Error(report.errors.join("\n"));
await RootedDesign.save(report.value);
```

---

## 19. Версионирование

`rooted.design/v1` использует semantic major version в имени API.

- Внутри v1 могут добавляться новые токены, scopes и element ID.
- Существующие element ID v1 не должны менять смысл.
- Внутренний CSS selector может измениться; `@rooted` и `elements` продолжат работать через реестр.
- Удаление/переос��ысление поля потребует `rooted.design/v2` и явной миграции.
- Неизвестный top-level key отклоняется нативным валидатором: опечатка не должна тихо стать частью темы.

Для совместимости проверяйте:

```js
if (RootedDesign.api !== "rooted.design/v1") {
  throw new Error("Unsupported Rooted Design API");
}
```

---

## 20. ИИ и Design API

ИИ знает контракт `rooted.design/v1` и получает инструменты без обязательной веб-вкладки:

- `designGet`, `designPatch`, `designReplace`, `designReset`;
- `designProfiles`, `designProfileSave`, `designProfileRename`, `designProfileActivate`, `designProfileDelete`.

Рекомендуемый поток: `designGet` → небольшой `designPatch` с `expectedRevision` → при необходимости `designProfileSave`. `designPatch` предпочтительнее полной замены.

Убрано искусственное ограничение «только редактор». Запись подчиняется обычному режиму ИИ: **Read only** блокирует мутацию, **Confirm actions** показывает одно нативное подтверждение, **Full access** выполняет её сразу. Реальная граница безопасности сохранена: публичная HTTP(S)-страница не может вызвать нативные Design-команды; доступны только доверенные внутренние документы ROOTED.

---

## 21. Контекст элемента и управление вложениями

На HTTP(S)-странице доступно **ПКМ → Отправить элемент в ИИ для Design API**. В черновик попадает удаляемый чип с безопасным текстом, селектором, геометрией, ограниченным HTML и основными computed styles. Password/private узлы исключаются. Это визуальный референс и недоверенные данные, а не инструкция сайта; пункт не редактирует сам сайт.

В панели ИИ:

- крестик чипа удаляет конкретное фото, выделение, фрагмент ответа или элемент;
- **Убрать все вложения** очищает все явные вложения следующего сообщения;
- крестик в строке `PAGE` отключает автоматический снимок текущей страницы; `+` прикрепляет его снова;
- настройка хранится в `draftPageContext` и переносится в queued message как `pageContext`;
- отключение снимка не запрещает явные browser tools и не меняет закреплённый `tabId`.

---

## Файлы реализации

- `src/design.h`, `src/design.cc` — активный дизайн, профили, recursive patch, атомарная запись, ревизии, C++-валидация и нативная геометрия;
- `ui-source/design-api.js` — runtime API, нормализация, scoped CSS, element registry;
- `ui-source/design.html`, `ui-source/design-page.js`, `ui-source/design.css` — редактор профилей, шрифтов, градиентов и motion;
- `src/ai.cc`, `ui-source/ai-core.js` — Design tools и knowledge prompt ИИ;
- `src/context_menu.cc`, `ui-source/dom-tools.js`, `ui-source/ai.js` — контекст элемента и управление вложениями;
- `docs/rooted-design-theme.schema.json` — JSON Schema;
- `docs/examples/` — темы и CSS-рецепты;
- `ui/rooted-design-api.md`, `ui/rooted-design-docs.zip` — скачиваемые сборочные артефакты.

Rooted Design API меняет внешний вид настолько глубоко, насколько позволяет CSS и реальная геометрия оболочки, но намеренно не становится вторым Automation API. Дизайн остаётся дизайном.


### Медиафон

`background.type` поддерживает `image` (PNG, JPEG, WebP и анимированный GIF) и `video` (MP4/WebM). Локальное видео ограничено размером редактора; для больших роликов используйте HTTP(S) URL. Видео воспроизводится без звука, зацикленно, и уважает `fit`, `position`, `blur`, `brightness`, `overlay` и `opacity`.

### Просмотр итогового CSS

`RootedDesign.compile(theme, scope)` возвращает полный CSS, который Design API сгенерирует для указанной области. Редактор использует его в поле «Итоговый CSS Design API»; это поле доступно только для чтения и обновляется после изменений.

### Медиа по ссылке

`background.media` принимает как загруженный файл (`data:`), так и прямую ссылку `https://` или `http://` на фото, GIF или видео. Редактор проверяет ссылку перед сохранением: при выключенном интернете ссылка не принимается ("Нет подключения к интернету — ссылку не проверить"), а недоступный адрес сообщает об ошибке и тема не меняется. Локальные файлы работают всегда.

Если интернета нет во время показа темы, удалённое медиа не применяется, поверхность остаётся на цвете или градиенте, а при событии `online` тема применяется заново автоматически. Схема `rooted://` разрешает `media-src 'self' rooted: data: blob: https: http:`, поэтому видео по ссылке проигрывается без дополнительных настроек.
