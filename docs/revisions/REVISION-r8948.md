# ROOTED r8948 — MSVC, initial theme and clarification attachments

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8948.md) for the exact revision, evidence and earlier instructions.

## Change

This revision addressed Windows compiler blockers, the first visible theme frame, missing images in AI clarification turns and closing omnibox suggestions. Later testing identified a different DOM target for composer chips.

## Regression checks

Build with MSVC, inspect cold and warm starts and confirm that the next request includes the selected image only once. Check cancellation, retry and the composer at narrow widths.
