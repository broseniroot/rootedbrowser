# Motion references for off-screen rendering

Open these standalone HTML files directly in Chromium. They need no external fonts, scripts or images. Compare timing at normal speed and inspect individual transitions at half or quarter speed. The icons, copy, backgrounds and window dimensions are placeholders. Match the motion, curves and layer order in the native renderer.

| Reference | What to compare |
| --- | --- |
| [Toolbar popups](rooted-popups-motion-demo.html) | Menu, downloads, Shields, close confirmation and CRT shutdown |
| [AI chat](rooted-ai-chat-motion-demo.html) | Opening and closing across chat styles. Use the cycle control to compare modes. |
| [Address bar](rooted-omnibox-motion-demo.html) | The 8.9.10.10 baseline, first iteration and target OSR transition |
| [Restore session](rooted-session-motion-demo.html) | The 8.9.10.10 baseline and the OSR strip from 8.9.10.12 |

## Porting a transition to C++

1. Evaluate `rooted::osr::Render(card, scene, u, …)` with progress 0 for closed and 1 for open. Reverse the path for closing using its own duration. Compare the final frame pixel by pixel with the static card.
2. Copy the exact cubic Bézier control points from the demo. Check the [rendering plan](../OSR-PLAN.md) for timings.
3. Render the last premultiplied BGRA frame with a row or affine transform. When `panelMotion.owner = "native"`, the page must not animate the DOM independently.
4. Anchor popups to the opening button. The demo reads its bounding rectangle. Rotate or mirror the effect for the toolbar edge in use.
5. Composite the scrim, shadow, card and glow in that order. Bring the scrim and shadow to their final opacity at rest.
6. Apply an antialiased alpha mask to rounded edges. A window region produces hard edges.

## Mode names

- Popups support `genie` (default, formerly `macos`), `fold`, `field`, `fade`, `slide` and `none`. Confirmation defaults to `lift` with a 0.38 scrim.
- AI chat supports `curtain`, `genie`, `slide`, `spring`, `jelly`, `depth`, `drift`, `fade` and `none`. The `auto` setting follows the chat style. Legacy names `softScale` and `elastic` map to `depth` and `jelly`.
- CRT shutdown uses the `crtoff` keyframes in the popup demo, 680 ms and the curve `(.65,0,.35,1)`.
