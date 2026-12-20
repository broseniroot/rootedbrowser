#!/usr/bin/env python3
"""Build local, unsigned Linux pilot artifacts from one isolated CMake prefix."""
import argparse
import hashlib
from html import escape
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
NAME = "rooted-linux-pilot"
RELEASE = "18"  # Packaging revision. Product version stays in app/src/version.h.
APP_ID = "org.rooted.LinuxPilot"
VERSION = re.search(r'^#define ROOTED_VERSION_STRING "([0-9.]+)"',
                    (HERE.parent.parent / "src/version.h").read_text(), re.M).group(1)
ICON = f"share/icons/hicolor/256x256/apps/{APP_ID}.png"
DESKTOP = f"share/applications/{APP_ID}.desktop"
LIB = f"lib/{NAME}"
BUNDLE = {
    f"bin/{NAME}", ICON, DESKTOP,
    *(f"share/licenses/{NAME}/{f}" for f in ("LICENSE", "LICENSE.txt", "CREDITS.html", "Inter-LICENSE.txt")),
    *(f"{LIB}/{f}" for f in (
        NAME, "desktop_smoke.py", "ui/greeting.js", "ui/newtab.html", "ui/welcome.html", "ui/inter-rooted.woff2",
        "ui/index.html", "ui/app.css", "ui/app.js", "ui/local-tabs.css", "ui/local-tabs.js", "ui/local-page.js",
        "ui/omnibox-core.js", "ui/browse.js", "ui/browse.css", "ui/common.js", "ui/data.html",
        "ui/downloads-popup.html", "ui/downloads.html", "ui/downloads.js", "ui/menu.html",
        "ui/settings.html", "ui/design.html", "ui/shields.html", "ui/error.html", "ui/confirm.html", "ui/first-run.html", "ui/session.html",
        "ui/import.html", "ui/ai.html", "ui/ai.css", "ui/chat_fixture.css", "ui/chat_fixture.js",
        "ui/omnibox.js", "ui/omnibox.css", "ui/omnibox-popup.js",
        "ui/omnibox-popup.html", "ui/omnibox-worker.js",
        "libcef.so", "libEGL.so",
        "libGLESv2.so", "libvk_swiftshader.so", "libvulkan.so.1", "icudtl.dat",
        "resources.pak", "chrome_100_percent.pak", "chrome_200_percent.pak",
        "v8_context_snapshot.bin", "vk_swiftshader_icd.json",
        "locales/en-US.pak", "locales/ru.pak")),
}


def run(*args, **options):
    subprocess.run(args, check=True, **options)


def digest(path):
    sha = hashlib.sha256()
    with path.open("rb") as stream:
        for data in iter(lambda: stream.read(1024 * 1024), b""):
            sha.update(data)
    return sha.hexdigest()


# Independent readback: the full Windows ai.html enables a different controller.
# Review these two generated resources together when the shared UI changes.
CHAT_GENERATED = {
    "ai.html": "acc38812768996466c1e0b790ed06c97aafba9e5f4337354751a834012e3e5c4",
    "ai.css": "0d662c927ebba1a86b2e6e9e8652eadccbbf9c67fc13a377881bd4e3cedafb83",
}
CHAT_LOCAL = ("chat_fixture.js", "chat_fixture.css")


def chat_receipt(ui):
    for name, expected in CHAT_GENERATED.items():
        if digest(ui / name) != expected:
            raise ValueError(f"Unexpected chat panel resource: {name}")
    for name in CHAT_LOCAL:
        if digest(ui / name) != digest(HERE / name):
            raise ValueError(f"Wrong Linux chat panel resource: {name}")


def data_dialog_receipt(common, library):
    # Settings loads common.js; History embeds the same runtime. Do not
    # accept a stale or substituted confirmation handler in either copy.
    source = HERE.parent.parent / "ui-source"
    expected = "\n".join((source / file).read_text(encoding="utf-8")
                         for file in ("common.js", "module-design.js", "design-api.js"))
    embedded = "<script>" + expected.replace("</script", "<\\/script") + "</script>"
    if common != expected or library.count(embedded) != 1:
        raise ValueError("unexpected confirmation runtime in Settings or History")


