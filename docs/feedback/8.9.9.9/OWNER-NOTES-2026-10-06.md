# 8.9.9.9 UI and tab-action regression checks

Historical review of the Windows build.

1. Internal pages: check transparent surfaces and the selected theme on New Tab and common system pages.
2. AI chat: verify streamed text can be recognized in the Basic style, without changing formatting or completion behavior in other styles.
3. Design backgrounds: verify that changing between custom and Chromium-style backgrounds selects the correct mode, option list and preview.
4. Tab actions: confirm an explicitly requested tab close reaches an implemented tab action, addresses the correct tab, and respects the normal permission and confirmation boundary. UI success must follow the actual operation, not a status message alone.
5. Restore strip: compare the session panel's opacity and corner style with the current design settings.

Keep test inputs synthetic. Use the [project status](../../PROJECT-STATUS.md) for current conclusions rather than treating these historical cases as open by default.
