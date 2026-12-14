#!/usr/bin/env python3
"""Build a user-installable tar.zst with a complete read-back check."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

from package import HERE, NAME, VERSION, RELEASE, check, digest, run
from user_install import fingerprint
from verify_packages import contents, tar_files


def build(prefix, out):
    if prefix.name != "usr" or prefix == Path("/usr") or out.is_relative_to(prefix):
        raise SystemExit("Use an isolated staging usr and a separate output directory")
    check(prefix)
    out.mkdir(parents=True, exist_ok=True)
    name = f"{NAME}-{VERSION}-{RELEASE}-x86_64.tar.zst"
    version = subprocess.check_output([prefix / "bin" / NAME, "--version"], text=True).strip()
    with TemporaryDirectory(dir=out) as work:
        extra = Path(work)
        archive = extra / name
        meta = {"name": NAME, "format": 1, "runtime": version, "release": RELEASE,
                "files": fingerprint(prefix)}
        (extra / "manifest.json").write_text(json.dumps(meta, sort_keys=True) + "\n")
        shutil.copyfile(HERE / "user_install.py", extra / "install.py")
        shutil.copyfile(HERE / "USER-BUNDLE.txt", extra / "README.txt")
        (extra / "Rooted").write_text(
            '#!/bin/sh\nset -eu\nself="$(readlink -f -- "$0")"\n'
            'exe="$(dirname -- "$self")/usr/bin/rooted-linux-pilot"\n'
            'case "${1:-}" in --help|-h|--version|--check-host) exec "$exe" "$@" ;; esac\n'
            'exec "$exe" --browse "$@"\n')
        for file in extra.iterdir():
            file.chmod(0o755 if file.name in ("Rooted", "install.py") else 0o644)
        expected = {f"ROOTED/{p}": info for p, info in contents(extra).items()}
        expected.update({f"ROOTED/usr/{p}": info for p, info in contents(prefix).items()})
        run("tar", "--sort=name", "--owner=0", "--group=0", "--numeric-owner",
            "--mtime=@0", "--transform=s,^,ROOTED/,", "-I", "zstd -T2 -3",
            "-cf", archive, "-C", prefix.parent, "usr", "-C", extra,
            "Rooted", "install.py", "manifest.json", "README.txt")
        if tar_files("zstd", "-dc", archive) != expected:
            raise SystemExit("Archive contents differ from the installed tree")
        checksum = digest(archive)
        os.link(archive, out / name)
        print(name, archive.stat().st_size, checksum, f"{len(expected)} files verified")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    build(args.prefix.resolve(), args.out.resolve())
