# Rooted Design API v1

## 1. Overview

Rooted Design v1 controls the appearance and layout of internal browser surfaces. It does not redefine browser behavior. F5 introduced the contract and F6 added motion, fonts and profiles. Use a palette for global colors, scopes for individual pages and element overrides for specific controls. Start with a copy of the active design so unrelated preferences survive edits.

## 2. Quick start

Open the Design editor, export a backup, then import a UTF-8 theme or edit its JSON. Review the preview before applying a complete replacement. Start with a minimal document.

```json
{
  "api": "rooted.design/v1",
  "meta": {
    "name": "My Green Theme",
    "author": "me",
    "description": "My theme"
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

On a trusted internal page, try the same change through JavaScript.

```js
await RootedDesign.patch({
  tokens: { accent: "#ff9e64" },
  shape: { radius: 14, tabRadius: 12 }
}, { save: true });
```

## 3. Access and validation

Only trusted internal pages have the full API. Ordinary web pages cannot write browser themes. AI tools use separate access controls. Modules can request `design.scoped` for temporary overrides in the Override Registry. See the Scoped design section of the Module API reference and `examples/modules/newtab-night`. Disabling or unloading the module, or a crash, removes the overlay without changing the saved theme.

Treat imported CSS and remote resources as untrusted. Review URLs, embedded images and fonts. Keep browser controls visible and reachable. Validate a draft before saving it and retain a known working export for recovery.

## 4. Theme document

The contract identifier is `rooted.design/v1`. The host maintains the revision. Use the current revision when saving an edited copy. Theme metadata accepts a name and author of up to 120 characters each and a description of up to 600. Use the [JSON schema](rooted-design-theme.schema.json) to check property names.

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
    "popups": null,
    "session": null,
    "blur": false
  },
  "elements": {},
  "customCSS": "",
  "scopes": {}
}
```

### Surface opacity and blur

`opacity` ranges from 0 to 100 and defaults to 100. Override it per group with `sidebar`, `cards`, `search`, `chrome`, `ai`, `popups` or `session`. A null value inherits the overall setting except for the session strip, which defaults to opaque over live pages.

Enable `blur` for backdrop filtering. Use `blurGroups` to select groups or null for all. The default `blurRadius` is 14 px within a range of 0–40. Without backdrop filtering, panels retain at least 70% opacity.

## 5. JavaScript API

### Contract properties

Inspect the contract and current values.

```js
RootedDesign.api      // "rooted.design/v1"
RootedDesign.version  // 1
```

### `get()`

Return a deep copy. Mutating the copy has no effect until you apply it.

```js
const current = RootedDesign.get();
console.log(current.meta.name, current.revision);
```

### `defaults()`

Create a fresh base document.

```js
const theme = RootedDesign.defaults();
theme.meta.name = "From scratch";
```

### `load()`

Read design.json from the local Rooted profile and apply it.

```js
const current = await RootedDesign.load();
```

### `validate(theme)`

Return a validation report without changing the interface.

```ts
{
  valid: boolean,
  errors: string[],
  warnings: string[],
  value: NormalizedTheme
}
```

```js
const report = RootedDesign.validate(candidate);
if (!report.valid) console.error(report.errors);
if (report.warnings.length) console.warn(report.warnings);
```

### `normalize(theme)`

Supply missing defaults, clamp ranges and remove unknown element IDs. Validate first to catch mistakes.

### `apply(theme)`

Apply locally and update the cache without writing the native file.

```js
RootedDesign.apply(theme);
```

### `preview(theme)`

Render temporarily without changing the cache or native file.

```js
const before = RootedDesign.get();
RootedDesign.preview({ ...before, density: "compact" });
// Cancel preview
RootedDesign.apply(before);
```

### `save(theme)` / `commit(theme)`

Validate, write atomically, advance the revision and apply the result. Both names perform the same operation.

```js
const saved = await RootedDesign.save(theme);
console.log(saved.revision);
```

### `patch(partial, options?)`

Merge objects recursively into the active document. Arrays are replaced as a unit.

```js
// Preview only
RootedDesign.patch({ metrics: { tabHeight: 42 } });

// Save
await RootedDesign.patch(
  { layout: { tabsPosition: "left" } },
  { save: true, source: "my-theme-tool" }
);
```

### `replace(theme, options?)`

