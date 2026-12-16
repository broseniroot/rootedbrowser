# Audio visualizer API

Enable the visualizer in Appearance and choose a source. The Windows WASAPI loopback analyzer in `app/src/audio_visualizer.cc` groups the spectrum into 24 bands. The shell sends audioViz updates at about 30 frames per second. In tab mode the page analyzer uses `__rootedVizTap` in module_api_v2.cc. The toolbar renderer lives in app/ui-source/app.js and chrome.css.

## Design targets

| Element ID | Selector | Target |
| --- | --- | --- |
| `chrome.audioViz` | `body.chrome .audio-viz` | All canvases |
| `chrome.audioViz.left` | `body.chrome .audio-viz-left` | Left of the address bar |
| `chrome.audioViz.right` | `body.chrome .audio-viz-right` | Right of the address bar |
| `chrome.audioViz.single` | `body.chrome .audio-viz-single` | Single canvas under or behind the address bar |

The renderer recomputes placement when the toolbar order changes. It samples computed style roughly three times per second, so theme edits can take effect without a restart.

## CSS properties

| Property | Default | Meaning |
| --- | --- | --- |
| `--rooted-audio-viz-style` | — | Style ID when theme selection is enabled |
| `--rooted-audio-viz-color` | `--accent` | Color, independently configurable on each side |
| `--rooted-audio-viz-placement` | `sides` | sides, left, right, under or behind |
| `--rooted-audio-viz-width` | `180` | Width per side, 24–600 px |
| `--rooted-audio-viz-gap` | `8` | Distance from the address bar in pixels |
| `--rooted-audio-viz-height` | auto | Height in pixels. Zero uses automatic sizing. Under defaults to 4 px. |
| `--rooted-audio-viz-opacity` | `1` (`behind`: `.22`) | Opacity from 0 to 1 |
| `--rooted-audio-viz-step` | `4` | Bar or dot spacing in pixels |
| `--rooted-audio-viz-bar` | `2` | Bar, dot or line thickness in pixels |
| `--rooted-audio-viz-round` | `none` | none, top or both when no explicit rounding preference is set |
| `--rooted-audio-viz-radius` | `3` | Corner radius from 0 to 32 px, capped at half the bar width and height |

```css
@rooted chrome.audioViz { --rooted-audio-viz-placement: under; --rooted-audio-viz-color: #ff5c8a; }
```

## JavaScript on the index page

Use `window.RootedAudioViz` from the browser chrome page.

- `registerStyle(id, {label, draw(ctx, info), fullHeight}, {replace})` returns a cleanup function. Remove a style with `unregisterStyle(id)` and inspect built-in and custom styles with `styles()`.
- `subscribe(fn)` returns an unsubscribe function. Each frame contains `bands`, `levels`, `time`, `live` and `style`.
- `config()` reads placement, dimensions, style, source scope, order, fade, fadeStrength, round, radius and fullHeight. Call `refresh()` to recalculate position.

Use `info.at(k, n)` to sample smoothed levels in display order. Column zero starts at the address bar or center. Respect the current side when calculating coordinates. Fade strength ranges from 0 to 100. At full strength the outermost bars can become transparent. Use the configured radius for rounded bars.

## Module example

```js
rooted.call("ui.mount", {
  page: "index", slot: "bottom",
  js: `
    window.RootedAudioViz?.registerStyle("neon", {
      label: "Neon",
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

## Limitations

- WebAudio without audio or video elements may not mark a tab as audible.
- Cross-origin media without CORS requires loopback in tab mode and only one audible tab.
- Settings read `rooted.audioViz.styles` from the chrome page's local storage. A module must load at least once before its styles appear.
- The generated browser help does not cover this API. Use this guide for visualizer integrations.
