#!/usr/bin/env python3
"""Collect a ROOTED build into an installer staging folder (INSTALLER-PLAN §2).

    python tools/stage_installer.py --build app/build/Release \
        --node-zip downloads/node-v24.21.0-win-x64.zip --out dist/stage

Layout produced (what installer/rooted.iss packs as-is):

    rooted.exe, rooted_module_host.exe, rooted_codec_host.exe and rooted_stt.exe (if built), CEF files, locales\\, ui\\, mcp\\
    runtime\\node\\            pinned Node.js LTS (tools/installer-runtime.json)
    transfer-extension\\       unpacked from app/transfer-extension
    licenses\\                 Rooted and third-party licenses
    rooted-version.txt         version from app/src/version.h
    rooted-logo.ico            custom logo (installer DisplayIcon, shortcuts, ProgIDs)
    installer\\install-manifest.json   path, size, SHA-256 of every file above
    installer\\install-manifest.txt    the same as "sha256<TAB>size<TAB>path" lines
                                      (read by the Pascal code of installer/rooted.iss)
    installer\\mcp-packages.txt        pinned npm packages of the MCP presets
                                      («Подготовить MCP-серверы сейчас»)

The script never deletes outside --out and refuses an --out that is not empty
unless --clean is given (then only --out itself is wiped after a marker check).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
import sys
import zipfile
from pathlib import Path, PurePosixPath

REPO = Path(__file__).resolve().parents[1]
APP = REPO / "app"
RUNTIME_PIN = REPO / "tools" / "installer-runtime.json"
STAGE_MARKER = ".rooted-stage"

# Must exist in the build output (CEF 144 minimal distribution + ROOTED).
REQUIRED = [
    "rooted.exe", "rooted_module_host.exe", "libcef.dll", "chrome_elf.dll",
    "icudtl.dat", "resources.pak", "chrome_100_percent.pak", "chrome_200_percent.pak",
    "v8_context_snapshot.bin", "locales/en-US.pak", "locales/ru.pak",
]
# Copied when present (differs between CEF builds).
OPTIONAL_GLOBS = ["*.dll", "*.bin", "*.pak", "*.dat", "vk_swiftshader_icd.json", "locales/*.pak",
                  # H.264/AAC compatibility host (built only with vcpkg, MEDIA-CODECS-PLAN §9)
                  "rooted_codec_host.exe",
                  # Local speech recognition for AI voice input (whisper.cpp, AI-CHAT-STYLES-PLAN §5.13)
                  "rooted_stt.exe"]
CODEC_NOTICES = REPO / "tools" / "codec" / "THIRD-PARTY-NOTICES.txt"
STT_NOTICES = REPO / "tools" / "stt" / "THIRD-PARTY-NOTICES.txt"
HOST_NOTICES = (
    ("rooted_codec_host.exe", CODEC_NOTICES, "codec-THIRD-PARTY-NOTICES.txt"),
    ("rooted_stt.exe", STT_NOTICES, "stt-THIRD-PARTY-NOTICES.txt"),
)
NEVER = re.compile(r"(\.pdb|\.ilk|\.lib|\.exp|\.log|\.obj|\.iobj|\.ipdb)$", re.I)
REQUIRED_DIRS = ["ui", "mcp"]
REQUIRED_UI = ["ui/settings.html", "ui/import.html"]
MANIFEST_FILES = ("installer/install-manifest.json", "installer/install-manifest.txt")
# Inputs of the Inno compiler only (defines, wizard images): staged, never installed.
BUILD_ONLY = "installer/build/"
# Pinned npx packages of the MCP presets in app/src/mcp.cc ("args":["-y","pkg@1.2.3"]).
NPX_PRESET = re.compile(r'"args"\s*:\s*\[\s*"-y"\s*,\s*"([^"]+)"')
NPM_SPEC = re.compile(r"^(@[a-z0-9][a-z0-9._-]*/)?[a-z0-9][a-z0-9._-]*@[0-9][0-9A-Za-z.+-]*$")
NODE_REQUIRED = ["runtime/node/node.exe", "runtime/node/npx.cmd", "runtime/node/npm.cmd",
                 "runtime/node/node_modules/npm/package.json"]


class StageError(RuntimeError):
    pass


def version() -> str:
    text = (APP / "src" / "version.h").read_text(encoding="utf-8")
    m = re.search(r'#define\s+ROOTED_VERSION_STRING\s+"([0-9.]+)"', text)
    if not m:
        raise StageError("ROOTED_VERSION_STRING not found in app/src/version.h")
    parts = {k: re.search(rf"#define\s+ROOTED_VERSION_{k}\s+(\d+)", text) for k in ("MAJOR", "MINOR", "PATCH", "BUILD")}
    numeric = ".".join(p.group(1) for p in parts.values() if p)
    if numeric != m.group(1):
        raise StageError(f"version.h mismatch: numeric {numeric} vs string {m.group(1)}")
    return m.group(1)


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def safe_member(name: str) -> PurePosixPath:
    p = PurePosixPath(name.replace("\\", "/"))
    if p.is_absolute() or ".." in p.parts or (p.parts and ":" in p.parts[0]):
        raise StageError(f"unsafe archive member: {name}")
    return p


def copy_file(src: Path, dst: Path) -> None:
    if src.is_symlink():
        raise StageError(f"symlink in build output: {src}")
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)


def copy_tree(src: Path, dst: Path) -> None:
    for item in sorted(src.rglob("*")):
        if item.is_symlink():
            raise StageError(f"symlink in build output: {item}")
        if item.is_file() and not NEVER.search(item.name) and "__pycache__" not in item.parts:
            copy_file(item, dst / item.relative_to(src))


def stage_build(build: Path, out: Path) -> None:
    missing = [r for r in REQUIRED if not (build / r).is_file()]
    if missing:
        raise StageError("build output incomplete: " + ", ".join(missing))
    for rel in REQUIRED:
        copy_file(build / rel, out / rel)
    for pattern in OPTIONAL_GLOBS:
        for item in sorted(build.glob(pattern)):
            if item.is_file() and not NEVER.search(item.name):
                copy_file(item, out / item.relative_to(build))
    for d in REQUIRED_DIRS:
        source = build / d if (build / d).is_dir() else APP / d
        if not source.is_dir():
            raise StageError(f"missing folder: {d}")
        copy_tree(source, out / d)


def stage_node(node_zip: Path, out: Path, pin: dict) -> None:
    if node_zip.name != pin["archive"]:
        raise StageError(f"Node archive must be {pin['archive']} (pinned), got {node_zip.name}")
    digest = sha256(node_zip)
    if digest != pin["sha256"]:
        raise StageError(f"Node archive SHA-256 mismatch: {digest} != pinned {pin['sha256']}")
    prefix = pin["archive"][:-len(".zip")]
    target = out / "runtime" / "node"
    with zipfile.ZipFile(node_zip) as z:
        for info in z.infolist():
            member = safe_member(info.filename)
            if not member.parts or member.parts[0] != prefix:
                raise StageError(f"unexpected Node archive layout: {info.filename}")
            rel = PurePosixPath(*member.parts[1:])
            if info.is_dir() or not rel.parts:
                continue
            dst = target / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            with z.open(info) as src, dst.open("wb") as f:
                shutil.copyfileobj(src, f)


def stage_extras(out: Path, cef_root: Path | None) -> None:
    # Custom logo for DisplayIcon, shortcuts and ProgIDs (same as resource 1).
    sys.path.insert(0, str(REPO / "tools"))
    import make_icons
    make_icons.decode_to(out / "rooted-logo.ico")
    copy_tree(APP / "transfer-extension", out / "transfer-extension")
    lic = out / "licenses"
    lic.mkdir(parents=True, exist_ok=True)
    copy_file(REPO / "LICENSE", lic / "rooted-LICENSE.txt")
    copy_file(APP / "ui-source/vendor/markdown-it.LICENSE", lic / "markdown-it-LICENSE.txt")
    copy_file(APP / "ui-source/assets/Inter-LICENSE.txt", lic / "Inter-LICENSE.txt")
    node_license = out / "runtime" / "node" / "LICENSE"
    if node_license.is_file():
        copy_file(node_license, lic / "node-LICENSE.txt")
    for host, source, name in HOST_NOTICES:
        if (out / host).is_file():
            copy_file(source, lic / name)

    # The minimal SDK may omit credits. Keep the pinned project notices
    # available for local and stub builds, preferring the actual SDK license.
    copy_file(APP / "licenses/chromium-LICENSE.txt", lic / "chromium-LICENSE.txt")
    for name in ("LICENSE.txt", "CREDITS.html"):
        source = cef_root / name if cef_root else None
        if not source or not source.is_file():
            source = APP / "licenses" / ("cef-" + name)
        if source.is_file():
            copy_file(source, lic / ("cef-" + name))


def build_manifest(out: Path, ver: str) -> dict:
    files = []
    for item in sorted(out.rglob("*"), key=lambda p: p.relative_to(out).as_posix().casefold()):
        rel = item.relative_to(out).as_posix()
        if item.is_symlink():
            raise StageError(f"symlink in staging: {rel}")
        if not item.is_file() or rel == STAGE_MARKER or rel in MANIFEST_FILES or rel.startswith(BUILD_ONLY):
            continue
        files.append({"path": rel.replace("/", "\\"), "size": item.stat().st_size, "sha256": sha256(item)})
    return {"product": "ROOTED", "version": ver, "schema": 1, "files": files}


def mcp_packages(source: Path | None = None) -> list[str]:
    """Pinned npm specs of the npx-based MCP presets (deduplicated, in order)."""
    text = (source or APP / "src" / "mcp.cc").read_text(encoding="utf-8")
    out: list[str] = []
    for spec in NPX_PRESET.findall(text):
        if not NPM_SPEC.match(spec):
            raise StageError(f"MCP preset package is not a pinned npm spec: {spec}")
        if spec not in out:
            out.append(spec)
    return out


def version_defines() -> dict[str, str]:
    """Constants shared by the browser (app/src/version.h) and installer/rooted.iss."""
    text = (APP / "src" / "version.h").read_text(encoding="utf-8")
    out = {"AppVersion": version()}
    for macro, name in (("ROOTED_PRODUCT_NAME", "AppName"), ("ROOTED_PUBLISHER", "AppPublisher"),
                        ("ROOTED_APP_USER_MODEL_ID", "AppUserModelId"),
                        ("ROOTED_REGISTERED_APP_NAME", "RegisteredAppName")):
        m = re.search(rf'#define\s+{macro}\s+L?"([^"]+)"', text)
        if not m:
            raise StageError(f"{macro} not found in app/src/version.h")
        out[name] = m.group(1)
    m = re.search(r"#define\s+ROOTED_PROFILE_SCHEMA\s+(\d+)", text)
    if not m:
        raise StageError("ROOTED_PROFILE_SCHEMA not found in app/src/version.h")
    out["ProfileSchema"] = m.group(1)
    return out


def write_build_inputs(out: Path) -> None:
    """installer/build/: defines.iss for ISPP and (with Pillow) dark wizard images."""
    build = out / "installer" / "build"
    build.mkdir(parents=True, exist_ok=True)
    lines = ["; Generated by tools/stage_installer.py from app/src/version.h - do not edit"]
    for name, value in version_defines().items():
        if '"' in value:
            raise StageError(f"quote in {name}")
        lines.append(f'#define {name} "{value}"')
    (build / "defines.iss").write_text("\r\n".join(lines) + "\r\n", encoding="utf-8")
    try:
        from PIL import Image
    except ImportError:  # optional: rooted.iss falls back to the built-in dark images
        return
    with Image.open(out / "rooted-logo.ico") as ico:
        ico.size = (256, 256)
        logo = ico.convert("RGBA")
    bg = (19, 25, 22)  # make_icons.DEFAULT_BG, the ROOTED dark surface
    for name, (w, h), size in (("wizard-image.bmp", (240, 459), 168), ("wizard-small.bmp", (138, 140), 112)):
        canvas = Image.new("RGB", (w, h), bg)
        mark = logo.resize((size, size), Image.LANCZOS)
        canvas.paste(mark, ((w - size) // 2, (h - size) // 2), mark)
        canvas.save(build / name, format="BMP")


def manifest_text(manifest: dict) -> str:
    """Line format for Pascal Script: no JSON parser there."""
    lines = [f"# ROOTED {manifest['version']} schema {manifest['schema']}"]
    for f in manifest["files"]:
        if not f["path"].isascii() or any(ord(c) < 0x20 for c in f["path"]):
            raise StageError(f"non-ASCII or control character in staged path: {f['path']!r}")
        lines.append(f"{f['sha256']}\t{f['size']}\t{f['path']}")
    return "\r\n".join(lines) + "\r\n"


def check_complete(out: Path, manifest: dict, require_node: bool) -> list[str]:
    have = {f["path"].replace("\\", "/").casefold() for f in manifest["files"]}
    want = REQUIRED + REQUIRED_UI + ["transfer-extension/manifest.json", "rooted-version.txt", "rooted-logo.ico",
                                     "installer/mcp-packages.txt"]
    want += ["licenses/" + name for name in ("rooted-LICENSE.txt", "markdown-it-LICENSE.txt",
             "Inter-LICENSE.txt", "cef-LICENSE.txt", "chromium-LICENSE.txt")]
    want += ["licenses/" + name for host, _, name in HOST_NOTICES if host in have]
    if require_node:
        want += NODE_REQUIRED + ["licenses/node-LICENSE.txt"]
    problems = [f"missing: {w}" for w in want if w.casefold() not in have]
    for entry in manifest["files"]:
        p = PurePosixPath(entry["path"].replace("\\", "/"))
        if p.is_absolute() or ".." in p.parts:
            problems.append(f"unsafe path: {entry['path']}")
        if NEVER.search(p.name):
            problems.append(f"build artefact staged: {entry['path']}")
    seen = set()
    for entry in manifest["files"]:
        k = entry["path"].casefold()
        if k in seen:
            problems.append(f"case-duplicate path: {entry['path']}")
        seen.add(k)
    return problems


def prepare_out(out: Path, clean: bool) -> None:
    if out.exists():
        if any(out.iterdir()):
            if not clean:
                raise StageError(f"{out} is not empty (use --clean)")
            if not (out / STAGE_MARKER).is_file():
                raise StageError(f"{out} has no {STAGE_MARKER}: refusing to wipe a folder this script did not create")
            if out.is_symlink():
                raise StageError(f"{out} is a symlink")
            shutil.rmtree(out)
    out.mkdir(parents=True, exist_ok=True)
    (out / STAGE_MARKER).write_text("ROOTED installer staging\n", encoding="utf-8")


def stage(build: Path, out: Path, node_zip: Path | None, *, clean=False, cef_root: Path | None = None,
          allow_no_node=False) -> dict:
    pin = json.loads(RUNTIME_PIN.read_text(encoding="utf-8"))["node"]
    if node_zip is None and not allow_no_node:
        raise StageError("--node-zip is required for the full installer (or --allow-no-node for a dev stage)")
    ver = version()
    prepare_out(out, clean)
    stage_build(build, out)
    if node_zip is not None:
        stage_node(node_zip, out, pin)
    stage_extras(out, cef_root)
    (out / "rooted-version.txt").write_text(ver + "\n", encoding="utf-8")
    (out / "installer").mkdir(exist_ok=True)
    (out / "installer" / "mcp-packages.txt").write_text("".join(p + "\r\n" for p in mcp_packages()), encoding="utf-8")
    write_build_inputs(out)
    manifest = build_manifest(out, ver)
    problems = check_complete(out, manifest, require_node=node_zip is not None)
    if problems:
        raise StageError("staging incomplete:\n  " + "\n  ".join(problems))
    (out / "installer" / "install-manifest.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    # ASCII-only (checked above), so the encoding is unambiguous for Pascal Script.
    (out / "installer" / "install-manifest.txt").write_bytes(manifest_text(manifest).encode("utf-8"))
    return manifest


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--build", type=Path, required=True, help="CMake output folder with rooted.exe")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--node-zip", type=Path)
    ap.add_argument("--cef-root", type=Path)
    ap.add_argument("--clean", action="store_true")
    ap.add_argument("--allow-no-node", action="store_true")
    args = ap.parse_args(argv)
    try:
        manifest = stage(args.build, args.out, args.node_zip, clean=args.clean,
                         cef_root=args.cef_root, allow_no_node=args.allow_no_node)
    except StageError as e:
        print("stage_installer: " + str(e), file=sys.stderr)
        return 1
    total = sum(f["size"] for f in manifest["files"])
    print(f"staged ROOTED {manifest['version']}: {len(manifest['files'])} files, {total / 1048576:.1f} MiB -> {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

