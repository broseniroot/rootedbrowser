# 8.9.10.15 rendering follow-ups

Historical Windows reproduction notes for 8.9.10.16 and later. The [diagnostic summary](osr-release-summary.md) records observations separately from conclusions. Keep UI fixes at the shared component or native surface boundary when the regression affects several pages.

## Omnibox first frame
The reproduction recorded populated rows, page readiness, first measurement and the visibility path, followed by a frame-wait event. A successful visibility call did not show that a drawable frame was ready. Verify the order of native resize, visibility and OSR paint, and ensure the first visible row can actually be selected. Recheck dismissal and immediately opening a new popup.

## Popup transitions
Recheck menus, downloads and blocking notifications. On opening and closing, the rounded surface should remain clipped, with no rectangular flash, black fill or stale backdrop. Design settings for borders, blur and animation should apply to the intended component only.

## Settings and session surfaces
Check the session restore strip against the selected theme and while it overlaps the design page. Follow up on focus, tooltip presentation and popup styling in the shared design controls. Track custom animation effects in the [effects plan](../../CUSTOM-EFFECTS-PLAN.md), independently of the regression fix.

[Previous build regression checklist](../8.9.10.14/OWNER-NOTES-2026-10-12.md)
