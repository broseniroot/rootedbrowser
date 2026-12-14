#!/usr/bin/env python3
"""Build and read back one additional local artifact. Never install or publish."""
import argparse
import configparser
import json
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

import package
from package import APP_ID, NAME, VERSION, check, digest, run
from verify_packages import contents, tar_files


# SHA-256 digests of official x86-64 release assets (see docs/linux-pilot.md).
IMAGE_TOOL = "e8c1169c4af66c3184d7ee110713d4be04befe671fa358e2c1591ee840553b03"
IMAGE_RUNTIME = "617aa77314d57c8b8e4fae9c3f0b35af7b30d5529cb69e98f64f92510ed98a46"


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def matches(source, unpacked):
    check(unpacked)
    expected, actual = contents(source), contents(unpacked)
    require(expected == actual, "Package payload differs from staging")
    print(f"Read back {len(expected)} files: SHA-256 + modes OK", flush=True)


def arch(source, work, args):
    package.arch(source, work)
    env = {**os.environ, "PKGEXT": ".pkg.tar.zst", "PACKAGER": "ROOTED Linux Pilot <pilot@localhost.invalid>"}
    for var in ("BUILDDIR", "PKGDEST", "SRCDEST", "LOGDEST", "SRCPKGDEST"):
        env[var] = str(work)
    command = ["makepkg", "--clean"]
    if args.archive_only:
        # Prebuilt payload on non-Arch hosts. Do not resolve/install dependencies.
        print("Archive-only: dependency resolution on Arch not tested", flush=True)
        command.append("--nodeps")
    run(*command, cwd=work, env=env)
    artifact, = work.glob(f"{NAME}-{VERSION}-*-x86_64.pkg.tar.zst")
    label = subprocess.check_output([os.environ.get("PACMAN", "pacman"),
                                     "-Qp", artifact], text=True).strip()
    require(label.startswith(f"{NAME} {VERSION}-"), "Unexpected pacman identity")
    files = tar_files("zstd", "-dc", artifact)
    for entry in (".BUILDINFO", ".PKGINFO", ".MTREE"):
        require(entry in files, f"Missing {entry}")
        files.pop(entry)
    require(files == contents(source), "Arch payload differs from staging")
    print(f"{label}: {len(files)} files, SHA-256 + modes OK", flush=True)
    return artifact


def appimage(source, work, args):
    require(args.tool and args.runtime, "Supply --tool and --runtime (see docs)")
    for path, sha in ((args.tool, IMAGE_TOOL), (args.runtime, IMAGE_RUNTIME)):
        require(path.is_file() and digest(path) == sha, f"Unverified input: {path}")
    run(args.tool.resolve(), "--appimage-extract", cwd=work, stdout=subprocess.DEVNULL)
    output = work / f"{NAME}-{VERSION}-x86_64.AppImage"
    # Supply a verified local runtime: never rely on the tool's automatic download.
    with TemporaryDirectory(dir=work) as stage:
        package.appdir(source, Path(stage))
        run(work / "squashfs-root/AppRun", "--runtime-file", args.runtime.resolve(),
            "--comp", "zstd", "--mksquashfs-opt=-processors", "--mksquashfs-opt=2",
            Path(stage) / f"{NAME}.AppDir", output,
            env={**os.environ, "ARCH": "x86_64"}, cwd=work)
    with output.open("rb") as stream:
        header = stream.read(11)
        require(header[:4] == b"\x7fELF" and header[8:11] == b"AI\x02", "Not Type 2")
    extracted = work / "extracted"
    run("unsquashfs", "-processors", "2", "-no-progress", "-offset",
        str(args.runtime.stat().st_size), "-dest", extracted, output)
    matches(source, extracted / "usr")
    require((extracted / "AppRun").resolve() == extracted / "usr/bin" / NAME,
            "Unexpected AppRun entry point")
    run(extracted / "AppRun", "--version")
    return output


