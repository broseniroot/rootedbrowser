# r8950 — Settings navigation scrolls away

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/archive/reports/BUGS-r8950-subnav-sticky-2026-09-18.md) for the exact revision, evidence and earlier instructions.

Scroll a long Settings page. The secondary navigation should remain visible while the content moves. The original implementation set position sticky and top 24px on .settings-subnav, but an ancestor captured the scrolling context.

In app/ui-source/common.css, inspect .page-inner and .page-main. Horizontal overflow set to hidden on .page-inner can establish an unintended scroll container. Clip the horizontal overflow without creating a new scroll owner.

Test with enough content to scroll several screens. Compare the navigation rectangle before and after scrolling. Verify that horizontal overflow stays contained, selection tracking works and the compact layout remains usable. See the r8951 revision for the follow-up.
