#!/usr/bin/env python3
"""Activate a trusted, unpacked ROOTED build for this user only. Never downloads."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import tempfile

NAME = "rooted-linux-pilot"
APP_ID = "org.rooted.LinuxPilot"
DESKTOP = f"share/applications/{APP_ID}.desktop"
ICON = f"share/icons/hicolor/256x256/apps/{APP_ID}.png"


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def fingerprint(prefix):
    """Bind contents and owner execute bits. A restrictive extraction umask is OK."""
    files = {}
    require(prefix.is_dir() and not prefix.is_symlink(), "Expected a real usr directory")
    for path in sorted(prefix.rglob("*")):
        name = path.relative_to(prefix).as_posix()
        mode = path.lstat().st_mode
        require(not mode & 0o6002, f"Unsafe file permissions: {name}")
        if stat.S_ISDIR(mode):
            continue
        require(stat.S_ISREG(mode) and path.stat().st_size, f"Unexpected entry: {name}")
        h = hashlib.sha256()
        with path.open("rb") as stream:
            for data in iter(lambda: stream.read(1024 * 1024), b""):
                h.update(data)
        files[name] = [h.hexdigest(), bool(mode & stat.S_IXUSR)]
    return files


def verify(build, identity=None):
    require(build.is_dir() and not build.is_symlink(), "Expected a real build directory")
    metadata = build / "manifest.json"
    require(metadata.is_file() and not metadata.is_symlink(), "Missing manifest")
    data = metadata.read_bytes()
    actual = hashlib.sha256(data).hexdigest()
    require(identity is None or actual == identity, "Unexpected build identity")
    manifest = json.loads(data)
    require(manifest["name"] == NAME and manifest["format"] == 1, "Unknown package")
    prefix = build / "usr"
    files = fingerprint(prefix)
    require(files == manifest["files"], "Package differs from manifest; nothing activated")
    required = {f"bin/{NAME}", f"lib/{NAME}/{NAME}", f"lib/{NAME}/libcef.so", DESKTOP, ICON}
    require(required.issubset(files), "Incomplete package")
    env = {key: value for key, value in os.environ.items() if not key.startswith("LD_")}
    version = subprocess.check_output([prefix / "bin" / NAME, "--version"],
                                      env=env, text=True, timeout=20)
    require(version == manifest["runtime"] + "\n", "Runtime does not match manifest")
    print(manifest["runtime"], "build", actual[:12], flush=True)
    return actual


def desktop(build, current):
    source = (build / "usr" / DESKTOP).read_text(encoding="utf-8")
    # This is desktop-entry syntax, not a shell command. Never interpolate a
    # path into a shell or allow command/field-code substitution.
    require(not re.search(r'[\x00-\x1f"\\$`%]', str(current)),
            "Choose XDG_DATA_HOME without control characters, quotes, $, %, ` or backslash")
    launcher = current / "usr/bin" / NAME
    return source.replace(f"Exec={NAME}", f'Exec="{launcher}"').replace(
        f"Icon={APP_ID}", f"Icon={current / 'usr' / ICON}")


def managed_link(path):
    if not os.path.lexists(path):
        return None
    require(path.is_symlink(), f"Refusing to replace {path}")
    value = os.readlink(path)
    require(re.fullmatch(r"builds/[0-9a-f]{64}", value), f"Unmanaged link: {path}")
    return value


def switch(path, value):
    with tempfile.TemporaryDirectory(dir=path.parent) as temporary:
        link = Path(temporary) / "link"
        link.symlink_to(value)
        os.replace(link, path)


def directory(path):
    path.mkdir(mode=0o700, parents=True, exist_ok=True)
    info = path.lstat()
    require(stat.S_ISDIR(info.st_mode) and info.st_uid == os.geteuid()
            and not info.st_mode & 0o002, f"Not a private user directory: {path}")


def manage(action, source):
    require(os.geteuid() != 0, "Run as the desktop user, never as root")
    if action == "verify":
        verify(source)
        return
    home = Path.home()
    data = Path(os.environ.get("XDG_DATA_HOME") or home / ".local/share")
    require(home.is_absolute() and data.is_absolute(), "HOME and XDG_DATA_HOME must be absolute")
    root = data / NAME
    current, previous = root / "current", root / "previous"
    links = {home / ".local/bin" / NAME: current / "usr/bin" / NAME,
             data / "applications" / f"{APP_ID}.desktop": current / f"{APP_ID}.desktop"}
    directory(root)
    # Serialize staging and symlink updates; an interrupted copy cannot be current.
    fd = os.open(root, os.O_DIRECTORY | os.O_RDONLY | os.O_NOFOLLOW)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX)
        directory(root / "builds")
        live, old = managed_link(current), managed_link(previous)
        for path, target in links.items():
            directory(path.parent)
            if os.path.lexists(path):
                require(path.is_symlink() and os.readlink(path) == str(target),
                        f"Existing shortcut is not managed by ROOTED: {path}")
        if action == "unlink":
            for path in links:
                if path.is_symlink():
                    path.unlink()
            print("Removed only the menu and CLI links. Builds retained in", root)
            return
        if action == "rollback":
            require(old and live and old != live, "No previous build available")
            chosen = old
        else:
            chosen = "builds/" + verify(source)
        build = root / chosen
        if action == "install" and not os.path.lexists(build):
            entry = desktop(source, current)
            with tempfile.TemporaryDirectory(dir=root / "builds") as temporary:
                stage = Path(temporary) / "payload"
                shutil.copytree(source / "usr", stage / "usr", symlinks=True)
                shutil.copyfile(source / "manifest.json", stage / "manifest.json")
                (stage / f"{APP_ID}.desktop").write_text(entry, encoding="utf-8")
                verify(stage, build.name)
                stage.rename(build)
        else:
            verify(build, build.name)
        menu = build / f"{APP_ID}.desktop"
        require(menu.is_file() and not menu.is_symlink() and
                menu.read_text(encoding="utf-8") == desktop(build, current),
                "Bad local launcher; nothing activated")
        created = []
        try:
            for path, target in links.items():
                if not path.is_symlink():
                    path.symlink_to(target)
                    created.append(path)
            if live != chosen:
                if live:
                    switch(previous, live)
                switch(current, chosen)
        except BaseException:
            for path in created:
                if path.is_symlink() and os.readlink(path) == str(links[path]):
                    path.unlink()
            raise
        print("Active:", build.name[:12], "| Start:", home / ".local/bin" / NAME, "--browse")
    finally:
        os.close(fd)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("action", choices=("verify", "install", "rollback", "unlink"))
    try:
        manage(cli.parse_args().action, Path(__file__).resolve().parent)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as exc:
        raise SystemExit(f"ROOTED: {exc}") from None
