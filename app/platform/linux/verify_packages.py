#!/usr/bin/env python3
"""Read back the five local outputs; no installs, repo access or GUI required."""
import hashlib
from pathlib import Path
import stat
import subprocess
import sys
import tarfile

from package import digest, check


def compare(label, files):
    if files != reference:
        changed = set(files.items()) ^ set(reference.items())
        raise SystemExit(f"{label}: unexpected payload {sorted(changed)[:3]}")
    print(f"{label}: {len(files)} regular files match (SHA-256 + modes)", flush=True)


def contents(prefix):
    return {p.relative_to(prefix).as_posix(): (digest(p), stat.S_IMODE(p.stat().st_mode))
            for p in prefix.rglob("*") if p.is_file()}


def tar_files(*command):
    files = {}
    with subprocess.Popen(command, stdout=subprocess.PIPE) as reader:
        with tarfile.open(fileobj=reader.stdout, mode="r|") as archive:
            for member in archive:
                if member.isdir():
                    continue
                name = member.name.removeprefix("./").removeprefix("usr/")
                if not member.isfile() or name in files or member.uid or member.gid:
                    raise SystemExit(f"Unexpected member or ownership: {member.name}")
                sha = hashlib.sha256()
                with archive.extractfile(member) as stream:
                    for block in iter(lambda: stream.read(1024 * 1024), b""):
                        sha.update(block)
                files[name] = (sha.hexdigest(), member.mode)
        if reader.wait():
            raise SystemExit(f"Failed to read {command}")
    return files


def rpm_files(package):
    subprocess.run(["rpmkeys", "--checksig", package], check=True)
    query = "[%{FILENAMES}|%{FILEDIGESTS}|%{FILEMODES}|%{FILEUSERNAME}|%{FILEGROUPNAME}\n]"
    metadata = subprocess.check_output(["rpm", "-qp", "--qf", query, package], text=True)
    files = {}
    for line in metadata.splitlines():
        path, sha, mode, user, group = line.split("|")
        if stat.S_ISDIR(int(mode)):
            continue
        if not stat.S_ISREG(int(mode)) or (user, group) != ("root", "root"):
            raise SystemExit(f"Unexpected RPM file: {path}")
        files[path.removeprefix("/usr/")] = (sha, stat.S_IMODE(int(mode)))
    return files


if __name__ == "__main__":
    prefix, out = map(Path, sys.argv[1:])
    check(prefix)
    reference = contents(prefix)
    deb, = out.glob("deb/*.deb")
    rpm, = out.glob("rpm/RPMS/x86_64/*.rpm")
    arch, = out.glob("arch/*.tar.zst")
    appdir, = out.glob("appdir/*.AppDir")
    compare("DEB", tar_files("dpkg-deb", "--fsys-tarfile", deb))
    compare("RPM", rpm_files(rpm))
    compare("Arch source", tar_files("zstd", "-dc", arch))
    for label, tree in [("AppDir", appdir), ("Flatpak source", out / "flatpak")]:
        check(tree / "usr")
        compare(label, contents(tree / "usr"))
    for item in (deb, rpm, arch):
        print(digest(item), item.name)