def settings_receipt(text):
    """Check the staged settings page, never the full Windows controller."""
    from stage_settings import Controls, MOUNT, verify_card_head
    marker = '<body data-rooted-settings="1" class="" data-page="settings">'
    locale = (HERE.parent.parent / "ui-source/settings-locale.js").read_text(encoding="utf-8")
    required = {"settings.locale.label", "settings.locale.hint", "settings.locale.error",
                "labels.settings.interfaceScale", "labels.settings.matchSystem", "labels.settings.importData",
                "labels.settings.takesEffectImmediatelyNoRestartRequired",
                "labels.settings.settingsRooted", "labels.settings.whenTheLastTabCloses",
                "labels.settings.chooseWhatHappensWhenYouClose",
                "labels.settings.askBeforeClosingTheWindow",
                "labels.settings.closeTheWindowImmediately", "labels.settings.keepANewTabOpen",
                "labels.settings.browserData", "labels.settings.clearBrowsingHistory",
                "labels.settings.deleteAllBookmarks", "settings.deleteAllBookmarks",
                "settings.allSavedBookmarksWillBePermanentlyDeleted", "settings.deleteAll",
                "settings.bookmarksDeleted", "common.cancel"}
    labels = form_receipt(text, marker, Controls, MOUNT, required, locale)
    # Reading back just the values is insufficient: a visible "80 %" must
    # not activate a different zoom. Verify both the native-select fallback
    # and the system/temporary labels of the Linux projection.
    fallback = labels["ru-RU"]
    choices = "".join(f'<option value="{n}">{n} %</option>'
                      for n in (80, 90, 110, 125, 150, 175, 200))
    row = ('<label class="setting-label" for="uiScale">'
           '<strong data-rl="0:labels.settings.interfaceScale">'
           f'{fallback["labels.settings.interfaceScale"]}</strong>'
           '<p id="uiScaleHint"></p></label><div class="appearance-control">'
           '<select class="select" id="uiScale" data-rooted-select="off" '
           'aria-describedby="uiScaleHint uiScaleNote">'
           '<option data-rl="0:labels.settings.matchSystem" value="auto">'
           f'{fallback["labels.settings.matchSystem"]}</option>{choices}</select>'
           '<small data-rl="0:labels.settings.takesEffectImmediatelyNoRestartRequired" '
           f'id="uiScaleNote">{fallback["labels.settings.takesEffectImmediatelyNoRestartRequired"]}'
           '</small></div>')
    if text.count(row) != 1:
        raise ValueError("unexpected interface scale labels, choices or accessibility binding")

    # Keep the last-tab choice in its reviewed position, after UI scale.
    # A value-only check would not detect "Ask" displayed over "Close now".
    def setting(key):
        return escape(fallback["labels.settings." + key], quote=False)

    title = ('<title data-rl="0:labels.settings.settingsRooted">' +
             setting("settingsRooted") + '</title>')
    verify_card_head(text.partition(marker)[0], title)
    actions = (("confirm", "askBeforeClosingTheWindow"),
               ("close", "closeTheWindowImmediately"),
               ("keep", "keepANewTabOpen"))
    options = "".join(f'<option data-rl="0:labels.settings.{key}" value="{value}">'
                      f'{setting(key)}</option>' for value, key in actions)
    closing = ('<div class="setting-row"><label class="setting-label" for="lastTabClose">'
               '<strong data-rl="0:labels.settings.whenTheLastTabCloses">' +
               setting("whenTheLastTabCloses") + '</strong>'
               '<p data-rl="0:labels.settings.chooseWhatHappensWhenYouClose">' +
               setting("chooseWhatHappensWhenYouClose") + '</p>'
               '<p id="lastTabCloseHint"></p></label>'
               '<select data-rooted-select="off" id="lastTabClose" class="select">' +
               options + '</select></div>')
    controls = text.partition(marker)[2].partition(MOUNT)[0]
    # A bookmark-only picker is advertised only after the browser verifies
    # an ordinary local profile. The staged default must not expose it.
    import_row = ('<div class="p6-settings-links" id="bookmarkImport" hidden>'
                  '<a class="p6-settings-link" href="rooted://import" data-go="import">'
                  '<span data-icon="downloads" aria-hidden="true"></span><span>'
                  '<strong data-rl="0:labels.settings.importData">' + setting("importData") +
                  '</strong><small id="bookmarkImportHint"></small></span></a></div>')
    # Read back both action targets, not just two trash icons. Swapping the
    # labels must not turn a history link into a destructive bookmark action.
    def danger(name, key):
        return (f'<button type="button" class="danger-row" id="{name}" '
                'aria-describedby="browserDataHint" disabled>'
                '<span data-icon="trash" aria-hidden="true"></span>'
                f'<span data-rl="0:labels.settings.{key}">{setting(key)}</span>'
                '<span data-icon="chevron" aria-hidden="true"></span></button>')

    data = ('<div id="browserDataControls" hidden>'
            '<h2 data-rl="0:labels.settings.browserData" id="browser-data" class="section-title">' +
            setting("browserData") + '</h2><p id="browserDataHint"></p><section class="panel">' +
            danger("clearHistory", "clearBrowsingHistory") +
            danger("clearBookmarks", "deleteAllBookmarks") +
            '</section><p id="browserDataStatus" role="status" hidden></p></div>')
    end = ('<div class="setting-row">' + row + '</div>' + closing + import_row + '</section>' +
           data + '<div id="settingsStatus" role="status" hidden></div>'
           '</section></div></div></main>')
    if (controls.count('<section class="panel">') != 2 or '<!' in controls or
            '<?' in controls or not controls.endswith(end)):
        raise ValueError("unexpected settings panel, last-tab choice or inactive browser-data actions")
    return labels, locale


