# ROOTED r8953 — Composer controls and first-frame colors

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8953.md) for the exact revision, evidence and earlier instructions.

## Change

This revision adjusted native window background painting, composer chips, model picker animation and history filtering. The actual composer buttons require their own selectors.

## Regression checks

Compare first paint against the profile theme. Check chip spacing at multiple lengths and confirm the model picker opens without a second transition. Repeat history searches after clearing the filter.
