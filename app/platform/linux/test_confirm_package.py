"""Read back the two-count Linux close dialog, including its initial safe state."""
import json
from pathlib import Path
import sys

from package import confirm_receipt
from stage_confirm import MARKER, MOUNT, stage

source, output = map(Path, sys.argv[1:])
original = source.read_text(encoding="utf-8")
text = output.read_text(encoding="utf-8")
if text != stage(original) or text == original:
    raise SystemExit("Packaged close card must not include the unfiltered Windows handler")
catalog = confirm_receipt(text)
keys = {"labels.confirm." + key for key in ("closeTheBrowserRooted", "closeTheBrowser",
        "openTabs", "allOfThemWillClose", "downloadsInProgress", "willBeCanceled")}
keys.update({"labels.settings.cancel", "labels.index.close"})
if any({k for k in values if not k.startswith("common.")} != keys for values in catalog.values()):
    raise SystemExit("Unexpected close dialog translation selection")


def encode(obj):
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")


def edit(old, new):
    if old not in text:
        raise SystemExit("Missing close dialog fixture: " + old[:90])
    return text.replace(old, new)


tests = [original]
for other in ("design.html", "settings.html", "error.html"):
    tests.append(output.with_name(other).read_text(encoding="utf-8"))
for old, new in [
        (MARKER, MARKER.replace('data-rooted-confirm="1"', 'data-rooted-confirm="0"')),
        (MARKER, MARKER + '<form action="other"></form>'),
        ('id="count">?', 'id="count">0'), ('id="count"', 'id="tabs"'),
        ('id="downloads">0', 'id="downloads">99'),
        ('id="downloadsNote" hidden', 'id="downloadsNote"'),
        ('id="no"', 'id="no" hidden'), ('id="yes"', 'id="yes" autofocus'),
        ('id="no" type="button" disabled', 'id="no" type="button"'),
        ('id="yes" type="button" disabled', 'id="yes" type="button"'),
        ('id="no"', 'id="yes"'), ('id="yes"', 'id="yes" onclick="other()"'),
        ('type="button"', 'type="submit"'), ('</button>', '</button><button>extra</button>'),
        ('2:labels.confirm.willBeCanceled', '0:labels.confirm.willBeCanceled'),
        ('class="button danger"', 'class="button"'),
        ('<style>', '<style>button{display:none}'), ('<head>', '<head><base href="other">'),
        ('rooted://app/inter-rooted.woff2', 'other.woff2'),
        ('<script src="common.js"></script>', '<script src="other.js"></script>'),
        (MOUNT, MOUNT + '<script>other()</script>'), (MOUNT, "")]:
    tests.append(edit(old, new))
payload = encode(catalog)
for lang, other in (("en-US", "ru-RU"), ("ru-RU", "en-US")):
    for key in sorted(keys):
        replaced = {**catalog, lang: {**catalog[lang], key: catalog[other][key]}}
        tests.append(edit(payload, encode(replaced)))
    swapped = {**catalog[lang], "labels.settings.cancel": catalog[lang]["labels.index.close"],
               "labels.index.close": catalog[lang]["labels.settings.cancel"]}
    tests.append(edit(payload, encode({**catalog, lang: swapped})))
    tests.append(edit(payload, "{" + encode(lang) + ":{}, " + payload[1:]))

for i, sample in enumerate(tests):
    try:
        confirm_receipt(sample)
    except ValueError:
        continue
    raise SystemExit(f"Altered confirmation accepted: {i}")
print("PASS", len(tests), "confirm readback refusals;", sum(map(len, catalog.values())),
      "packaged labels match source; Close and Cancel distinct")
