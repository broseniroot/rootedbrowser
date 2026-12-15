# 8.9.10.14 rendering diagnostics

Historical Windows OSR evidence. This build's diagnostic capture did not contain the newer omnibox readiness, first-measurement or frame-wait markers. It cannot establish whether a visible omnibox frame reached the screen.

Use it only as a regression reference for popup and close handling. On a subsequent Windows build, verify the first visible frame, one stable popup position, keyboard input, and clean dismissal. This record does not verify a Linux desktop or a production rollout.

[Related regression checklist](OWNER-NOTES-2026-10-12.md)

The diagnostic covered opening, closing and reversal of animated surfaces. Use those transitions as separate regression cases; their presence in a diagnostic does not establish proper clipping or a smooth result.
