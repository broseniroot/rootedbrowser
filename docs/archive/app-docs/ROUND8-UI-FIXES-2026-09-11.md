> **АРХИВ — было, но не актуально.** Причина: «раунд 8» сентября 2026-09-11 (ещё до r8955) — не путать с раундом 8 в reports/FIXES-r8955. Все пункты давно в коде.
> Актуальное: [`PROJECT-GUIDE.md`](../../../PROJECT-GUIDE.md) и [`docs/PROJECT-STATUS.md`](../../PROJECT-STATUS.md). Прежний путь: `app/docs/ROUND8-UI-FIXES.md`.

# Round 8 — UI fixes (2026-09-11)

- Dynamic Windows icon is refreshed after the taskbar button exists, so the running taskbar icon receives the active theme/state palette.
- Tab chips no longer stretch across the whole strip; the new-tab button stays next to the last tab, including favicon-only layouts.
- Removed the expensive full-page backdrop blur from the New Tab appearance dialog.
- Background preview now uses a documented 16:9 viewport; fit and position settings are preserved.
- Shields/downloads compact popups inherit their matching page background unless they have an explicit popup override. Color and gradient modes no longer reveal the inherited photo.
- Rounded browser window controls, menu, close/session prompts, blocker/download popups, and the menu logo.
- Toolbar and tab-content order chips support drag-and-drop while retaining arrow controls and keyboard access.
- Downloads popup ignores synthetic refresh events, removes terminal tasks from live state, and no longer renders a phantom in-progress duplicate.

## Validation

- UI resources regenerated successfully with `ui-source/build.py`.
- JavaScript syntax checks passed for the modified UI modules.
- Preview, Design, New Tab appearance, menu, and downloads states rendered without console errors, overflow, or overlap diagnostics.
- Native Windows behavior (taskbar refresh and CEF download callbacks) requires the normal Windows build/runtime acceptance pass.

## Round 8.1 hotfix

- Restored intrinsic label width for tabs and bookmarks. They expand to normal readable sizes again while the plus button remains directly after the last tab.
- Added the generated live logo through the Windows taskbar overlay API as well as the existing window/class icon refresh, bypassing the pinned shortcut icon cache.

## Round 8.2 hotfix

- Removed the floating taskbar overlay badge completely.
- Dynamic logo pixels are clipped to a rounded silhouette before the HICON is created.
- The current dynamic icon is exported to a real ICO and applied to the matching pinned Rooted taskbar shortcut, then Explorer is notified to refresh it.
- Background previews now render their image/gradient on a dedicated overscanned layer with the configured blur, brightness, overlay, opacity, fit, position, and repeat.
- Per-page preview aspect ratio now follows the selected target: actual menu/popup/dialog proportions, otherwise 16:9.
- Menu, downloads, blocker, close-confirmation, and session CEF child windows are clipped with a native rounded Windows region, eliminating the rectangular corners behind the rounded HTML card.

## Round 8.3 hotfix

- Replaced the wrapped chip reordering UI with clear numbered vertical sortable rows.
- Dragging starts only from the six-dot handle; drop position is calculated from the live target geometry.
- Arrow buttons now resolve the element's current index on every click, so repeated moves cannot use stale positions.
- Generated toolbar/tab CSS order is authoritative with `!important`, preventing older element rules from blocking movement.
- Reused menu/session/close child windows are re-clipped immediately after every resize/show; the close prompt now uses one consistent geometry.

## Round 8.4 hotfix

- Added the current page zoom percentage inside the address bar.
- Zoom percentage updates immediately for zoom-in and zoom-out shortcuts using Chromium's actual zoom-level conversion.
- Non-default zoom remains visible; resetting to 100% briefly confirms the value and then hides the badge.

## Round 8.5 hotfix

- Download updates received before `OnBeforeDownload` are ignored instead of receiving a second synthetic ID.
- Terminal downloads now clear every associated live-state map entry.
- The popup rejects nameless/invalid live rows and marks saved progress without a matching live task as interrupted.
- The zoom percentage is now always a transient 1.8-second notification; repeated zoom changes restart the timer.

