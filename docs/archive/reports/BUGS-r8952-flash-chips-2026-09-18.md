# r8952 — First paint, composer chips and model selection

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/archive/reports/BUGS-r8952-flash-chips-2026-09-18.md) for the exact revision, evidence and earlier instructions.

Start with a saved theme and compare the first visible frame with the final page. Repeat on internal navigation. Earlier changes did not eliminate every flash of the default surface.

The earlier selector targeted a descendant that does not exist in the composer. Inspect the actual .composer-settings controls in ai.html, especially #modelChip, #modelLabel and .chip-chevron. Keep the arrow adjacent to short labels while allowing long names to truncate.

Open and dismiss the model picker repeatedly. Verify that the transition starts once, does not flicker and returns focus. Compare pointer and keyboard interaction and reduced motion.
