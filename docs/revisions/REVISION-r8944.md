# ROOTED r8944 — Conversation summarization and recovery

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/revisions/REVISION-r8944.md) for the exact revision, evidence and earlier instructions.

## Change

A failed summary could terminate an otherwise usable conversation. The revision isolated summary handling in agent-runtime helpers and kept user stop or abort as the explicit interruption path. It also restored behavior from the earlier round.

## Regression checks

Exercise a failed summary, an empty reply, a successful continuation and an explicit stop. Keep the current user turn intact and avoid duplicating messages during recovery.
