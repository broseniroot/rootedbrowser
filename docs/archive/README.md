# ROOTED development archive

These English summaries describe historical proposals, implementation rounds and regression reports. For current instructions use the [developer guide](../../PROJECT-GUIDE.md), [project status](../PROJECT-STATUS.md) and [branch guide](../BRANCHES.md).

## Complete source records

The [original documentation snapshot](https://github.com/broseniroot/rootedbrowser/tree/5c24980b8d886d26a956c30c677966fce5d1cf62/docs) contains the full Russian records, including exact measurements, failed checks and superseded designs. The English historical editions are condensed. When reproducing a specific failure, check the source record for the exact revision and environment.

To read the original version offline in a checkout with the full Git history, run this from the repository root.

```sh
git show 5c24980b8d886d26a956c30c677966fce5d1cf62:docs/OSR-PLAN.md
```

Replace the path after the commit ID to read a different file. For example, the original revision notes are in [docs/revisions](https://github.com/broseniroot/rootedbrowser/tree/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions) and the original reports are in [reports](https://github.com/broseniroot/rootedbrowser/tree/5c24980b8d886d26a956c30c677966fce5d1cf62/reports).

## Development history

- [Branch layout on October 13, 2026](BRANCHES-2026-10-13.md)
- [Building historical source archives](BUILD-MANUAL-worker-archives.md)
- [ROOTED engineering snapshot of October 13, 2026](PROJECT-STATUS-2026-10-13.md)
- [Development history from 8.9.6.0 to 8.9.9.8](PROJECT-STATUS-history-8.9.6.0-8.9.9.8.md)
- [Early browser implementation roadmap](TODO-phases-plan.md)

## Requirements and acceptance

- [r8935 address bar acceptance](app-docs/OMNIBOX-ACCEPTANCE-r8935.md)
- [Phase 6 Windows acceptance](app-docs/PHASE6-WINDOWS-ACCEPTANCE.md)
- [Rooted Phase 7](app-docs/PHASE7-IMPLEMENTATION.md)
- [Round 8 — UI fixes (2026-09-11)](app-docs/ROUND8-UI-FIXES-2026-09-11.md)
- [r8936 regression testing](app-docs/TESTING-r8936.md)
- [Module API v2 specification history](app-docs/TZ-MODULE-API-V2.md)
- [Phase 6 requirements](app-docs/TZ-PHASE6-AUTOMATION-MODULES.md)
- [Phase 7 requirements](app-docs/TZ-PHASE7-IMPORT-HOTKEYS-DOWNLOADS.md)
- [Module API v2 integration review of September 10, 2026](app-docs/ZCODE-RFX2-FINAL-REPORT.md)

## Regression reports

- [r8949 — Design controls, scroll tracking and motion](reports/BUGS-r8949-settings-design-2026-09-18.md)
- [r8950 — Settings navigation scrolls away](reports/BUGS-r8950-subnav-sticky-2026-09-18.md)
- [r8951 — Settings search and reset controls](reports/BUGS-r8951-search-danger-2026-09-18.md)
- [r8952 — First paint, composer chips and model selection](reports/BUGS-r8952-flash-chips-2026-09-18.md)
- [r8953 Windows UI regressions](reports/BUGS-r8953-owner-2026-09-18.md)
- [r8954 — Restore-session corners must remain antialiased](reports/BUGS-r8954-session-corners-2026-09-19.md)
- [r8955 — Outstanding integration checks at r8955](reports/TODO-coder-gaps-r8955-2026-09-26.md)

## Revision notes

- [ROOTED r8933 — Passwords, downloads and browser integration](../revisions/REVISION-r8933.md)
- [ROOTED r8934 — Sign-in flow and AI recovery](../revisions/REVISION-r8934.md)
- [ROOTED r8940 — Search completions and restore sheet](../revisions/REVISION-r8940.md)
- [Revision r8941 — round 2 fixes (session sheet, AI tools, completions)](../revisions/REVISION-r8941.md)
- [ROOTED r8942 — Pointer selection and navigation targets](../revisions/REVISION-r8942.md)
- [ROOTED r8944 — Conversation summarization and recovery](../revisions/REVISION-r8944.md)
- [ROOTED r8946 — Suggestion dismissal and settings descriptors](../revisions/REVISION-r8946.md)
- [ROOTED r8948 — MSVC, initial theme and clarification attachments](../revisions/REVISION-r8948.md)
- [ROOTED r8949 — Settings categories and filtering](../revisions/REVISION-r8949.md)
- [ROOTED r8950 — Control overlap and scroll tracking](../revisions/REVISION-r8950.md)
- [ROOTED r8951 — Sticky navigation and horizontal clipping](../revisions/REVISION-r8951.md)
- [ROOTED r8952 — Reset visibility after search](../revisions/REVISION-r8952.md)
- [ROOTED r8953 — Composer controls and first-frame colors](../revisions/REVISION-r8953.md)
- [ROOTED r8954 — Model picker and session sheet](../revisions/REVISION-r8954.md)
- [ROOTED r8955 — Theme initialization and session recovery](../revisions/REVISION-r8955.md)