Replace the full document, including any fields omitted from the input.

```js
await RootedDesign.replace(imported, { save: true });
```

### `reset()`

Write a fresh base document with a new revision.

```js
await RootedDesign.reset();
```

### `import(text)`

Parse a JSON string and return the validation report without applying it.

```js
const report = RootedDesign.import(fileText);
if (report.valid) await RootedDesign.save(report.value);
```

### `export(options?)`

Serialize without the host revision. Use withoutImage to exclude a large embedded photo.

```js
const json = RootedDesign.export();
const portable = RootedDesign.export({ withoutImage: true });
```

### `download(filename?)`

Download a .rooted-theme.json file.

```js
RootedDesign.download("my-oled-theme");
```

### `selector(elementId)`

Resolve a stable ID to its current CSS selector. Store the ID in the theme, since selectors can change.

```js
RootedDesign.selector("chrome.omnibox");
// body.chrome #url-wrap
```

### `elements()`

Copy the complete mapping of element IDs to selectors.

```js
for (const [id, selector] of Object.entries(RootedDesign.elements())) {
  console.log(id, selector);
}
```

### `inspect(elementOrPoint)`

Inspect a node or coordinates. The result contains tag, id, classes, rooted IDs and the bounding box.

```js
RootedDesign.inspect(document.activeElement);
RootedDesign.inspect({ x: 120, y: 32 });
```

### `subscribe(callback)`

Observe applied themes. Call the returned function to unsubscribe.

```js
const off = RootedDesign.subscribe(({ design, scope, source, warnings }) => {
  console.log("theme", design.meta.name, "scope", scope, "source", source);
});
off();
```

### `scopes()`

List supported scopes.

### Named profiles

Manage named snapshots independently of the active editor draft.

```js
const store = await RootedDesign.profiles();
await RootedDesign.saveProfile("Soft motion");
await RootedDesign.activateProfile(store.profiles[0].id);
await RootedDesign.renameProfile(store.profiles[0].id, "Night motion");
await RootedDesign.deleteProfile(store.profiles[0].id);
```

`profiles()` returns revision, active ID and profile metadata (id, name, updatedAt). `saveProfile(name, id?)` saves and activates a snapshot. `activateProfile(id)` creates a new design revision. Renaming or deleting a profile does not redraw the current design. The editor uses `gradientCss(background)` to preview a structured gradient. The standalone preview uses localStorage when the native host is unavailable.

## 6. Palette tokens

| JSON token | CSS variable | Purpose | Dark default |
|---|---|---|---|
| `bg` | `--bg` | Main background | `#131916` |
| `surface` | `--surface` | Panel | `#1d2521` |
| `raised` | `--raised` | Raised panel | `#29332d` |
| `dialog` | `--dialog` | Dialog | `#1c241f` |
| `text` | `--text` | Primary text | `#edf1ec` |
| `muted` | `--muted` | Muted text | `#a2ada5` |
| `subtle` | `--subtle` | Subtle text | `#99a59c` |
| `line` | `--line` | Divider | `#38433c` |
| `controlLine` | `--control-line` | Control outline | `#697b6e` |
| `accent` | `--accent` | Accent | `#b6e9c7` |
| `accentInk` | `--accent-ink` | Text on accent | `#172d1f` |
| `accentSoft` | `--accent-soft` | Soft accent | Computed by the theme |
| `accentChip` | `--accent-chip` | Accent chip | Computed by the theme |
| `textSoft` | `--text-soft` | Secondary text | Computed by the theme |
| `glow` | `--glow` | Glow | `#7baf8715` |
| `danger` | `--danger` | Destructive action | `#f4ab9c` |
| `dangerFill` | `--danger-fill` | Destructive fill | `#963b33` |
| `dangerSoft` | `--danger-soft` | Soft warning | `#f4ab9c12` |

Keep text and foreground controls legible on every surface, including hover and focus states.

```json
"tokens": {
  "myGlow": "#61ffb033"
}
```

## 7. Backgrounds

