"""Run only under a dedicated Xvfb. Tests the installed executable, never a user browser.

The fixture listens on 127.0.0.1 with a new port/token each run. All navigation
originates in normal UI actions; the native product has no automation switch.
"""
import argparse
from collections import Counter
from contextlib import nullcontext
from hashlib import sha256
from http.client import HTTPConnection, RemoteDisconnected
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
from threading import Thread
import time


def document(token, name):
    if name == "filter-check":
        return f"""<!doctype html><title>Network filter</title><script>
(async () => {{
  let ok = location.search === "?q=keep" && typeof window.cefQuery === "undefined";
  try {{
    ok &&= (await fetch("allowed.json", {{cache:"no-store"}})).ok;
    const response = await fetch("adsbygoogle.js", {{cache:"no-store"}});
    ok &&= response.ok && location.hash === "#exception";
  }} catch (_) {{
    ok &&= location.hash !== "#exception";
  }}
  fetch("/{token}/seen/filter-check/" + (ok ? "isolated" : "unexpected"), {{cache:"no-store"}});
}})();
</script>""".encode()
    if name in ("storage-write", "storage-read", "storage-empty"):
        return f"""<!doctype html><title>Website storage</title><script>
const mode = "{name}";
let ok = typeof window.cefQuery === "undefined" && typeof window.RootedUI === "undefined";
try {{
  const cookie = key => document.cookie.split("; ").includes(key+"=yes");
  const saved = () => localStorage.getItem("site") === "saved" && cookie("lasting");
  if (mode === "storage-read") {{
    ok &&= saved() && !cookie("session");
  }} else {{
    ok &&= localStorage.getItem("site") === null && !cookie("lasting") && !cookie("session");
    if (mode === "storage-write") {{
      document.cookie = "lasting=yes; Max-Age=3600; Path=/; SameSite=Strict";
      document.cookie = "session=yes; Path=/; SameSite=Strict";
      localStorage.setItem("site","saved");
      ok &&= saved() && cookie("session");
    }}
  }}
}} catch (_) {{ ok = false; }}
fetch("/{token}/seen/{name}/" + (ok ? "isolated" : "unexpected"), {{cache:"no-store"}});
</script>""".encode()
    frame = "" if name == "frame" else '<iframe src="frame" title="Subframe"></iframe>'
    if name in ("scale", "private-scale", "home", "private-home", "posted"):
        frame = '<link rel="stylesheet" href="scale.css"><div id="sample"></div>'
    if name == "home":
        frame += '<form method="post" action="posted"><button id="submit" type="submit">Test POST</button></form>'
    if name == "posted":
        frame = frame.replace('id="sample"', 'id="posted"')
    if name == "link-menu":
        frame = '<link rel="stylesheet" href="link.css"><a href="private-link">Open the isolated page</a>'
    return f'''<!doctype html><meta charset="utf-8"><title>Fixture {name}</title>
<h1>Page {name}</h1>{frame}<script>
// The context-menu test clicks empty page space, not a link. Report only
// trusted input and Chromium's navigation type, never any selected text.
if (window === top && "{name}" === "two") {{
  addEventListener("contextmenu", event => {{
    if (event.isTrusted && event.button === 2)
      fetch("/{token}/seen/two/context", {{cache:"no-store"}});
  }});
  if (performance.getEntriesByType("navigation")[0]?.type === "reload")
    fetch("/{token}/seen/two/reloaded", {{cache:"no-store"}});
}}
if (window === top && "{name}" === "link-menu") {{
  addEventListener("contextmenu", event => {{
    if (event.isTrusted && event.button === 2 && event.target instanceof HTMLAnchorElement)
      fetch("/{token}/seen/link-menu/context", {{cache:"no-store"}});
  }});
}}
addEventListener("pageshow", () => {{
  let isolated = typeof window.cefQuery === "undefined" &&
                 typeof window.cefQueryCancel === "undefined" &&
                 typeof window.RootedUI === "undefined";
  // Only the temporary loopback origin is touched. No cookie data or
  // storage values ever leave this document: the server receives a boolean.
  if (window === top) {{
    try {{
      const page = "{name}";
      const marker = page.startsWith("private-") ? "private" : "regular";
      const pristine = ["private-first", "private-again", "private-scale", "private-link"].includes(page);
      const key = "rootedFixture";
      const old = localStorage.getItem(key);
      const present = document.cookie.split("; ").find(s => s.startsWith(key + "="));
      if (pristine || (page === "one" && old === null && !present)) {{
        isolated &&= old === null && !present;
        document.cookie = key + "=" + marker + "; Path=/; SameSite=Strict";
        localStorage.setItem(key, marker);
      }}
      isolated &&= localStorage.getItem(key) === marker &&
                   document.cookie.split("; ").includes(key + "=" + marker);
    }} catch (_) {{ isolated = false; }}
  }}
  fetch("/{token}/seen/{name}/" + (isolated ? "isolated" : "unexpected"),
        {{cache:"no-store"}});
}});
</script>'''.encode()


# The sample is a fixed CSS area, the background covers the web viewport.
# Neither is a ROOTED palette colour.
SCALE_CSS = (b"html,body{margin:0;background:#d9edf4}h1{display:none}"
             b"#sample,#posted{width:240px;height:30px;background:#ac3674}#posted{background:#7c3602}"
             b"#submit{position:fixed;left:0;top:60px;width:100vw;height:calc(100vh - 60px);"
             b"background:#d9edf4;border:0}")


# No HTML auto-downloads and no product option to supply a saving path.
# The manual fixture requires an actual click and native Save As selection.
DOWNLOADS = b'''<!doctype html><meta charset="utf-8"><title>ROOTED local downloads</title>
<h1>ROOTED: local download test</h1>
<p>Click a link. Select a new name in the native dialog or cancel.</p>
<a href="sample.txt">Small plain text</a><br>
<a href="slow.txt">Slow plain text (pause / resume / cancel)</a>'''
BLOCK = b"ROOTED Linux local text fixture.\n" * 512
CHUNKS = {"sample.txt": 2, "slow.txt": 256}


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        self.server.seen["post"] += 1
        if (self.path != "/" + self.server.token + "/posted" or
                self.headers.get("Content-Length") != "0" or self.headers.get("Transfer-Encoding")):
            self.send_error(400)
            return
        self.page("posted")  # only an empty form on this disposable local origin

    def do_GET(self):
        prefix = "/" + self.server.token + "/"
        if not self.path.startswith(prefix):
            self.send_error(404)
            return
        name = self.path[len(prefix):]
        if name in ("home", "private-home", "draft", "posted", "one", "three", "private-first", "scale"):
            # Count even a request whose renderer never ran pageshow.
            self.server.seen["get/" + name] += 1
        if name.startswith("filter-check?"):
            self.server.seen["get/" + name] += 1
            self.page("filter-check")
            return
        if name in ("allowed.json", "adsbygoogle.js"):
            self.server.seen["get/" + name] += 1
            self.send_response(204)
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            return
        if name == "recover":
            # No response at all until the harness enables the explicit
            # retry. Chromium may repeat a connection before reporting EOF.
            if not self.server.allow_retry:
                self.server.seen["network-failure"] += 1
                self.close_connection = True
                return
            self.server.seen["allowed-get"] += 1
        if name == "private-link":
            self.server.seen["get/private-link"] += 1
            if self.headers.get("Referer") or self.headers.get("Cookie"):
                self.server.seen["private-link-leak"] += 1
        if name == "link.css":
            body = b"a{position:fixed;inset:30px 0 0;display:grid;place-items:center;background:#d9edf4}"
            self.send_response(200)
            self.send_header("Content-Type", "text/css")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if name == "scale.css":
            self.send_response(200)
            self.send_header("Content-Type", "text/css")
            self.send_header("Content-Length", str(len(SCALE_CSS)))
            self.end_headers()
            self.wfile.write(SCALE_CSS)
            return
        if name == "downloads":
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Security-Policy",
                             "default-src 'none'; base-uri 'none'; form-action 'none'")
            self.send_header("Content-Length", str(len(DOWNLOADS)))
            self.end_headers()
            self.wfile.write(DOWNLOADS)
            return
        if name in CHUNKS:
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=utf-8")
            self.send_header("Content-Disposition", f'attachment; filename="rooted-{name}"')
            self.send_header("Content-Length", str(len(BLOCK) * CHUNKS[name]))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.end_headers()
            try:
                for _ in range(CHUNKS[name]):
                    self.wfile.write(BLOCK)
                    if self.server.throttle and name == "slow.txt":
                        time.sleep(.10)
            except (BrokenPipeError, ConnectionResetError):
                pass  # a deliberate cancellation is a normal part of this fixture
            return
        if name == "redirect":
            self.send_response(302)
            self.send_header("Location", prefix + "two")
            self.end_headers()
            return
        if name.startswith("seen/"):
            self.server.seen[name] += 1
            self.send_response(204)
            self.end_headers()
            return
        if name not in ("one", "two", "three", "frame", "private-first", "private-next",
                        "private-again", "scale", "private-scale", "recover", "home", "private-home",
                        "link-menu", "private-link", "storage-write", "storage-read", "storage-empty"):
            self.send_error(404)
            return
        self.page(name)

    def page(self, name):
        body = document(self.server.token, name)
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Content-Security-Policy",
                         "default-src 'self'; script-src 'unsafe-inline'; object-src 'none'; base-uri 'none'")
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)


def xwd_frame(data):
    """Read xwd v7 TrueColor pixels from a single Xvfb test window, in memory."""
    if len(data) < 100:
        raise ValueError("Missing XWD header")
    hdr = struct.unpack_from(">25I", data)
    width, height = hdr[4:6]
    start = hdr[0] + hdr[19] * 12  # includes the name and XWDColor entries
    if (hdr[0] < 100 or hdr[1:4] != (7, 2, 24) or not 0 < width <= 4096 or
            not 0 < height <= 4096 or hdr[6] or hdr[7] not in (0, 1) or
            hdr[11:17] != (32, width * 4, 4, 0xff0000, 0xff00, 0xff) or
            len(data) != start + width * height * 4):
        raise ValueError("Expected Xvfb XWD v7 24-bit TrueColor ZPixmap")
    return width, height, memoryview(data)[start:], ">I" if hdr[7] else "<I"


