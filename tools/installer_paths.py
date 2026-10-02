#!/usr/bin/env python3
"""Path-safety rules of docs/INSTALLER-PLAN.md §8, as testable pure logic.

installer/code/paths.pas and installer/code/manifest.pas implement the same
rules in Pascal Script; this module is the reference (offline tests:
app/tests/installer_stage1_offline.py, app/tests/installer_iss_offline.py).
Scenario tests of the real installer: installer/tests/.

All paths are Windows paths (ntpath), compared case-insensitively after
normalisation. Filesystem probes (reparse points, emptiness) are injected so
the logic runs and is tested on any OS.
"""
from __future__ import annotations

import ntpath
from dataclasses import dataclass, field
from typing import Callable, Iterable, Mapping

PRODUCT_DIR = "Rooted"


def norm(path: str) -> str:
    """Absolute-looking, normalised, no trailing separator (except a root)."""
    p = ntpath.normpath(path.replace("/", "\\").strip().strip('"'))
    if len(p) > 3 and p.endswith("\\"):
        p = p.rstrip("\\")
    return p


def key(path: str) -> str:
    return norm(path).casefold()


def is_within(child: str, parent: str) -> bool:
    """child is parent or inside it (no '..' escapes, case-insensitive)."""
    c, p = key(child), key(parent)
    if ".." in c.split("\\"):
        return False
    return c == p or c.startswith(p.rstrip("\\") + "\\")


def is_drive_root(path: str) -> bool:
    drive, rest = ntpath.splitdrive(norm(path))
    return bool(drive) and rest in ("", "\\")


def is_network(path: str) -> bool:
    p = norm(path)
    return p.startswith("\\\\") or ntpath.splitdrive(p)[0].startswith("\\\\")


@dataclass
class KnownFolders:
    """Resolved shell folders of the installing user (installer passes these)."""
    windows: str = "C:\\Windows"
    program_files: Iterable[str] = ("C:\\Program Files", "C:\\Program Files (x86)")
    program_data: str = "C:\\ProgramData"
    users: str = "C:\\Users"
    user_profile: str = "C:\\Users\\user"
    desktop: str = "C:\\Users\\user\\Desktop"
    documents: str = "C:\\Users\\user\\Documents"
    downloads: str = "C:\\Users\\user\\Downloads"
    onedrive: Iterable[str] = ("C:\\Users\\user\\OneDrive",)
    local_app_data: str = "C:\\Users\\user\\AppData\\Local"
    roaming_app_data: str = "C:\\Users\\user\\AppData\\Roaming"
    public: str = "C:\\Users\\Public"
    common_desktop: str = "C:\\Users\\Public\\Desktop"
    common_documents: str = "C:\\Users\\Public\\Documents"
    extra: Iterable[str] = field(default_factory=tuple)

    @property
    def profile_dir(self) -> str:
        return ntpath.join(self.local_app_data, PRODUCT_DIR)

    @property
    def user_programs(self) -> str:
        """{userpf}: %LOCALAPPDATA%\\Programs (the default parent, not a target)."""
        return ntpath.join(self.local_app_data, "Programs")

    def exact_forbidden(self) -> list[str]:
        """Folders that may not BE the install dir (but may contain it)."""
        return [self.users, self.user_profile, self.local_app_data, self.roaming_app_data,
                self.program_data, *self.program_files, *self.onedrive, self.user_programs, self.public]

    def tree_forbidden(self) -> list[str]:
        """Folders the install dir may be neither equal to nor inside."""
        return [self.windows, self.desktop, self.common_desktop, self.documents, self.common_documents,
                self.downloads, self.profile_dir, ntpath.join(self.roaming_app_data, "Microsoft"), *self.extra]


@dataclass
class Verdict:
    ok: bool
    path: str
    reason: str = ""
    adjusted: bool = False


