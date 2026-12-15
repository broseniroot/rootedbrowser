# 8.9.10.17 shared UI startup hotfix

The 8.9.10.16 shared preference initialization could try to log through the native bridge before that bridge was initialized. The resulting early exception could prevent the remaining startup code and popup callbacks from running.

Defer the log call until the bridge exists. Verify preferences and popup readiness reach the shared UI; test opening and closing a menu, the omnibox and the download panel. Check both default and edited settings.

Browser fixtures cover the JavaScript startup order. Native first-frame rendering and compositor interaction remain separate checks on a supported Windows desktop.
