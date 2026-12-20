#!/bin/sh
set -eu
self="$(readlink -f -- "$0")"
dir="$(dirname -- "$self")/../lib/rooted-linux-pilot"
exe="$dir/rooted-linux-pilot"
if [ "$#" -eq 0 ] && [ "${0##*/}" = AppRun ]; then
    set -- --browse
fi
if [ "$#" -eq 1 ]; then
    case "$1" in
        --help|-h)
            cat <<'HELP'
ROOTED Linux pilot (experimental, temporary by default)
  rooted-linux-pilot --browse         Browser window; network requests possible
  rooted-linux-pilot --browse -- https://example.org/
      Open one HTTP(S) link in a new temporary window. Not a default-browser change.
  rooted-linux-pilot --browse --local-profile
      Keep settings, history and bookmarks on disk in plain text (opt-in)
      First use without --locale offers language and theme
  rooted-linux-pilot --browse --local-profile --keep-site-data
      Reuse website storage and persistent cookies in ordinary windows only.
      Omit this flag for temporary site data. It does not erase saved data.
  rooted-linux-pilot --browse --local-profile --remember-tabs
      Also save eligible tabs in plain text. Use the same flags to review them.
      Sites load only when you select their tab or choose Open site.
  rooted-linux-pilot --browse --welcome [--local-profile]
      Open the two-step wizard explicitly; no data import
  rooted-linux-pilot --browse --chat-fixture
      Test UI only (Ctrl+Shift+A). Local simulated replies, no AI service.
      Temporary window only. Browsing the web can still use the network.
  rooted-linux-pilot --browse --manual-chat
      OpenAI Responses over HTTPS (api.openai.com). Temporary window only.
      Ctrl+Shift+A; approve each message in the native dialog. Charges may apply.
      Enter credentials only there, never on the command line or in the chat.
  rooted-linux-pilot                  Offline New Tab
  rooted-linux-pilot --tabs           Offline local tabs
  rooted-linux-pilot --setup          Language and theme for this session
  rooted-linux-pilot --version        Print the packaged ROOTED and CEF versions
  rooted-linux-pilot --check-host     Report prerequisites only (Python 3)
  Window options: --locale=en-US|ru-RU  --ozone-platform=x11|wayland
Use a normal desktop account with Chromium sandbox support. Not a release.
HELP
            exit 0 ;;
        --check-host)
            exec python3 -I -B "$dir/desktop_smoke.py" "$exe" --diagnose ;;
    esac
fi
exec "$exe" "$@"