| Field | Values |
|---|---|
| `type` | `default`, `color`, `gradient`, `image` |
| `gradientMode` | `css`, `stops` |
| `gradient` | Safe CSS background-image, up to 8192 characters |
| `gradientSpec` | Linear, radial or conic with 2–16 stops |
| `fit` | `cover`, `contain`, `auto`, `100% 100%` |
| `position` | Safe CSS background-position, up to 80 characters |
| `repeat` | `no-repeat`, `repeat`, `repeat-x`, `repeat-y` |
| `blur` | `0…40` px |
| `brightness` | `20…180` % |
| `overlay` | Black overlay from 0 to 90% |
| `chrome` | always (default), service or never |
| `chromeService` | Set rooted, error, pdf or viewSource to false to exclude that page type in service mode |

### Solid color

```json
"background": { "type": "color", "color": "#090c0a" }
```

### Structured gradient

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

### CSS layers

```json
"background": {
  "type": "gradient",
  "gradientMode": "css",
  "gradient": "radial-gradient(circle at 75% 10%,#284b39,transparent 48%),linear-gradient(145deg,#08110d,#16281f)"
}
```

### Local image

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

### Remote image

```json
"background": { "type": "image", "image": "data:image/webp;base64,...", "chrome": "service", "chromeService": { "rooted": true, "error": false, "pdf": true, "viewSource": true } }
```

## 8. Typography, motion and shape

| Field | Values |
|---|---|
| `family` | `system`, `serif`, `mono`, `custom` |
| `customFamily` | CSS font-family such as Manrope, sans-serif |
| `fontUrl` | Google Fonts CSS, HTTPS WOFF/WOFF2/TTF/OTF, rooted://app font or base64 font data up to 3 MiB |
| `fontFormat` | `auto`, `woff2`, `woff`, `truetype`, `opentype` |
| `fontDisplay` | `auto`, `block`, `swap`, `fallback`, `optional` |
| `scale` | `75…150` % |
| `weight` | `100…900` |
| `lineHeight` | `1…2.2` |
| `enabled` | Enable theme motion |
| `defaultDuration` | 0–5000 ms, --rooted-motion-duration |
| `defaultEasing` | CSS easing, --rooted-motion-easing |
| `reducedMotion` | `respect`, `reduce`, `allow` |
| `keyframes` | 64 names, up to 32 KiB each |
| `radius` | 0–32 px for cards and panels |
| `controlRadius` | 0–24 px for fields and buttons |
| `tabRadius` | `0…24` px |
| `borderWidth` | `0…4` px |
| `shadow` | `none`, `soft`, `strong`, `custom` |
| `popupBorder` | none (default), line or accent |
| `popupBorderTargets` | Array of menu, downloadsPopup, shieldsPopup and confirm. Defaults to all. |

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

```css
.card { padding: calc(16px * var(--rooted-density-space)); }
```

## 9. Native geometry

| Metric | Range | Default | Target |
|---|---|---|---|
| `tabHeight` | 26–64 | 34 | Tab and tab row |
| `toolbarHeight` | 28–72 | 30 | Toolbar |
| `bookmarksHeight` | 20–64 | 26 | Bookmarks bar |
| `chromeWidth` | 180–520 | 264 | Chrome width |
| `tabMinWidth` | 40–220 | 64 | Minimum tab width |
| `tabMaxWidth` | 80–480 | 196 | Maximum tab width |
| `iconSize` | 12–32 | 16 | Icon size |
| `controlHeight` | 26–64 | 36 | Control height |
| `sidebarWidth` | 180–420 | 248 | Sidebar width |
| `pageWidth` | 560–1800 | 1120 | Page width |

## 10. Shell layout

### Top tabs

```json
"layout": { "tabsPosition": "top" }
```

### Bottom tabs

```json
"layout": { "tabsPosition": "bottom" }
```

### Vertical tabs

```json
"layout": { "tabsPosition": "left" }
```

### Toolbar order

```json
"layout": {
  "toolbarOrder": ["ai", "navigation", "omnibox", "downloads", "shields"]
}
```

### Tab contents

```json
"layout": {
  "tabOrder": ["audio", "favicon", "title", "close"]
}
```

## 11. Element overrides

| Field | Type | Effect |
|---|---|---|
| `style` | object | CSS declarations keyed by property |
| `order` | integer | Flex or grid order |
| `hidden` | boolean | Hide the element |
| `scale` | number `50…300` | CSS zoom percentage with layout recalculation |
| `transition` | string | CSS transition |
| `animation` | string | CSS animation using named or custom keyframes |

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

```json
"chrome.tab": {
  "style": {
    "--my-tab-opacity": ".92",
    "opacity": "var(--my-tab-opacity)"
  }
}
```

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

