# ROOTED r8942 — Pointer selection and navigation targets

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8942.md) for the exact revision, evidence and earlier instructions.

## Change

The native suggestions child window took focus before a click reached the page. Address-bar blur could call close(true) and send omniboxHide before selection. Enter still worked, so keyboard-only checks missed the defect. Link handling also opened unexpected new tabs.

## Regression checks

Compare mouse selection with Enter. Verify that one action navigates once, that an outside click dismisses the list and that ordinary same-tab links preserve the intended destination.
