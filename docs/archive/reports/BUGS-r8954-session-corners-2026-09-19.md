# r8954 — Restore-session corners must remain antialiased

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/archive/reports/BUGS-r8954-session-corners-2026-09-19.md) for the exact revision, evidence and earlier instructions.

The window-region approach tried in r8940 and r8954 produced a hard pixel staircase at the corners of the restore sheet. Inspect both the moving sheet and the stationary frame against contrasting backgrounds.

Do not apply SetWindowRgn to the session browser, including during startup, after animation, through wrappers or as a compatibility fallback. Do not restore RootedClipPopupWindow, RootedSyncSessionRegion or a session_region_applied_ flag on this path. Parent window styles and ancestor clipping can produce the same artifact.

A regression test must detect region application in the session path and inspect helper calls as well as direct references. Check rounded corners at more than one scale. Treat a visually clean intermediate frame as insufficient evidence for the resting state.