## 12. Custom CSS

Use custom CSS within a specific scope. Prefer stable element selectors over implementation classes. Verify keyboard focus and readability at different display scales.

```css
body.chrome #toolbar {
  background: linear-gradient(90deg, #101713, #1f3428);
}
```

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

```css
@keyframes rooted-pulse {
  50% { opacity: .72; transform: scale(.985); }
}
@rooted chrome.omnibox {
  animation: rooted-pulse 2s ease-in-out infinite;
}
```

## 13. Scopes and panel motion

| Scope or property | Meaning |
|---|---|
| `chrome` | Tabs and address bar |
| `newtab` | New Tab |
| `internal` | Internal pages |
| `settings` | Settings |
| `design` | Design editor |
| `data` | Data |
| `downloads` | Downloads |
| `shields` | Shields |
| `ai` | AI panel |
| `popup` | Popup |
| `providers` | Providers |
| `error` | All errors |
| `errorOffline` | Offline |
| `errorDns` | DNS |
| `errorTimeout` | Timeout |
| `errorTls` | TLS |
| `errorConnection` | Connection |
| `errorBlocked` | Blocked |
| `errorHttp` | HTTP |
| `errorOther` | Other errors |
| `menu`, `downloadsPopup`, `shieldsPopup`, `confirm`, `session` | Menu, downloads, Shields, confirmation and session surfaces |
| `omnibox` | Omnibox |

| Scope or property | Meaning |
|---|---|
| `mode` | Motion mode |
| `duration` | Duration |
| `keyframes`, `easing` | Closing keyframes and easing, reversed for opening |
| `shader` | RSL program up to 16 KiB with source coordinates, alpha and RGB multipliers |
| `mesh` | Grid step in pixels, default 8, 0–1 for per-pixel evaluation |
| `overflow` | Drawing margin of 0–4000 px |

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

```json
"scopes": { "menu": { "panelMotion": {
  "mode": "custom", "duration": 520,
  "shader": "d = length(x - ax, y - ay)\nsx = x + sin(d * 24 - u * 10) * .04 * k\nsy = y + k * .15\nalpha = e"
} } }
```

A shader error produces a validation warning and a diagnostic in osr.log. The panel falls back to keyframes or a standard effect.

## 14. Stable element IDs

Use `selector(elementId)` to resolve these IDs and `elements()` to inspect the available catalog.

```js
RootedDesign.elements()
```

### Chrome

`chrome.root`, `chrome.tabstrip`, `chrome.tabs`, `chrome.tab`, `chrome.tab.active`, `chrome.tab.favicon`, `chrome.tab.title`, `chrome.tab.audio`, `chrome.tab.close`, `chrome.newTab`, `chrome.windowControls`, `chrome.menu`, `chrome.minimize`, `chrome.maximize`, `chrome.close`, `chrome.toolbar`, `chrome.navigation`, `chrome.back`, `chrome.forward`, `chrome.reload`, `chrome.omnibox`, `chrome.omnibox.input`, `chrome.omnibox.suggestions`, `chrome.omnibox.suggestion`, `chrome.omnibox.suggestion.selected`, `chrome.omnibox.suggestion.title`, `chrome.omnibox.suggestion.detail`, `chrome.omnibox.suggestion.icon`, `chrome.omnibox.ai`, `chrome.omnibox.footer`, `chrome.security`, `chrome.bookmark`, `chrome.shields`, `chrome.downloads`, `chrome.ai`, `chrome.bookmarksBar`, `chrome.bookmarkItem`

### Error

`error.root`, `error.card`, `error.icon`, `error.title`, `error.description`, `error.url`, `error.details`, `error.actions`, `error.retry`

### Internal

`internal.root`, `internal.sidebar`, `internal.brand`, `internal.navigation`, `internal.navigation.item`, `internal.page`, `internal.page.content`, `internal.page.header`, `internal.panel`, `internal.button`, `internal.input`, `internal.card`

### Newtab

`newtab.root`, `newtab.topbar`, `newtab.hero`, `newtab.greeting`, `newtab.search`, `newtab.search.input`, `newtab.favorites`, `newtab.tile`, `newtab.stats`, `newtab.footer`

### Ai

