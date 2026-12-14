#!/usr/bin/env bash
# Virtual X11 is separate from real GNOME/KDE, Wayland and hardware QA.
set -euo pipefail
if (( $# != 1 )); then
    echo "Usage: bash app/platform/linux/x11_smoke.sh STAGED_USR" >&2
    exit 2
fi
if [[ $EUID == 0 || -n ${WAYLAND_DISPLAY:-} ]]; then
    echo "Use a dedicated, ordinary test account without a Wayland session." >&2
    exit 3
fi
here="$(cd -- "$(dirname -- "$0")" && pwd -P)"
pilot="$(cd -- "$1" && pwd -P)/bin/rooted-linux-pilot"
for tool in timeout xvfb-run xauth xdotool xwd; do
    command -v "$tool" >/dev/null || { echo "Missing $tool" >&2; exit 3; }
done
x11=(xvfb-run --auto-servernum --error-file=/dev/stderr
     --server-args="-screen 0 1280x1024x24 -nolisten tcp")
# A missing sandbox, nonzero code (including unavailable=3), timeout or imprecise
# IPC marker is a failed gate. Never adjust policy or fall back to another browser.
timeout --kill-after=5s 80s "${x11[@]}" python3 -I -B "$here/desktop_smoke.py" \
    "$pilot" --desktop xvfb --backend x11 --dpr 1
for locale in en-US ru-RU; do
    echo "Native X11 keyboard, web and main menus, isolated navigation: $locale"
    timeout --kill-after=5s 125s "${x11[@]}" python3 -B "$here/test_browse_desktop.py" \
        "$pilot" --locale="$locale" --web-menu --main-menu
done
# New, disposable XDG state; a second process must read the first one's
# settings/bookmarks/history without navigating to a stored URL at startup.
echo "Native X11 local profile: save, reopen, reject unknown schema; private window separation"
timeout --kill-after=5s 150s "${x11[@]}" python3 -B "$here/test_browse_desktop.py" \
    "$pilot" --locale=ru-RU --local-profile --private-window
# Exercise live settings in two ordinary windows. Never reuse the previous HOME
# or mix this profile's expected language and search choice with a private run.
echo "Native X11 settings: two-window language, search and bookmark bar"
timeout --kill-after=5s 170s "${x11[@]}" python3 -B "$here/test_browse_desktop.py" \
    "$pilot" --locale=en-US --local-profile --settings
# The color check reads only the pilot window under the dedicated Xvfb,
# not a desktop or a previously opened profile. No image is written to disk.
echo "Native X11 appearance: theme and accent in the test window"
timeout --kill-after=5s 170s "${x11[@]}" python3 -B "$here/test_browse_desktop.py" \
    "$pilot" --locale=en-US --design
# Fresh dedicated XDG state: save, reopen, isolate private color changes,
# then preserve a malformed color file without blocking the primary profile.
echo "Native X11 appearance: explicit local profile and backward-safe colors"
timeout --kill-after=5s 210s "${x11[@]}" python3 -B "$here/test_browse_desktop.py" \
    "$pilot" --locale=en-US --local-profile --design-profile
# Two ordinary test windows, no persistent profile. The content of an already
# open Bookmarks view must change and revert when the other window toggles
# a bookmark. Keep this separate from the local profile and appearance tests.
echo "Native X11 live data: shared bookmark changes across open windows"
# Require evidence from this scenario, not just a successful generic run.
live_result=$(timeout --kill-after=5s 175s "${x11[@]}" python3 -B "$here/test_browse_desktop.py" \
    "$pilot" --locale=en-US --live-data) || {
    status=$?
    printf '%s\n' "$live_result"
    exit "$status"
}
printf '%s\n' "$live_result"
expected='ROOTED_LIVE_DATA_PASS en-US bookmarks/add/remove/two-windows/return'
if [[ $(grep -Fxc -- "$expected" <<<"$live_result") != 1 ]]; then
    echo "Missing or duplicate live-data marker" >&2
    exit 1
fi
