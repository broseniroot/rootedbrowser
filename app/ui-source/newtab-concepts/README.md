# Five standalone New Tab concepts

Open [the gallery](index.html) in a browser. These sketches use system fonts and CSS illustrations. They run independently of ROOTED, never load a profile and do not persist data. Search goes to DuckDuckGo only when you submit the form. Shortcut links are illustrative.

| Concept | Layout |
| --- | --- |
| [Orbit](01-orbit.html) | Centered search, large type and lime accents on a dark background |
| [Paper](02-paper.html) | Two columns, serif type, warm paper tones and an abstract illustration |
| [Bento](03-bento.html) | Separate cards for search, the clock and shortcuts |
| [Terminal](04-terminal.html) | A keyboard-oriented command line, numbered entries and monospace details |
| [Horizon](05-horizon.html) | A panoramic CSS landscape, large clock and translucent controls |

Press `/` to focus search and Tab to move between controls. Each sketch adapts to narrow windows and respects reduced motion. The examples omit simulated personal tasks and statistics.

From the repository root, run `node app/tests/workspace_edge_browser.mjs` with Edge installed or set `ROOTED_TEST_BROWSER`. The suite checks desktop and mobile layouts, horizontal overflow, JavaScript errors and keyboard focus.
