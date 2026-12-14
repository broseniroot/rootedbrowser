"""Check the first paint of the packaged session prompt, before browser binding."""
from html.parser import HTMLParser
import json
from pathlib import Path
import sys

from package import session_receipt
from stage_session import MARKER, MOUNT, stage


class Banner(HTMLParser):
    def __init__(self):
        super().__init__()
        self.ids = set()
        self.actions = []
        self.links = []
        self.labels = []
        self.active = None

    def handle_starttag(self, tag, attrs):
        fields = dict(attrs)
        if (len(fields) != len(attrs) or any(k.startswith("on") for k in fields) or
                set(fields) & {"autofocus", "accesskey", "srcdoc", "formaction", "action"} or
                tag in {"a", "img", "object", "embed", "iframe", "form", "input", "select", "textarea"}):
            raise ValueError("unexpected action or embedded resource")
        for key in ("src", "href"):
            if key in fields:
                self.links.append(fields[key])
        if "id" in fields:
            if fields["id"] in self.ids:
                raise ValueError("duplicate ID")
            self.ids.add(fields["id"])
        if fields.get("role") == "region":
            self.labels.append((fields["aria-labelledby"], fields["aria-describedby"]))
        if tag == "button":
            self.actions.append((fields["id"], fields["type"], "disabled" in fields))
        if fields.get("id") in {"sessionHosts", "sessionSites", "sessionHint"}:
            self.active = tag

    def handle_data(self, text):
        if self.active and text.strip():
            raise ValueError("personalized data in a static banner")

    def handle_endtag(self, tag):
        if self.active == tag:
            self.active = None


def encode(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")


source, output = map(Path, sys.argv[1:])
original = source.read_text(encoding="utf-8")
text = output.read_text(encoding="utf-8")
if text != stage(original) or text == original:
    raise SystemExit("Expected a staged session banner")
catalog = session_receipt(text)
banner = Banner()
banner.feed(text)
banner.close()
if (banner.ids != {"rooted-translated", "sessionTitle", "sessionNote", "count", "countWord",
                   "sessionHosts", "sessionSites", "sessionHint", "no", "yes"} or
        banner.labels != [("sessionTitle", "sessionNote")] or
        banner.actions != [("no", "button", True), ("yes", "button", True)] or
        banner.links != ["#rooted-translated", "rooted://app/inter-rooted.woff2", "common.js"]):
    raise SystemExit("Unexpected labels, link or initial action")
for key in ("thisNewTabWillCloseAfter", "restoreSession", "discardSession", "sessionMotionDone",
            "sessionInfo", "session-osr.js", "location.search"):
    if key in text:
        raise SystemExit("Unexpected Windows restore controller: " + key)
wanted = {"labels.session." + key for key in
          ("restorePreviousSessionRooted", "continueWhereYouLeftOff", "tabs", "notNow", "restore")}
if any({k for k in lang if not k.startswith("common.")} != wanted for lang in catalog.values()):
    raise SystemExit("Unexpected session translations")

count = 0


def reject(sample):
    global count
    if sample == text:
        raise ValueError("missing session mutation fixture")
    try:
        session_receipt(sample)
    except ValueError:
        count += 1
        return
    raise SystemExit(f"Altered session document accepted: {count}")


reject(original)
for other in ("design.html", "settings.html", "error.html", "confirm.html", "first-run.html"):
    reject(output.with_name(other).read_text(encoding="utf-8"))
for token, change in [
        (MARKER, MARKER.replace('="1"', '="0"')), (MOUNT, MOUNT + '<script>other()</script>'),
        ('id="sessionHint"></span>', 'id="sessionHint">other</span>'),
        ('id="sessionHosts"', 'id="sessionHosts" onclick="go()"'),
        ('id="sessionSites" aria-hidden="true">', 'id="sessionSites"><img src="other">'),
        ('id="no"', 'id="yes"'), ('id="yes"', 'id="yes" autofocus'),
        ('type="button" disabled>', 'type="button">'), ('role="region"', ''),
        ('aria-describedby="sessionNote"', ''), ('</p>', '<a href="other">other</a></p>'),
        ('<head>', '<head><base href="other">'), ('<style>', '<style>#no{display:none}'),
        ('src="common.js"', 'src="other.js"')]:
    reject(text.replace(token, change))
payload = encode(catalog)
for lang, labels in catalog.items():
    for key, value in labels.items():
        reject(text.replace(payload, encode({**catalog, lang: {**labels, key: value + "!"}})))
    reject(text.replace(payload, encode({**catalog, lang: {**labels, "labels.session.other": "extra"}})))
    reject(text.replace(payload, "{" + encode(lang) + ":{}, " + payload[1:]))
print("PASS", count, "session readback refusals; paired labels, no prefilled host or automatic action")