def check_install_dir(path: str, folders: KnownFolders, *,
                      is_reparse: Callable[[str], bool] = lambda p: False,
                      exists: Callable[[str], bool] = lambda p: False,
                      is_empty_dir: Callable[[str], bool] = lambda p: True,
                      has_install_marker: Callable[[str], bool] = lambda p: False,
                      allow_adjust: bool = True) -> Verdict:
    """§8 rules 1-3. Returns the (possibly adjusted) install dir or a refusal.

    allow_adjust=False is the re-check right before copying (the folder page
    already adjusted): a foreign non-empty folder is then refused."""
    if not path or not path.strip():
        return Verdict(False, path, "empty")
    raw = norm(path)
    drive, _ = ntpath.splitdrive(raw)
    if not drive:
        return Verdict(False, raw, "not_absolute")
    if is_network(raw):
        return Verdict(False, raw, "network_path")
    if any(ch in raw[len(drive):] for ch in '<>:"|?*'):
        return Verdict(False, raw, "invalid_characters")
    adjusted = False

    def foreign(p: str) -> bool:
        # A folder already named Rooted is ours (e.g. user files left after an
        # uninstall) and is used as is.
        return (exists(p) and not is_empty_dir(p) and not has_install_marker(p)
                and ntpath.basename(norm(p)).casefold() != PRODUCT_DIR.casefold())

    # Rule 2: a non-empty foreign folder (no .rooted-install) gets \Rooted.
    if allow_adjust and foreign(raw):
        raw = ntpath.join(raw, PRODUCT_DIR)
        adjusted = True
    if is_drive_root(raw):
        return Verdict(False, raw, "drive_root")
    for folder in folders.exact_forbidden():
        if key(raw) == key(folder):
            return Verdict(False, raw, "system_folder")
    for folder in folders.tree_forbidden():
        if is_within(raw, folder):
            return Verdict(False, raw, "protected_tree")
    # The profile may never live inside the program folder either.
    if is_within(folders.profile_dir, raw):
        return Verdict(False, raw, "contains_profile")
    if not allow_adjust and foreign(raw):
        return Verdict(False, raw, "foreign_folder")
    # Rule 3: neither the folder nor any existing ancestor is a junction/link.
    probe = raw
    while True:
        if exists(probe) and is_reparse(probe):
            return Verdict(False, raw, "reparse_point")
        parent = ntpath.dirname(probe)
        if parent == probe or not parent:
            break
        probe = parent
    return Verdict(True, raw, "", adjusted)


@dataclass
class RemovalPlan:
    delete: list[str]
    skipped: list[tuple[str, str]]
    dirs: list[str]


def plan_uninstall(install_dir: str, manifest_paths: Iterable[str], *,
                   marker_guid: str, expected_guid: str,
                   is_reparse: Callable[[str], bool] = lambda p: False,
                   exists: Callable[[str], bool] = lambda p: True) -> RemovalPlan:
    """§8 rules 5-7: only manifest files, inside the install dir, no links.

    Returns files to delete, skipped entries with reasons, and the candidate
    directories (deepest first) that may be removed if they end up empty.
    """
    root = norm(install_dir)
    if not marker_guid or marker_guid.casefold() != expected_guid.casefold():
        return RemovalPlan([], [(p, "marker_mismatch") for p in manifest_paths], [])
    delete, skipped, dirs = [], [], set()
    for rel in manifest_paths:
        if ntpath.isabs(rel) or ntpath.splitdrive(rel)[0] or rel.startswith(("\\", "/")):
            skipped.append((rel, "absolute_entry"))
            continue
        full = norm(ntpath.join(root, rel))
        if not is_within(full, root) or key(full) == key(root):
            skipped.append((rel, "outside_install_dir"))
            continue
        # Never follow links: the file itself and every folder up to root.
        probe, linked = full, False
        while key(probe) != key(root):
            if exists(probe) and is_reparse(probe):
                linked = True
                break
            probe = ntpath.dirname(probe)
        if linked:
            skipped.append((rel, "reparse_point"))
            continue
        if not exists(full):
            skipped.append((rel, "missing"))
            continue
        delete.append(full)
        parent = ntpath.dirname(full)
        while key(parent) != key(root) and is_within(parent, root):
            dirs.add(parent)
            parent = ntpath.dirname(parent)
    ordered = sorted(dirs, key=lambda d: (-d.count("\\"), d.casefold()))
    return RemovalPlan(delete, skipped, ordered)


def manifest_relpaths(manifest: Mapping) -> list[str]:
    return [entry["path"].replace("/", "\\") for entry in manifest.get("files", [])]