`ai.root`, `ai.header`, `ai.history`, `ai.conversation`, `ai.userMessage`, `ai.assistantMessage`, `ai.tool`, `ai.composer`, `ai.prompt`, `ai.send`

### Popup

`popup.root`, `popup.card`

## 15. Events

Subscribe to design changes and release the subscription when leaving the page.

```js
addEventListener("rooted-design", event => {
  const { design, scope, source, warnings } = event.detail;
});
```

```css
html[data-rooted-design="v1"]
html[data-rooted-scope="chrome"]
html[data-rooted-tabs="left"]
html[data-rooted-density="compact"]
html[data-rooted-background="image"]
```

## 16. Import, export and revisions

Use UTF-8 and a filename such as `theme-name.rooted-theme.json`. The editor validates imports, previews them and saves automatically. A programmatic `import(text)` validates without saving. Export omits the host revision and can include a local background image. The editor offers rooted-design-api.md, rooted-design-docs.zip and rooted-design-theme.schema.json.

Profiles live in `design-profiles.json` in the local Rooted directory. Save As creates and activates a snapshot. On revision-conflict, reload the current document, review the competing change and reapply your patch.

## 17. Errors and limits

| Resource | Limit |
|---|---|
| Active document | 8 MiB |
| Background data URL or font URL | 3 MiB each |
| Custom CSS | 256 KiB per scope |
| Profile store | 96 MiB and 64 profiles |
| Gradient stops | 2–16 |
| Keyframes | 64 names, 32 KiB per body |
| JSON depth and values | 16 levels and 8192 values |
| Element overrides | 256 |
| CSS properties | 128 per element |
| Scopes | 32 |

For unsupported api, verify the contract identifier. Check unknown keys against the schema. Remove active or network tokens rejected in custom CSS. Check font sources, image size, gradient stop count and keyframes independently. Valid tab positions are top, bottom, left and right.

## 18. Recipes

### OLED without shadows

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

### Tabs on the left

```js
await RootedDesign.patch({
  layout: { tabsPosition: "left" },
  metrics: { chromeWidth: 286, tabHeight: 40 }
}, { save: true });
```

### Right tabs with AI first

```json
"layout": {
  "tabsPosition": "right",
  "toolbarOrder": ["ai", "shields", "downloads", "navigation", "omnibox"]
}
```

### Rounded address bar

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

### Active tab underline

```css
@rooted chrome.tab.active {
  border-color: transparent;
  background: var(--surface);
  box-shadow: inset 0 -2px var(--accent);
}
```

### Audio icon before favicon

```json
"layout": {
  "tabOrder": ["audio", "favicon", "title", "close"]
}
```

### Hide downloads and AI

```json
"elements": {
  "chrome.downloads": { "hidden": true },
  "chrome.ai": { "hidden": true }
}
```

### Glass panels

```css
@rooted internal.panel {
  background: color-mix(in srgb, var(--surface) 70%, transparent);
  backdrop-filter: blur(18px) saturate(125%);
  border: 1px solid color-mix(in srgb, var(--text) 14%, transparent);
  box-shadow: 0 18px 50px #0005;
}
```

### AI styling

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

### New Tab photo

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

### Monospace theme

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

### Respond to a theme change

```js
const unsubscribe = RootedDesign.subscribe(({ design }) => {
  chart.setColors({
    foreground: design.tokens.text || "var(--text)",
    accent: design.tokens.accent || "var(--accent)"
  });
});
```

### Inspect an element

```js
addEventListener("click", e => {
  console.table(RootedDesign.inspect(e.target));
}, { once: true });
```

### Validate a theme in code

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

## 19. Versioning

Check the contract identifier before applying a theme.

```js
if (RootedDesign.api !== "rooted.design/v1") {
  throw new Error("Unsupported Rooted Design API");
}
```

## 20. AI and Design API

Use the available design tools within the selected user access mode. Inspect the active document and available scopes before proposing a patch. Review the resulting preview before persisting a change.

## 21. Element references and attachments

On HTTP(S) pages, use the context menu to attach an element to an AI draft. The removable chip contains filtered text, a selector, geometry, bounded HTML and selected computed styles. Password and private nodes are excluded. Treat site content as untrusted visual reference. Attaching a reference does not edit the site. Remove a chip to discard one attachment, clear attachments to remove explicit items, or disable automatic page context separately in the PAGE row.
