"""Independent readback of the inactive bookmarks-only import page."""
from html.parser import HTMLParser
import json
from pathlib import Path
import sys

from package import import_receipt
from stage_import import MOUNT, MARKER, stage


class Picker(HTMLParser):
    def __init__(self):
        super().__init__()
        self.ids = set()
        self.links = []
        self.actions = []
        self.status = {}
        self.scripts = 0

    def handle_starttag(self, tag, attrs):
        fields = dict(attrs)
        if (len(fields) != len(attrs) or any(k.startswith("on") for k in fields) or
                set(fields) & {"autofocus", "accesskey", "formaction", "srcdoc", "action", "srcset"} or
                tag in {"iframe", "form", "input", "select", "textarea", "object", "embed", "img"}):
            raise ValueError("unexpected form, handler or embedded resource")
        if tag == "script":
            self.scripts += 1
        for key in ("src", "href"):
            if key in fields:
                self.links.append(fields[key])
        item = fields.get("id")
        if item:
            if item in self.ids:
                raise ValueError("duplicate element ID")
            self.ids.add(item)
        if tag == "button":
            self.actions.append((item, fields.get("type"), "disabled" in fields, "hidden" in fields))
        if item in {"importNotice", "importResult", "importBrowsers"}:
            self.status[item] = (fields.get("role"), fields.get("aria-live"), "hidden" in fields)


def encode(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")


source, output = map(Path, sys.argv[1:])
original = source.read_text(encoding="utf-8")
text = output.read_text(encoding="utf-8")
if text != stage(original) or text == original:
    raise SystemExit("Expected the projected import document")
catalog = import_receipt(text)
picker = Picker()
picker.feed(text)
picker.close()
if (picker.scripts != 3 or
        picker.ids != {"pageTitle", "pageSubtitle", "rooted-translated", "importSummary",
                       "importHtml", "importCancel", "importStart", "importNotice",
                       "importBrowsers", "importResult"} or
        picker.links != ["#rooted-translated", "rooted://app/inter-rooted.woff2", "common.js",
                         "rooted://settings", "rooted://design", "rooted://history",
                         "rooted://bookmarks", "rooted://downloads", "rooted://shields"] or
        picker.actions != [("importHtml", "button", True, False),
                           ("importCancel", "button", True, True), ("importStart", "button", True, True)] or
        picker.status != {"importNotice": ("alert", None, True), "importBrowsers": (None, "polite", False),
                          "importResult": ("status", None, True)}):
    raise SystemExit("Unexpected local links, controls or first-paint state")
for token in ("importScan", "importRun", "importRefresh", "importPasswordsCsv",
              "importCookieTransfer", "importBookmarksHtml", "data-import-type", "passwordsCsv"):
    if token in text:
        raise SystemExit("Unexpected import controller: " + token)
wanted = {"labels.import." + x for x in ("localTransfer", "bookmarksHtmlFile", "startImport",
                                        "importDataRooted")}
for messages in catalog.values():
    if {k for k in messages if k.startswith("labels.import.")} != wanted:
        raise SystemExit("Unexpected import label")
count = 0


def reject(sample):
    global count
    if sample == text:
        raise ValueError("missing import mutation fixture")
    try:
        import_receipt(sample)
    except ValueError:
        count += 1
        return
    raise SystemExit(f"Altered import document accepted: {count}")


reject(original)
for other in ("design.html", "settings.html", "error.html", "confirm.html", "first-run.html", "session.html"):
    reject(output.with_name(other).read_text(encoding="utf-8"))
for old, new in [
        (MARKER, MARKER.replace('="1"', '="0"')), (MOUNT, MOUNT + '<script>other()</script>'),
        ('id="importSummary"></span>', 'id="importSummary">file.html</span>'),
        ('id="importHtml"', 'id="importRefresh"'), ('id="importHtml"', 'id="importHtml" autofocus'),
        ('id="importStart"', 'id="importCancel"'), ('id="importCancel"', 'id="importStart"'),
        ('type="button" disabled>', 'type="button">'), ('type="button" hidden disabled>', 'type="submit">'),
        ('id="importStart" type="button" hidden', 'id="importStart" type="button"'),
        ('aria-live="polite"', ''), ('role="alert"', ''), ('role="status"', 'role="alert"'),
        ('</main>', '<input type="file"></main>'), ('</main>', '<img src="other"></main>'),
        ('href="rooted://settings"', 'href="other"'), ('data-go="history"', 'data-go="import"'),
        ('<head>', '<head><base href="other">'), ('<style>', '<style>button{display:none}'),
        ('src="common.js"', 'src="other.js"'), ('</h1>', '</h1><p onclick="other()"></p>')]:
    reject(text.replace(old, new))
payload = encode(catalog)
for lang, messages in catalog.items():
    for key, value in messages.items():
        reject(text.replace(payload, encode({**catalog, lang: {**messages, key: value + "!"}})))
    reject(text.replace(payload, encode({**catalog, lang: {**messages, "labels.import.other": "extra"}})))
    reject(text.replace(payload, "{" + encode(lang) + ":{}, " + payload[1:]))
print("PASS", count, "import readback refusals; no embedded form, file data or automatic action")
