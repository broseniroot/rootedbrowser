# r8935 address bar acceptance

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/archive/app-docs/OMNIBOX-ACCEPTANCE-r8935.md) for the exact revision, evidence and earlier instructions.

The first row reflects the current input. Local suggestions draw on history, bookmarks and open tabs. Optional DuckDuckGo, Google and Bing completions use a 170 ms delay. Check that the network request excludes local history, bookmarks and saved cookies.

## Interaction checks

Test arrow navigation, Enter, Escape, Alt+Enter, pointer selection and the middle button. During IME composition, avoid premature navigation. An AI request must follow explicit selection. Confirm that the selected row and action stay consistent after an asynchronous result arrives.

## Native checks

The proposal used a separate CEF child window above content. Test focus transfer and dismissal at several scales and toolbar positions. Verify colors, font size and corners with a custom theme. Follow the [later omnibox notes](../../feedback/8.9.10.19/NOTES.md) for current behavior.
