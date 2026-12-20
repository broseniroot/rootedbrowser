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
# Dedicated temporary sessions. A generic browse pass is not evidence
# that a specific scenario ran. Propagate timeout/error codes.
marked_scenario() {
    local duration=$1 flag=$2 expected=$3 result status marker
    local -a options=("$flag") markers=("$expected")
    if [[ $flag == --ui-prefs-profile ]]; then
        options+=(--local-profile)
        markers+=('ROOTED_PROFILE_PASS en-US save/reopen/no-autoload/reject-unsupported')
    fi
    if [[ $flag == --ui-prefs-profile || $flag == --home ]]; then
        markers+=('ROOTED_BROWSE_PASS en-US typed/redirect/back/forward/reload/tabs/isolated/exit')
    fi
    result=$(timeout --kill-after=5s "$duration" "${x11[@]}" python3 -B "$here/test_browse_desktop.py" \
        "$pilot" --locale=en-US "${options[@]}") || {
        status=$?
        printf '%s\n' "$result"
        return "$status"
    }
    printf '%s\n' "$result"
    for marker in "${markers[@]}"; do
        if [[ $(grep -Fxc -- "$marker" <<<"$result") != 1 ]]; then
            echo "Missing or duplicate $flag marker: $marker" >&2
            return 1
        fi
    done
}
echo "Native X11 persistent website data: ordinary, private and temporary contexts"
marked_scenario 120s --site-data 'ROOTED_SITE_DATA_PASS en-US cookies/localStorage/private/temporary/reopen'
echo "Native X11 Shields: real requests, toolbar, exception, reopen, private context"
marked_scenario 120s --shields 'ROOTED_SHIELDS_PASS en-US ads/allowed/params/exception/reopen/private'
if [[ ${ROOTED_TEST_CHROME_DOCK:-0} == 1 ]]; then
    echo "Native X11 Design: four dock positions, two windows, no page reload, private isolation"
    marked_scenario 185s --design-dock 'ROOTED_DESIGN_DOCK_PASS en-US four-positions/two-windows/no-reload/private'
fi
if [[ ${ROOTED_TEST_DESKTOP_LINK:-0} == 1 ]]; then
    echo "Native X11 desktop link: selected loopback URL opened once with no persistent profile"
    marked_scenario 145s --desktop-link 'ROOTED_DESKTOP_LINK_PASS en-US direct/once/isolation/no-profile'
    echo "Native X11 private link: no cookie or referrer from the ordinary window"
    marked_scenario 145s --private-link 'ROOTED_PRIVATE_LINK_PASS en-US context-menu/no-cookie/no-referrer/ordinary-unchanged'
fi
echo "Native X11 local profile: restore UI scale and last-tab action, isolate private windows"
marked_scenario 245s --ui-prefs-profile 'ROOTED_UI_PREFS_PASS en-US scale/last-tab/reopen/private'
echo "Native X11 live data: shared bookmark changes across open windows"
marked_scenario 175s --live-data 'ROOTED_LIVE_DATA_PASS en-US bookmarks/add/remove/two-windows/return'
echo "Native X11 UI scale: two windows, independent page zoom and private isolation"
marked_scenario 185s --ui-scale 'ROOTED_UI_SCALE_PASS en-US two-windows/zoom/private/return'
echo "Native X11 error card: switch tabs, explicitly retry a failed loopback GET and recover"
marked_scenario 170s --page-error 'ROOTED_PAGE_ERROR_PASS en-US fail/switch/retry/recover'
echo "Native X11 Alt+Home: page, omnibox, explicit Back and isolated private window"
marked_scenario 160s --home 'ROOTED_HOME_PASS en-US page/omnibox/same-slot/back/private'
echo "Native X11 last tab: ask, close, keep and private-window separation"
marked_scenario 200s --last-tab-close 'ROOTED_LAST_TAB_CLOSE_PASS en-US confirm/close/keep/private'
echo "Native X11 close: keyboard, cancel, repeat, accept"
marked_scenario 200s --confirm-close 'ROOTED_CONFIRM_CLOSE_PASS en-US cancel/repeat/window/accept'
if [[ ${GITHUB_ACTIONS:-} == true && ${GITHUB_EVENT_NAME:-} == workflow_dispatch ]]; then
    for tool in openbox xprop; do
        command -v "$tool" >/dev/null || { echo "Missing manual WM dependency: $tool" >&2; exit 3; }
    done
    echo "Manual X11 close: fresh Xvfb, isolated Openbox and Alt+F4"
    ROOTED_CI_WM=xvfb-openbox marked_scenario 200s --confirm-wm-close \
        'ROOTED_CONFIRM_WM_CLOSE_PASS en-US cancel/repeat/window/accept'
else
    echo "Alt+F4 window-manager coverage not tested: requires a manual CI run."
fi
