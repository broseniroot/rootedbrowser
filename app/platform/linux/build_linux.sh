#!/usr/bin/env bash
# Fresh isolated Linux build. No system install, CI secrets or desktop changes.
set -euo pipefail
if (( $# != 1 )); then
    echo "Usage: bash app/platform/linux/build_linux.sh NEW_OUTPUT_DIR" >&2
    exit 2
fi
if [[ $(uname -s) != Linux || $(uname -m) != x86_64 || $EUID == 0 ]]; then
    echo "Run this pilot as an ordinary user on Linux x86_64." >&2
    exit 2
fi
here="$(cd -- "$(dirname -- "$0")" && pwd -P)"
for tool in python3 cmake ctest ninja tar bzip2 zstd sha256sum desktop-file-validate; do
    command -v "$tool" >/dev/null || { echo "Missing $tool" >&2; exit 2; }
done
python3 -c 'import sys; sys.exit("Python 3.9+ required" if sys.version_info < (3,9) else 0)'
# Refuse an existing tree instead of mixing versions or replacing user files.
mkdir -- "$1"
work="$(cd -- "$1" && pwd -P)"
url='https://cef-builds.spotifycdn.com/cef_binary_144.0.34%2Bg8fc21c8%2Bchromium-144.0.7559.261_linux64_minimal.tar.bz2'
expected='466ef7b7138ac564e6cf63d2d845b1c34e83fe050decca62e25fb8bdf3b3d451'
archive="${CEF_ARCHIVE:-$work/cef.tar.bz2}"
if [[ -z ${CEF_ARCHIVE:-} ]]; then
    curl --fail --silent --show-error --location --proto '=https' --proto-redir '=https' \
        --retry 2 --connect-timeout 15 --max-time 600 --output "$archive" "$url"
fi
if [[ $(stat -Lc %s -- "$archive") != 411936567 ]] ||
   [[ $(sha256sum < "$archive") != "$expected  -" ]]; then
    echo "Unexpected CEF Linux x86_64 minimal SDK. Nothing extracted." >&2
    exit 1
fi
mkdir "$work/cef"
tar -xjf "$archive" -C "$work/cef" --strip-components=1
cmake -S "$here/../.." -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DROOTED_LINUX_PILOT=ON -DCEF_ROOT="$work/cef"
cmake --build "$work/build" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
ctest --test-dir "$work/build" --no-tests=error --output-on-failure
prefix="$work/stage/usr"
cmake --install "$work/build" --prefix "$prefix"
"$prefix/bin/rooted-linux-pilot" --version
python3 -B "$here/user_bundle.py" "$prefix" --out "$work/dist"
(
    cd "$work/dist"
    sha256sum -- *.tar.zst > SHA256SUMS
    sha256sum --check --strict SHA256SUMS
)
echo "Unsigned Linux package: $work/dist"
echo "No graphical session tested by this command. For X11: bash $here/x11_smoke.sh $prefix"
