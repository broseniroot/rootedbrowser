#!/usr/bin/env python3
"""Activate a trusted, unpacked ROOTED build for this user only. Never downloads."""
import argparse
from contextlib import ExitStack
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
from typing import NamedTuple

NAME = "rooted-linux-pilot"
APP_ID = "org.rooted.LinuxPilot"
DESKTOP = f"share/applications/{APP_ID}.desktop"
ICON = f"share/icons/hicolor/256x256/apps/{APP_ID}.png"
REQUIRED = {f"bin/{NAME}", f"lib/{NAME}/{NAME}", f"lib/{NAME}/libcef.so", DESKTOP, ICON}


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
    require(REQUIRED.issubset(files), "Incomplete package")
    env = {key: value for key, value in os.environ.items() if not key.startswith("LD_")}
    version = subprocess.check_output([prefix / "bin" / NAME, "--version"],
                                      env=env, text=True, timeout=20)
    require(version == manifest["runtime"] + "\n", "Runtime does not match manifest")
    print(manifest["runtime"], "build", actual[:12], flush=True)
    return actual


def desktop(build, current):
    source = (build / "usr" / DESKTOP).read_text(encoding="utf-8")
    return desktop_entry(source, current)


def desktop_entry(source, current):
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


class Entry(NamedTuple):
    device: int
    inode: int
    mode: int
    owner: int
    links: int = 0
    size: int = 0
    mtime: int = 0
    ctime: int = 0


class RemovalPlan:
    """Plan only manifest-bound user builds. Never run an installed binary."""

    def __init__(self, home, stack):
        self.home = home
        self.stack = stack
        self.fds = {}
        self.items = []
        self.total = 0
        self.device = None

    def folder(self, path):
        # Pin every parent, including the menu and CLI directories. Final
        # lookups and removals are single components relative to these FDs.
        if path not in self.fds:
            require(path.is_relative_to(self.home) and ".." not in path.parts,
                    "Removal is limited to this user's HOME")
            parent = None if path == self.home else self.folder(path.parent)
            fd = os.open(path if parent is None else path.name,
                         os.O_DIRECTORY | os.O_RDONLY | os.O_NOFOLLOW, dir_fd=parent)
            self.stack.callback(os.close, fd)
            info = os.fstat(fd)
            require(info.st_uid == os.geteuid() and not info.st_mode & 0o022 and
                    info.st_mode & 0o700 == 0o700, f"Untrusted or read-only directory: {path}")
            self.fds[path] = fd
        return self.fds[path]

    def identity(self, path):
        info = os.stat(path.name, dir_fd=self.folder(path.parent), follow_symlinks=False)
        require(info.st_uid == os.geteuid(), f"Not owned by this user: {path}")
        key = (info.st_dev, info.st_ino, info.st_mode, info.st_uid)
        if stat.S_ISDIR(info.st_mode):
            # Directory timestamps change as verified children are removed.
            return Entry(*key)
        return Entry(*key, info.st_nlink, info.st_size, info.st_mtime_ns, info.st_ctime_ns)

    def link(self, path, targets):
        try:
            key = self.identity(path)
        except FileNotFoundError:
            return
        require(stat.S_ISLNK(key.mode) and key.links == 1 and
                os.readlink(path.name, dir_fd=self.folder(path.parent)) in targets,
                f"Not a managed shortcut: {path}")
        self.items.append((path, key))

    def regular(self, path, expected=None):
        key = self.identity(path)
        require(stat.S_ISREG(key.mode) and not key.mode & 0o6022 and key.links == 1 and
                key.device == self.device, f"Unexpected file type, owner or mode: {path}")
        retain = expected is None or path.name == f"{APP_ID}.desktop"
        require(not retain or key.size <= 2 * 1024 * 1024, f"Oversized metadata: {path}")
        sha = hashlib.sha256()
        body = bytearray()
        flags = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK
        with os.fdopen(os.open(path.name, flags, dir_fd=self.folder(path.parent)), "rb") as handle:
            info = os.fstat(handle.fileno())
            require((info.st_dev, info.st_ino) == (key.device, key.inode), f"File changed: {path}")
            for chunk in iter(lambda: handle.read(1024 * 1024), b""):
                sha.update(chunk)
                if retain:
                    require(len(body) + len(chunk) <= 2 * 1024 * 1024, "Metadata grew")
                    body.extend(chunk)
        require(self.identity(path) == key, f"File changed: {path}")
        if expected is not None:
            require(expected == [sha.hexdigest(), bool(key.mode & stat.S_IXUSR)],
                    f"File differs from installed manifest: {path}")
        self.total += key.size
        self.items.append((path, key))
        return bytes(body)

    def build(self, path, current):
        label = f"{APP_ID}.desktop"
        require(set(os.listdir(self.folder(path))) == {"usr", "manifest.json", label},
                f"Unexpected installed entries: {path}")
        raw = self.regular(path / "manifest.json")
        require(hashlib.sha256(raw).hexdigest() == path.name, "Manifest identity mismatch")
        meta = json.loads(raw)
        require(isinstance(meta, dict) and meta.get("name") == NAME and meta.get("format") == 1,
                "Unrecognized installed build")
        files = meta["files"]
        require(isinstance(files, dict) and REQUIRED.issubset(files), "Incomplete manifest")
        prefix = path / "usr"
        directories = set()
        for rel, entry in files.items():
            parts = rel.split("/")
            allowed = rel in REQUIRED or rel.startswith((f"lib/{NAME}/", f"share/licenses/{NAME}/"))
            require(allowed and len(parts) <= 12 and all(p not in ("", ".", "..") for p in parts)
                    and isinstance(entry, list) and len(entry) == 2 and isinstance(entry[1], bool),
                    "Invalid installed path or file record")
            directories.update(prefix.joinpath(*parts[:i]) for i in range(len(parts)))
        expected = {prefix / rel for rel in files} | directories
        for directory_path in sorted(directories):
            fd = self.folder(directory_path)
            require(os.fstat(fd).st_dev == self.device and
                    all(directory_path / name in expected for name in os.listdir(fd)),
                    f"Unlisted contents or mount: {directory_path}")
        for rel, entry in sorted(files.items()):
            body = self.regular(prefix / rel, entry)
            if rel == DESKTOP:
                source = body.decode("utf-8")
        require(self.regular(path / label) == desktop_entry(source, current).encode("utf-8"),
                "Local desktop entry does not match this installation")
        for directory_path in sorted(directories, reverse=True) + [path]:
            self.items.append((directory_path, self.identity(directory_path)))

    def apply(self, confirm):
        snapshot = [(str(path), key) for path, key in self.items]
        token = hashlib.sha256(json.dumps(snapshot).encode()).hexdigest()
        print(f"Managed entries: {len(snapshot)}; file bytes: {self.total}")
        if confirm is None:
            print("Dry run only. Close ROOTED. To remove only these builds and links:")
            print("python3 -I -B install.py uninstall --confirm", token)
            return
        require(confirm == token, "Plan changed or confirmation incorrect; run --dry-run again")
        # Recheck the entire selection first, then the individual target immediately
        # before each unlink. Never recursively delete or follow a symlink.
        require(all(self.identity(path) == key for path, key in self.items),
                "Installation changed before removal; nothing removed")
        for path, key in self.items:
            require(self.identity(path) == key, f"Entry changed; stopping: {path}")
            remove = os.rmdir if stat.S_ISDIR(key.mode) else os.unlink
            remove(path.name, dir_fd=self.folder(path.parent))
        print("Removed verified ROOTED user builds and links. Profile and downloads retained.")


