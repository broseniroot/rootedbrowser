# 8.9.10.15 rendering diagnostics

Historical Windows OSR evidence. The captured sequence includes suggestion rows, page readiness, first measurement and a visibility event, followed by a wait for a drawable frame. Those events do not prove that the menu actually appeared or could accept input.

On a subsequent build, confirm the first presented frame, stable position and keyboard selection. Check the first opening separately from reopen, resize and dismissal. Treat the result as unresolved until a real window shows the menu.

[Related rendering follow-ups](OWNER-REQUESTS-2026-10-12.md)

Popup diagnostics and omnibox diagnostics are separate. A view in a ready state is not a substitute for checking its first painted frame and subsequent keyboard focus.
