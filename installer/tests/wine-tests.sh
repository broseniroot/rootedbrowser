#!/usr/bin/env bash
# Installer scenario tests under Wine (Linux). The same matrix for real Windows
# is installer/tests/run-installer-tests.ps1 (CI windows-latest).
#
# Needs: wine (64-bit prefix), Inno-built installers in $DIST for versions
# $V1 < $V2 < $V3 (iscc /DAppVersionOverride=...), built from a staging folder
# whose rooted.exe/rooted_module_host.exe are installer/tests/stub/rooted_stub.c,
# and installer/tests/stub/locker.exe. Wine must show dot files:
#   wine reg add 'HKCU\Software\Wine' /v ShowDotFiles /d Y /f
# Usage: DIST=/path/to/dist LOCKER=/path/locker.exe installer/tests/wine-tests.sh [test...]
set -u
DIST=${DIST:?DIST=folder with RootedSetup-*.exe}
LOCKER=${LOCKER:?LOCKER=path to locker.exe}
V1=${V1:-8.9.5.5}; V2=${V2:-8.9.5.6}; V3=${V3:-8.9.5.7}
GUID='741C8885-F600-4765-9047-06E02EA8C63A'
UKEY="HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{$GUID}_is1"
win() { winepath -w "$1" 2>/dev/null; }
unix() { winepath -u "$1" 2>/dev/null; }
WUSER=$(wine cmd /c 'echo %USERPROFILE%' 2>/dev/null | tr -d '\r\n ')
U=$(unix "$WUSER")
LA=$U/AppData/Local
APP=$LA/Programs/Rooted
PROF=$LA/Rooted
DOCS=$U/Documents
STARTM="$U/AppData/Roaming/Microsoft/Windows/Start Menu/Programs"
LOGS=${LOGS:-/tmp/rooted-wine-tests}
mkdir -p "$LOGS"
PASS=0; FAILS=0; FAILED=()

