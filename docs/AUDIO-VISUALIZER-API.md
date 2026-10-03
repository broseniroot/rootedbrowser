# Визуализатор звука — Design API и Module API

Визуализатор рисуется на странице хрома (`rooted://app/index.html`) в canvas'ах
рядом с адресной строкой. Темы и модули могут менять его вид, размещение и
добавлять свои стили отрисовки. Новых RPC-методов нет — используются
существующие `design.*` и `ui.mount`.

## Как это работает (по шагам)

1. **Когда включается.** Только пока хотя бы одна вкладка «звучит» (индикатор звука
   на вкладке — по отчёту о медиа страницы). Выключено при вертикальных вкладках,
   при анимации «Без анимации» и выключателем «Оформление → Визуализация звука»
   (`audioVisualizer`).
2. **Откуда берётся звук.**
   - Режим «Во всём браузере» (`audioVizScope=browser`, по умолчанию):
     `app/src/audio_visualizer.cc` захватывает звук **только процесса ROOTED** через
     WASAPI process loopback (Windows 10 2004+; на старых тихо выключается). Звук
     в колонки при этом не трогается — это копия.
   - Режим «Только на вкладке со звуком» (`audioVizScope=tab`): в открытую звучащую
     вкладку внедряется анализатор `__rootedVizTap` (`module_api_v2.cc`):
     `captureStream()` медиа-элемента → `AnalyserNode`, к колонкам не подключён.
     Кадры приходят командой `audioVizBands` и идут только в окно этой вкладки.
     Если страница данных не даёт (кросс-доменное медиа, чистый WebAudio) —
     запасной loopback, но лишь когда эта вкладка единственная со звуком.
3. **Что передаётся.** ~30 кадров в секунду событие `{type:"audioViz", bands:[24 числа 0..1]}`
   на страницу хрома: 24 полосы с логарифмическим шагом 40 Гц…16 кГц
   (−60…−6 dBFS → 0..1). Пустой массив — тишина.
4. **Как рисуется.** `window.RootedAudioViz` в `app/ui-source/app.js`:
   - сглаживает уровни (быстрый подъём, медленный спад) → `levels`;
   - раскладывает canvas'ы по `--rooted-audio-viz-placement` в свободном месте
     тулбара (не налезая на кнопки);
   - раз в ~300 мс перечитывает цвет и CSS-переменные — смена темы/акцента
     видна сразу;
   - вызывает функцию выбранного стиля для каждой стороны;
   - через ~250 мс без кадров плавно гаснет и останавливает анимацию.
5. **Какой стиль выбран.** Настройка `audioVizStyle`: `bars` (по умолчанию), `wave`,
   `dots`, `line`, `theme` или id стиля модуля. `theme` = взять id из
   `--rooted-audio-viz-style` (так тема может выбрать стиль, не перебивая ручной
   выбор пользователя). Неизвестный id → `bars`. Хранение и проверка id —
   `storage.cc`/`storage.h` (`RootedAudioVizStyleId`), отправка в UI — `shell.cc`
   (`SendTabsState`).
6. **Порядок частот и затухание** (8.9.8.0, «Оформление»).
   `audioVizOrder`: `inner` (по умолчанию — басы у адресной строки, как раньше),
   `outer` (басы с краёв), `ltr` (слева направо: басы слева), `rtl` (справа налево).
   Для `ltr`/`rtl` при двух сторонах спектр идёт через обе половины, при одной — внутри неё.
   `audioVizFade`: `out` (по умолчанию — гаснет к концу спектра), `in` (наоборот), `none`.
   Кнопка «Сбросить визуализацию» возвращает: вкл., «Полоски», «Во всём браузере», `inner`, `out`.
   Проверка значений — `RootedAudioVizOrderId` / `RootedAudioVizFadeId` (`storage.h`).

### Что такое «стиль»

Стиль — функция, которая рисует один кадр на canvas. Встроенные: «Полоски», «Волна»,
«Точки», «Линия». Модуль добавляет свой через `registerStyle` (ниже): браузер ~30 раз
в секунду вызывает его `draw(ctx, info)` с уровнями, размерами и цветом, а что
рисовать — решает модуль. Зарегистрированный стиль появляется в
«Настройки → Вид визуализации». Модуль может и сразу подменить встроенный стиль
(`{replace:true}` для `bars` и т.п.) — тогда выбор в настройках не нужен.

### Файлы

| Файл | Что |
|---|---|
| `app/src/audio_visualizer.cc/.h` | WASAPI loopback, БПФ, 24 полосы |
| `app/src/shell.cc/.h` | рассылка кадров, режим вкладки, настройки в событии `tabs` |
| `app/src/module_api_v2.cc` | анализатор страницы `__rootedVizTap` |
| `app/src/storage.cc/.h` | настройки `audioVisualizer`, `audioVizStyle`, `audioVizScope`, `audioVizOrder`, `audioVizFade` |
| `app/src/design_catalog.inc`, `app/ui-source/design-api.js` | элементы `chrome.audioViz*` |
| `app/ui-source/app.js` | `window.RootedAudioViz`: раскладка, стили, API |
| `app/ui-source/chrome.css` | базовые стили canvas'ов (появление/исчезание) |
| `app/ui-source/build.py`, `pages.js` | строки настроек и список стилей модулей |

