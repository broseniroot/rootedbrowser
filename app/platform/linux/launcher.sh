#!/bin/sh
set -eu
self="$(readlink -f "$0")"
exec "$(dirname "$self")/../lib/rooted-linux-pilot/rooted-linux-pilot" "$@"
