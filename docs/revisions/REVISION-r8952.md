# ROOTED r8952 — Reset visibility after search

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8952.md) for the exact revision, evidence and earlier instructions.

## Change

The filter now includes the reset section. The former Danger zone label changed to Reset. Clearing search should restore the rows visibly and keep the clear-button transition consistent.

## Regression checks

Test a search with no matching reset controls, clear it and navigate directly to Reset. Compare keyboard and pointer clearing without activating a destructive action.