## Round 8.6 — macOS motion + per-surface animation controls
- Replaced the AI panel's fake content-only transition with a synchronized native reveal: the CEF child width and page viewport now resize together at ~60 FPS using a critically damped spring.
- Added a compositor-side macOS Genie Fluid animation using transform, opacity and a small border-radius transition, with smooth mid-flight reversal.
- Prevented the full-size AI child from flashing on first creation; the first open now starts collapsed.
- Added per-surface animation presets to the Design page: macOS Genie, Spring, Fade, Slide, None and Custom CSS keyframes.
- Added per-surface duration/easing controls and a custom collapse-keyframe editor; opening automatically plays those frames in reverse.
- Added the AI chat itself to the per-surface selector.
- Added an explicit “Полностью выключить” mode for any Rooted Design API element, disabling both transitions and animations.
- The AI native motion respects its scoped Design setting, global motion preference, Windows animation preference and reduced-motion behavior.
- Verified compositor midpoint, reverse-in-flight behavior, clean final state, and the new editor controls in Chromium automation.
- Packaging hotfix: `src/hotkeys.h` now includes `include/internal/cef_types_wrappers.h` instead of the invalid direct `cef_types.h` include.

## Round 8.7 — smooth fixed-surface AI motion
- Removed per-frame resizing of the AI CEF viewport. The AI HWND now keeps its full width and slides as a single native surface while the page viewport reflows beside it.
- Batched page and AI child-window geometry updates with `BeginDeferWindowPos`, eliminating the one-frame layer race.
- Removed forced DWM/ANGLE presentation on every animation tick.
- Increased the default macOS motion to 980 ms and Spring to 900 ms.
- Reduced internal AI distortion: native movement handles travel while compositor motion adds only subtle scale, opacity, skew and radius.
- Hid the conversation scrollbar only while the panel is moving so its thumb cannot visually outrun the chat surface.
- Added staggered entrance/exit motion for the AI header, conversation, context controls and composer.
- Added Soft scale, Drift and Elastic presets to the per-surface animation selector.
- Preserved interruption/reversal behavior and the scoped `none`/custom CSS modes.

## Round 8.8 — anchored hamburger menu + startup restore sheet
- The main menu no longer exposes its full child window before the transition starts. Its CEF child stays hidden until `menu.html` reports ready.
- Added a native rounded reveal region that grows from the real top-right hamburger anchor, synchronized with the compositor transform/opacity animation.
- Menu opening/closing can reverse mid-flight without the old full-card flash.
- Replaced the centered session dialog with a compact 430×230 top-right macOS-style drop sheet.
- The sheet uses `translateY(-118%)`, opacity and `cubic-bezier(.32,1.55,.5,1)` over 560 ms, while its native child window slides from above the top edge.
- Added a 280 ms non-interactive dim layer across chrome and the startup tab.
- Browser startup now always creates and displays New Tab before offering session restoration.
- Restoring opens every saved tab, marks them as restored, and then closes only the untouched startup New Tab.
- The secondary action is now “Закрыть”; it only dismisses the restore sheet and leaves the already-open New Tab intact.

## Round 8.8.1 — session-sheet exit correction
- Replaced the close animation's spring overshoot with a dedicated 420 ms ease-in exit (`cubic-bezier(.4,0,.7,.2)`).
- Synchronized native upward movement and compositor opacity/transform timing.
- Added a one-frame compositor head start before the native child begins moving, preventing layer separation.
- The exit now accelerates monotonically upward to `translateY(-112%)` and opacity 0, with no bounce or downward recoil.
- Preview close behavior now waits for the animation before dismissing the sheet.

## Round 8.8.2 — remove top-edge session-sheet remnant
- Fixed the actual native geometry bug: the sheet's closed Y coordinate previously left roughly the toolbar-height portion of its HWND visible above the page until the delayed hide.
- The native child now travels completely beyond the top of the client area (`closed_y = -height - 8px`) before being hidden.
- Exit timing is now 360 ms with immediate, monotonic ease-out movement instead of a slow-start curve that looked like a pause.
- Compositor transform/opacity and native travel use the same 360 ms close duration.

## Round 8.8.3 — motion controls only for animated surfaces
- Per-surface animation settings are now shown only for Main menu, AI chat and Session restore.
- Settings, Design, Import, History, Bookmarks, Downloads, Shields and the remaining internal pages keep their background controls but no longer expose meaningless open/close animation options.
- Runtime panel motion is explicitly disabled for every scope outside `menu`, `ai` and `session`.

