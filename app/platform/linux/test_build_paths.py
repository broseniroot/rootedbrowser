"""Reject host source, build and CEF SDK paths in the packaged Linux ELF."""
import os
from pathlib import Path
import sys

native = Path(sys.argv[1]).read_bytes()
for name, root in zip(("source", "build", "SDK"), sys.argv[2:]):
    for absolute in {os.path.abspath(root), os.path.realpath(root)}:
        if os.fsencode(os.path.join(absolute, "")) in native:
            raise SystemExit(f"Local {name} path embedded in the executable")
print("PASS no embedded source, build or CEF SDK directory")
