# ROOTED r8951 — Sticky navigation and horizontal clipping

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8951.md) for the exact revision, evidence and earlier instructions.

## Change

Changing overflow-x from hidden to clip on .page-inner removed an unintended scroll container. This allows sticky navigation to follow the real scrolling ancestor while clipping horizontal spill.

## Regression checks

Scroll through the full Settings page and check the sidebar offset. Test horizontal overflow at narrow widths and verify that filtering leaves the navigation usable.
