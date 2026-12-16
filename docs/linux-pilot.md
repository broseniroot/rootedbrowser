# ROOTED Linux x86_64 pilot

This guide covers the isolated CEF pilot on `main`. It does not establish Windows feature parity. Build in a clean workspace as a regular user. Keep the same shell for the examples below.

## Build and install locally

Use the pinned Linux CEF SDK. Verify the archive before extraction. The temporary install prefix keeps the pilot separate from your system browser.

```sh
set -eu
work=$(mktemp -d)
sdk="$work/cef"
mkdir "$sdk"
archive="$work/cef.tar.bz2"
curl -fL 'https://cef-builds.spotifycdn.com/cef_binary_144.0.34%2Bg8fc21c8%2Bchromium-144.0.7559.261_linux64_minimal.tar.bz2' -o "$archive"
test "$(wc -c < "$archive")" = 411936567
echo "db04c1ebb1f6dc5bb66ee38b7440c36596056937  $archive" | sha1sum -c -
echo "466ef7b7138ac564e6cf63d2d845b1c34e83fe050decca62e25fb8bdf3b3d451  $archive" | sha256sum -c -
tar -xjf "$archive" -C "$sdk" --strip-components=1

cmake -S app -B "$work/build" -G Ninja -DROOTED_LINUX_PILOT=ON -DCMAKE_BUILD_TYPE=Release -DCEF_ROOT="$sdk"
cmake --build "$work/build" --parallel 4
ctest --test-dir "$work/build" --output-on-failure
prefix="$work/stage/usr"
cmake --install "$work/build" --prefix "$prefix"
pilot="$prefix/bin/rooted-linux-pilot"
"$pilot" --version
python3 -B app/platform/linux/package.py "$prefix"
```

## Language

English is the default. Pass `--locale=ru-RU` for Russian. Check both locales with the browser harness.

```sh
node app/platform/linux/locale_browser.mjs "$prefix/lib/rooted-linux-pilot/rooted-linux-pilot"
```

## Session setup

Use `--setup` to choose the language and theme before opening New Tab. The choices expire on exit. This flow does not import a browser profile.

```sh
"$prefix/bin/rooted-linux-pilot" --setup
# Choose a different initial language
"$prefix/bin/rooted-linux-pilot" --setup --locale=ru-RU
```

Inspect the generated pages and run the setup checks independently of the desktop window.

```sh
"$prefix/bin/rooted-linux-pilot" --print-setup --locale=en-US > "$work/setup-en.html"
"$prefix/bin/rooted-linux-pilot" --print-setup --locale=ru-RU > "$work/setup-ru.html"
ctest --test-dir "$work/build" -R linux_setup -V
```

## Local tabs

Start with two offline tabs. Add up to twelve, close them individually or cycle through ready tabs with Ctrl+Tab and Ctrl+Shift+Tab. Closing the last tab creates a replacement. External navigation is unavailable.

```sh
"$prefix/bin/rooted-linux-pilot" --tabs
"$prefix/bin/rooted-linux-pilot" --tabs --locale=ru-RU
```

Run the model and page checks. These tests alone cannot verify native CEF window behavior.

```sh
ctest --test-dir "$work/build" -R '^linux_(test_)?tab_' --output-on-failure
p="$work/build/platform/linux"
node app/platform/linux/local_tabs_browser.mjs "$p/test_tabs" "$p/ui"
LD_LIBRARY_PATH="$sdk/Release" node app/platform/linux/local_page_browser.mjs \
  "$p/test_tab_content" "$p/ui"
LD_LIBRARY_PATH="$sdk/Release" node app/platform/linux/tab_model/test_tab_protocol.mjs \
  "$p/test_tab_protocol" "$p/test_tabs" "$p/ui" "$p/ui"
```

## Desktop verification

Run in a real desktop session with the standard Chromium sandbox enabled. Match the backend and display scale to your environment. Record the desktop, session type, locale and observed scale with the result. A missing display or sandbox failure leaves the check unresolved.

```sh
native="$prefix/lib/rooted-linux-pilot/rooted-linux-pilot"
python3 -B app/platform/linux/desktop_smoke.py "$native" \
  --desktop gnome --backend wayland --dpr 1.5 > "$work/gnome-wayland-150.json"
cat "$work/gnome-wayland-150.json"
```

For a direct launch, set `pilot="$prefix/bin/rooted-linux-pilot"`. Inspect keyboard focus, scaling, rendering and clean shutdown in both languages. Repeat on X11 and Wayland before claiming support for both.

```sh
timeout 30 "$pilot" --ozone-platform=wayland --locale=ru-RU --smoke-test --expect-dpr=1.5
# Inspect manually without automatic exit
"$pilot" --ozone-platform=wayland --locale=ru-RU
```

## Packaging

Build each package from the same verified install tree. Compare the payloads before testing installation on the target distributions.

```sh
out="$work/packages"
python3 -B app/platform/linux/package.py "$prefix" --out "$out" \
  --formats deb rpm arch appdir flatpak
python3 -B app/platform/linux/verify_packages.py "$prefix" "$out"
```

Portable formats require additional distribution tools. Verify the tools independently. Packaging alone does not test installation, desktop integration or launch.

```sh
tool=app/platform/linux/portable.py
# On Arch with makepkg, pacman and the required dependencies
python3 -B "$tool" arch "$prefix" --out "$work/extra"

# Use verified x86_64 releases of appimagetool and the runtime
python3 -B "$tool" appimage "$prefix" --out "$work/extra" \
  --tool /path/to/appimagetool-x86_64.AppImage --runtime /path/to/runtime-x86_64

# Finish the Flatpak tree without installing it
python3 -B "$tool" flatpak-tree "$prefix" --out "$work/extra"
# Only on a host that supports the verifier sandbox
python3 -B "$tool" flatpak "$prefix" --out "$work/extra"
```
