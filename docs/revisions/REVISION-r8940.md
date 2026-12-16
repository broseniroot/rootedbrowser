# ROOTED r8940 — Search completions and restore sheet

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8940.md) for the exact revision, evidence and earlier instructions.

## Change

The suggestion panel height changed from scale(540) to scale(392). This round also addressed session sheet edges, Passwords navigation from Design, ordinary links routed as popups and recovery of malformed model output.

## Regression checks

Test suggestion placement and activation in the native window. Check restore corners before and after motion. Subsequent r8954 feedback supersedes the early clipping approach.

## Original examples

```text
cmake -S app -B build -DCEF_ROOT="C:/path/to/cef_binary_144_windows64_minimal"
cmake --build build --config Release
```
