# ROOTED r8933 — Passwords, downloads and browser integration

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8933.md) for the exact revision, evidence and earlier instructions.

## Change

This revision covered password management, download tracking, tab appearance, AI and import packaging. Direct import of Chromium App-Bound v20 data remained unresolved.

## Regression checks

Use disposable profiles to check saved-login suggestions, tab closure during downloads and import feedback. Distinguish files present in a package from features verified in the Windows build.

## Original examples

```text
python tests/run_revision_checks.py --group offline
python tests/run_revision_checks.py --group syntax
python tests/run_revision_checks.py --group browser
```
