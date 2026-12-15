# 8.9.10.13 UI regression checklist

Historical Windows UI observations, not a Linux runtime result.

- Check native omnibox placement when the available screen area changes. The first valid popup frame should appear at the final position, without jumping between provisional positions.
- Verify that design settings do not leak the configured background or blur to unrelated system surfaces. Check New Tab and the workspace separately.
- Reverse the AI panel animation from its current progress when opening and closing are requested in quick succession. Keep the final open and closed states consistent.
- Recheck focus, keyboard navigation and page layout after a popup or panel closes.

See the [OSR plan](../../OSR-PLAN.md) for the architecture and separate runtime checks.
