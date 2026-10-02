> **АРХИВ — было, но не актуально.** Причина: заметка о реализации фазы 7 (импорт, хоткеи, загрузки). Реализовано и с тех пор переделано.
> Актуальное: [`PROJECT-GUIDE.md`](../../../PROJECT-GUIDE.md) и [`docs/PROJECT-STATUS.md`](../../PROJECT-STATUS.md). Прежний путь: `app/docs/PHASE7-IMPLEMENTATION.md`.

# Rooted Phase 7

Implemented on top of the AI-notice hotfix integration archive.

## Included
- `rooted://import`: Chrome, Edge, Brave, Vivaldi, Opera and Firefox profile scan; bookmarks, history, cookies and password import; HTML bookmark fallback; safe SQLite snapshot reads; result counts and security warnings.
- `rooted://hotkeys`: table-driven defaults, capture/rebind, conflict protection, persistence, row reset/reset-all, all requested browser actions.
- Downloads v2: pre-download collision policy, system save dialog option, persistent terminal states, live bytes/progress/speed/ETA/active count, pause/resume/cancel/open/copy/remove/clear/folder actions.
- Automation and Module APIs for hotkeys/downloads. Module permissions: `hotkeys.write`, `downloads`.
- Dynamic in-product logo modes (`static`, `timeOfDay`, `state`) with reduced-motion handling; branded native `.ico` remains attached to every Rooted window.
- Win32/DWM/ANGLE resize redraw fallback using `RedrawWindow` + `DwmFlush` after live resize.
- New Tab adaptive tiers at 620/540/480 px, auto-fit quick access, no horizontal overflow.

## Security/acceptance notes
- Modern Chrome App-Bound (`v20`) secrets are intentionally not bypassed. Chromium `v10/v11` records that cannot be safely decrypted in this build are counted and skipped with a visible warning.
- Firefox passwords require NSS and remain explicitly unsupported; Firefox bookmarks/history/cookies are supported.
- Native Windows/CEF acceptance must be run with the project's documented MSVC x64 toolchain. Linux static/UI regressions pass, but this environment cannot execute the Windows CEF binary.

## 2026-09-11 performance/import hotfix
- Fixed literal icon-template text on Settings Phase 7 cards.
- Removed synchronous DwmFlush/RDW_UPDATENOW from WM_SIZE; redraw is now non-blocking.
- History/bookmarks render in 200-row chunks with content-visibility/layout containment; responsive cards cannot leave the viewport.
- Chromium v10/v11 cookie/password decryption now uses Local State DPAPI master key + AES-GCM; v20 remains blocked by App-Bound protection.
- settings-counter now skips internal/file tabs instead of crashing.
- Hotkeys can be disabled/deleted and restored/added; added Ctrl +/-/0 zoom and Ctrl+P.
- Taskbar icon is recolored live through WM_SETICON; SHChangeNotify refreshes icon cache without restarting/killing Explorer.

## Round 3 UI/live-background hotfix
- Reworked import into Rooted's card/panel visual language with local-only trust cues and profile/type cards.
- Broadcast download progress to full rooted://downloads tabs, replaced stale live maps on refresh, and deduplicated by normalized file path/name and newest id.
- Rebuilt the downloads popup with compact progress/status/actions and no completed+active duplicate for one file.
- Added exact Design API background scopes for settings, design, import, hotkeys, automation, modules, history, bookmarks, downloads, shields, providers, main menu, downloads/shields popups, close confirmation, and session restore.
- Added per-surface inherit/color/image/gradient controls, local image upload, color picker, and reset.


## Round 4 acceptance fixes
- Moved storage.h before the native taskbar icon helper so RootedStorage declarations are available at compile time.
- Added live taskbar/window icon foreground and background settings plus theme/accent, custom, time-of-day, and state modes.
- Added arbitrary additional hotkey bindings per action and corrected Ctrl++, Ctrl+=, Ctrl+-, numeric keypad zoom bindings.
- Snapshot Chromium SQLite main/WAL/SHM files together so open Brave profiles remain visible to the importer.
- Moved import type selection before browser/profile selection and added Import/Hotkeys to the Design sidebar.
- Enforced non-wrapping horizontally scrollable tab and bookmark bars with ellipsis.


## Round 4.1 hotkey dispatch fix
- Rooted now consumes Chromium's built-in accelerator after a default binding is moved or disabled, preventing the old Ctrl+N/Ctrl+T/etc. action from firing underneath the custom manager.


## Round 5 visual/runtime acceptance
- Made the complete Background editor full-width and constrained every control at narrow widths.
- Added hard paint containment, zero-width flex shrink, and ellipsis for tab/bookmark labels; scrollbars are hidden until hover.
- Fixed initial tab orientation detection and subscribed tab reflow to Design attribute and window resize changes.
- Added CEF compositor invalidation and move/resize notification on every native WM_SIZE.
- Taskbar theme updates now set window icons, class icons, and a Windows taskbar overlay; colors come from the active Design document tokens/background, not only the named accent.
- Simplified logo modes and connected state mode to actual active downloads.


## Round 7 UI truthfulness and customization
- Removed the taskbar corner overlay; dynamic colors now target the actual window/class icon only. Added a true rounded icon mask and minute refresh for time-of-day mode (evening begins at 16:00).
- Added per-page gradient start/end/angle controls, background opacity, contextual controls, and an exact per-page preview.
- Settings now labels and locks base theme/accent controls while custom Design tokens are active, showing the real custom accent swatch.
- Rounded close/session surfaces and corrected navigation, hotkey, import copy, and import direction.
