# 8.9.10.7 visual regression checks

Historical Windows visual cases with follow-up recorded for 8.9.10.9.

- Search inputs: remove the unintended dark inner outline without losing a visible keyboard focus state.
- AI panel: review the Basic, Paper, Aurora, Cosmos, Graphite, Studio, Neon and Journal themes independently. Check compact and expanded layouts, opening and closing, message list scrolling, menu clipping, rounded edges and the composition area. Do not copy one theme's overflow or background rule to another unless both surfaces need it.
- Audio visualization: preserve independent frequency and volume response, including the preference to disable volume weighting.
- History: check the search field, clear control, list scrolling and empty state after the shared style update.

Regenerate the shared UI and compare the style preview with a real Windows window. Preview-only results do not prove that shell geometry or focus is correct.

## Acceptance details

| Area | Check |
| --- | --- |
| Search | Check both Settings and History. Focus with keyboard and mouse; the field must retain one intentional focus cue and remain aligned while clearing the query. |
| Basic and Paper | With a short and long synthetic conversation, switch between collapsed and expanded chat. Check scroll bounds and sizing of the message list, composer and frame. |
| Aurora and Cosmos | Compare panel outlines, gradients and effects during open, close and reverse. Effects must not extend past the intended clipping boundary. |
| Graphite and Studio | Verify readability and containment for cards, menus and long assistant messages in both narrow and wide layouts. |
| Neon and Journal | Compare input controls, scrolling and spacing with the existing theme. Inner content must stay within the visible panel and not jump when it reflows. |
| Visualizer | Disable volume weighting, keep playback active and verify the frequency response and setting persistence. |
| History | Reopen the history page, use search and clear; confirm content and empty-state geometry. |

Use the shared appearance preview for comparison rather than changing native defaults between tests. Recheck the actual Windows shell transitions separately.