def xwd_colors(data, content=False, *, chat=False):
    width, height, pixels, order = xwd_frame(data)
    if chat:
        # Default Xvfb DPR, 410-DIP dock, 100% UI. Exclude the header,
        # activity/stop row, blinking caret, composer and window borders.
        if width < 900 or height < 710:
            raise ValueError("Chat fixture needs the full initial window at DPR 1")
        for y in range(175, 485, 16):
            if any((color & 0xffffff) != 0xd9edf4 for (color,) in struct.iter_unpack(
                    order, pixels[(y * width + 32) * 4:(y * width + width - 440) * 4])):
                raise ValueError("Underlying loopback page changed")
        if chat == "controls":  # bottom toolbar, excluding the text area
            return Counter(rgb & 0xffffff for y in range(height - 54, height - 13)
                           for (rgb,) in struct.iter_unpack(order, pixels[
                               (y * width + width - 394) * 4:(y * width + width - 16) * 4]))
        return Counter(rgb & 0xffffff for y in range(175, 485) for (rgb,) in struct.iter_unpack(
            order, pixels[(y * width + width - 394) * 4:(y * width + width - 24) * 4]))
    if content:
        # Drop the entire strip/bookmarks bar, page title and left sidebar.
        # A changing star, favicon, hover, or focus ring must not pass alone.
        if width < 700 or height < 480:
            raise ValueError("Fixture window too small for content sampling")
        return Counter(rgb & 0xffffff
                       for y in range(200, height)
                       for (rgb,) in struct.iter_unpack(order, pixels[(y * width + 240) * 4:
                                                                     (y + 1) * width * 4]))
    return Counter(rgb & 0xffffff for (rgb,) in struct.iter_unpack(order, pixels))


