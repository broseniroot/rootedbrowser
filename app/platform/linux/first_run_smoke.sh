#!/usr/bin/env bash
# Separate manual gate. Never run this test against an existing display or HOME.
set -euo pipefail
if (( $# != 1 )); then
    echo "Usage: bash app/platform/linux/first_run_smoke.sh STAGED_USR" >&2
    exit 2
fi
if [[ $EUID == 0 || -n ${DISPLAY:-} || -n ${WAYLAND_DISPLAY:-} ]]; then
    echo "Use an ordinary dedicated test account with no display session." >&2
    exit 3
fi
here="$(cd -- "$(dirname -- "$0")" && pwd -P)"
prefix="$(cd -- "$1" && pwd -P)"
pilot="$prefix/bin/rooted-linux-pilot"
if [[ ! -x $pilot || ! -r $prefix/lib/rooted-linux-pilot/ui/first-run.html ]]; then
    echo "Expected a staged ROOTED installation with the browser wizard." >&2
    exit 2
fi
for tool in timeout xvfb-run xauth xdotool xwd python3; do
    command -v "$tool" >/dev/null || { echo "Missing $tool" >&2; exit 3; }
done
# The driver owns a fresh HOME/XDG state for all restart checks. --locale
# selects the test language, not an explicit override on the first launch.
result=$(timeout --kill-after=5s 250s xvfb-run --auto-servernum --error-file=/dev/stderr \
    --server-args="-screen 0 1280x1024x24 -nolisten tcp" \
    python3 -I -B "$here/test_browse_desktop.py" "$pilot" --locale=en-US --local-profile --first-run) || {
    code=$?
    printf '%s\n' "$result"
    exit "$code"
}
printf '%s\n' "$result"
for marker in 'ROOTED_FIRST_RUN_PASS en-US cancel/finish/reopen/explicit/private' \
              'ROOTED_PROFILE_PASS en-US save/reopen/no-autoload/reject-unsupported' \
              'ROOTED_BROWSE_PASS en-US typed/redirect/back/forward/reload/tabs/isolated/exit'; do
    if [[ $(grep -Fxc -- "$marker" <<<"$result") != 1 ]]; then
        echo "Missing or duplicate first-run result: $marker" >&2
        exit 1
    fi
done
