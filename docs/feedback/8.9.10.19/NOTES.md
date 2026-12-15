# 8.9.10.19 omnibox suggestions on older Windows environments

## Symptoms and scope
An older Windows environment could show ordinary OSR popups smoothly while the suggestion dropdown failed to appear or update consistently. The two paths are not equivalent: a suggestion list is remeasured and updated as its rows and selection change.

## Changes
The omnibox path coordinates the first popup, measurement, position and model delivery. Keep the native size and selection consistent between EnsurePopup, Position and DeliverModel. The renderer should select the reported row without making every pointer-move event re-present the popup.

## Verify
- On an affected Windows environment, enter a query, wait for the real suggestion frame, select an item with the keyboard and dismiss it.
- Reopen the list, move over multiple rows, resize the window and switch between ordinary and internal pages. Look for an empty first frame, jumping geometry or a selection that no longer matches the rows.
- Verify that downloads and blocking popups still use their own surface behavior and remain smooth. Record OSR diagnostics separately from the visible outcome.

This is a historical Windows case, not evidence that the full interface or Wayland has been tested. See the [OSR plan](../../OSR-PLAN.md) for the native verification boundaries.

## Native suggestion route

For this revision, omnibox suggestions remain on the pre-OSR native route. Download, menu and blocking popups may keep their separate OSR paths. A smooth download transition does not establish that the suggestion frame has appeared. Compare the suggestion fallback and popup checks independently.
