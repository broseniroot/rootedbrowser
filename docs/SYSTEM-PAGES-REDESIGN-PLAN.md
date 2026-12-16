# Internal page design and regression guide

The redesign covers shared navigation, settings, search, data, modules, MCP, import and appearance controls. Keep the existing commands and storage format intact while replacing presentation components.

## Shared controls

Use a segmented control for a small set of short alternatives. For longer choices, use a shared selection control with keyboard navigation and matching focus treatment. Position an expanded menu using its measured size and available space. Verify it near the bottom and sides of a narrow window. A saved value must not insert a new row that shifts nearby controls.

## Settings and search

The sidebar should open and collapse without flashing or losing the selected section. For Ctrl+K, test changing a value directly from its result. Compare the palette with the source setting after the change, reopening the page and restarting. Ensure Escape restores focus and that arrow keys do not alter an unrelated setting.

## Page-specific acceptance

| Page | Check |
| --- | --- |
| Modules | Keep header actions together and documentation links readable. Exercise an empty list, long names and several cards. |
| MCP | Toggle a server while scrolled down. Retain the current position and focus. |
| Import | Remove redundant labels without obscuring source, selection or progress. |
| Design | Theme cards should remain aligned while changing previews and opacity. |
| AI | Links to ordinary web content should open in a web tab. Preserve chat state. |
| Data | Verify scrolling, filtering, empty states and long rows. |

## Compatibility

Exercise English and Russian strings at different widths and display scales. Keep existing Design API IDs, module mounts and theme selectors stable. Check motion with reduced motion both enabled and disabled. A preview is sufficient for some layout checks. Verify native scale, menus, media and window position on Windows.

See the [8.9.9.8 regression record](BUGS-8.9.9.8.md) for the follow-up cases and the [Design API](../app/docs/ROOTED-DESIGN-API.md) for supported customization.

## Historical record

This English edition condenses the engineering notes. The [original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/SYSTEM-PAGES-REDESIGN-PLAN.md) includes the earlier proposals, implementation details and revision history.