## Элементы Design API

| id | селектор | что это |
|---|---|---|
| `chrome.audioViz` | `body.chrome .audio-viz` | все canvas'ы визуализатора |
| `chrome.audioViz.left` | `body.chrome .audio-viz-left` | слева от адресной строки |
| `chrome.audioViz.right` | `body.chrome .audio-viz-right` | справа |
| `chrome.audioViz.single` | `body.chrome .audio-viz-single` | общий canvas для `under` / `behind` |

Работают обычные возможности элементов: `hidden`, `--переменные`, `@rooted chrome.audioViz { … }` в customCSS.

## CSS-переменные

Читаются из computed style примерно 3 раза в секунду, поэтому меняются на лету.
Глобальные задавайте на `chrome.audioViz` (или выше, например на `chrome.toolbar`).

| переменная | по умолчанию | значение |
|---|---|---|
| `--rooted-audio-viz-style` | — | id стиля; работает, когда в настройках выбран вид «Из темы или модуля» |
| `--rooted-audio-viz-color` | `--accent` | цвет (можно отдельно на `.left` / `.right`) |
| `--rooted-audio-viz-placement` | `sides` | `sides` \| `left` \| `right` \| `under` (полоска внизу адресной строки) \| `behind` (под адресной строкой во всю ширину) |
| `--rooted-audio-viz-width` | `180` | ширина каждой стороны, px (24–600) |
| `--rooted-audio-viz-gap` | `8` | отступ от адресной строки, px |
| `--rooted-audio-viz-height` | авто | высота, px (0 = авто; для `under` — 4) |
| `--rooted-audio-viz-opacity` | `1` (`behind`: `.22`) | общая прозрачность 0–1 |
| `--rooted-audio-viz-step` | `4` | шаг столбиков/точек, px |
| `--rooted-audio-viz-bar` | `2` | толщина столбика/точки/линии, px |

Пример темы (customCSS):

```css
@rooted chrome.audioViz { --rooted-audio-viz-placement: under; --rooted-audio-viz-color: #ff5c8a; }
```

## JS API: `window.RootedAudioViz` (страница `index`)

- `registerStyle(id, {label, draw(ctx, info)}, {replace})` → функция-отписка.
  `id` — `/^[a-z0-9][a-z0-9_-]{0,31}$/`. Повторная регистрация своего id заменяет стиль;
  чтобы переопределить встроенный (`bars`, `wave`, `dots`, `line`), нужен `{replace: true}`.
  После 3 ошибок подряд в `draw` стиль снимается.
- `unregisterStyle(id)`, `styles()` — список встроенных и зарегистрированных.
- `subscribe(fn)` → отписка. Каждый кадр: `{bands, levels, time, live, style}`.
- `config()` — текущая конфигурация (размещение, размеры, выбранный стиль, scope, `order`, `fade`).
- `refresh()` — пересчитать положение.

`info` в `draw`: `width`, `height` (px canvas'а), `dpr`, `side` (`'left'|'right'`;
колонка 0 — у адресной строки или в центре), `levels` (сглаженные 0..1), `bands`
(сырые), `at(k, count)` — уровень для колонки k из count **уже с учётом порядка частот
и стороны** (колонка 0 — у адресной строки/в центре, как и раньше), `fade(k, count)` — 0..1,
насколько «погасить» колонку по настройке затухания (0 — не гасить), `order`, `fadeMode`,
`color`, `time`, `step`, `bar`, `placement`. `ctx.fillStyle`/`strokeStyle` уже равны цвету, `globalAlpha` — прозрачности.
Для `under`/`behind` `draw` вызывается дважды — для левой и правой (зеркальной) половины.

Свои стили попадают в «Настройки → Вид визуализации» (список берётся из
`localStorage['rooted.audioViz.styles']`, который пишет страница хрома).

## Пример модуля

```js
rooted.call("ui.mount", {
  page: "index", slot: "bottom",
  js: `
    window.RootedAudioViz?.registerStyle("neon", {
      label: "Неон",
      draw(g, i) {
        const n = 16;
        for (let k = 0; k < n; k++) {
          const r = Math.max(1, i.at(k, n) * i.height * .45);
          const x = i.side === "left" ? i.width - (k + .5) * i.width / n : (k + .5) * i.width / n;
          g.globalAlpha = 1 - k / n; g.fillStyle = "hsl(" + k * 20 + ",90%,60%)";
          g.beginPath(); g.arc(x, i.height / 2, r, 0, 7); g.fill();
        }
      }
    });
    window.__neonSub?.();
    window.__neonSub = window.RootedAudioViz?.subscribe(f => { /* f.levels */ });
  `
});
```

`js` у `ui.mount` перезапускается при каждом обновлении дизайна, поэтому
подписки храните в `window` и снимайте перед повторной подпиской (как выше).

## Ограничения

- Не видит WebAudio без `<audio>/<video>` (вкладка не помечается звучащей).
- В режиме «вкладка» кросс-доменное медиа без CORS — только через loopback и только если вкладка одна со звуком.
- Список стилей модулей в настройках берётся из `localStorage` страницы хрома: появляется после того, как модуль хотя бы раз загрузился.
- Встроенная справка ИИ/`browserHelp` генерируется из API-контракта и про этот API пока не знает — ссылайтесь на этот файл.