ok() { PASS=$((PASS+1)); echo "  ok   $*"; }
bad() { FAILS=$((FAILS+1)); FAILED+=("$CUR: $*"); echo "  FAIL $*"; }
check() { local d=$1; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
rq() { wine reg query "$@" 2>/dev/null | tr -d '\r'; }
regval() { rq "$1" /v "$2" | sed -n "s/^ *$2 \{1,\}REG_[A-Z_]* \{0,\}//p" | head -1 | sed 's/^ *//'; }
haskey() { wine reg query "$1" >/dev/null 2>&1; }
setup() { local v=$1 log=$2; shift 2
  timeout 900 wine "$(win "$DIST/RootedSetup-$v.exe")" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG="$(win "$LOGS")\\$log.log" "$@"
  local rc=$?; wineserver -w; return $rc; }
unins() { local log=$1; shift
  timeout 600 wine "$(win "$APPDIR/installer/unins000.exe")" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG="$(win "$LOGS")\\$log.log" "$@"
  local rc=$?; sleep 2; [[ -n $NOWAIT ]] || wineserver -w; return $rc; }
manifest_count() { grep -vc '^#' "$APPDIR/installer/install-manifest.txt" 2>/dev/null || echo 0; }
manifest_ok() {  # every manifest file present with the recorded SHA-256
  local bad=0
  while IFS=$'\t' read -r h s p; do
    p=${p%$'\r'}
    [[ $h == \#* || -z $p ]] && continue
    f="$APPDIR/${p//\\//}"
    [[ -f $f ]] || { echo "    missing $p"; bad=1; continue; }
    [[ $(sha256sum "$f" | cut -d' ' -f1) == "$h" ]] || { echo "    hash $p"; bad=1; }
  done < "$APPDIR/installer/install-manifest.txt"
  return $bad; }
snapshot() { find "$1" -mindepth 1 2>/dev/null | sort; }
reset() {
  wineserver -k 2>/dev/null; sleep 1
  for k in "HKCU\\Software\\Rooted" "$UKEY" "HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{${GUID}_is1" \
           "HKCU\\Software\\Clients\\StartMenuInternet\\Rooted" "HKCU\\Software\\Classes\\RootedHTML" "HKCU\\Software\\Classes\\RootedURL" \
           "HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\rooted.exe" "HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce" \
           "HKLM\\Software\\Rooted" "HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{$GUID}_is1" \
           "HKLM\\Software\\Clients\\StartMenuInternet\\Rooted" "HKLM\\Software\\Classes\\RootedHTML" "HKLM\\Software\\Classes\\RootedURL"; do
    wine reg delete "$k" /f >/dev/null 2>&1
  done
  wine reg delete 'HKCU\Software\RegisteredApplications' /v ROOTED /f >/dev/null 2>&1
  wine reg delete 'HKLM\Software\RegisteredApplications' /v ROOTED /f >/dev/null 2>&1
  rm -rf "$APP" "$PROF" "$LA"/Rooted.backup-* "$U/Desktop/Rooted.lnk" "$STARTM/Rooted.lnk" "$DOCS/rooted-test" \
         "$(unix 'C:\Games')" "$(unix 'C:\Program Files\Rooted')" "$U/outside-target"
  APPDIR=$APP
}
fake_profile() { mkdir -p "$PROF/Default"; printf '{"product":"ROOTED","schema":%s,"lastVersion":"%s"}\n' "${1:-1}" "${2:-$V1}" > "$PROF/.rooted-profile"
  echo bookmarks > "$PROF/Default/Bookmarks"; }

t_fresh() {
  reset
  setup $V1 fresh; check "exit code 0" test $? -eq 0
  check "rooted.exe installed" test -f "$APP/rooted.exe"
  check "files match manifest (sha256)" manifest_ok
  check "file count = manifest + marker/manifest/setup copy/uninstaller" test "$(find "$APP" -type f | wc -l)" -eq $(( $(manifest_count) + 5 ))
  check "marker has appid" grep -q "appid={$GUID}" "$APP/.rooted-install"
  check "no pending/backup folder" test ! -e "$APP/.rooted-pending" -a ! -e "$APP/.rooted-backup"
  check "uninstall key version" test "$(regval "$UKEY" DisplayVersion)" = "$V1"
  check "ModifyPath -> RootedSetup.exe" test -f "$APP/installer/RootedSetup.exe"
  check "InstallGuid = marker" test "$(regval 'HKCU\Software\Rooted\Install' InstallGuid)" = "$(sed -n 's/^install=//p' "$APP/.rooted-install" | tr -d '\r')"
  check "handoff Pending=1" test "$(regval 'HKCU\Software\Rooted\Setup' Pending)" = "0x1"
  check "handoff ProfileReused=0" test "$(regval 'HKCU\Software\Rooted\Setup' ProfileReused)" = "0x0"
  check "browser registered" test "$(regval 'HKCU\Software\RegisteredApplications' ROOTED)" = 'Software\Clients\StartMenuInternet\Rooted\Capabilities'
  check "ProgID command" grep -q -- '-- "%1"' <(rq 'HKCU\Software\Classes\RootedHTML\shell\open\command')
  check "Start menu shortcut" test -f "$STARTM/Rooted.lnk"
  check "desktop shortcut" test -f "$U/Desktop/Rooted.lnk"
  check "profile not created by setup" test ! -e "$PROF"
}

t_uninstall_keep() {
  # Continues from t_fresh. User files + junction + running browser/host/node.
  mkdir -p "$DOCS/rooted-test"; echo precious > "$DOCS/rooted-test/doc.txt"
  echo mine > "$APP/user-notes.txt"; echo mine > "$APP/ui/user.css"
  wine cmd /c mklink /J "$(win "$APP")\\docs-link" "$(win "$DOCS/rooted-test")" >/dev/null 2>&1
  fake_profile
  echo keep > "$U/Desktop/foreign.txt"
  local before; before=$(snapshot "$U" | grep -v "^$APP" | grep -v '/AppData/Local/Temp' | grep -v '/Start Menu/Programs/Rooted.lnk' | grep -v '/Desktop/Rooted.lnk')
  (wine "$(win "$APP/rooted.exe")" >/dev/null 2>&1 &)
  (wine "$(win "$APP/rooted_module_host.exe")" --host >/dev/null 2>&1 &)
  (cd "$APP" && wine "$(win "$APP/runtime/node/node.exe")" -e "setInterval(()=>{},1000)" >/dev/null 2>&1 &)
  sleep 4
  APPDIR=$APP; unins keep; check "uninstall exit 0" test $? -eq 0
  check "rooted.exe removed" test ! -e "$APP/rooted.exe"
  check "node removed" test ! -e "$APP/runtime/node/node.exe"
  check "user file in app folder kept" test -f "$APP/user-notes.txt"
  check "user file in ui\\ kept" test -f "$APP/ui/user.css"
  check "junction target untouched" test -f "$DOCS/rooted-test/doc.txt"
  check "profile kept" test -f "$PROF/Default/Bookmarks"
  check "marker removed" test ! -e "$APP/.rooted-install"
  check "uninstall key removed" bash -c "! wine reg query '$UKEY' >/dev/null 2>&1"
  check "StartMenuInternet removed" bash -c "! wine reg query 'HKCU\\Software\\Clients\\StartMenuInternet\\Rooted' >/dev/null 2>&1"
  check "RegisteredApplications value removed" test -z "$(regval 'HKCU\Software\RegisteredApplications' ROOTED)"
  check "OpenWithProgids value removed" bash -c "! wine reg query 'HKCU\\Software\\Classes\\.html\\OpenWithProgids' /v RootedHTML >/dev/null 2>&1"
  check "shortcuts removed" test ! -e "$STARTM/Rooted.lnk" -a ! -e "$U/Desktop/Rooted.lnk"
  check "foreign desktop file kept" test -f "$U/Desktop/foreign.txt"
  check "Setup handoff key removed" bash -c "! wine reg query 'HKCU\\Software\\Rooted\\Setup' >/dev/null 2>&1"
  check "no ROOTED process left" bash -c "! winedbg --command 'info proc' 2>/dev/null | grep -qi 'rooted\\|node.exe'"
  local after; after=$(snapshot "$U" | grep -v "^$APP" | grep -v '/AppData/Local/Temp')
  check "nothing outside the install folder disappeared" test -z "$(comm -23 <(echo "$before") <(echo "$after"))"
  check "journal written" bash -c "ls '$LA/Temp'/RootedUninstall-*.log >/dev/null 2>&1"
  rm -f "$U/Desktop/foreign.txt"
}

t_reinstall_reuse() {
  # Continues: profile + user files exist, program removed.
  setup $V1 reuse; check "exit 0" test $? -eq 0
  check "installed into the same folder (named Rooted, not Rooted\\Rooted)" test -f "$APP/rooted.exe" -a ! -e "$APP/Rooted"
  check "user file still there" test -f "$APP/user-notes.txt"
  check "handoff ProfileReused=1" test "$(regval 'HKCU\Software\Rooted\Setup' ProfileReused)" = "0x1"
  check "profile untouched" test -f "$PROF/Default/Bookmarks"
  check "no backup made" bash -c "! ls -d '$LA'/Rooted.backup-* >/dev/null 2>&1"
}

t_dry_run() {
  local before; before=$(snapshot "$APP")
  APPDIR=$APP; unins dry /DRYRUN /DELETEPROFILE
  check "dry run deleted nothing (program)" test "$before" = "$(snapshot "$APP")"
  check "dry run deleted nothing (profile)" test -f "$PROF/Default/Bookmarks"
  check "uninstall key still there" haskey "$UKEY"
  local j; j=$(ls -t "$LA"/Temp/RootedUninstall-*.log | head -1)
  check "journal lists files" grep -q "would delete: .*rooted.exe" "$j"
  check "journal lists profile" grep -q "would delete folder: .*Rooted" "$j"
}

t_upgrade_running() {
  wine reg delete 'HKCU\Software\Rooted\Setup' /f >/dev/null 2>&1
  local guid; guid=$(regval 'HKCU\Software\Rooted\Install' InstallGuid)
  (wine "$(win "$APP/rooted.exe")" --stubborn >/dev/null 2>&1 &)
  sleep 3
  setup $V2 upgrade; check "exit 0" test $? -eq 0
  check "version $V2 registered" test "$(regval "$UKEY" DisplayVersion)" = "$V2"
  check "marker version $V2" grep -q "version=$V2" "$APP/.rooted-install"
  check "same InstallGuid" test "$(regval 'HKCU\Software\Rooted\Install' InstallGuid)" = "$guid"
  check "no first-run handoff on upgrade" bash -c "! wine reg query 'HKCU\\Software\\Rooted\\Setup' /v Pending >/dev/null 2>&1"
  check "files ok" manifest_ok
  check "stubborn browser was terminated" grep -q "terminate pid" "$LOGS/upgrade.log"
  check "profile untouched" test -f "$PROF/Default/Bookmarks"
}

t_downgrade() {
  setup $V1 downgrade; check "older installer refused silently (exit != 0)" test $? -ne 0
  check "still $V2" test "$(regval "$UKEY" DisplayVersion)" = "$V2"
  setup $V1 downgrade2 /ALLOWDOWNGRADE; check "/ALLOWDOWNGRADE accepted" test $? -eq 0
  check "now $V1" test "$(regval "$UKEY" DisplayVersion)" = "$V1"
}

t_modify_repair() {
  setup $V1 modify /TASKS="browser,transferext"; check "modify exit 0" test $? -eq 0
  check "node removed (component off)" test ! -e "$APP/runtime/node/node.exe"
  check "manifest has no node" bash -c "! grep -q 'runtime\\\\node' '$APP/installer/install-manifest.txt'"
  check "desktop shortcut removed (task off)" test ! -e "$U/Desktop/Rooted.lnk"
  check "Start menu shortcut kept" test -f "$STARTM/Rooted.lnk"
  check "files ok" manifest_ok
  setup $V1 modify2 /TASKS="desktopicon,mcpnode,transferext"; check "modify2 exit 0" test $? -eq 0
  check "node back" test -f "$APP/runtime/node/node.exe"
  check "browser registration removed (task off)" bash -c "! wine reg query 'HKCU\\Software\\Clients\\StartMenuInternet\\Rooted' >/dev/null 2>&1"
  check "desktop shortcut back" test -f "$U/Desktop/Rooted.lnk"
  echo broken > "$APP/rooted-logo.ico"; rm -f "$APP/libcef.dll"
  setup $V1 repair /TASKS="desktopicon,browser,mcpnode,transferext"; check "repair exit 0" test $? -eq 0
  check "repair restored files" manifest_ok
  check "repair counted damage" grep -q "repair: 2 differed" "$LOGS/repair.log"
  check "browser registered again" haskey 'HKCU\Software\Clients\StartMenuInternet\Rooted'
  check "user file survived all of it" test -f "$APP/user-notes.txt"
}

t_commit_failure() {
  # A file locked by another program: commit must roll back completely.
  local v; v=$(regval "$UKEY" DisplayVersion)
  local sum; sum=$(sha256sum "$APP/resources.pak" | cut -d' ' -f1)
  (wine "$LOCKER" "$(win "$APP/resources.pak")" >/dev/null 2>&1 &)
  sleep 3
  # Not setup(): its `wineserver -w` would wait for the locker too.
  timeout 900 wine "$(win "$DIST/RootedSetup-$V2.exe")" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG="$(win "$LOGS")\\lockfail.log"; local rc=$?
  pkill -f '[l]ocker.exe C:'; wineserver -w
  check "exit code 9 on failed commit" test $rc -eq 9
  check "version unchanged ($v)" test "$(regval "$UKEY" DisplayVersion)" = "$v"
  check "marker unchanged" grep -q "version=$v" "$APP/.rooted-install"
  check "no pending/backup left" test ! -e "$APP/.rooted-pending" -a ! -e "$APP/.rooted-backup"
  check "old files intact" manifest_ok
  check "locked file intact" test "$(sha256sum "$APP/resources.pak" | cut -d' ' -f1)" = "$sum"
  wineserver -k; sleep 1
}

t_clean_profile_and_delete() {
  APPDIR=$APP; unins keep2; check "uninstall exit 0" test $? -eq 0
  setup $V1 clean /PROFILE=clean; check "exit 0" test $? -eq 0
  check "backup Rooted.backup-* created" bash -c "ls '$LA'/Rooted.backup-*/Default/Bookmarks >/dev/null 2>&1"
  check "handoff ProfileReused=0" test "$(regval 'HKCU\Software\Rooted\Setup' ProfileReused)" = "0x0"
  fake_profile
  mkdir -p "$U/outside-target"; echo keep > "$U/outside-target/x.txt"
  wine cmd /c mklink /J "$(win "$PROF")\\link-out" "$(win "$U/outside-target")" >/dev/null 2>&1
  APPDIR=$APP; unins delete /DELETEPROFILE; check "uninstall exit 0" test $? -eq 0
  check "profile deleted" test ! -e "$PROF"
  check "junction target outside the profile kept" test -f "$U/outside-target/x.txt"
  check "backup of the old profile kept" bash -c "ls -d '$LA'/Rooted.backup-* >/dev/null 2>&1"
}

t_forbidden_dirs() {
  reset
  local d n=0
  for d in 'C:\windows\Rooted' "$(win "$U/Desktop")\\Rooted" "$(win "$LA")" "$(win "$PROF")" "$(win "$U")" '\\server\share\Rooted'; do
    n=$((n+1)); setup $V1 forbidden-$n /DIR="$d"; local rc=$?
    check "refused: $d" test $rc -ne 0
  done
  check "nothing registered" bash -c "! wine reg query '$UKEY' >/dev/null 2>&1"
  # A non-empty drive root is not used itself: it becomes C:\Rooted (§8 rule 2).
  setup $V1 drive-root /DIR='C:\'; check "C:\\ adjusted to C:\\Rooted" test $? -eq 0 -a -f "$(unix 'C:\Rooted')/rooted.exe"
  APPDIR=$(unix 'C:\Rooted'); unins drive-root-un; check "C:\\Rooted removed" test ! -e "$APPDIR"
  setup $V1 base-elsewhere; setup $V1 elsewhere /DIR='C:\Elsewhere\Rooted'
  check "installed copy is not moved by /DIR=" test $? -ne 0 -a ! -e "$(unix 'C:\Elsewhere')/Rooted/rooted.exe"
  APPDIR=$APP; unins base-elsewhere-un
  mkdir -p "$(unix 'C:\Games')"; echo game > "$(unix 'C:\Games')/game.exe"
  setup $V1 foreign /DIR='C:\Games'; check "foreign folder accepted" test $? -eq 0
  APPDIR=$(unix 'C:\Games\Rooted')
  check "installed into C:\\Games\\Rooted" test -f "$APPDIR/rooted.exe"
  unins foreign-un; check "uninstall exit 0" test $? -eq 0
  check "C:\\Games\\game.exe kept" test -f "$(unix 'C:\Games')/game.exe"
  check "C:\\Games\\Rooted removed" test ! -e "$APPDIR"
}

t_killed_midway() {
  reset
  setup $V1 base; APPDIR=$APP
  ( timeout 900 wine "$(win "$DIST/RootedSetup-$V3.exe")" /VERYSILENT /SUPPRESSMSGBOXES /LOG="$(win "$LOGS")\\killed.log" >/dev/null 2>&1 & )
  for i in $(seq 1 120); do [[ -d $APP/.rooted-pending/runtime ]] && break; sleep 0.5; done
  sleep 1; wineserver -k; sleep 1
  check "pending folder was being filled" test -d "$APP/.rooted-pending"
  check "old version still complete" manifest_ok
  check "still $V1" test "$(regval "$UKEY" DisplayVersion)" = "$V1"
  setup $V3 after-kill; check "next run succeeds" test $? -eq 0
  check "now $V3" test "$(regval "$UKEY" DisplayVersion)" = "$V3"
  check "leftover pending cleaned" test ! -e "$APP/.rooted-pending"
  check "files ok" manifest_ok
}

t_all_users() {
  reset
  setup $V1 allusers /ALLUSERS; check "exit 0" test $? -eq 0
  APPDIR=$(unix 'C:\Program Files\Rooted')
  check "installed to Program Files" test -f "$APPDIR/rooted.exe"
  check "HKLM uninstall key" haskey "HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{$GUID}_is1"
  check "HKLM browser registration" haskey 'HKLM\Software\Clients\StartMenuInternet\Rooted'
  check "marker mode=machine" grep -q "mode=machine" "$APPDIR/.rooted-install"
  unins allusers-un; check "uninstall exit 0" test $? -eq 0
  check "removed" test ! -e "$APPDIR"
  check "HKLM keys removed" bash -c "! wine reg query 'HKLM\\Software\\Clients\\StartMenuInternet\\Rooted' >/dev/null 2>&1"
}

t_hostile_uninstall() {
  # Uninstall must never touch anything outside the install folder, even with a
  # tampered manifest, a junction in place of our folder or same-named processes
  # running from elsewhere.
  reset
  setup $V1 hostile; APPDIR=$APP
  local OUT=$U/outside-target OTHER; OTHER=$(unix 'C:\Other')
  mkdir -p "$OUT" "$OTHER"
  echo v > "$U/victim1.txt"; echo v > "$(unix 'C:\')/victim2.txt"; echo v > "$LA/victim3.txt"
  echo v > "$OUT/en-US.pak"; echo v > "$OUT/ru.pak"
  printf '%s\n' "0	1	..\\..\\..\\..\\victim1.txt" "0	1	C:\\victim2.txt" "0	1	\\\\?\\C:\\victim2.txt" \
    "0	1	runtime\\..\\..\\..\\victim3.txt" "0	1	locales\\..\\..\\..\\victim3.txt" "0	1	/victim2.txt" \
    "0	1	." "0	1	installer\\.." "0	1	C:victim2.txt" >> "$APP/installer/install-manifest.txt"
  rm -rf "$APP/locales"; wine cmd /c mklink /J "$(win "$APP")\\locales" "$(win "$OUT")" >/dev/null 2>&1
  cp "$APP/rooted.exe" "$OTHER/rooted.exe"; cp "$APP/runtime/node/node.exe" "$OTHER/node.exe"
  (wine "$(win "$OTHER/rooted.exe")" >/dev/null 2>&1 &)
  (cd "$OTHER" && wine "$(win "$OTHER/node.exe")" -e "setInterval(()=>{},1000)" >/dev/null 2>&1 &)
  sleep 4
  NOWAIT=1 unins hostile-un; check "uninstall exit 0" test $? -eq 0
  check "../ entry did not escape" test -f "$U/victim1.txt"
  check "absolute / \\\\?\\ / drive-relative entries ignored" test -f "$(unix 'C:\')/victim2.txt"
  check "runtime\\..\\.. entry did not escape" test -f "$LA/victim3.txt"
  check "files behind a junction in place of locales\\ kept" test -f "$OUT/en-US.pak" -a -f "$OUT/ru.pak"
  check "the junction itself was not followed (target dir kept)" test -d "$OUT"
  check "our real files removed" test ! -e "$APP/rooted.exe" -a ! -e "$APP/runtime/node/node.exe"
  check "same-named processes elsewhere not killed" bash -c "winedbg --command 'info proc' 2>/dev/null | grep -qi 'rooted.exe' && winedbg --command 'info proc' 2>/dev/null | grep -qi 'node.exe'"
  check "the app is not left registered" bash -c "! wine reg query '$UKEY' >/dev/null 2>&1"
  wineserver -k; sleep 1
  rm -rf "$OTHER" "$U/victim1.txt" "$(unix 'C:\')/victim2.txt" "$LA/victim3.txt" "$APP"
}

t_foreign_marker() {
  # A marker from another installation (or none) => program files are kept.
  reset
  setup $V1 fm; APPDIR=$APP
  sed -i 's/^appid=.*/appid={00000000-0000-0000-0000-000000000000}/' "$APP/.rooted-install"
  local n; n=$(find "$APP" -type f | wc -l)
  unins fm-un; check "uninstall exit 0" test $? -eq 0
  check "program files kept with a foreign marker" test -f "$APP/rooted.exe" -a -f "$APP/runtime/node/node.exe"
  check "journal explains why" bash -c "grep -ql 'NOT deleted\\|do not match' '$LA/Temp'/RootedUninstall-*.log"
  rm -rf "$APP"
}

TESTS=("$@")
[[ ${#TESTS[@]} -eq 0 ]] && TESTS=(fresh uninstall_keep reinstall_reuse dry_run upgrade_running downgrade modify_repair commit_failure clean_profile_and_delete forbidden_dirs killed_midway all_users hostile_uninstall foreign_marker)
for t in "${TESTS[@]}"; do CUR=$t; echo "== $t"; "t_$t"; done
echo "passed: $PASS, failed: $FAILS"
for f in "${FAILED[@]}"; do echo "  - $f"; done
[[ $FAILS -eq 0 ]]
