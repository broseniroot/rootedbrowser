# 8.9.10.16 Windows UI regression follow-up

Historical change record; confirm visibility and interaction on a real desktop.

- Omnibox and popup work addressed a visible native surface that had not yet received a drawable frame. Recheck the order of WasHidden, WasResized and Invalidate on the first opening and after dismissal.
- Confirm the close dialog stays clickable and responds to keyboard cancellation. Keep animation work outside the critical input path.
- Follow the configured popup border and blur scope. Check the shared border modes, clipping, shader and overflow on several surfaces rather than only testing the design preview.
- Verify the omnibox hint, tooltip and selected row, and compare the menu and downloads popups.

Use the [previous rendering follow-ups](../8.9.10.15/OWNER-REQUESTS-2026-10-12.md) and their diagnostic summary when comparing the first visible frame.

[Custom effects plan](../../CUSTOM-EFFECTS-PLAN.md)
