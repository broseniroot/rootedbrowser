# ROOTED r8954 — Model picker and session sheet

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8954.md) for the exact revision, evidence and earlier instructions.

## Change

The picker moved toward a single animation mechanism. Work continued on theme flashing and close controls. The attempted native region for the session sheet was later rejected because it removed edge antialiasing.

## Regression checks

Inspect both animation endpoints and final corners. Follow the r8954 regression report before changing any window-region code. Compare the model picker under normal and reduced motion.