def permissions(metadata):
    config = configparser.ConfigParser(interpolation=None)
    config.read(metadata, encoding="utf-8")
    app = config["Application"]
    require(app["name"] == APP_ID and app["command"] == NAME and
            app["runtime"] == "org.freedesktop.Platform/x86_64/25.08",
            "Unexpected Flatpak identity or runtime")
    granted = {key: set(value.strip(";").split(";")) for key, value in config["Context"].items()}
    require(granted.keys() == {"shared", "sockets", "devices"} and
            granted["shared"] == {"ipc"} and granted["devices"] == {"dri"} and
            granted["sockets"] in ({"wayland", "fallback-x11"}, {"wayland", "fallback-x11", "x11"}),
            f"Unexpected Flatpak permissions: {granted}")


def finish_tree(source, build):
    package.flatpak(source, build)
    spec = json.loads((build / f"{APP_ID}.json").read_text(encoding="utf-8"))
    (build / "usr").rename(build / "files")
    platform = f"/x86_64/{spec['runtime-version']}"
    (build / "metadata").write_text(
        f"[Application]\nname={APP_ID}\nruntime={spec['runtime']}{platform}\n"
        f"sdk={spec['sdk']}{platform}\n", encoding="utf-8")
    run("flatpak", "build-finish", "--no-inherit-permissions",
        f"--command={NAME}", *spec["finish-args"], build)
    permissions(build / "metadata")
    for path in (package.ICON, package.DESKTOP):
        require((build / "export" / path).is_file(), f"Missing desktop export: {path}")


def flatpak(source, work, args):
    output = work / f"{APP_ID}-{VERSION}-x86_64.flatpak"
    branch = "pilot"
    ref = f"app/{APP_ID}/x86_64/{branch}"
    # This is the low-level prebuilt-files workflow. No runtime installation,
    # dependency download or execution inside the target runtime takes place.
    with TemporaryDirectory(dir=work) as temp:
        build = Path(temp)
        finish_tree(source, build)
        repo = work / "export"
        run("flatpak", "build-export", "--arch=x86_64", repo, build, branch)
        run("flatpak", "build-bundle", "--arch=x86_64", repo, output, APP_ID, branch)
    imported = work / "readback"
    repo_arg = f"--repo={imported}"
    run("ostree", repo_arg, "init", "--mode=archive-z2")
    run("flatpak", "build-import-bundle", imported, output)
    run("ostree", repo_arg, "fsck")
    original = subprocess.check_output(["ostree", f"--repo={repo}", "rev-parse", ref])
    received = subprocess.check_output(["ostree", repo_arg, "rev-parse", ref])
    require(original == received, "OSTree commit changed during round trip")
    run("ostree", repo_arg, "checkout", "--user-mode", ref, work / "extract")
    permissions(work / "extract/metadata")
    matches(source, work / "extract/files")
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("format", choices=("appimage", "flatpak", "flatpak-tree", "arch"))
    parser.add_argument("prefix", type=Path, help="Private CMake staging prefix ending in usr")
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--tool", type=Path, help="Verified appimagetool-x86_64.AppImage")
    parser.add_argument("--runtime", type=Path, help="Verified runtime-x86_64")
    parser.add_argument("--archive-only", action="store_true",
                        help="Build Arch package on non-Arch hosts without checking installed dependencies")
    args = parser.parse_args()
    if args.archive_only and args.format != "arch":
        parser.error("--archive-only is an Arch packaging option")
    source, output = args.prefix.resolve(), args.out.resolve()
    require(source.name == "usr" and source != Path("/usr"), "Use a private CMake prefix")
    require(not output.is_relative_to(source), "Keep output outside staging")
    check(source)
    output.mkdir(parents=True, exist_ok=True)
    tasks = {"appimage": appimage, "flatpak": flatpak, "arch": arch}
    with TemporaryDirectory(prefix="pilot-", dir=output) as temp:
        if args.format == "flatpak-tree":
            target = output / f"{APP_ID}.flatpak-dir"
            require(not target.exists(), "Use a fresh output directory")
            tree = Path(temp) / "tree"
            tree.mkdir()
            finish_tree(source, tree)
            matches(source, tree / "files")
            tree.rename(target)
            print("Prepared Flatpak build directory, not an exported bundle", target)
            return
        artifact = tasks[args.format](source, Path(temp), args)
        final = output / artifact.name
        # Publish to the local output dir only after the format checks pass.
        os.link(artifact, final)  # Never replace an existing artifact.
        print(final.name, final.stat().st_size, digest(final), flush=True)


if __name__ == "__main__":
    main()