## Round 8.9 — balanced Chromium process/memory policy
### Root causes found
- CEF was left on its unrestricted renderer policy, while ROOTED uses multiple trusted `rooted://app` Browser instances for chrome, New Tab, AI and on-demand popup surfaces.
- Every ordinary web tab adds its own renderer; hidden popup Browser instances remain reusable by design, and up to three closed-tab browsers were also parked to avoid the known CEF 144 close race.
- Uploaded Design backgrounds are data URLs; the blur raster cache retained up to six prepared image copies in every page context.
- Crash reporting, component update, domain reliability, Optimization Hints, Media Router, Global Media Controls and Translate services were enabled despite ROOTED not exposing those browser services.

### Safe changes
- Added `process-per-site` so trusted ROOTED surfaces and same-site pages can reuse renderer processes without single-process mode or in-process GPU/network hacks.
- Added a 12-renderer ceiling to prevent near-linear unbounded process growth across many tabs. Web pages, workers, GPU, network, audio, downloads and site isolation remain enabled.
- Disabled only unused browser-shell services: crash reporter, component updater, domain reliability, Optimization Hints, Media Router, Global Media Controls and Translate.
- Reduced the closed-tab safety pool from three parked browsers to one; tab restore/reopen behavior is unchanged, but only one instant-reuse renderer is retained.
- Reduced per-context prepared-background cache from six images to two; backgrounds, blur, gradients and preview behavior are unchanged.
- Changed production CEF logging from INFO to WARNING to reduce continuous log churn.

## Round 8.9.1 — smooth session-sheet compositor path and copy review
- Removed full-shell `Layout()` calls from every session-sheet animation tick. The timer now moves only the already-composited session child HWND with no z-order churn or repeated tab geometry JavaScript.
- The native window owns vertical travel; the CEF document now animates only opacity and a subtle scale. This removes the doubled native+CSS translation that could visually tear or advance in chunks.
- Kept the full off-screen close position and 360 ms exit; opening remains 560 ms. Both directions are monotonic and reversible.
- Applied the 2026-09-12 user-facing copy review across AI settings, modules, import, Design, New Tab, provider setup, downloads, unread AI replies, browser errors and bookmark cleanup.
- Preserved owner-approved English AI labels and terms: Full browser access / Confirm actions / Read only, Smooth / Buffered / Instant, Auto summary, summary, PAGE and allowlist.

## Round 8.9.2 — custom navigation-error surfaces
- Added a dedicated reusable `rooted://app/error.html` native child above the content HWND. No failed tab is navigated to a `data:` or internal error URL, so history, the address bar and F5 keep Chromium semantics.
- Main-frame `OnLoadError` handles every non-`ERR_ABORTED` CEF navigation failure. HTTPS-upgrade fallback still runs first.
- The failed content HWND is hidden before the custom surface is ready, preventing the built-in Chromium error page from flashing through.
- Added human categories for offline, DNS, timeout, TLS/certificate, connection, blocked and fallback/other errors. Raw code/text stay under Technical details.
- Added Retry, Back, F5/Ctrl+R and global-key handling on the overlay surface.
- Settings now offer `ROOTED screen` (default) or `Standard Chromium page`, switchable live.
- Design API adds generic `error` plus seven category scopes, ten stable `error.*` element IDs, and exact-code styling through `data-error-code`.
- Updated the Design JSON schema and bundled documentation.

## Round 8.9.2.1 — preserve HTTP status behind CEF -379
- Fixed `ERR_HTTP_RESPONSE_CODE_FAILURE` (`-379`) being mislabeled as a generic connection failure.
- The existing per-request resource handler now captures the main-frame HTTP response status and posts it safely from CEF IO to UI.
- Error payloads include both `httpStatus` and the CEF net error. Technical details render, for example, `HTTP 503 · CEF -379`.
- Added human copy for 400, 401, 403, 404, 408, 429, 500, 502, 503 and 504, with a generic HTTP fallback.
- Added the dedicated `errorHttp` Design scope.
- The hidden error surface is warmed at the beginning of external navigation, not after failure, preventing Chromium's built-in error from flashing while the custom browser is created.

