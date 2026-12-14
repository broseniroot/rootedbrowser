"""Read back the Linux error card and reject an unfiltered or altered one."""
import json
from pathlib import Path
import sys

from package import error_receipt
from stage_error import MARKER, MOUNT, RETRY, stage

source, output = map(Path, sys.argv[1:])
original = source.read_text(encoding="utf-8")
text = output.read_text(encoding="utf-8")
if text != stage(original) or text == original:
    raise SystemExit("Packaged error page is not the selected projection")

catalog = error_receipt(text)
keys = {"labels.error." + key for key in ("rootedPageLoadError", "pageLoadErrorRooted",
        "couldnTOpenThePage", "checkYourConnectionAndTryAgain", "tryAgain", "technicalDetails")}
if any({k for k in labels if not k.startswith("common.")} != keys for labels in catalog.values()):
    raise SystemExit("Wrong error translation selection")


def encode(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")


def edit(old, new):
    if old not in text:
        raise SystemExit("Missing fixture marker: " + old[:96])
    return text.replace(old, new)


tests = [original, output.with_name("settings.html").read_text(encoding="utf-8"),
         output.with_name("design.html").read_text(encoding="utf-8")]
for old, new in [
        (MARKER, MARKER.replace('data-rooted-error="1"', 'data-rooted-error="0"')),
        (MARKER, MARKER + '<p id="errorUrl"></p>'),
        ('</details>', '<p id="errorText"></p></details>'),
        ('id="pageError"', 'id="other"'), ('id="errorCode"', 'id="errorCode" hidden'),
        ('id="errorIcon"', 'id="errorIcon" title="extra"'),
        ('id="errorTitle"', 'id="errorTitle" data-go="settings"'),
        ('id="errorDescription"', 'id="errorDescription" contenteditable'),
        ('id="errorDetails"', 'id="errorDetails" open'),
        ('data-error-code="0"', 'data-error-code="-3"'),
        (RETRY + " disabled", RETRY), (RETRY, RETRY + ' onclick="other()"'),
        (RETRY, RETRY + ' autofocus'), (RETRY, RETRY + ' id="duplicate"'),
        ('</button>', '</button><button>another</button>'),
        ('<head>', '<head><base href="other">'),
        ('<style>', '<style>button{display:none}'),
        ('rooted://app/inter-rooted.woff2', 'other.woff2'),
        ('<script src="common.js"></script>', '<script src="other.js"></script>'),
        (MOUNT, MOUNT + "<script>extra()</script>"), (MOUNT, ""),
        ("labels.error.tryAgain", "labels.error.other")]:
    tests.append(edit(old, new))

payload = encode(catalog)
for lang, other in (("ru-RU", "en-US"), ("en-US", "ru-RU")):
    for key in sorted(keys):
        replaced = {**catalog, lang: {**catalog[lang], key: catalog[other][key]}}
        tests.append(edit(payload, encode(replaced)))
    missing = {**catalog, lang: {k: v for k, v in catalog[lang].items() if k != "labels.error.tryAgain"}}
    tests.append(edit(payload, encode(missing)))
    tests.append(edit(payload, "{" + encode(lang) + ":{}, " + payload[1:]))

for i, page in enumerate(tests):
    try:
        error_receipt(page)
    except ValueError:
        continue
    raise SystemExit(f"Incorrect staged error page accepted: {i}")
print("PASS", len(tests), "error readback refusals;", sum(map(len, catalog.values())),
      "packaged labels match source; no request fields")