def uninstall(home, root, links, confirm):
    require(home != Path("/") and home.resolve() == home and root.is_relative_to(home)
            and ".." not in root.parts, "Use an ordinary HOME and XDG_DATA_HOME inside it")
    with ExitStack() as stack:
        plan = RemovalPlan(home, stack)
        builds = root / "builds"
        try:
            fd = plan.folder(root)
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
            plan.device = os.fstat(fd).st_dev
            names = sorted(os.listdir(plan.folder(builds)))
        except FileNotFoundError:
            names = []
        if not names:
            require(confirm is None, "No matching installation; nothing removed")
            print("No managed ROOTED builds to remove.")
            return
        require(all(re.fullmatch("[0-9a-f]{64}", name) for name in names),
                "Unknown entry in installed builds; nothing removed")
        for path, target in links.items():
            plan.link(path, {str(target)})
        for name in ("current", "previous"):
            plan.link(root / name, {"builds/" + item for item in names})
        for name in names:
            plan.build(builds / name, root / "current")
        plan.items.append((builds, plan.identity(builds)))
        print(f"User builds in {builds}: {len(names)}")
        for path, key in plan.items:
            if stat.S_ISLNK(key.mode) or path.parent == builds:
                print("  ", path)
        print("Profile, downloaded files, unpacked archives and system packages are not selected.")
        plan.apply(confirm)


def manage(action, source, confirm=None):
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
    if action == "uninstall":
        uninstall(home, root, links, confirm)
        return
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
    cli = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    cli.add_argument("action", choices=("verify", "install", "rollback", "unlink", "uninstall"))
    options = cli.add_mutually_exclusive_group()
    options.add_argument("--dry-run", action="store_true", help="preview uninstall (default)")
    options.add_argument("--confirm", metavar="PLAN_SHA256", help="confirm the reviewed uninstall plan")
    args = cli.parse_args()
    if args.action != "uninstall" and (args.dry_run or args.confirm is not None):
        cli.error("--dry-run and --confirm are only for uninstall")
    if args.action in ("install", "rollback", "unlink"):
        # A shared process umask (e.g. 002) must not make newly created
        # metadata, intermediate user directories or desktop entries writable
        # by others. This CLI never chmods any pre-existing parent.
        os.umask(0o077)
    try:
        manage(args.action, Path(__file__).resolve().parent, args.confirm)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as exc:
        raise SystemExit(f"ROOTED: {exc}") from None