## Round 8.9.2.2 — error settings UX cleanup
- Removed the internal milestone label `Phase 7` from Settings; the section is now `Браузер и данные`.
- Added a dedicated, prominent `Экраны ошибок` card in Design with the actual ROOTED/Chromium mode selector.
- Added a dedicated category selector and live category preview for all error types, including HTTP.
- Error backgrounds are no longer dumped into the unrelated generic page dropdown. `Настроить фон` opens the existing background editor for exactly the selected error category.
- Added direct jumps to the selected error category's element overrides and Custom CSS.
- Kept the same mode selector in Settings so it is available from both normal settings and Design.

## Round 8.9.2.3 — error overlay redesign and media backgrounds
- Removed the non-working Back action from the error overlay, its native command and the public element registry.
- Rebuilt the error page as a compact, left-aligned glass panel with a real HTTP status badge and one clear Retry action.
- Fixed error-background inheritance: error scopes now inherit the global background instead of the internal-page/new-tab override, and the error canvas no longer paints an opaque layer above it.
- Replaced the temporary error option in the generic page-background selector with dedicated inline controls in the Error Screens card.
- Added animated GIF preservation and MP4/WebM video backgrounds, including URL/local file input, cover/contain positioning, blur, brightness, dimming and looping muted playback.
- Extended the JS API, native validator, JSON schema and documentation for video backgrounds.

## Round 8.9.2.4 — live CSS inspection and session exit motion
- Added a read-only live computed CSS snapshot to `Rooted Design API · элементы`. It loads the real target rooted:// surface and reports the styles actually applied to the selected stable element ID.
- Kept the editable element override separate from the current CSS snapshot and added one-click copy.
- Added a read-only complete Design API CSS output for the selected Custom CSS scope, with one-click copy and immediate refresh after edits.
- Exposed `RootedDesign.compile(theme, scope)` for the editor's exact generated CSS output.
- Removed per-frame native HWND movement from session restore dismissal; Windows/CEF quantization was the source of the slideshow effect.
- The fixed native surface now stays in place while Chromium animates transform, opacity, clipping and corner radius over four interpolated keyframes.
- Session exit runs for 560 ms, the shade follows the full exit, and the native surface receives an 80 ms completion grace before hiding so the final frames are never cut off.

## Round 8.9.2.6 — error-screen sliders, session restore motion, same-origin CSS inspector and media URLs
- Rebuilt the Error Screens blur/dimming controls as a labelled two-row grid; the fit selector moved to its own row, every slider keeps its label, value and a 24 px thumb track, and the layout collapses cleanly below 680 px.
- Slider drags no longer rerender the card mid-gesture, so the thumb stays where the pointer is and the live preview repaints on every input event.
- Dragging a slider no longer flips an inherited photo background to "Color": the inherited background is cloned first and only an empty background falls back to a colour.
- "Restore" now waits for the exit animation: the native shell hides the sheet, then recreates the tabs after the motion duration, so restoring is as smooth as closing (Close behaviour unchanged).
- Fixed the surface scope regression behind the broken restore animation: the cached theme was applied before <body> existed, which pinned every popup to the "internal" scope, gave the session sheet the page keyframes and made it fight the native window. The scope is now recomputed once the body exists and page identity wins for sheets.
- The CSS inspector loads the target surface from the same rooted:// origin, so computed styles are readable again instead of returning a cross-origin error comment. The scheme handler serves the UI hosts' sub-paths and the CSP allows `frame-src 'self'`.
- Added http(s) URL support for photo, GIF and video backgrounds — global, per-surface and per-error-screen. Links are probed for reachability (7 s timeout), refused with a plain explanation while offline, and the theme re-applies automatically when the connection returns.

### Проверки
- `python3 ui-source/build.py` — Built 51 drop-in resources and preview.html; whitelist OK.
- Static guards for the slider grid, deferred restore, scheme sub-paths, CSP `media-src`/`frame-src`, media probing and the online hook.
- Playwright UI run (24 checks): stacked slider grid at equal widths, blur/dimming values survive a drag, inherited photo preserved, inspector returns real declarations, offline link refused and not written to the theme, unreachable link reported, local media still applies offline, per-surface video mode and URL field, session sheet fades in over 220 ms with no geometry animation and settles clean, no page errors.

