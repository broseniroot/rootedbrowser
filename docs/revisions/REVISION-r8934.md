# ROOTED r8934 — Sign-in flow and AI recovery

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8934.md) for the exact revision, evidence and earlier instructions.

## Change

Suggestions were extended to login fields and the first step of multi-page sign-in. The composer grouped model and access controls. Recovery retries use the current provider and model. The Telegram file tool relies on an explicit file choice in the Windows dialog.

## Regression checks

Exercise open Shadow DOM and a two-step login. Change the model before retrying an AI request. Check cancellation of the native file chooser. Direct App-Bound v20 import remained unavailable.

## Original examples

```text
python ui-source/build.py .
python tests/run_revision_checks.py --group offline
python tests/run_revision_checks.py --group syntax
python tests/run_revision_checks.py --group browser
```

```text
cmake -S app -B build -DCEF_ROOT="C:/path/to/cef_binary_144_windows64_minimal"
cmake --build build --config Release
```
