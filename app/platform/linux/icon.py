"""Extract the existing PNG layer from the shared ROOTED icon; no resampling."""
from base64 import b64decode
from pathlib import Path
from struct import unpack_from
import sys

data = b64decode(Path(sys.argv[1]).read_bytes())
reserved, kind, count = unpack_from("<HHH", data)
if (reserved, kind) != (0, 1):
    raise SystemExit("Expected an ICO file")
for index in range(count):
    w, h, size, offset = unpack_from("<BB6xII", data, 6 + index * 16)
    if w or h:  # 0 means 256 pixels
        continue
    png = data[offset:offset + size]
    if (len(png) == size and png.startswith(b"\x89PNG\r\n\x1a\n") and
            unpack_from(">II", png, 16) == (256, 256)):
        Path(sys.argv[2]).write_bytes(png)
        break
else:
    raise SystemExit("Missing 256x256 PNG layer")