## Round 8.9.3 — remote GIF/video backgrounds, menu edge artifact, help v7, Telegram options and remote control
- Remote photo/GIF/video backgrounds now work from a plain http(s) link. `safeCssUrl` only percent-encodes quoting characters for `http(s)/rooted/data/blob` URLs instead of dropping the value, so long CDN links with query strings survive.
- Remote images and GIFs are applied as `background-image` and are never rasterised through a canvas, so animated GIFs keep animating; remote video always creates the `<video>` layer with `muted`, `loop`, `autoplay`, `preload="auto"` and an explicit `load()`.
- Media probing is no longer a gate: `navigator.onLine === false` or a slow/failing probe only produces a warning and sets `bg.dataset.mediaError` (`image` / `video`). The URL is still written to the theme, so the background appears by itself once the resource becomes reachable.
- `design-page.js` keeps the same rule for all three entry points (global, per-surface, per-error-screen): the link is saved, the probe result is advisory, and the expected media kind is passed explicitly instead of being guessed from the extension.
- Fixed the faint frame that peeked above the hamburger menu. The animated window region used the corner radius as the ellipse size, so the native clip curve did not match the CSS radius and left an aliased fringe; the region now uses `radius * 2` (DPI-aware, clamped) for both the animation and the resting state.
- Every native surface colour is now theme-driven through `RootedThemeSurfaceArgb()` (menu, downloads/shields popups, session restore, confirm, UI chrome, tab content, error overlay) and the main window class brush plus `WM_ERASEBKGND` use `RootedCurrentColors().bg`, so the hardcoded `#141b17` fill can no longer show through rounded corners on a custom theme.
- Settings copy for the window/taskbar logo is rewritten: the sub-text describes where the mark is used instead of mentioning Explorer restarts, and both dynamic modes are explained inline (`По времени суток` — night 22:00–7:00 blue, morning 7:00–11:00 warm, day green, evening after 16:00 pink; `По состоянию` — blue mark while a download is running).
- Built-in AI help is now version 7 with 20 topics: full Design API v1 surface, a dedicated background/remote-media topic, Module API v1, a new Module API v2 reference, Automation API v1 with the complete method and event list, a new "browser capabilities" topic listing every AI tool and the Full/Confirm/Read modes, refreshed notification/appearance topics and a new Telegram control topic.
- Telegram clarification requests now carry the answer options: up to five options are rendered as a numbered list in the message and as an inline keyboard (`rfb:<feedbackId>:<index>`), button presses are acknowledged and the keyboard is cleared, and a bare digit in a reply selects the matching option.
- Added optional remote control of the AI chat from a private Telegram chat (`telegram.control`, off by default, requires delivery enabled and a numeric private chat ID): `/status`, `/models`, `/model`, `/providers`, `/provider`, `/think`, `/mode`, `/ask`, `/answer`, `/queue`, `/stop`, `/new`, `/help`; plain text is treated as a prompt, or as the answer to an open question.
- Telegram polling is now a single guarded timer (2 s while a question is open, 4 s for commands only), stops after five consecutive failures with an in-chat notice, and resumes on settings save; command delivery opens the AI panel when it is not running and queues the event until `aiReady`.
- Requests that arrive from Telegram never touch the local composer, draft or attachments, and their final answer (or `Остановлено` / `Ошибка: …`) is sent back to the same chat.

### Проверки
- `python3 ui-source/build.py <app>` — Built 51 drop-in resources and preview.html; whitelist OK.
- `node --check` for `ai.js`, `notifications.js`, `design-api.js`, `design-page.js` and the generated `ui/ai.js`.
- `tests/`: `phase6_static`, `phase6_deep_static`, `phase6_release_audit`, `phase7_static`, `phase7_round3..5`, `regression_menu_navigation`, `regression_background_ai`, `regression_close_modules`, `regression_jscript_runtime` — pass. `phase7_round6_performance` updated to guard the new remote-media logic instead of the reverted raster cache.
- Pre-existing baseline failures kept as-is (verified identical on the untouched 8.9.2.6 tree): `phase6_v2_real_static` (`shields.cc` handler string), `phase7_round7_ui` (`honest page preview`, `copy corrections`), `regression_v68` (`shared image applies to settings`).