def chrome_dock_insets(data, color=0xd9edf4):
    # The loopback fixture paints the full site a unique solid colour.
    # Scan its centerlines, away from the sample, URL controls and title.
    width, height, pixels, order = xwd_frame(data)
    unpack = struct.Struct(order).unpack_from
    horizontal = [x for x in range(width)
                  if unpack(pixels, 4 * (width * (height // 2) + x))[0] & 0xffffff == color]
    vertical = [y for y in range(height)
                if unpack(pixels, 4 * (width * y + width // 2))[0] & 0xffffff == color]
    if not horizontal or not vertical:
        return None
    return horizontal[0], vertical[0], width - 1 - horizontal[-1], height - 1 - vertical[-1]


def chat_ink(panel):
    # Bright text on the dark dock. Compare identical prompts with and
    # without Stop, not changes to a spinner, focus ring or page content.
    if panel[0xd9edf4] or panel[0x131916] < 20000:
        return None
    return sum(n for color, n in panel.items() if ((color >> 8) & 255) >= 140)


def library_delta(before, after):
    if not before or sum(before.values()) != sum(after.values()):
        raise ValueError("Missing or resized fixture content")
    return sum((before - after).values())


def library_changed(before, after):
    return library_delta(before, after) >= 3000


def library_restored(before, after):
    return library_delta(before, after) <= 128


def scale_matches(base, colors, width, percent, page_smaller=False):
    # At default Xvfb DPR a 240 x 30 CSS rectangle should stay at 7200
    # pixels while the trusted strip changes height. Ctrl+- is independent:
    # its -0.5 zoom level scales a two-dimensional area by 1/1.2.
    target = 6000 if page_smaller else 7200
    if not 6900 <= base[0xac3674] <= 7300 or abs(colors[0xac3674] - target) > 300:
        return False
    if width < 640 or base[0xd9edf4] < 100000 or sum(base.values()) != sum(colors.values()):
        return False

    def area(frame):
        return frame[0xd9edf4] + frame[0xac3674]

    strip = (90 * percent + 99) // 100
    return abs(area(base) - area(colors) - width * (strip - 90)) <= width * 2


def supports_wm_close(protocols):
    # Openbox may forcibly end a client that does not advertise a graceful
    # close protocol. Require the atom itself on one unambiguous property.
    match = re.fullmatch(r"WM_PROTOCOLS\(ATOM\)(?:\s*=\s*|:\s*protocols\s+)"
                         r"([A-Za-z0-9_]+(?:,\s*[A-Za-z0-9_]+)*)", protocols.strip())
    return bool(match and "WM_DELETE_WINDOW" in [v.strip() for v in match[1].split(",")])


def xwd_test():
    for msb in (0, 1):
        # XWD metadata is always network-order, pixels use server byte order.
        hdr = [104, 7, 2, 24, 3, 1, 0, msb, 32, 0, 32, 32, 12, 4,
               0xff0000, 0xff00, 0xff, 8, 256, 1, 3, 1, 0, 0, 0]
        blob = (struct.pack(">25I", *hdr) + b"win\0" + bytes(12) +
                struct.pack(">3I" if msb else "<3I", 0xff131916, 0x131916, 0x72539a))
        if xwd_colors(blob) != {0x131916: 2, 0x72539a: 1}:
            raise RuntimeError("Wrong XWD test palette")
        for bad in (blob[:99], blob[:-1], blob + b"x", bytes(len(blob))):
            try:
                xwd_colors(bad)
            except ValueError:
                continue
            raise RuntimeError("Invalid XWD image accepted")
        width, height = 700, 480
        hdr[4:6] = hdr[20:22] = [width, height]
        hdr[12] = width * 4
        header = struct.pack(">25I", *hdr) + b"win\0" + bytes(12)
        area = (width - 240) * (height - 200)
        row = bytes(240 * 4) + struct.pack(">I" if msb else "<I", 0x131916) * (width - 240)
        sample = xwd_colors(header + bytes(200 * width * 4) + row * (height - 200), True)
        if sample != {0x131916: area} or not library_restored(sample, sample):
            raise RuntimeError("Incorrect fixture content area")
        cursor = Counter({0x131916: area - 1, 0xffffff: 1})
        card = Counter({0x131916: area - 4000, 0xffffff: 4000})
        if (library_changed(sample, cursor) or not library_restored(sample, cursor) or
                not library_changed(sample, card) or library_restored(sample, card)):
            raise RuntimeError("Incorrect content change thresholds")
        hdr[4:6] = hdr[20:22] = [1080, 740]
        hdr[12] = 1080 * 4
        header = struct.pack(">25I", *hdr) + b"win\0" + bytes(12)
        pixel = struct.Struct(">I" if msb else "<I").pack
        dark = pixel(0x131916)
        page = pixel(0xd9edf4)
        sample = header + dark * 1080 * 20 + (dark * 30 + page * 1000 + dark * 50) * 680 + dark * 1080 * 40
        if chrome_dock_insets(sample) != (30, 20, 50, 40):
            raise RuntimeError("Incorrect XWD viewport insets")
        row = pixel(0xd9edf4) * 670 + pixel(0x131916) * 390 + pixel(0xedf1ec) * 20
        image = header + row * 175 + row[:-200] + pixel(0xedf1ec) * 50 + row * 564
        if (chat_ink(xwd_colors(image, chat=True)) != 26 or
                xwd_colors(image, chat="controls")[0xedf1ec] != 4 * 41):
            raise RuntimeError("Incorrect chat sampling area")


def fixture_test(server):
    xwd_test()
    for protocols, expected in (
            ("WM_PROTOCOLS(ATOM): protocols  WM_DELETE_WINDOW, WM_TAKE_FOCUS", True),
            ("WM_PROTOCOLS(ATOM) = WM_TAKE_FOCUS, WM_DELETE_WINDOW", True),
            ("WM_PROTOCOLS(ATOM): protocols  WM_TAKE_FOCUS", False),
            ("WM_PROTOCOLS(ATOM): protocols  _WM_DELETE_WINDOW", False),
            ("WM_PROTOCOLS(ATOM) = WM_DELETE_WINDOW_EXTRA", False),
            ("WM_PROTOCOLS: not found.", False), ("WM_DELETE_WINDOW", False), ("", False),
            ("WM_PROTOCOLS(STRING) = WM_DELETE_WINDOW", False),
            ("WM_PROTOCOLS(ATOM) = WM_DELETE_WINDOW\nWM_PROTOCOLS(ATOM) = OTHER", False)):
        if supports_wm_close(protocols) != expected:
            raise RuntimeError("Ambiguous window close protocol handling")

    def sample(height, pixels=7200):
        return Counter({0xd9edf4: 1080 * (740 - height) - pixels, 0xac3674: pixels, 0: 1080 * height})

    for scale, height in ((80, 72), (100, 90), (125, 113), (200, 180)):
        if (not scale_matches(sample(90), sample(height), 1080, scale) or
                not scale_matches(sample(90), sample(height, 6000), 1080, scale, True) or
                scale_matches(sample(90), sample(height, 6000), 1080, scale) or
                scale_matches(sample(90), sample(height + 10), 1080, scale)):
            raise RuntimeError("Wrong separation between UI and website scaling")
    conn = HTTPConnection(*server.server_address, timeout=4)
    for _ in range(2):
        conn.request("GET", "/" + server.token + "/recover")
        try:
            conn.getresponse()
        except RemoteDisconnected:
            continue
        raise RuntimeError("Failure fixture replied before a deliberate retry")
    if server.seen["network-failure"] != 2 or server.seen["allowed-get"]:
        raise RuntimeError("Failure fixture had an unexpected request count")
    server.allow_retry = True
    conn.request("GET", "/" + server.token + "/recover")
    recovered = conn.getresponse()
    if (recovered.status != 200 or recovered.read() != document(server.token, "recover") or
            server.seen["allowed-get"] != 1):
        raise RuntimeError("Fixture recovery did not deliver exactly one page")
    conn.request("GET", "/" + server.token + "/scale.css")
    response = conn.getresponse()
    if (response.status != 200 or response.getheader("Content-Type") != "text/css" or
            response.read() != SCALE_CSS):
        raise RuntimeError("Missing scale fixture stylesheet")
    for path, code in (("one", 200), ("frame", 200), ("redirect", 302),
                       ("two", 200), ("three", 200), ("scale", 200), ("private-scale", 200),
                       ("private-first", 200),
                       ("private-next", 200), ("private-again", 200), ("missing", 404)):
        conn.request("GET", "/" + server.token + "/" + path)
        result = conn.getresponse()
        body = result.read()
        if result.status != code or (code == 200 and b"typeof window.cefQuery" not in body):
            raise RuntimeError("Invalid local fixture: " + path)
        if path in ("scale", "private-scale") and b'href="scale.css"><div id="sample"' not in body:
            raise RuntimeError("Missing scale fixture")
        if path in ("one", "three", "private-first") and server.seen["get/" + path] != 1:
            raise RuntimeError("Invalid restore request counter")
        if path == "two" and not all(x in body for x in
                (b"event.isTrusted", b"/seen/two/context", b"/seen/two/reloaded")):
            raise RuntimeError("Missing context menu fixture")
        if code == 302 and result.getheader("Location") != "/" + server.token + "/two":
            raise RuntimeError("Unexpected redirect destination")
    for name in ("home", "private-home"):
        conn.request("GET", "/" + server.token + "/" + name)
        response = conn.getresponse()
        if (response.status != 200 or response.read() != document(server.token, name) or
                server.seen["get/" + name] != 1):
            raise RuntimeError("Invalid Home request counter")
    conn.request("POST", "/" + server.token + "/posted", body=b"")
    response = conn.getresponse()
    if response.status != 200 or response.read() != document(server.token, "posted") or server.seen["post"] != 1:
        raise RuntimeError("Invalid local POST result")
    conn.request("GET", "/" + server.token + "/posted")
    response = conn.getresponse()
    response.read()
    if response.status != 404 or server.seen["get/posted"] != 1:
        raise RuntimeError("A POST result cannot be fetched as a GET")
    conn.request("GET", "/" + server.token + "/downloads")
    result = conn.getresponse()
    if result.status != 200 or result.read() != DOWNLOADS:
        raise RuntimeError("Download fixture index unavailable")
    for name, chunks in CHUNKS.items():
        conn.request("GET", "/" + server.token + "/" + name)
        result = conn.getresponse()
        data = result.read()
        if (result.status != 200 or data != BLOCK * chunks or
                result.getheader("Content-Disposition") != f'attachment; filename="rooted-{name}"' or
                result.getheader("Content-Length") != str(len(data))):
            raise RuntimeError("Invalid local text fixture")
    conn.close()
    print("PASS loopback fixture routes, GET/empty POST, interruption/recovery and plain-text attachments (no browser)")


def run(pilot, locale, server, home, local_profile=False, private_window=False,
        web_menu=False, main_menu=False, settings=False, design=False, design_profile=False,
        live_data=False, ui_scale=False, page_error=False,
        confirm_close=False, confirm_wm_close=False, last_tab_close=False, ui_prefs_profile=False,
        home_key=False, first_run=False, restore_tabs=False, chat_fixture=False, design_dock=False,
        desktop_link=False, private_link=False, site_data=False, shields=False):
    env = dict(os.environ, HOME=home, XDG_RUNTIME_DIR=home + "/runtime",
               XDG_CONFIG_HOME=home + "/config", XDG_CACHE_HOME=home + "/cache",
               XDG_DATA_HOME=home + "/data", XDG_STATE_HOME=home + "/state")
    os.mkdir(env["XDG_RUNTIME_DIR"], mode=0o700)
    state = Path(env["XDG_STATE_HOME"]) / "rooted-linux-pilot" / "profile-v1" / "state.json"
    appearance = state.with_name("appearance-v1.json")
    prefs = state.with_name("ui-prefs-v1.json")
    command = [str(pilot), "--browse", "--ozone-platform=x11"]
    if local_profile or site_data or shields:
        command.append("--local-profile")
    if site_data:
        command.append("--keep-site-data")
    if chat_fixture:
        command.append("--chat-fixture")
    initial_env = dict(env, XDG_STATE_HOME=home + "/first-state")
    # Omit the application locale only for an automatic first-run offer.
    remembered = [*command, "--locale=" + locale, "--remember-tabs"]
    base = "http://127.0.0.1:" + str(server.server_port) + "/" + server.token + "/"
    if first_run:
        proc = subprocess.Popen(command, env=initial_env)
    elif restore_tabs:
        proc = subprocess.Popen(remembered, env=initial_env)
    else:
        startup = ["--", base + "one"] if desktop_link else []
        proc = subprocess.Popen([*command, "--locale=" + locale, *startup], env=env)

    def tool(*args, required=True):
        return subprocess.run(["xdotool", *args], stdout=subprocess.PIPE, text=True,
                              check=required, timeout=4).stdout.strip()

    def wait(check, label, seconds=8):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            if proc.poll() is not None:
                raise RuntimeError(f"ROOTED exited {proc.returncode} before {label}")
            if any(key.endswith("/unexpected") for key in server.seen.copy()):
                raise RuntimeError("A loopback document observed a native bridge")
            result = check()
            if result:
                return result
            time.sleep(.05)
        raise RuntimeError(f"Timeout waiting for {label}: {server.seen!r}")

    def window(private=False, exclude=None):
        suffix = " [|] (Private|Приватно)" if private else ""
        matches = tool("search", "--onlyvisible", "--all", "--pid", str(proc.pid),
                       "--name", "^ROOTED Browser [|] Linux" + suffix + "$",
                       required=False).splitlines()
        matches = [match for match in matches if match != exclude]
        return matches[0] if len(matches) == 1 else None

    def focus(target):
        nonlocal wid
        wid = target
        if tool("getwindowpid", wid) != str(proc.pid):
            raise RuntimeError("Unexpected browser window")
        tool("windowfocus", "--sync", wid)
        wait(lambda: tool("getwindowfocus", "-f") == wid, "input focus")

    def send(*args):
        # No inputs may leave this disposable process's own window.
        if tool("getwindowpid", wid) != str(proc.pid) or tool("getwindowfocus", "-f") != wid:
            raise RuntimeError("Lost the fixture window; refusing to type")
        tool(*args)

    def key(name):
        send("key", "--clearmodifiers", name)

    def navigate(path):
        key("ctrl+l")
        time.sleep(.20)
        key("ctrl+a")
        send("type", "--clearmodifiers", "--delay", "8", base + path)
        key("Return")

    def expect(page, action, label):
        top = "seen/" + page + "/isolated"
        count = server.seen[top]
        action()
        wait(lambda: server.seen[top] > count, label)

    def check_web_menu():
        # This fixture runs on its own Xvfb. Fail closed on a focus change:
        # do not send input to an arbitrary popup or fall back to Ctrl+R.
        geometry = tool("getwindowgeometry", "--shell", wid)
        size = dict(line.split("=", 1) for line in geometry.splitlines()
                    if line.startswith(("WIDTH=", "HEIGHT=")))
        width, height = int(size["WIDTH"]), int(size["HEIGHT"])
        if width < 700 or height < 480:
            raise RuntimeError("Fixture window too small for the page target")
        before = server.seen.copy()
        send("mousemove", "--window", wid, str(width * 3 // 4), str(height * 2 // 3))
        send("click", "3")
        wait(lambda: server.seen["seen/two/context"] > before["seen/two/context"],
             "trusted web right click")
        key("End")  # Reload is the last item in both locales.
        expect("two", lambda: key("Return"), "menu reload in isolated page")
        wait(lambda: server.seen["seen/two/reloaded"] > before["seen/two/reloaded"],
             "navigation type reload")

    def check_private_link():
        original = wid
        key("ctrl+t")
        expect("link-menu", lambda: navigate("link-menu"), "ordinary page with an explicit link")
        geometry = tool("getwindowgeometry", "--shell", wid)
        size = dict(line.split("=", 1) for line in geometry.splitlines()
                    if line.startswith(("WIDTH=", "HEIGHT=")))
        x, y = int(size["WIDTH"]) // 2, int(size["HEIGHT"]) // 2
        before = server.seen["seen/link-menu/context"]
        send("mousemove", "--window", wid, str(x), str(y))
        send("click", "3")
        wait(lambda: server.seen["seen/link-menu/context"] > before, "web link context menu")
        key("Home")
        key("Down")  # second item: open in private window, in either locale
        key("Return")
        child = wait(lambda: window(True), "separate private browser window", 15)
        front(child)
        wait(lambda: server.seen["seen/private-link/isolated"] == 1, "isolated direct link")
        if server.seen["get/private-link"] != 1 or server.seen["private-link-leak"]:
            raise RuntimeError("The private link was reopened or sent a cookie or referrer")
        key("ctrl+shift+w")
        wait(lambda: not window(True), "private link window closed")
        front(original)
        expect("link-menu", lambda: key("ctrl+r"), "ordinary source and storage unchanged")
        key("ctrl+w")
        expect("two", lambda: key("ctrl+r"), "return from private link test")

    def check_main_menu():
        # A real keyboard selection must create the private window; there is
        # no fallback to the Ctrl+Shift+N accelerator or privileged script.
        original = wid
        key("F10")
        time.sleep(.8)
        key("Escape")
        time.sleep(.2)
        key("F10")
        time.sleep(.6)
        key("Down")
        key("Down")
        key("Return")
        child = wait(lambda: window(True), "third menu item: private window", 15)
        focus(child)
        expect("private-first", lambda: navigate("private-first"), "menu private page")
        key("ctrl+shift+w")
        wait(lambda: not window(True), "menu child dismissed")
        focus(original)
        expect("two", lambda: key("ctrl+r"), "ordinary window after F10 menu")

    def close_extra_tab():
        # Scenarios that opened a single auxiliary tab should leave only
        # the initial one before requesting ordinary, unprompted shutdown.
        key("ctrl+w")
        time.sleep(.35)

    def open_settings():
        key("F10")
        time.sleep(.8)
        key("End")
        key("Return")
        time.sleep(.9)

    def check_settings():
        # Both pages must already be open at the time of the first change.
        # Operate strictly via the installed UI. The test has no RPC or way
        # to write settings, and only reads its own store after a clean quit.
        original = wid
        key("ctrl+n")
        other = wait(lambda: window(exclude=original), "second ordinary window", 15)
        focus(other)
        open_settings()
        focus(original)
        open_settings()
        key("End" if locale == "en-US" else "Home")
        time.sleep(.45)
        key("Tab")
        key("End")  # Brave, not the default DuckDuckGo
        time.sleep(.45)
        key("Tab")
        key("space")  # Hide the bookmarks bar
        time.sleep(.45)
        focus(other)
        key("Tab")
        key("Up")  # Brave -> Bing only if this existing window updated
        time.sleep(.45)
        key("Tab")
        key("space")  # Show again (a stale switch would hide it)
        time.sleep(.45)
        close_extra_tab()
        key("ctrl+shift+w")
        wait(lambda: window() == original, "second ordinary window closed")
        focus(original)
        key("ctrl+w")
        time.sleep(.35)
        expect("two", lambda: key("ctrl+r"), "ordinary page after settings")

    def front(target):
        focus(target)
        tool("windowraise", wid)

    def window_pixels():
        # Only this process, its ephemeral HOME and dedicated Xvfb. Do not
        # capture the root window, save a screenshot or inject any IPC.
        if tool("getwindowpid", wid) != str(proc.pid) or tool("getwindowfocus", "-f") != wid:
            raise RuntimeError("Lost the fixture window; refusing to read pixels")
        return subprocess.run(["xwd", "-id", wid, "-silent", "-nobdrs"],
                              capture_output=True, check=True, timeout=4).stdout

    def window_colors(content=False, *, chat=False):
        return xwd_colors(window_pixels(), content, chat=chat)

    def check_chat():
        expect("scale", lambda: navigate("scale"), "isolated chat control page")
        wait(lambda: window_colors()[0xac3674] == 7200, "default page scale")
        before = server.seen.copy()
        send("mousemove", "--window", wid, "5", "5")  # avoid any button hover

        def closed():
            return window_colors(chat=True)[0xd9edf4] == 370 * 310

        def panel():
            colors = window_colors(chat=True)
            return colors if chat_ink(colors) is not None else None

        def open_dock():
            wait(closed, "full-width loopback page")
            key("ctrl+shift+a")
            wait(lambda: (chat_ink(window_colors(chat=True)) or 0) > 200, "local chat content")
            time.sleep(1.1)  # wait out the shared staggered welcome animation
            return wait(panel, "stable demo dock")

        def pristine(colors):
            # The small shared hero glyph rotates even while idle.
            return colors and library_delta(empty, colors) < 700

        def submit():
            def send_area():
                return window_colors(chat="controls")[0xedf1ec]

            wait(lambda: send_area() < 200, "disabled Send")
            for line in range(4):
                if line:
                    key("shift+Return")
                send("type", "--clearmodifiers", "--delay", "5", "w" * 19)
                # Do not press Enter unless typing actually enabled the
                # 28px white Send button inside the dock, not the address bar.
                if not line:
                    wait(lambda: send_area() > 350, "typed text inside chat")
            key("Return")

        empty = open_dock()
        submit()
        key("Escape")  # Stop during the native 1200 ms delay, not Close
        time.sleep(1.65)
        stopped = panel()
        if not stopped or chat_ink(stopped) < 900 or not library_changed(empty, stopped):
            raise RuntimeError("No visible user message after Stop")
        key("Escape")
        if not pristine(open_dock()):
            raise RuntimeError("Conversation survived Close")
        submit()
        wait(lambda: (chat_ink(window_colors(chat=True)) or 0) > chat_ink(stopped) + 900,
             "extra echo text beyond the stopped control")
        submit()
        key("ctrl+shift+a")  # discard another pending reply, then reopen
        open_dock()
        time.sleep(1.65)
        if not pristine(panel()) or server.seen != before:
            raise RuntimeError("Late echo, stale transcript or unexpected page request")
        key("Escape")
        wait(closed, "page width restored")

    def check_first_run():
        nonlocal proc, wid
        directory = Path(initial_env["XDG_STATE_HOME"]) / "rooted-linux-pilot" / "profile-v1"
        profile = directory / "state.json"
        palette = directory / "appearance-v1.json"
        seen = server.seen.copy()

        def wizard():
            matches = tool("search", "--onlyvisible", "--all", "--pid", str(proc.pid),
                           "--name", "^ROOTED Browser [|] Linux [|] Welcome$",
                           required=False).splitlines()
            return matches[0] if len(matches) == 1 else None

        def begin(light=False):
            front(wait(wizard, "first-run language choice", 15))
            foreground = 0x25262a if light else 0xf2f3f5
            wait(lambda: window_colors()[foreground] > 2000, "visible first-run controls")
            time.sleep(.35)
            if window() or window(True):
                raise RuntimeError("A normal or private browser appeared behind first run")

        def russian_light():
            begin()
            key("Down")  # en-US -> ru-RU
            time.sleep(.35)
            language = window_colors()
            key("Return")
            time.sleep(.35)
            wait(lambda: library_changed(language, window_colors()), "theme step")
            key("Right")  # dark -> light
            wait(lambda: window_colors()[0x25262a] > 2000, "light theme preview")
            if wizard() != wid or any(directory.iterdir()):
                raise RuntimeError("Preview left setup or wrote profile data")

        def stop():
            if proc.wait(timeout=12) != 0:
                raise RuntimeError("First-run fixture did not exit cleanly")

        def saved():
            # Read only this script's throwaway profile, after its process exits.
            if set(directory.iterdir()) != {profile, palette}:
                raise RuntimeError("Unexpected first-run files")
            return [(file.stat().st_ino, file.stat().st_mtime_ns, file.read_bytes())
                    for file in (profile, palette)]

        russian_light()
        key("Tab")  # the cancel button follows the checked radio
        key("Return")
        stop()
        if any(directory.iterdir()):
            raise RuntimeError("Cancelled first run persisted a draft")

        proc = subprocess.Popen(command, env=initial_env)
        russian_light()
        first_window = wid
        key("Return")
        wait(lambda: window() == first_window and not wizard(), "same window after welcome", 15)
        front(first_window)
        wait(lambda: window_colors()[0xf3f5ef] > 4000, "ordinary light start page")
        key("ctrl+shift+n")
        front(wait(lambda: window(True), "private start without welcome", 15))
        if wizard() or tool("getwindowname", wid) != "ROOTED Browser | Linux | Приватно":
            raise RuntimeError("Private launch did not use the selected language")
        wait(lambda: window_colors()[0x131916] > 4000, "independent dark private start page")
        key("ctrl+shift+w")
        wait(lambda: not window(True), "private closed")
        front(first_window)
        if any(directory.iterdir()):
            raise RuntimeError("Profile was written before normal exit")
        key("ctrl+shift+w")
        stop()
        initial = saved()
        data = json.loads(initial[0][-1])
        if (data["locale"] != "ru-RU" or data["history"] or data["bookmarks"] or
                json.loads(initial[1][-1]) != {"schema": 1, "theme": "light", "accent": "mint"}):
            raise RuntimeError("First-run choices did not survive ordinary exit")

        proc = subprocess.Popen(command, env=initial_env)
        front(wait(window, "automatic setup skipped for existing profile", 15))
        wait(lambda: window_colors()[0xf3f5ef] > 4000, "reopened light start page")
        key("ctrl+shift+w")
        stop()
        before = saved()
        proc = subprocess.Popen([*command, "--welcome"], env=initial_env)
        begin(light=True)
        key("Up")  # draft English over the existing Russian setting
        time.sleep(.35)
        key("Return")
        time.sleep(.5)
        key("Escape")
        stop()
        if before != saved():
            raise RuntimeError("Cancelled explicit setup rewrote the existing profile")

        temporary = [arg for arg in command if arg != "--local-profile"]
        proc = subprocess.Popen([*temporary, "--welcome", "--locale=en-US"], env=initial_env)
        begin()
        key("ctrl+shift+w")
        stop()
        if saved() != before or server.seen != seen:
            raise RuntimeError("Temporary setup changed stored data or contacted the fixture")
        # Run the ordinary explicit-locale profile contract in a second,
        # pristine directory. It must not be interrupted by setup.
        proc = subprocess.Popen([*command, "--locale=" + locale], env=env)

    def check_restore():
        nonlocal proc, wid
        directory = Path(initial_env["XDG_STATE_HOME"]) / "rooted-linux-pilot" / "profile-v1"
        snapshot = directory / "session-v1.json"

        def counts():
            return tuple(server.seen[k] for k in
                         ("get/one", "get/home", "get/three", "get/private-first", "get/posted", "post"))

        def unchanged(expected):
            time.sleep(.50)
            if counts() != expected:
                raise RuntimeError("A saved address was loaded without that tab being selected")

        def receipt():
            # Only after clean exit, and only the disposable fixture file.
            stamp = snapshot.stat()
            if stamp.st_mode & 0o777 != 0o600:
                raise RuntimeError("Unexpected saved list permissions")
            return stamp.st_ino, stamp.st_mtime_ns, snapshot.read_bytes()

        def assert_order():
            data = json.loads(receipt()[-1])
            rows = data.get("tabs", [])
            if (set(data) != {"schema", "tabs"} or data["schema"] != 1 or len(rows) != 3 or
                    rows[2] != {"local": "history"} or
                    [row.get("get") for row in rows[:2]] != [base + "one", base + "home"] or
                    any(set(row) != {"get", "at", "n"} or row["at"] <= 0 or row["n"] <= 0
                        for row in rows[:2])):
                raise RuntimeError("Saved a private, earlier, POST or unsupported tab, or changed order")

        def shutdown():
            if proc.wait(timeout=12) != 0:
                raise RuntimeError("Restore fixture did not exit cleanly")

        def close_group():
            key("ctrl+shift+w")
            wait(lambda: window_colors()[0x963b33] > 640, "multi-tab close confirmation", 12)
            time.sleep(.3)
            key("Tab")
            key("Return")

        def offered():
            # Only the session prompt puts a large primary action at the
            # top of this start page. The card has its button near center.
            return window_colors()[0xb6e9c7] - window_colors(True)[0xb6e9c7] > 1300

        def launch(offer, enabled=True):
            nonlocal proc
            flags = remembered if enabled else [*command, "--locale=" + locale]
            proc = subprocess.Popen(flags, env=initial_env)
            front(wait(window, "reopened local profile", 15))
            if offer:
                wait(offered, "visible offer above the start page", 12)
                time.sleep(.35)
            else:
                wait(lambda: window_colors()[0x131916] > 4000, "ordinary start")
                time.sleep(.55)
                if offered():
                    raise RuntimeError("Unexpected session offer")

        # Save the second ordinary window while another private one lives.
        front(wait(window, "new ordinary window", 15))
        first = wid
        expect("one", lambda: navigate("one"), "fresh fixture origin")
        expect("three", lambda: navigate("three"), "first window only")
        key("ctrl+n")
        front(wait(lambda: window(exclude=first), "second ordinary window", 15))
        last = wid
        expect("one", lambda: navigate("one"), "first saved GET")
        key("ctrl+t")
        time.sleep(.5)
        expect("home", lambda: navigate("home"), "second saved GET")
        key("ctrl+t")
        time.sleep(.5)
        expect("home", lambda: navigate("home"), "form in an additional tab")
        wait(lambda: window_colors()[0xac3674] > 6000, "local form displayed")
        send("mousemove", "--window", wid, "360", "280")
        expect("posted", lambda: send("click", "1"), "POST excluded from the saved list")
        key("ctrl+h")
        time.sleep(.65)
        key("ctrl+shift+n")
        front(wait(lambda: window(True), "private window during capture", 15))
        private = wid
        expect("private-first", lambda: navigate("private-first"), "private site excluded from capture")
        front(first)
        key("ctrl+shift+w")
        wait(lambda: window() == last, "closing earlier ordinary window")
        front(last)
        close_group()
        wait(lambda: not window(), "last ordinary window closed")
        front(private)
        if snapshot.exists():
            raise RuntimeError("Saved the list before an orderly application shutdown")
        key("ctrl+shift+w")
        shutdown()
        assert_order()
        original, before = receipt(), counts()
        if before != (2, 2, 1, 1, 0, 1):
            raise RuntimeError("Unexpected initial GET/POST counts")

        # Two kinds of explicit decline, and a launch without the flag.
        for choice in ("Escape", "Return", None):
            launch(choice is not None, choice is not None)
            if choice:
                key(choice)
                wait(lambda: not offered(), "declined restore without replacing start")
            unchanged(before)
            key("ctrl+shift+w")
            shutdown()
            if receipt() != original or counts() != before:
                raise RuntimeError("Decline or a flagless launch changed the saved list")

        launch(True)
        key("Tab")  # the default is Not now
        key("Return")
        wait(lambda: window_colors(True)[0xb6e9c7] > 1300, "local placeholder, no initial GET", 12)
        unchanged(before)
        key("ctrl+3")  # local history, not a network selection
        wait(lambda: window_colors(True)[0xb6e9c7] < 1000, "restored history tab")
        unchanged(before)
        expect("one", lambda: key("ctrl+1"), "one explicit GET of the first address")
        after = (3, 2, 1, 1, 0, 1)
        key("ctrl+1")
        unchanged(after)
        expect("home", lambda: key("ctrl+2"), "one explicit GET of the second address")
        wait(lambda: window_colors()[0xac3674] > 6000, "second restored website")
        after = (3, 3, 1, 1, 0, 1)
        unchanged(after)
        close_group()
        shutdown()
        assert_order()

        # Keep future versions and malformed data byte-for-byte. This is
        # the only file modified by the test, in its own disposable folder.
        for value in (b'{"schema":2,"tabs":[]}', b'{"schema":1,"tabs":['):
            snapshot.write_bytes(value)
            unsupported = receipt()
            launch(False)
            unchanged(after)
            key("ctrl+shift+w")
            shutdown()
            if receipt() != unsupported or counts() != after:
                raise RuntimeError("Wrong-version or invalid list was rewritten or used")
        # Keep the existing no-autoload profile tests in a separate profile.
        proc = subprocess.Popen([*command, "--locale=" + locale], env=env)

    def check_home():
        original = wid

        def counts():
            return tuple(server.seen[name] for name in
                         ("get/home", "get/private-home", "get/draft", "get/posted", "post"))

        def on_start():
            colors = window_colors()
            return not colors[0xac3674] and colors[0x131916] > 4000

        def go_home(omnibox):
            wait(lambda: window_colors()[0xac3674] > 6000, "visible GET before Home")
            before = counts()
            if omnibox:
                key("ctrl+l")
                time.sleep(.25)
                key("ctrl+a")
                send("type", "--clearmodifiers", "--delay", "8", base + "draft")
            else:
                # 90 px strip, then the first 30 px of non-interactive art.
                # The only form control starts 60 px below the strip.
                send("mousemove", "--window", wid, "125", "106")
                send("click", "1")
            key("alt+Home")
            wait(on_start, "local Home without a web view")
            key("alt+Home")  # idempotent, never append a tab
            time.sleep(.45)
            if not on_start() or counts() != before:
                raise RuntimeError("Home navigated without an explicit Back")

        def go_back(private):
            page = "private-home" if private else "home"
            before = list(counts())
            before[1 if private else 0] += 1
            expect(page, lambda: key("alt+Left"), "one explicit return to the source")
            wait(lambda: window_colors()[0xac3674] > 6000, "restored web content")
            key("alt+Left")
            time.sleep(.4)
            if list(counts()) != before:
                raise RuntimeError("Back repeated, crossed windows or submitted an unconfirmed URL")

        key("ctrl+t")
        time.sleep(.4)
        expect("home", lambda: navigate("home"), "direct GET for Home")
        go_home(False)
        key("ctrl+Tab")
        time.sleep(.25)
        expect("two", lambda: key("ctrl+r"), "previous tab remains beside Home")
        key("ctrl+Tab")
        wait(on_start, "same two tabs, no extra start tab")
        go_back(False)
        go_home(True)
        before = counts()
        key("ctrl+shift+n")
        front(wait(lambda: window(True), "isolated Home window", 15))
        expect("private-first", lambda: navigate("private-first"), "fresh private origin")
        expect("private-home", lambda: navigate("private-home"), "direct private GET")
        go_home(False)
        go_back(True)
        key("ctrl+shift+w")
        wait(lambda: not window(True), "private Home window closed")
        front(original)
        wait(on_start, "ordinary Home was not consumed by private Back")
        if counts()[0] != before[0]:
            raise RuntimeError("Unrequested normal GET from private window")
        go_back(False)
        go_home(False)
        before = counts()
        expect("three", lambda: navigate("three"), "discard the pending return on new input")
        key("alt+Left")
        time.sleep(.5)
        if counts() != before:
            raise RuntimeError("A replaced Home return was replayed")
        expect("home", lambda: navigate("home"), "local form")
        wait(lambda: window_colors()[0xac3674] > 6000, "local form displayed")
        send("mousemove", "--window", wid, "360", "280")
        expect("posted", lambda: send("click", "1"), "one user-submitted empty local form")
        wait(lambda: window_colors()[0x7c3602] > 6000, "POST result before Home")
        before = counts()
        key("alt+Home")
        time.sleep(.65)
        if (counts() != before or before[-1] != 1 or before[2:4] != (0, 0) or
                window_colors()[0x7c3602] < 6000):
            raise RuntimeError("Alt+Home replaced or resubmitted a POST")
        close_extra_tab()
        expect("two", lambda: key("ctrl+r"), "original tab after the Home checks")

    def check_ui_prefs(stage):
        # Keyboard input and visible pixels only. Never read the real profile
        # or bypass the normal last-tab command to cause a clean shutdown.
        original = wid

        def expect_prompt():
            wait(lambda: window_colors()[0x131916] > 4000, "new tab before last-tab action")
            if window_colors()[0x963b33] > 640:
                raise RuntimeError("Unexpected pending last-tab question")
            key("ctrl+w")
            wait(lambda: window_colors()[0x963b33] > 640, "default last-tab confirmation", 12)
            time.sleep(.3)

        if stage == "unsupported":
            expect_prompt()
            key("Escape")
            wait(lambda: window_colors()[0x963b33] < 100, "cancel after invalid setting")
        open_settings()
        key("Tab")  # language -> search
        key("Tab")  # enabled bookmarks bar
        if stage == "saved":
            wait(lambda: window_colors()[0xb6e9c7] > 950, "restored 200% switch")
        else:
            wait(lambda: 180 < window_colors()[0xb6e9c7] < 950, "default scale switch")
            key("Tab")
            key("End")  # 200%
            time.sleep(.65)
            key("shift+Tab")
            wait(lambda: window_colors()[0xb6e9c7] > 950, "updated 200% switch")
            key("Tab")
            key("Tab")
            key("End")  # Keep, left in memory if the file is unsupported
            if stage == "first":
                key("Up")  # Close
            time.sleep(.65)
        close_extra_tab()
        if stage == "first":
            expect("two", lambda: key("ctrl+r"), "original page after settings")
            key("ctrl+shift+n")
            front(wait(lambda: window(True), "private preferences window", 15))
            expect_prompt()  # ordinary Close must not suppress this question
            key("Tab")
            key("Return")
            wait(lambda: not window(True), "close private preferences window")
            front(original)

    def check_last_tab_close():
        original = wid
        key("ctrl+n")
        child = wait(lambda: window(exclude=original), "single-tab window", 15)
        front(child)

        def prompt():
            return window_colors()[0x963b33] > 640

        def ask():
            if prompt():
                raise RuntimeError("Stale prompt before the last-tab request")
            key("ctrl+w")
            wait(prompt, "last-tab question", 12)
            time.sleep(.3)
            if not prompt():
                raise RuntimeError("Last-tab question disappeared")

        # The settings control is in a different, already open ordinary
        # window. Use no test IPC. Confirm is the Windows default.
        expect("scale", lambda: navigate("scale"), "last-tab web sample")
        wait(lambda: window_colors()[0xac3674] > 6000, "visible source tab")
        ask()
        key("Return")
        wait(lambda: not prompt(), "last-tab default cancel")
        expect("scale", lambda: key("ctrl+r"), "same tab after cancel")
        front(original)
        open_settings()
        for _ in range(4):  # language -> provider -> bar -> UI scale -> last tab
            key("Tab")
        key("End")  # Keep
        time.sleep(.6)
        front(child)
        wait(lambda: window_colors()[0xac3674] > 6000, "web sample before replacement")
        key("ctrl+F4")  # same command via the alternate shortcut

        def replaced():
            screen = window_colors()
            return not screen[0xac3674] and screen[0x131916] > 4000 and screen[0x963b33] < 100

        wait(replaced, "new-tab replacement in the same window")
        expect("three", lambda: navigate("three"), "usable replacement")
        front(original)
        key("Up")  # Keep -> Close
        time.sleep(.6)
        front(child)
        key("ctrl+w")
        wait(lambda: window() == original, "close ordinary window without a prompt")

        # An ordinary Close preference must not suppress a private prompt.
        front(original)
        key("ctrl+shift+n")
        private = wait(lambda: window(True), "new private window for last-tab mode", 15)
        front(private)
        expect("private-first", lambda: navigate("private-first"), "isolated last-tab window")
        ask()
        key("Tab")
        key("Return")
        wait(lambda: not window(True), "confirmed private last-tab close")
        front(original)
        close_extra_tab()
        expect("two", lambda: key("ctrl+r"), "first window survived other tab closures")

    def check_confirm_close():
        original = wid
        key("ctrl+n")
        child = wait(lambda: window(exclude=original), "window for close prompt", 15)
        front(child)
        key("ctrl+t")
        time.sleep(.45)
        expect("three", lambda: navigate("three"), "second tab in target window")
        send("mousemove", "--window", wid, "6", "6")

        def request():
            if not confirm_wm_close:
                key("ctrl+shift+w")
                return
            # Only an explicit, protocol-aware request in the manual CI
            # fixture. Never use a destructive xdotool window command.
            def owned_active():
                return (proc.poll() is None and wid == child and
                        tool("getwindowpid", wid) == str(proc.pid) and
                        tool("getwindowfocus", "-f") == wid and tool("getactivewindow") == wid)
            if not owned_active():
                raise RuntimeError("Not the active test window")
            protocols = subprocess.check_output(["xprop", "-id", wid, "WM_PROTOCOLS"],
                                                env=dict(os.environ, LC_ALL="C"),
                                                text=True, timeout=3)
            if not supports_wm_close(protocols) or not owned_active():
                raise RuntimeError("Refusing close without WM_DELETE_WINDOW and verified ownership")
            key("alt+F4")

        def prompt():
            # The fixed danger fill is not used on the loopback fixture.
            return window_colors()[0x963b33] > 640

        def show():
            request()
            wait(prompt, "confirmation controls", 12)
            time.sleep(.3)  # allow deferred focus assignment after the receipt
            if not prompt():
                raise RuntimeError("Confirmation vanished before a decision")

        if prompt():
            raise RuntimeError("Confirmation already present before close")
        show()
        key("Return")  # default is Cancel
        wait(lambda: not prompt(), "default cancel")
        expect("three", lambda: key("ctrl+r"), "active tab after default cancel")
        show()
        show()  # requesting close again must not count as accepting
        key("Escape")
        wait(lambda: not prompt(), "cancel repeated request")
        expect("three", lambda: key("ctrl+r"), "active tab after Escape")
        show()
        key("Tab")
        key("Return")
        wait(lambda: window() == original, "only the confirmed window closed")
        front(original)
        expect("two", lambda: key("ctrl+r"), "original window after confirmation")

    def check_page_error():
        # Read only the test window's content. The shared mint primary
        # action is much larger than a focus ring, caret or tab-strip star.
        def card():
            return window_colors(True)[0xb6e9c7] > 1800

        key("ctrl+t")
        time.sleep(.45)
        send("mousemove", "--window", wid, "5", "5")
        navigate("recover")
        wait(lambda: server.seen["network-failure"], "local GET interruption")
        wait(card, "visible ROOTED error action")
        key("ctrl+shift+Tab")
        wait(lambda: not card(), "card hidden on another tab")
        expect("two", lambda: key("ctrl+r"), "other tab is still a web page")
        attempts = server.seen["network-failure"]
        key("ctrl+Tab")
        wait(card, "failed tab selected again")
        time.sleep(.3)
        if server.seen["network-failure"] != attempts or server.seen["allowed-get"]:
            raise RuntimeError("Tab selection retried the interrupted request")
        server.allow_retry = True
        expect("recover", lambda: key("Return"), "single explicit GET retry")
        wait(lambda: not card(), "error card replaced by isolated web content")
        time.sleep(.25)
        if server.seen["allowed-get"] != 1:
            raise RuntimeError("The retry was not consumed exactly once")
        key("ctrl+w")
        time.sleep(.25)
        expect("two", lambda: key("ctrl+r"), "return from local network failure")

    def check_ui_scale():
        original = wid
        key("ctrl+t")
        time.sleep(.5)
        expect("scale", lambda: navigate("scale"), "ordinary scale sample")
        geometry = tool("getwindowgeometry", "--shell", wid)
        width = int(next(v.split("=", 1)[1] for v in geometry.splitlines() if v.startswith("WIDTH=")))

        def baseline():
            colors = window_colors()
            return colors if scale_matches(colors, colors, width, 100) else None

        base = wait(baseline, "unscaled CSS sample")

        def check(percent, page_smaller=False):
            wait(lambda: scale_matches(base, window_colors(), width, percent, page_smaller),
                 f"strip {percent}% and independent page zoom")

        key("ctrl+n")
        other = wait(lambda: window(exclude=original), "second scaling window", 15)
        front(other)
        open_settings()
        key("Tab")  # search provider
        key("Tab")  # enabled bookmarks switch
        wait(lambda: window_colors()[0xb6e9c7] > 180, "visible switch at default scale")
        key("Tab")  # interface scale
        key("End")  # 200%
        time.sleep(.65)
        key("shift+Tab")  # scroll the same switch back into view
        wait(lambda: window_colors()[0xb6e9c7] > 950, "larger rendered switch at 200%")
        key("Tab")
        front(original)
        check(200)
        key("ctrl+minus")
        check(200, True)
        key("ctrl+0")
        check(200)
        key("ctrl+shift+n")
        child = wait(lambda: window(True), "private scaling window", 15)
        front(child)
        expect("private-scale", lambda: navigate("private-scale"), "private scale sample")
        check(100)
        key("ctrl+shift+w")
        wait(lambda: not window(True), "private scaling window closed")
        front(original)
        check(200)
        for percent, downs in ((125, 4), (80, 1), (100, 0)):
            front(other)
            key("Home")
            for _ in range(downs):
                key("Down")
                time.sleep(.12)
            front(original)
            check(percent)
        front(other)
        close_extra_tab()
        key("ctrl+shift+w")
        wait(lambda: window() == original, "second scaling window closed")
        front(original)
        key("ctrl+w")
        time.sleep(.25)
        expect("two", lambda: key("ctrl+r"), "return from interface scaling")

    def check_live_data():
        original = wid

        def visible(label, matches):
            front(original)
            send("mousemove", "--window", wid, "5", "5")
            time.sleep(.65)  # let the window and tab transitions finish

            def stable():
                first = window_colors(True)
                if not matches(first):
                    return None
                time.sleep(.25)
                second = window_colors(True)
                return second if library_restored(first, second) and matches(second) else None

            return wait(stable, label)

        key("ctrl+b")
        empty = visible("empty bookmarks", lambda frame: frame[0x131916] > 15000)
        key("ctrl+n")
        other = wait(lambda: window(exclude=original), "second ordinary window", 15)
        front(other)
        expect("three", lambda: navigate("three"), "second window loopback navigation")
        visible("unchanged bookmarks after a visit", lambda c: library_restored(empty, c))
        front(other)
        key("ctrl+d")
        visible("new bookmark without reload", lambda c: library_changed(empty, c))
        key("ctrl+t")  # leave the original data page in the background
        time.sleep(.45)
        front(other)
        key("ctrl+d")
        time.sleep(.30)
        front(original)
        key("ctrl+w")
        visible("empty bookmarks on reactivation", lambda c: library_restored(empty, c))
        front(other)
        key("ctrl+shift+w")
        wait(lambda: window() == original, "second ordinary window closed")
        front(original)
        key("ctrl+w")
        time.sleep(.25)
        expect("two", lambda: key("ctrl+r"), "return from live bookmarks")

    def check_design(reopen=None):
        def palette(light, lilac):
            background = 0xf3f5ef if light else 0x131916
            if lilac:
                accent = 0x72539a if light else 0xd2c3f5
            else:
                accent = 0x2c6841 if light else 0xb6e9c7

            def visible():
                colors = window_colors()
                return colors[background] > 15000 and colors[accent] > 40

            wait(visible, f"visible ROOTED design {background:06x}/{accent:06x}")

        def open_design(saved=False):
            key("F10")
            time.sleep(.8)
            key("End")
            key("Up")  # Design, immediately above Settings
            key("Return")
            time.sleep(.9)
            palette(saved, saved)

        if reopen:
            front(wid)
            open_design(saved=reopen == "saved")
            if reopen == "unsupported":
                key("Right")  # usable, but must not overwrite a newer version
                palette(True, False)
            return

        original = wid
        key("ctrl+n")
        other = wait(lambda: window(exclude=original), "second ordinary design window", 15)
        front(other)
        open_design()
        front(original)
        open_design()
        key("Right")  # Dark -> Light
        palette(True, False)
        key("Tab")
        key("End")  # Mint -> Lilac
        palette(True, True)
        front(other)
        palette(True, True)  # the already open page, not a fresh load
        key("ctrl+shift+n")
        child = wait(lambda: window(True), "private design window", 15)
        front(child)
        open_design()  # no ordinary light/lilac in this new session
        if design_profile:
            key("Right")  # a different private selection must not be saved
            palette(True, False)
        close_extra_tab()
        key("ctrl+shift+w")
        wait(lambda: not window(True), "private design window closed")
        front(other)
        palette(True, True)
        close_extra_tab()
        key("ctrl+shift+w")
        wait(lambda: window() == original, "second design window closed")
        front(original)
        palette(True, True)
        key("ctrl+w")
        time.sleep(.35)
        expect("two", lambda: key("ctrl+r"), "ordinary page after design")

    def check_chrome_dock():
        # A regular CEF content tab in one window must stay live while the
        # active Design page in another window moves both native Chrome views.
        original = wid
        key("ctrl+t")
        expect("scale", lambda: navigate("scale"), "ordinary dock viewport")
        count = server.seen["get/scale"]

        def layout(expected):
            def matches():
                actual = chrome_dock_insets(window_pixels())
                return actual and all(abs(x - y) <= 3 for x, y in zip(actual, expected))
            wait(matches, f"content viewport with insets {expected}")

        layout((0, 90, 0, 0))
        key("ctrl+n")
        control = wait(lambda: window(exclude=original), "design controls window", 15)
        front(control)
        key("F10")
        time.sleep(.8)
        key("End")
        key("Up")
        key("Return")
        wait(lambda: window_colors()[0x131916] > 15000, "Design page")
        time.sleep(.5)
        key("Tab")  # Theme -> Accent
        key("Tab")  # Accent -> Tab position
        for position, shortcut, insets in (
                ("bottom", "Right", (0, 0, 0, 90)),
                ("left", "Right", (264, 0, 0, 0)),
                ("right", "Right", (0, 0, 264, 0)),
                ("top", "Home", (0, 90, 0, 0))):
            front(control)
            key(shortcut)
            front(original)
            layout(insets)
            if server.seen["get/scale"] != count:
                raise RuntimeError("Changing tab position reloaded the page")
            if position == "left":
                key("ctrl+shift+n")
                private = wait(lambda: window(True), "private dock window", 15)
                front(private)
                expect("private-scale", lambda: navigate("private-scale"), "isolated dock viewport")
                layout((0, 90, 0, 0))
                key("ctrl+shift+w")
                wait(lambda: not window(True), "private dock window closed")
                front(original)
                layout(insets)
        front(control)
        close_extra_tab()
        key("ctrl+shift+w")
        wait(lambda: window() == original, "design controls window closed")
        front(original)
        key("ctrl+w")
        expect("two", lambda: key("ctrl+r"), "back from dock sample")

    def check_private_windows():
        original = wid
        key("ctrl+shift+n")
        first = wait(lambda: window(True), "first private window", 15)
        focus(first)
        expect("private-first", lambda: navigate("private-first"), "separate web storage")
        key("ctrl+d")
        key("ctrl+shift+b")
        key("ctrl+t")
        time.sleep(.45)
        expect("private-next", lambda: navigate("private-next"), "private sibling tab")
        focus(original)
        expect("two", lambda: key("ctrl+r"), "ordinary storage after private navigation")
        focus(first)
        close_extra_tab()
        key("ctrl+shift+w")
        wait(lambda: not window(True), "private window closed before ordinary")
        focus(original)
        key("ctrl+shift+n")
        second = wait(lambda: window(True), "fresh private window", 15)
        focus(second)
        expect("private-again", lambda: navigate("private-again"), "fresh private storage")
        focus(original)
        key("ctrl+shift+w")
        wait(lambda: not window(), "ordinary window closed before private")
        focus(second)
        expect("private-next", lambda: navigate("private-next"), "surviving private window")

    try:
        if first_run:
            check_first_run()
        if restore_tabs:
            check_restore()
        frame_count = server.seen["seen/frame/isolated"]
        wid = wait(window, "shared ROOTED controls and ready IPC", 15)
        focus(wid)
        if shields:
            config = state.with_name("shields-v1.cfg")
            def visit_filter(allowed, total):
                path = "filter-check?utm_source=remove&q=keep" + ("#exception" if allowed else "")
                expect("filter-check", lambda: navigate(path), "real network filtering")
                if (server.seen["get/allowed.json"] != total or
                        server.seen["get/filter-check?q=keep"] != total or
                        server.seen["get/adsbygoogle.js"] != int(total >= 2)):
                    raise RuntimeError(f"Unexpected server-side counts: {server.seen!r}")
            visit_filter(False, 1)
            # Default desktop layout at DPR 1. Exercise the same toolbar and
            # site-specific switch a user sees. No renderer bridge injection.
            geometry = tool("getwindowgeometry", "--shell", wid).splitlines()
            if not {"WIDTH=1080", "HEIGHT=740"}.issubset(geometry):
                raise RuntimeError("Shields controls need the default 1080x740 window")
            for x, y in ((1032, 48), (662, 702)):
                time.sleep(.8)
                send("mousemove", "--window", wid, str(x), str(y))
                send("click", "1")
            time.sleep(.5)
            key("ctrl+w")  # Close the Shields tab before exiting a single-page window.
            time.sleep(.4)
            key("ctrl+shift+w")
            if proc.wait(timeout=12) or "total 1 0 0 1 0" not in config.read_text().splitlines():
                raise RuntimeError("Shields counters were not written on exit")
            proc = subprocess.Popen([*command, "--locale=" + locale], env=env)
            wid = wait(window, "reopened ordinary window", 15)
            focus(wid)
            visit_filter(True, 2)
            key("ctrl+shift+n")
            focus(wait(lambda: window(True), "private Shields context", 15))
            visit_filter(False, 3)
            key("ctrl+shift+w")
            wait(lambda: not window(True), "close isolated private window")
            focus(wait(window, "ordinary window after private test"))
            key("ctrl+shift+w")
            if proc.wait(timeout=12) or "total 1 0 0 2 0" not in config.read_text().splitlines():
                raise RuntimeError("Shields counters were not restored on restart")
            print(f"ROOTED_SHIELDS_PASS {locale} ads/allowed/params/exception/reopen/private")
            return
        if site_data:
            expect("storage-write", lambda: navigate("storage-write"), "save website data")
            ordinary = wid
            key("ctrl+shift+n")
            focus(wait(lambda: window(True), "private window", 15))
            expect("storage-empty", lambda: navigate("storage-empty"), "private isolation")
            key("ctrl+shift+w")
            wait(lambda: not window(True), "close private window")
            focus(ordinary)
            for persist, page in ((False, "storage-empty"), (True, "storage-read")):
                key("ctrl+shift+w")
                if proc.wait(timeout=12):
                    raise RuntimeError("Site storage window failed to exit normally")
                flags = command if persist else command[:-1]
                proc = subprocess.Popen([*flags, "--locale=" + locale], env=env)
                focus(wait(window, "reopened window", 15))
                expect(page, lambda: navigate(page), "check website data after restart")
            key("ctrl+shift+w")
            if proc.wait(timeout=12):
                raise RuntimeError("Persistent window failed to close")
            print(f"ROOTED_SITE_DATA_PASS {locale} cookies/localStorage/private/temporary/reopen")
            return
        if desktop_link:
            wait(lambda: server.seen["seen/one/isolated"] == 1, "one explicit desktop link")
            wait(lambda: server.seen["seen/frame/isolated"] >= 1, "desktop link subframe isolation")
            if server.seen["get/one"] != 1:
                raise RuntimeError("The launch link did not navigate exactly once")
        else:
            expect("one", lambda: navigate("one"), "typed navigation")
            wait(lambda: server.seen["seen/frame/isolated"] > frame_count, "subframe isolation")
        if chat_fixture:
            check_chat()
            key("ctrl+shift+w")
            if proc.wait(timeout=10) or state.exists() or appearance.exists() or prefs.exists():
                raise RuntimeError("Chat fixture did not close cleanly without a profile")
            print(f"ROOTED_CHAT_FIXTURE_PASS {locale} dock/submit/stop/echo/close/late")
            return
        expect("two", lambda: navigate("redirect"), "HTTP redirect")
        if web_menu:
            check_web_menu()
        if main_menu:
            check_main_menu()
        expect("one", lambda: key("alt+Left"), "back")
        expect("two", lambda: key("alt+Right"), "forward")
        expect("two", lambda: key("ctrl+r"), "reload")
        key("ctrl+t")
        time.sleep(.45)
        expect("three", lambda: navigate("three"), "new tab")
        key("ctrl+shift+Tab")
        time.sleep(.20)
        expect("two", lambda: key("ctrl+r"), "previous tab")
        key("ctrl+Tab")
        time.sleep(.20)
        expect("three", lambda: key("ctrl+r"), "next tab")
        if main_menu:
            # Repeat both directions from the native Find field, not a
            # CefBrowserView. No click, Escape or refocus before reloading:
            # the shortcut must retire Find and give focus to the new tab.
            for shortcut, page in (("ctrl+shift+Tab", "two"), ("ctrl+Tab", "three")):
                key("ctrl+f")
                time.sleep(.35)
                send("type", "--clearmodifiers", "--delay", "35", "Page")
                key(shortcut)
                time.sleep(.35)
                expect(page, lambda: key("ctrl+r"), "tab from Find: " + shortcut)
        key("ctrl+w")
        time.sleep(.20)
        expect("two", lambda: key("ctrl+r"), "close tab")
        if home_key:
            check_home()
        if ui_prefs_profile:
            check_ui_prefs("first")
        if last_tab_close:
            check_last_tab_close()
        if confirm_close or confirm_wm_close:
            check_confirm_close()
        if page_error:
            check_page_error()
        if ui_scale:
            check_ui_scale()
        if live_data:
            check_live_data()
        if design_dock:
            check_chrome_dock()
        if private_link:
            check_private_link()
        if design or design_profile:
            check_design()
        if settings:
            check_settings()
        if local_profile:
            key("ctrl+d")
            key("ctrl+shift+b")
            if state.exists() or appearance.exists() or prefs.exists():
                raise RuntimeError("Profile committed before orderly exit")
        if private_window:
            check_private_windows()
        key("ctrl+shift+w")
        if proc.wait(timeout=10) != 0:
            raise RuntimeError("Browser did not shut down cleanly")
        if any(key.endswith("/unexpected") for key in server.seen):
            raise RuntimeError("A web document observed the native bridge")
        if local_profile:
            saved = json.loads(state.read_text(encoding="utf-8"))
            if set(saved) != {"schema", "locale", "showBar", "search", "history", "bookmarks"}:
                raise RuntimeError("Changed the v1 profile schema")
            if design_profile:
                initial = appearance.stat()
                sidecar = appearance.read_bytes()
                if (initial.st_mode & 0o777 != 0o600 or
                        json.loads(sidecar) != {"schema": 1, "theme": "light", "accent": "lilac"}):
                    raise RuntimeError("Wrong normal appearance, permissions or private data")
            elif appearance.exists():
                raise RuntimeError("Unrequested creation of appearance file")
            if ui_prefs_profile:
                initial_prefs = prefs.stat()
                saved_prefs = prefs.read_bytes()
                if (initial_prefs.st_mode & 0o777 != 0o600 or
                        json.loads(saved_prefs) != {"schema": 1, "uiScale": "200", "lastTabClose": "close"}):
                    raise RuntimeError("Wrong normal UI preferences or permissions")
            elif prefs.exists():
                raise RuntimeError("Unrequested creation of UI preferences")
            sites = {item["u"] for item in saved["history"]}
            expected = {base + path for path in ("one", "two", "three")}
            language = ("ru-RU" if locale == "en-US" else "en-US") if settings else locale
            engine = "bing" if settings else "ddg"
            if (saved["schema"] != 1 or saved["locale"] != language or saved["showBar"] or
                    saved["search"] != engine or
                    sites != expected or [b["u"] for b in saved["bookmarks"]] != [base + "two"]):
                raise RuntimeError("Unexpected profile state after first exit")
            seen = server.seen.copy()
            # Reopen with no explicit locale. A profile load must not turn
            # history/bookmarks into automatic traffic or restore open tabs.
            proc = subprocess.Popen(command, env=env)
            wid = wait(window, "reopened profile", 15)
            focus(wid)
            if design_profile:
                check_design("saved")
                close_extra_tab()
            key("ctrl+shift+b")
            if ui_prefs_profile:
                check_ui_prefs("saved")
                key("ctrl+w")  # stored Close must shut down without a question
            else:
                key("ctrl+shift+w")
            if proc.wait(timeout=10) != 0:
                raise RuntimeError("Reopened browser did not shut down cleanly")
            saved["showBar"] = True
            if json.loads(state.read_text(encoding="utf-8")) != saved or server.seen != seen:
                raise RuntimeError("Profile failed to round-trip or loaded a site automatically")
            # Test newer versions inside this test's disposable store only.
            unsupported = b'{"schema":2}'
            if design_profile:
                current = appearance.stat()
                if (current.st_ino != initial.st_ino or current.st_mtime_ns != initial.st_mtime_ns or
                        appearance.read_bytes() != sidecar):
                    raise RuntimeError("Rewrote unchanged appearance on reopen")
                appearance.write_bytes(unsupported)
                proc = subprocess.Popen(command, env=env)
                wid = wait(window, "unsupported appearance with a valid main profile", 15)
                focus(wid)
                check_design("unsupported")
                close_extra_tab()
                key("ctrl+shift+w")
                if (proc.wait(timeout=10) != 0 or appearance.read_bytes() != unsupported or
                        json.loads(state.read_text(encoding="utf-8")) != saved or server.seen != seen):
                    raise RuntimeError("Invalid appearance was overwritten or disrupted the main profile")
            if ui_prefs_profile:
                current_prefs = prefs.stat()
                if (current_prefs.st_ino != initial_prefs.st_ino or
                        current_prefs.st_mtime_ns != initial_prefs.st_mtime_ns or
                        prefs.read_bytes() != saved_prefs):
                    raise RuntimeError("Rewrote unchanged UI preferences")
                bad_ui = b'{"schema":1,"uiScale":"200","lastTabClose":"unsupported"}'
                prefs.write_bytes(bad_ui)
                proc = subprocess.Popen(command, env=env)
                wid = wait(window, "unsupported UI preferences with a valid main profile", 15)
                focus(wid)
                check_ui_prefs("unsupported")
                key("ctrl+shift+w")
                if (proc.wait(timeout=10) != 0 or prefs.read_bytes() != bad_ui or appearance.exists() or
                        json.loads(state.read_text(encoding="utf-8")) != saved or server.seen != seen):
                    raise RuntimeError("Invalid UI preferences overwritten or disrupted the main profile")
            state.write_bytes(unsupported)
            invalid = subprocess.run(command, env=env, timeout=8, capture_output=True)
            if invalid.returncode != 5 or state.read_bytes() != unsupported:
                raise RuntimeError("Unsupported profile not preserved")
            print(f"ROOTED_PROFILE_PASS {locale} save/reopen/no-autoload/reject-unsupported")
            if ui_prefs_profile:
                print(f"ROOTED_UI_PREFS_PASS {locale} scale/last-tab/reopen/private")
            if design_profile:
                print(f"ROOTED_DESIGN_PROFILE_PASS {locale} save/reopen/no-rewrite/preserve-invalid")
            if settings:
                print(f"ROOTED_SETTINGS_PASS {locale} two-windows/locale/search/bar/reopen")
        elif state.exists() or appearance.exists() or prefs.exists():
            raise RuntimeError("Default browsing unexpectedly created a persistent profile")
        if restore_tabs:
            print(f"ROOTED_RESTORE_PASS {locale} save/decline/defer/select/private/preserve")
        if first_run:
            print(f"ROOTED_FIRST_RUN_PASS {locale} cancel/finish/reopen/explicit/private")
        if home_key:
            print(f"ROOTED_HOME_PASS {locale} page/omnibox/same-slot/back/private")
        if last_tab_close:
            print(f"ROOTED_LAST_TAB_CLOSE_PASS {locale} confirm/close/keep/private")
        if confirm_close:
            print(f"ROOTED_CONFIRM_CLOSE_PASS {locale} cancel/repeat/window/accept")
        if confirm_wm_close:
            print(f"ROOTED_CONFIRM_WM_CLOSE_PASS {locale} cancel/repeat/window/accept")
        if page_error:
            print(f"ROOTED_PAGE_ERROR_PASS {locale} fail/switch/retry/recover")
        if ui_scale:
            print(f"ROOTED_UI_SCALE_PASS {locale} two-windows/zoom/private/return")
        if live_data:
            print(f"ROOTED_LIVE_DATA_PASS {locale} bookmarks/add/remove/two-windows/return")
        if design:
            print(f"ROOTED_DESIGN_PASS {locale} two-windows/light/lilac/private/return")
        if design_dock:
            print(f"ROOTED_DESIGN_DOCK_PASS {locale} four-positions/two-windows/no-reload/private")
        if desktop_link:
            print(f"ROOTED_DESKTOP_LINK_PASS {locale} direct/once/isolation/no-profile")
        if private_link:
            print(f"ROOTED_PRIVATE_LINK_PASS {locale} context-menu/no-cookie/no-referrer/ordinary-unchanged")
        if private_window:
            print(f"ROOTED_PRIVATE_PASS {locale} new/switch/cookies/storage/reopen/both-close-orders")
        if main_menu:
            print(f"ROOTED_MAIN_MENU_PASS {locale} F10/escape/arrows/enter/private/return")
        if web_menu:
            print(f"ROOTED_WEB_MENU_PASS {locale} right-click/reload/isolated")
        print(f"ROOTED_BROWSE_PASS {locale} typed/redirect/back/forward/reload/tabs/isolated/exit")
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("pilot", nargs="?", type=Path)
    parser.add_argument("--locale", choices=["en-US", "ru-RU"], default="en-US")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--fixture-only", action="store_true")
    mode.add_argument("--shields", action="store_true",
                      help="confirm filtering and clean navigations on a disposable loopback server")
    mode.add_argument("--site-data", action="store_true",
                      help="verify opt-in CEF storage across three disposable launches")
    mode.add_argument("--chat-fixture", action="store_true",
                      help="manual local echo test on dedicated Xvfb, no provider")
    mode.add_argument("--local-profile", action="store_true")
    mode.add_argument("--serve-downloads", action="store_true",
                      help="serve manual local download checks for three minutes")
    parser.add_argument("--private-window", action="store_true")
    parser.add_argument("--web-menu", action="store_true")
    parser.add_argument("--main-menu", action="store_true")
    parser.add_argument("--settings", action="store_true",
                        help="test two ordinary windows in a dedicated --local-profile run")
    mode.add_argument("--design", action="store_true",
                      help="check two ordinary windows and a private palette on isolated Xvfb")
    mode.add_argument("--design-dock", action="store_true",
                      help="check the native viewport in all four tab positions on dedicated Xvfb")
    mode.add_argument("--desktop-link", action="store_true",
                      help="open one selected loopback link through the packaged launcher on Xvfb")
    mode.add_argument("--private-link", action="store_true",
                      help="verify a link opens once in a new private CEF context on Xvfb")
    mode.add_argument("--home", action="store_true",
                      help="check Alt+Home and an explicit Back in isolated normal and private windows")
    mode.add_argument("--last-tab-close", action="store_true",
                      help="check three last-tab modes in ordinary and private windows on isolated Xvfb")
    mode.add_argument("--confirm-close", action="store_true",
                      help="check Ctrl+Shift+W in dedicated Xvfb windows")
    mode.add_argument("--confirm-wm-close", action="store_true",
                      help="check Alt+F4 in a separate manual CI Xvfb/Openbox session")
    mode.add_argument("--page-error", action="store_true",
                      help="exercise a dropped local GET and one user retry under Xvfb")
    mode.add_argument("--ui-scale", action="store_true",
                      help="compare interface and website zoom in dedicated Xvfb windows")
    mode.add_argument("--live-data", action="store_true",
                      help="check live bookmarks in two temporary windows on isolated Xvfb")
    parser.add_argument("--design-profile", action="store_true",
                        help="verify appearance in a disposable --local-profile, including a restart")
    parser.add_argument("--ui-prefs-profile", action="store_true",
                        help="verify saved scale and last-tab mode in a disposable --local-profile")
    parser.add_argument("--first-run", action="store_true",
                        help="verify welcome in a dedicated disposable English profile run")
    parser.add_argument("--restore-tabs", action="store_true",
                        help="verify a consented, deferred restore in an isolated disposable profile")
    args = parser.parse_args()
    if args.shields and any(value for key, value in vars(args).items()
                            if key not in {"pilot", "locale", "shields"}):
        parser.error("--shields requires a dedicated run")
    if args.site_data and any(value for key, value in vars(args).items()
                              if key not in {"pilot", "locale", "site_data"}):
        parser.error("--site-data requires a dedicated run")
    if args.chat_fixture and (args.private_window or args.web_menu or args.main_menu or args.settings):
        parser.error("--chat-fixture requires a dedicated run")
    if args.restore_tabs and (args.locale != "en-US" or not args.local_profile or args.first_run or
                              args.private_window or args.web_menu or args.main_menu or args.settings or
                              args.ui_prefs_profile or args.design_profile):
        parser.error("--restore-tabs requires a dedicated --local-profile --locale=en-US run")
    if args.first_run and (args.locale != "en-US" or not args.local_profile or args.private_window or
                           args.web_menu or args.main_menu or args.settings or
                           args.ui_prefs_profile or args.design_profile):
        parser.error("--first-run requires a dedicated --local-profile --locale=en-US run")
    if args.home and (args.private_window or args.web_menu or args.main_menu or args.settings):
        parser.error("--home requires a dedicated run")
    if args.ui_prefs_profile and (not args.local_profile or args.design_profile or args.private_window or
                                  args.web_menu or args.main_menu or args.settings):
        parser.error("--ui-prefs-profile requires a dedicated --local-profile run")
    if args.design_profile and (not args.local_profile or args.private_window or args.web_menu or
                                args.main_menu or args.settings):
        parser.error("--design-profile requires a dedicated --local-profile run")
    confirm = args.confirm_close or args.confirm_wm_close or args.last_tab_close
    if confirm and (args.private_window or args.web_menu or args.main_menu or args.settings):
        parser.error("close checks require a dedicated run")
    if args.confirm_wm_close and os.environ.get("ROOTED_CI_WM") != "xvfb-openbox":
        print("Window-manager check requires the dedicated manual CI fixture", file=sys.stderr)
        return 3
    if args.page_error and (args.private_window or args.web_menu or args.main_menu or args.settings):
        parser.error("--page-error requires a dedicated run")
    if args.ui_scale and (args.private_window or args.web_menu or args.main_menu or args.settings):
        parser.error("--ui-scale requires a dedicated run")
    if args.live_data and (args.private_window or args.web_menu or args.main_menu or args.settings):
        parser.error("--live-data requires a dedicated run")
    if (args.design or args.design_dock) and (args.private_window or args.web_menu or args.main_menu or args.settings):
        parser.error("--design/--design-dock requires a dedicated run")
    if (args.desktop_link or args.private_link) and (args.private_window or args.web_menu or
                                                    args.main_menu or args.settings):
        parser.error("--desktop-link/--private-link requires a disposable profile and dedicated run")
    if args.settings and (not args.local_profile or args.private_window or args.web_menu or args.main_menu):
        parser.error("--settings requires a dedicated --local-profile run")
    if (args.private_window or args.web_menu or args.main_menu) and (args.fixture_only or args.serve_downloads):
        parser.error("--private-window, --web-menu and --main-menu require a browser")
    if not args.fixture_only and not args.serve_downloads:
        if not args.pilot or not args.pilot.is_file():
            parser.error("supply the installed Linux pilot")
        try:
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM):
                pass
        except OSError as error:
            print("No desktop IPC:", error, file=sys.stderr)
            return 3
        if args.confirm_wm_close and not shutil.which("xprop"):
            print("Window-manager check requires xprop", file=sys.stderr)
            return 3
        if ((args.chat_fixture or args.design or args.design_dock or args.design_profile or args.ui_prefs_profile or args.live_data or
             args.ui_scale or args.home or args.first_run or args.restore_tabs or args.page_error or confirm)
                and not shutil.which("xwd")):
            print("Window palette test requires xwd", file=sys.stderr)
            return 3
        if not os.getenv("DISPLAY") or not shutil.which("xdotool"):
            print("Requires dedicated Xvfb DISPLAY and xdotool", file=sys.stderr)
            return 3
    with ThreadingHTTPServer(("127.0.0.1", 0), Fixture) as server:
        server.token = secrets.token_hex(8)
        server.seen = Counter()
        server.allow_retry = False
        server.throttle = args.serve_downloads
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            if args.fixture_only:
                fixture_test(server)
            elif args.serve_downloads:
                for name, chunks in CHUNKS.items():
                    data = BLOCK * chunks
                    print(f"{name}: {len(data)} bytes, SHA-256 {sha256(data).hexdigest()}")
                print(f"http://127.0.0.1:{server.server_port}/{server.token}/downloads", flush=True)
                try:
                    thread.join(timeout=180)
                except KeyboardInterrupt:
                    pass
            else:
                with tempfile.TemporaryDirectory(prefix="rooted-browse-") as home:
                    manager = nullcontext()
                    if args.confirm_wm_close or args.chat_fixture:
                        # Load only the matching test helper, never a module
                        # from the caller's current directory or PYTHONPATH.
                        from importlib.util import module_from_spec, spec_from_file_location
                        spec = spec_from_file_location("confirm_wm", Path(__file__).resolve().with_name("confirm_wm.py"))
                        helper = module_from_spec(spec)
                        spec.loader.exec_module(helper)
                        if args.chat_fixture:
                            display = re.fullmatch(r":([1-9][0-9]{1,4})", os.getenv("DISPLAY", ""))
                            auth = Path(os.getenv("XAUTHORITY", ""))
                            if (not display or int(display[1]) < 99 or os.getenv("WAYLAND_DISPLAY") or
                                    not os.geteuid() or not helper.private_inputs(Path(home), auth, os.geteuid())):
                                print("Chat test requires a private xvfb-run", file=sys.stderr)
                                return 3
                        else:
                            manager = helper.window_manager(home)
                    with manager:
                        run(args.pilot.resolve(), args.locale, server, home, args.local_profile,
                            args.private_window, args.web_menu, args.main_menu, args.settings,
                            args.design, args.design_profile, args.live_data, args.ui_scale, args.page_error,
                            args.confirm_close, args.confirm_wm_close, args.last_tab_close, args.ui_prefs_profile,
                            args.home, args.first_run, args.restore_tabs, args.chat_fixture, args.design_dock,
                            args.desktop_link, args.private_link, args.site_data, args.shields)
        finally:
            server.shutdown()
            thread.join()
    return 0


if __name__ == "__main__":
    sys.exit(main())