def design_receipt(text):
    """Check the staged appearance and tab position form, not the full editor."""
    from stage_design import Controls, DOCK_CONTROL, MOUNT
    marker = '<body data-rooted-design-page="1" class="design-page" data-page="design">'
    if text.partition(marker)[2].count(DOCK_CONTROL) != 1:
        raise ValueError("unexpected tab position controls or labels")
    return form_receipt(text, marker, Controls, MOUNT,
                        {"labels.design.baseTheme", "labels.design.baseAccent",
                         "labels.design.tabPosition"})


def error_receipt(text):
    """Keep only the inert retry card, not the Windows request details or scripts."""
    from stage_error import Controls, MARKER, MOUNT, verify_head
    verify_head(text.partition(MARKER)[0])
    return form_receipt(text, MARKER, Controls, MOUNT,
                        {"labels.error.tryAgain", "labels.error.technicalDetails"})


def confirm_receipt(text):
    """Require distinct, initially disabled actions and the original count labels."""
    from stage_confirm import Controls, MARKER, MOUNT, verify_head
    verify_head(text.partition(MARKER)[0])
    return form_receipt(text, MARKER, Controls, MOUNT,
                        {"labels.settings.cancel", "labels.index.close"})


def first_run_receipt(text):
    """Accept the two-step browser wizard, not the offline setup or its importer."""
    from stage_first_run import Controls, MARKER, MOUNT, REQUIRED, verify_head
    verify_head(text.partition(MARKER)[0])
    return form_receipt(text, MARKER, Controls, MOUNT, set(REQUIRED))


def session_receipt(text):
    """Only a dormant banner, not a serialized list, URL or OSR script."""
    from stage_session import Controls, MARKER, MOUNT, verify_head
    verify_head(text.partition(MARKER)[0])
    return form_receipt(text, MARKER, Controls, MOUNT,
                        {"labels.session.notNow", "labels.session.restore"})


def import_receipt(text):
    """No source discovery, credential input, auto-submit or HTML renderer."""
    from stage_import import Controls, MARKER, MOUNT, verify_head
    verify_head(text.partition(MARKER)[0])
    return form_receipt(text, MARKER, Controls, MOUNT,
                        {"labels.import.bookmarksHtmlFile", "labels.import.startImport",
                         "common.cancel", "labels.import.importDataRooted"})


