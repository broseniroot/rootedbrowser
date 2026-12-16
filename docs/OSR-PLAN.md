# Off-screen rendering and panel motion

For 8.9.10.19, read the [omnibox update](feedback/8.9.10.19/NOTES.md) before applying older popup guidance. Suggestions use a separate native popup. The model and size change while users type or move the selection, so a smooth static toolbar card does not prove that the suggestion path works.

## Rendering path

The 8.9.10.12 baseline used off-screen rendering for session restore. Later work extended the approach to toolbar panels, confirmation, AI transitions and window shutdown. The [HTML references](osr-demos/README.md) define the visual target. Use their easing and layer order when reviewing a native implementation.

1. Capture the latest premultiplied BGRA card at the correct device scale. Keep page layout independent of the transition.
2. Resolve the opener's bounds against the active monitor and the top, bottom, left or right tab layout. Account for the available screen space and the direction in which the panel expands.
3. Render progress from closed to open. Reverse the path on dismissal. Preserve continuity if a second action interrupts the first.
4. Compose the scrim, shadow, card and glow. Use antialiased edge alpha for rounded corners. At full progress the output must match the stationary surface.
5. Keep hit testing and focus aligned with the visible state. Closing a panel must release input and restore focus to the appropriate owner.

## Choosing an effect

System reduced motion takes precedence. An explicit no-motion setting also overrides any theme. Otherwise use the scope's Design API effect before the ordinary preference. AI chat can select a style-specific effect through automatic mode. See [custom effects](CUSTOM-EFFECTS-PLAN.md) for keyframes, shader input and fallbacks.

## Isolating a regression

The historical renderer reads empty marker files in the local Rooted profile at startup. Use a disposable profile, change one setting per run and remove the marker after comparison. Check the current implementation before relying on an older fallback.

| Marker | Comparison |
| --- | --- |
| osr-off | Disable off-screen surfaces together |
| session-osr-off | Windowed session strip |
| osr-popups-off | Windowed menu, downloads, Shields and confirmation |
| osr-omnibox-off | Earlier suggestion host |
| osr-ai-off | AI without snapshot transitions |
| osr-close-off | Disable the CRT closing effect |

## Windows review

Test the first open and repeated opens at 100%, 125% and 150% scaling. Move the window between monitors. Exercise all tab positions, fast dismissal, Escape, outside clicks, resize, maximize and restore. Check corner pixels against light and dark content. Watch for an empty first frame, clipped shadows, stale content, unexpected focus loss and animations playing twice.

For suggestions, compare EnsurePopup, Position and DeliverModel. Verify keyboard selection, pointer movement and result replacement while typing. A pointer move should not re-present the entire popup. Record actual presentation timing using the [frame guide](../tools/perf/FRAMES.md).

## Historical record

This English edition condenses the engineering notes. The [original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/OSR-PLAN.md) includes the earlier proposals, implementation details and revision history.
