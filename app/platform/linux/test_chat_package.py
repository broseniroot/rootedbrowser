"""Inspect the common panel assets without invoking a provider or native prompt."""
from html.parser import HTMLParser
from pathlib import Path
import re
import sys
from tempfile import TemporaryDirectory

from package import BUNDLE, LIB, CHAT_GENERATED, CHAT_LOCAL, chat_receipt
from stage_ai import stage


class Panel(HTMLParser):
    def __init__(self):
        super().__init__()
        self.resources = []
        self.controls = []
        self.ids = {}

    def handle_starttag(self, tag, attrs):
        fields = dict(attrs)
        if (tag not in "html head meta title link script body header div span i svg path strong "
                       "button main section h1 p form label textarea".split() or
                len(fields) != len(attrs) or any(k.startswith("on") for k in fields) or
                set(fields) & {"style", "action", "formaction", "target", "contenteditable",
                               "autofocus", "srcset", "srcdoc", "http-equiv", "xlink:href"}):
            raise ValueError("unexpected chat element or handler")
        if tag in {"link", "script"}:
            self.resources.append((tag, fields))
        elif "href" in fields or "src" in fields:
            raise ValueError("unexpected reference")
        if tag == "form" and fields != {"id": "composer"}:
            raise ValueError("unexpected chat form")
        item = fields.get("id")
        if item:
            if item in self.ids:
                raise ValueError("duplicate ID")
            self.ids[item] = fields
        if tag in {"button", "textarea"}:
            self.controls.append((item, fields.get("type"), "disabled" in fields))


source, output = map(Path, sys.argv[1:])
ui = output.parent
original = source.read_text(encoding="utf-8")
html = output.read_text(encoding="utf-8")
chat_receipt(ui)
if html == original or html != stage(original):
    raise SystemExit("expected the reduced chat document")
p = Panel()
p.feed(html)
p.close()
styles = ("app.css", "ai.css", "chat_fixture.css")
if p.resources != [("link", {"rel": "stylesheet", "href": s}) for s in styles] + [
        ("script", {"src": "chat_fixture.js", "defer": None})]:
    raise SystemExit("unexpected chat resources")
if (p.controls != [("closeAI", "button", True), ("stop", "button", True),
                   ("prompt", None, True), ("send", "submit", True)] or
        p.ids["prompt"].get("autocomplete") != "off" or
        p.ids["prompt"].get("spellcheck") != "false" or
        p.ids["prompt"].get("maxlength") != "16000" or
        p.ids["messages"].get("role") != "log" or
        not {"fixtureLabel", "fixtureDescription", "fixtureHint", "fixtureStatus"} <= p.ids.keys()):
    raise SystemExit("chat controls, label or privacy defaults changed")
for name in styles:
    css = (ui / name).read_bytes()
    if name != "chat_fixture.css" and css != source.with_name(name).read_bytes():
        raise SystemExit(f"shared stylesheet changed: {name}")
    # Bundled vector icons and the existing local Inter face, no remote assets.
    clean = re.sub(rb'url\("data:image/svg\+xml,[^"]*"\)', b"", css)
    clean = clean.replace(b'url("rooted://app/inter-rooted.woff2")', b"")
    if re.search(rb"@import\b|url\s*\(", clean, re.I):
        raise SystemExit(f"unexpected stylesheet dependency: {name}")
# A stale echo-only script must not mislabel an external submission. The
# renderer gets a message box, not a credential box or an HTTP client. Keep
# these drift checks in addition to the native IPC allow-list and CSP.
script = (ui / "chat_fixture.js").read_text(encoding="utf-8")
for marker in ("// rooted-manual-review-v1", 'document.body?.dataset.rootedManual === "1"',
               'request({cmd:"chatSubmit", id:ticket, text},', 'request({cmd:"chatStop", id:ticket},',
               'request({cmd:"chatClose"},', "reply.textContent = text;"):
    if script.count(marker) != 1:
        raise SystemExit("missing or ambiguous chat mode, request or reply binding")
if re.search(r"\b(?:fetch|XMLHttpRequest|WebSocket|EventSource|sendBeacon|Worker|localStorage|"
             r"sessionStorage|indexedDB|navigator\.credentials|Authorization|apiKey|innerHTML|outerHTML|"
             r"insertAdjacentHTML|FileReader)\b|https?://", script, re.I):
    raise SystemExit("unexpected network, credential, storage or markup API in chat renderer")
names = (*CHAT_GENERATED, *CHAT_LOCAL)
if (not all(f"{LIB}/ui/{name}" in BUNDLE for name in names) or
        any(f"{LIB}/ui/{name}" in BUNDLE for name in
            ("ai.js", "agent-runtime.js", "providers.html", "model-picker.js", "chat-view.js"))):
    raise SystemExit("unexpected chat allow-list")

with TemporaryDirectory() as scratch:
    root = Path(scratch)
    for name in names:
        (root / name).write_bytes((ui / name).read_bytes())
    chat_receipt(root)
    trials = [("ai.html", original), ("ai.html", html.replace("disabled", "", 1)),
              ("ai.html", html.replace(">Demo<", "><")),
              ("ai.html", html.replace("chat_fixture.js", "common.js")),
              ("ai.html", html.replace("<form ", '<form action="https://example.invalid" ')),
              ("ai.css", '@import "https://example.invalid";'),
              ("chat_fixture.css", "#fixtureLabel {display:none}"),
              ("chat_fixture.js", "/* wrong controller */")]
    for name, changed in trials:
        (root / name).write_text(changed, encoding="utf-8")
        try:
            chat_receipt(root)
        except ValueError:
            pass
        else:
            raise SystemExit(f"substitution accepted: {name}")
        (root / name).write_bytes((ui / name).read_bytes())
print(f"Chat panel: {len(names)} files, {len(p.controls)} disabled controls, "
      f"{len(trials)} rejected substitutions")