def form_receipt(text, marker, parser, mount_marker, required, controller=""):
    head, tag, body = text.partition(marker)
    controls, mount, tail = body.partition(mount_marker)
    script_count = 4 if controller else 3
    if not tag or not mount or text.lower().count("<script") != script_count:
        raise ValueError("missing selected form or unexpected script")
    parser().verify(controls)
    expected = ("<script>" + controller + "</script>" if controller else "") + "</body></html>"
    if tail != expected:
        raise ValueError("unexpected controller after localization")
    source = HERE.parent.parent / "ui-source"
    scripts = re.findall(r"<script([^>]*)>(.*?)</script>", head, re.S | re.I)
    if len(scripts) != 2 or scripts[0][0] or scripts[1] != (' src="common.js"', ""):
        raise ValueError("unexpected form scripts")
    runtime = (source / "i18n.js").read_text(encoding="utf-8")
    prefix, suffix = runtime.split("/*ROOTED_MESSAGES*/{}")
    script = scripts[0][1]
    if not script.startswith(prefix) or not script.endswith(suffix):
        raise ValueError("unexpected language runtime")
    payload = script[len(prefix):-len(suffix)]
    labels = json.loads(payload)
    # The stage writes one canonical JSON payload. A second copy of a key
    # must not be hidden by json.loads keeping only its last value.
    encoded = json.dumps(labels, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")
    if encoded != payload:
        raise ValueError("unexpected translation encoding or duplicate keys")
    if not isinstance(labels, dict) or set(labels) != {"en-US", "ru-RU"}:
        raise ValueError("missing form locale")
    required.update(slot.partition(":")[2] for rule in re.findall(r'data-rl="([^"]+)"', text)
                    for slot in rule.split())
    if any(not isinstance(c, dict) or not required.issubset(c) for c in labels.values()):
        raise ValueError("missing language labels")
    if labels["en-US"].keys() != labels["ru-RU"].keys():
        raise ValueError("unpaired form labels")
    # Comparing to the two original catalogs also catches a swapped or stale
    # translation that would still pass a simple presence or count check.
    for lang, values in labels.items():
        originals = {}
        for file in sorted((source / "locales").rglob(lang + ".json")):
            originals.update(json.loads(file.read_text(encoding="utf-8")))
        # Both catalogs could lose the same common entry and still have
        # matching key sets. Check each against the complete source selection.
        selected = required | {key for key in originals if key.startswith("common.")}
        if selected != values.keys():
            raise ValueError("unexpected form translation selection for " + lang)
        for key, value in values.items():
            if key not in originals or value != originals[key]:
                raise ValueError("unexpected form translation for " + lang)
    return labels


def check(prefix):
    files = set()
    for file in prefix.rglob("*"):
        rel = file.relative_to(prefix).as_posix()
        if file.is_symlink() or file.stat().st_mode & 0o6000:
            raise SystemExit(f"Unexpected link/privilege bits: {rel}")
        if file.is_dir():
            if not any(s.startswith(rel + "/") for s in BUNDLE):
                raise SystemExit(f"Unexpected directory: {rel}")
            continue
        if not file.is_file() or not file.stat().st_size:
            raise SystemExit(f"Not a regular, populated file: {rel}")
        if rel not in BUNDLE and not re.fullmatch(f"{LIB}/locales/[a-zA-Z0-9_-]+[.]pak", rel):
            raise SystemExit(f"Unexpected file in staging: {rel}")
        files.add(rel)
    missing = BUNDLE - files
    if missing:
        raise SystemExit(f"Missing: {sorted(missing)}")
    try:
        settings_receipt((prefix / LIB / "ui/settings.html").read_text(encoding="utf-8"))
        data_dialog_receipt((prefix / LIB / "ui/common.js").read_text(encoding="utf-8"),
                            (prefix / LIB / "ui/data.html").read_text(encoding="utf-8"))
        design_receipt((prefix / LIB / "ui/design.html").read_text(encoding="utf-8"))
        error_receipt((prefix / LIB / "ui/error.html").read_text(encoding="utf-8"))
        confirm_receipt((prefix / LIB / "ui/confirm.html").read_text(encoding="utf-8"))
        first_run_receipt((prefix / LIB / "ui/first-run.html").read_text(encoding="utf-8"))
        session_receipt((prefix / LIB / "ui/session.html").read_text(encoding="utf-8"))
        import_receipt((prefix / LIB / "ui/import.html").read_text(encoding="utf-8"))
        chat_receipt(prefix / LIB / "ui")
    except (ValueError, KeyError) as error:
        raise SystemExit(f"Invalid staged Linux document: {error}") from None
    for elf in [prefix / LIB / NAME, prefix / LIB / "libcef.so"]:
        with elf.open("rb") as stream:
            header = stream.read(20)
        if header[:6] != b"\x7fELF\x02\x01" or header[18:20] != b"\x3e\x00":
            raise SystemExit(f"Expected ELF x86-64: {elf}")
    if shutil.which("desktop-file-validate"):
        run("desktop-file-validate", prefix / DESKTOP)
    version = subprocess.check_output([prefix / "bin" / NAME, "--version"], text=True)
    if not version.startswith(f"ROOTED Linux pilot {VERSION} | CEF 144."):
        raise SystemExit(f"Unexpected runtime: {version}")
    print(f"{version.strip()}: {len(files)} files", flush=True)


def generate(template, dest, **pairs):
    body = (HERE / template).read_text(encoding="utf-8").replace("@VERSION@", VERSION)
    body = body.replace("@RELEASE@", RELEASE)
    for key, value in pairs.items():
        body = body.replace(f"@{key}@", str(value))
    dest.write_text(body, encoding="utf-8")


def deb(prefix, dest):
    root = dest / "package"
    shutil.copytree(prefix, root / "usr")
    (root / "DEBIAN").mkdir()
    generate("control.in", root / "DEBIAN/control")
    package = dest / f"{NAME}_{VERSION}-{RELEASE}_amd64.deb"
    run("dpkg-deb", "--root-owner-group", "-Zzstd", "-z3", "--build", root, package)
    run("dpkg-deb", "--info", package)


def rpm(prefix, dest):
    if re.search(r"[^a-zA-Z0-9_./+-]", str(dest)):
        raise SystemExit("RPM requires a simple output path without spaces")
    spec = dest / f"{NAME}.spec"
    generate("pilot.spec.in", spec)
    run("rpmbuild", "-bb", "--define", f"_topdir {dest}", spec,
        env={**os.environ, "PILOT_PREFIX": str(prefix)})


def arch(prefix, dest):
    archive = dest / f"{NAME}-{VERSION}.tar.zst"
    run("tar", "--sort=name", "--owner=0", "--group=0", "--numeric-owner",
        "--mtime=@0", "-I", "zstd -T2 -3", "-cf", archive,
        "-C", prefix, "bin", "lib", "share")
    generate("PKGBUILD.in", dest / "PKGBUILD", SHA256=digest(archive))


def appdir(prefix, dest):
    root = dest / f"{NAME}.AppDir"
    shutil.copytree(prefix, root / "usr")
    shutil.copy2(prefix / DESKTOP, root)
    shutil.copy2(prefix / ICON, root)
    (root / ".DirIcon").symlink_to(f"{APP_ID}.png")
    (root / "AppRun").symlink_to(f"usr/bin/{NAME}")
    run(root / "AppRun", "--version")


def flatpak(prefix, dest):
    manifest = HERE / f"{APP_ID}.json"
    spec = json.loads(manifest.read_text())
    if (spec["command"] != NAME or spec["app-id"] != APP_ID or
            set(spec["finish-args"]) != {
                "--socket=wayland", "--socket=fallback-x11", "--share=ipc", "--device=dri"}):
        raise SystemExit("Review Flatpak identity and desktop permissions")
    shutil.copytree(prefix, dest / "usr")
    shutil.copy2(manifest, dest)


if __name__ == "__main__":
    tasks = {"deb": deb, "rpm": rpm, "arch": arch, "appdir": appdir, "flatpak": flatpak}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", type=Path, help="Private CMake staging prefix ending in usr")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--formats", nargs="+", choices=tasks, default=[])
    args = parser.parse_args()
    source = args.prefix.resolve()
    if source.name != "usr" or source == Path("/usr"):
        parser.error("Supply the private CMake install prefix, not the system root")
    check(source)
    for kind in args.formats:
        if not args.out or args.out.resolve().is_relative_to(source):
            parser.error("Choose a separate --out directory outside the install tree")
        target = args.out.resolve() / kind
        target.mkdir(parents=True, exist_ok=False)
        print(kind, target, flush=True)
        tasks[kind](source, target)
