"""Check exactly the controls, order, accessibility and translations of first-run.html."""
from html.parser import HTMLParser
import json
from pathlib import Path
import sys

from package import first_run_receipt
from stage_first_run import MARKER, MOUNT, REQUIRED, stage


class Form(HTMLParser):
    def __init__(self):
        super().__init__()
        self.ids = set()
        self.controls = []
        self.steps = []
        self.links = []
        self.groups = []

    def handle_starttag(self, tag, attrs):
        attributes = dict(attrs)
        if len(attributes) != len(attrs) or any(key.startswith("on") for key in attributes):
            raise ValueError("duplicate attributes or scripting")
        if tag in {"iframe", "object", "embed", "textarea", "select"}:
            raise ValueError("unexpected first-run tag")
        if any(key in attributes for key in ("action", "formaction", "srcdoc", "autofocus")):
            raise ValueError("unexpected form endpoint or focus")
        key = attributes.get("id")
        if key:
            if key in self.ids:
                raise ValueError("duplicate first-run ID")
            self.ids.add(key)
        for url in ("href", "src"):
            if url in attributes:
                self.links.append(attributes[url])
        if tag == "li":
            self.steps.append(attributes["data-stage"])
        if tag == "fieldset":
            self.groups.append((key, attributes["aria-labelledby"], attributes["aria-describedby"],
                                "hidden" in attributes))
        if tag == "form":
            self.controls.append((tag, key))
        if tag == "input":
            self.controls.append((attributes["type"], attributes["name"],
                                  attributes["value"], "checked" in attributes))
        if tag == "button":
            self.controls.append((attributes["type"], key, "hidden" in attributes))
        if key == "welcomePreview" and ("inert" not in attributes or attributes.get("aria-hidden") != "true"):
            raise ValueError("first-run preview must not receive input")


def encode(obj):
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")


source, output = map(Path, sys.argv[1:])
original = source.read_text(encoding="utf-8")
text = output.read_text(encoding="utf-8")
if text == original or text != stage(original) or output.with_name("welcome.html").read_text(
        encoding="utf-8") != original:
    raise SystemExit("First-run must be a separate reduction of the untouched offline setup")
catalog = first_run_receipt(text)
form = Form()
form.feed(text)
form.close()
if (form.steps != ["language", "theme"] or
        form.links != ["#rooted-translated", "common.js"] or
        form.groups != [(key, "welcomeTitle", "welcomeHint", True)
                        for key in ("welcomeChoices", "welcomeThemes")] or
        form.controls != [("form", "welcomeForm"), ("button", "welcomeBack", True),
                          ("radio", "locale", "en-US", True), ("radio", "locale", "ru-RU", False),
                          ("radio", "theme", "dark", False), ("radio", "theme", "light", False),
                          ("radio", "theme", "system", False), ("button", "welcomeCancel", True),
                          ("submit", "welcomeNext", True), ("button", "welcomeRetry", True)]):
    raise SystemExit("Unexpected Linux first-run actions or focus order")
if any(key in text for key in ('data-stage="import"', 'welcome.import', 'welcomeImport',
                               'welcomeDone', 'import.html', 'session-only-v1', 'content:" / 3"')):
    raise SystemExit("Unfiltered setup action or label")

count = 0


def reject(sample):
    global count
    if sample == text:
        raise ValueError("missing mutation fixture")
    try:
        first_run_receipt(sample)
    except ValueError:
        count += 1
        return
    raise SystemExit(f"Altered first-run document accepted: {count}")


reject(original)
for other in ("design.html", "settings.html", "confirm.html", "error.html"):
    reject(output.with_name(other).read_text(encoding="utf-8"))
for tag, wrong in [
        (MARKER, MARKER.replace('="1"', '="0"')), (MOUNT, MOUNT + '<script>other()</script>'),
        ('<form id="welcomeForm">', '<form action="other" id="welcomeForm">'),
        ('value="en-US"', 'value="ru-RU"'), ('value="dark"', 'value="system"'),
        ('id="welcomeCancel"', 'id="welcomeImport"'), ('id="welcomeNext" hidden', 'id="welcomeNext"'),
        ('type="submit"', 'type="button"'), ('id="welcomeRetry"', 'id="welcomeBack"'),
        ('role="alert"', ''), ('aria-describedby="welcomeHint"', ''),
        ('aria-hidden="true" inert', ''), ('</form>', '<button>extra</button></form>'),
        ('<head>', '<head><base href="other">'), ('<style>', '<style>input{display:none}'),
        ('content:" / 2"', 'content:" / 3"'), ('src="common.js"', 'src="other.js"')]:
    reject(text.replace(tag, wrong))
payload = encode(catalog)
for lang, labels in catalog.items():
    for key in sorted(REQUIRED):
        reject(text.replace(payload, encode({**catalog, lang: {**labels, key: labels[key] + "!"}})))
    reject(text.replace(payload, encode({**catalog, lang: {**labels, "welcome.import": "extra"}})))
    reject(text.replace(payload, "{" + encode(lang) + ":{}, " + payload[1:]))
print("PASS", count, "first-run readback refusals;", sum(map(len, catalog.values())),
      "paired labels checked; two accessible groups, no external controls")
