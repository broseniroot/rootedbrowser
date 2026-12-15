# 8.9.10.14 Windows UI regressions

Follow-up cases for 8.9.10.15. See the [rendering diagnostic summary](osr-release-summary.md).

1. Omnibox: a populated model and measurement are not enough to prove the popup is visible. Verify first show, native frame dimensions and normal dismissal.
2. AI panel corners: reproduce the opening and closing transition and confirm that contents stay clipped to the intended rounded shape.
3. Taskbar icon: verify the current Windows icon after a settings change and after restarting.
4. Menus: verify the correct rounded outline and no square background during opening or closing.
5. Window-close confirmation: click both action buttons and use keyboard cancellation; neither action should lose focus or leave an invisible modal.
6. Session restore strip: verify its configured surface, opacity, and stacking above an active design page. Keep the session surface separate from popup surface defaults.

These were regression cases; implement and validate them separately on the intended Windows build.
