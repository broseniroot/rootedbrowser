# Визуализатор звука — Design API и Module API

Визуализатор рисуется на странице хрома (`rooted://app/index.html`) в canvas'ах
рядом с адресной строкой. Темы и модули могут менять его вид, размещение и
добавлять свои стили отрисовки. Новых RPC-методов нет — используются
существующие `design.*` и `ui.mount`.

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
- `config()` — текущая конфигурация (размещение, размеры, выбранный стиль, scope).
- `refresh()` — пересчитать положение.

`info` в `draw`: `width`, `height` (px canvas'а), `dpr`, `side` (`'left'|'right'`;
колонка 0 — у адресной строки или в центре), `levels` (сглаженные 0..1), `bands`
(сырые), `at(k, count)` — уровень для колонки k из count, `color`, `time`, `step`, `bar`,
`placement`. `ctx.fillStyle`/`strokeStyle` уже равны цвету, `globalAlpha` — прозрачности.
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

Ограничение: встроенная справка ИИ/`browserHelp` генерируется из API-контракта и
про этот API пока не знает — ссылайтесь на этот файл.
