#!/usr/bin/env python3
"""Custom ROOTED logo -> app/icons/rooted-logo.ico.b64 (docs/INSTALLER-PLAN.md §6).

The exe icon, installer, uninstaller, «Programs and Features», shortcuts and
file associations all use this icon. It is drawn with the SAME recipe as the
runtime dynamic icon (RootedRefreshTaskbarIcon in app/src/rooted_main.cc):

* master artwork: app/rooted.ico (resource 2 in rooted.rc; the runtime tints
  this one, never the already-tinted logo);
* clip to the rounded square: pixels 2..29 of 32, corner circles centred at
  9/22 with radius 7 (scaled for other sizes);
* opaque pixels -> foreground*0.78 + luminance*0.22, transparent pixels inside
  the square -> background;
* default palette = the C++ defaults: foreground #B6E9C7, background #131916.

The logo is committed as base64 text (the repository is synced through a
text-only API), and turned into a real .ico by --decode: CMake does this at
configure time into app/rooted-logo.ico (resource 1, gitignored) and
stage_installer.py into the staging folder.

Usage: python3 tools/make_icons.py [--check] [--fg #RRGGBB] [--bg #RRGGBB]
       python3 tools/make_icons.py --decode OUT.ico
--check exits 1 when the committed logo differs from a fresh render (pixel by\npixel: PNG bytes legitimately differ between zlib builds).
"""
from __future__ import annotations

import argparse
import base64
import io
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
MASTER = ROOT / "app" / "rooted.ico"
OUTPUT = ROOT / "app" / "icons" / "rooted-logo.ico.b64"


def encode(data: bytes) -> str:
    text = base64.b64encode(data).decode("ascii")
    return "\n".join(text[i:i + 76] for i in range(0, len(text), 76)) + "\n"


def decode_to(target: Path, source: Path = OUTPUT) -> None:
    data = base64.b64decode("".join(source.read_text(encoding="ascii").split()))
    if data[:4] != b"\x00\x00\x01\x00":
        raise SystemExit(f"{source} is not an encoded .ico")
    if target.is_file() and target.read_bytes() == data:
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    tmp = target.with_suffix(target.suffix + ".tmp")
    tmp.write_bytes(data)
    tmp.replace(target)
SIZES = (16, 20, 24, 32, 40, 48, 64, 256)
DEFAULT_FG = (182, 233, 199)
DEFAULT_BG = (19, 25, 22)
SUPERSAMPLE = 4


def parse_color(value: str) -> tuple[int, int, int]:
    value = value.strip()
    if len(value) != 7 or value[0] != "#":
        raise argparse.ArgumentTypeError("colour must be #RRGGBB")
    return tuple(int(value[i:i + 2], 16) for i in (1, 3, 5))  # type: ignore[return-value]


def master_at(size: int):
    from PIL import Image
    with Image.open(MASTER) as icon:
        available = sorted(icon.info.get("sizes", {(256, 256)}))
        best = min((s for s in available if s[0] >= size), default=available[-1])
        icon.size = best
        image = icon.convert("RGBA")
    return image if image.size == (size, size) else image.resize((size, size), Image.LANCZOS)


def inside_rounded(x: float, y: float, n: float) -> bool:
    """Same geometry as the C++ 32px mask, in continuous coordinates of n."""
    k = n / 32.0
    lo, hi = 2.0 * k, 30.0 * k            # pixels 2..29 inclusive
    c_lo, c_hi, r = 9.5 * k, 22.5 * k, 7.0 * k
    if not (lo <= x < hi and lo <= y < hi):
        return False
    dx = c_lo - x if x < c_lo else (x - c_hi if x > c_hi else 0.0)
    dy = c_lo - y if y < c_lo else (y - c_hi if y > c_hi else 0.0)
    return dx * dx + dy * dy <= (r + 0.5 * k) ** 2


def tint(pixel: tuple[int, int, int, int], fg, bg) -> tuple[int, int, int, int]:
    r, g, b, a = pixel
    if a:
        lum = (r * 54 + g * 183 + b * 19) >> 8
        return tuple(int(c * 0.78 + lum * 0.22) for c in fg) + (a,)  # type: ignore[return-value]
    return bg + (255,)


def render_32_exact(fg, bg):
    from PIL import Image
    """Bit-for-bit the runtime algorithm (hard mask, no antialiasing)."""
    src = master_at(32)
    out = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
    for y in range(32):
        for x in range(32):
            rx = 9 - x if x < 9 else (x - 22 if x > 22 else 0)
            ry = 9 - y if y < 9 else (y - 22 if y > 22 else 0)
            if 2 <= x <= 29 and 2 <= y <= 29 and rx * rx + ry * ry <= 49:
                out.putpixel((x, y), tint(src.getpixel((x, y)), fg, bg))
    return out


def render(size: int, fg=DEFAULT_FG, bg=DEFAULT_BG):
    from PIL import Image
    if size == 32:
        return render_32_exact(fg, bg)
    big = size * SUPERSAMPLE
    src = master_at(big)
    out = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    px, sp = out.load(), src.load()
    for y in range(big):
        for x in range(big):
            if inside_rounded(x + 0.5, y + 0.5, big):
                px[x, y] = tint(sp[x, y], fg, bg)
    return out.resize((size, size), Image.LANCZOS)


def build(fg=DEFAULT_FG, bg=DEFAULT_BG) -> bytes:
    frames = [render(s, fg, bg) for s in SIZES]
    buf = io.BytesIO()
    largest = frames[-1]
    largest.save(buf, format="ICO", sizes=[(s, s) for s in SIZES], append_images=frames[:-1])
    return buf.getvalue()


def same_pixels(source: Path, fg=DEFAULT_FG, bg=DEFAULT_BG, tolerance: int = 1) -> bool:
    """Compare the committed logo with a fresh render by PIXELS, not bytes.

    The .ico frames are PNG-compressed, and zlib builds differ between
    platforms (e.g. Pillow wheels for Windows vs Linux), so the same image can
    be encoded into different bytes. A difference of at most `tolerance` per
    channel is accepted (rounding in resampling)."""
    from PIL import Image
    data = base64.b64decode("".join(source.read_text(encoding="ascii").split()))
    if data[:4] != b"\x00\x00\x01\x00":
        return False
    with Image.open(io.BytesIO(data)) as icon:
        if sorted(s[0] for s in icon.info.get("sizes", ())) != sorted(SIZES):
            return False
        for size in SIZES:
            icon.size = (size, size)
            have = icon.convert("RGBA").tobytes()
            want = render(size, fg, bg).convert("RGBA").tobytes()
            if len(have) != len(want) or any(abs(a - b) > tolerance for a, b in zip(have, want)):
                return False
    return True


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--fg", type=parse_color, default=DEFAULT_FG)
    ap.add_argument("--bg", type=parse_color, default=DEFAULT_BG)
    ap.add_argument("--output", type=Path, default=OUTPUT)
    ap.add_argument("--decode", type=Path, metavar="OUT.ico")
    args = ap.parse_args(argv)
    if args.decode:  # stdlib only: no Pillow needed on the build machine
        decode_to(args.decode, args.output)
        return 0
    if args.check:
        same = args.output.is_file() and same_pixels(args.output, args.fg, args.bg)
        print("logo up to date" if same else "logo is stale: run tools/make_icons.py")
        return 0 if same else 1
    text = encode(build(args.fg, args.bg))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(text, encoding="ascii", newline="\n")
    print(f"wrote {args.output} (sizes {', '.join(map(str, SIZES))})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
