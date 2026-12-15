# 8.9.10.18 popup and design follow-up

Historical Windows UI change record.

- Recheck repeated pointer motion over an unchanged omnibox row. Avoid redundant hover, measuring and native positioning when the selection has not changed.
- Verify popup geometry and the animation boundary between the native surface and content. Check whether configured popup borders and blur scale apply only to the intended menu, downloads or blocking popup.
- Keep the Design form labels understandable without knowledge of the underlying API. Verify custom-effect previews and the session restore surface independently.

Acceptance: open and close each popup at least twice, exercise keyboard selection, and compare the default and custom themes in a real window. A UI fixture does not establish native animation or menu visibility.
