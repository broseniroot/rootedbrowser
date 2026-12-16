# Internal page regressions after 8.9.9.8

This checklist tracks the redesign baseline and the 8.9.9.9 follow-up. It describes historical fixes and checks to repeat when changing shared controls.

| Area | Behavior to reproduce and verify |
| --- | --- |
| Selection controls | Compare segmented controls and dropdowns across settings and search. Confirm keyboard selection and label alignment. |
| Ctrl+K | Edit the selected result without leaving the palette. Reopen the source setting and confirm the saved value. |
| Confirmation feedback | Saving must not add a green strip or move adjacent rows. |
| Sidebar | Expand and collapse Settings repeatedly. Watch for flicker or an unexpected jump. |
| Modules | Review header buttons, documentation links and aligned module cards. |
| MCP | Change a server switch without scrolling back to the top. |
| Import | Inspect initial setup for repeated badges and redundant descriptions. |
| Design | Compare theme tiles before and after changes. Verify surface opacity over the background. |
| AI | Open a link from chat and confirm it reaches a normal web tab. |
| Follow-up | Check task state persistence and the sidebar brand mark after a clean launch. |

The initial follow-up landed through PR 16. Browser-side checks alone do not verify native scaling, media loading, popup placement or window offsets. Repeat those checks in the Windows build. See the [design review](SYSTEM-PAGES-REDESIGN-PLAN.md).

## Historical record

This English edition condenses the engineering notes. The [original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/BUGS-8.9.9.8.md) includes the earlier proposals, implementation details and revision history.
