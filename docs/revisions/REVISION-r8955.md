# ROOTED r8955 — Theme initialization and session recovery

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8955.md) for the exact revision, evidence and earlier instructions.

## Change

Chromium paint holding did not cover custom rooted:// navigation in the same way as HTTP pages. Hiding the document until designGet returned could expose the host background before profile artwork and blur were ready. The revision also covered AI chat, session restore, internal page motion and repository cleanup.

## Regression checks

Compare first frames during navigation between Settings and History. Include a background image and blur. Check restore dismissal, chat state and interaction latency. Track incomplete offline runs separately from native Windows verification.
