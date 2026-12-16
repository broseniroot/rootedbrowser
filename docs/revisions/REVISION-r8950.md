# ROOTED r8950 — Control overlap and scroll tracking

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8950.md) for the exact revision, evidence and earlier instructions.

## Change

The follow-up addressed collisions on Design, synchronization between Settings sections and the selected sidebar item, and short interaction transitions.

## Regression checks

Scroll without clicking the sidebar and verify the active category. Open custom selectors in narrow rows. Sticky positioning still needed a separate fix in r8951.
