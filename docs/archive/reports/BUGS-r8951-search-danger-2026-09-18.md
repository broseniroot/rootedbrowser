# r8951 — Settings search and reset controls

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/archive/reports/BUGS-r8951-search-danger-2026-09-18.md) for the exact revision, evidence and earlier instructions.

Filter the Settings page, clear the search, then return to the reset category. The earlier filter could leave the entire section hidden. Check both matching and nonmatching queries, repeated clearing and navigation to another category.

Use Reset consistently in the heading, navigation label and search index. Verify that a search never triggers a reset operation. Clicking the clear button should restore all matching rows and return focus without an abrupt layout jump. Ensure the transition also works when reduced motion disables animation.

## Original examples

```js
const rows = () => [...document.querySelectorAll(
  ".settings-content .setting-row, .settings-content .p6-settings-link,
   #notificationSettings .notify-toggle-row, #notificationSettings .notification-field,
   #settingsModuleSections .settings-module-card")];
```
