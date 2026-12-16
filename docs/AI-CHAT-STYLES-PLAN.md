# AI chat appearance and behavior

Chat styles share the same messages, tools, attachments and session state. Changing appearance should preserve a draft, selection, scroll position and any running task. Review the base layout first and use it as the behavioral comparison for each variant.

| ID | Appearance | Key check |
| --- | --- | --- |
| base | Default browser styling | Preserve the standard interaction model. |
| glass | Aurora, pastel translucent panels | Check text contrast over bright backgrounds. |
| cosmos | Dark photographic background | Keep code and tool output readable. |
| paper | Light editorial surface | Verify long prose and quotations. |
| graphite | Dark counterpart to Paper | Check secondary text and borders. |
| studio | Dashboard layout | Keep navigation and chat controls reachable in narrow windows. |
| neon | Dark canvas with vivid pink and purple accents | Verify focus indicators and message contrast. |
| editorial | Quiet matte layout with serif details | Check wrapping and vertical rhythm. |

## Shared controls

Keep model selection, history, attachments, task controls and the composer reachable by keyboard. Exercise empty chat, long replies, tables, code, tool calls, errors, interrupted generation and restored sessions. Large content should scroll within its intended container. Switching styles must not dismiss a pending confirmation or submit a draft.

## Implementation

Review the shared AI page and ai-views resources in [UI sources](../app/ui-source/), then the individual ai-style stylesheets. Keep palette overrides compatible with the [Design API](../app/docs/ROOTED-DESIGN-API.md). Native panel geometry is defined in ai_panel_geometry.h. Inspect the visible card and the input bounds together.

## Motion and regression review

Compare automatic and explicit effects with the [AI motion reference](osr-demos/rooted-ai-chat-motion-demo.html). Exercise opening, closing and reversing an animation. With reduced motion enabled, verify immediate focus and a stable final position. Check overlay corners and panel boundaries at 100%, 125% and 150% scaling.

Run the AI styles offline tests and the localized browser checks in app/tests. Preserve separate evidence for native window geometry and browser-preview behavior.

## Historical record

This English edition condenses the engineering notes. The [original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/AI-CHAT-STYLES-PLAN.md) includes the earlier proposals, implementation details and revision history.
