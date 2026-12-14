"""Verify generated / staged settings separately, without a live session."""
import json
from pathlib import Path
import shutil
import subprocess
import sys

from package import data_dialog_receipt, settings_receipt
from stage_settings import stage

source, output = map(Path, sys.argv[1:])
original = source.read_text(encoding="utf-8")
text = output.read_text(encoding="utf-8")
if text != stage(original) or text == original:
    raise SystemExit("Runtime UI must contain the reduced page only")

catalog, script = settings_receipt(text)
label = "settings.locale.label"
tests = [original, text.replace(catalog["en-US"][label], catalog["ru-RU"][label])]
for old, new in [
        ('id="uiLocale"', 'id="unused"'),
        ('id="search"', 'id="other"'),
        ('id="showBar"', 'id="other"'),
        ('id="uiScale"', 'id="unboundScale"'),
        ('id="uiScaleHint"', 'id="noHint"'),
        ('aria-describedby="uiScaleHint uiScaleNote"', 'aria-describedby="uiScaleNote"'),
        ('for="uiScale"', 'for="search"'),
        ('id="uiScale" data-rooted-select="off"', 'id="uiScale" data-rooted-select="on"'),
        ('labels.settings.matchSystem', 'labels.settings.matchWindows'),
        ('Как в системе</option>', 'Как в Windows</option>'),
        ('value="125">125 %', 'value="125">150 %'),
        ('value="80">80 %', 'value="79">79 %'),
        ('<option value="90">90 %</option>', ''),
        ('value="200">200 %', 'value="200">200 %</option><option value="200">200 %'),
        ('id="uiScaleNote"', 'id="uiScaleNote" aria-hidden="true"'),
        ('<button ', '<input type="file"><button '),
        ('value="brave"', 'value="other"'),
        ('href="rooted://history"', 'href="rooted://unsupported"'),
        ('<script src="common.js"></script>', '<script src="other.js"></script>'),
        ('<head>', '<head><script>extra()</script>'),
        ('RootedI18n.mount()', 'other()'),
        ('k: "locale", v: locale', 'k: "other", v: locale'),
        ('"labels.settings.searchEngine"', '"labels.settings.other"'),
        ('"settings.locale.hint"', '"settings.locale.changed"')]:
    if old not in text:
        raise SystemExit("Missing fixture marker: " + old)
    tests.append(text.replace(old, new))


def altered(old, new):
    if not old or old not in text or old == new:
        raise SystemExit("Missing settings fixture: " + old[:60])
    tests.append(text.replace(old, new))


# An option must say what it does in the initial markup and after a locale
# change. Keep the initial cancellation-safe choice first and selectable.
actions = {"confirm": "askBeforeClosingTheWindow", "close": "closeTheWindowImmediately",
           "keep": "keepANewTabOpen"}
for value, key in actions.items():
    other = "confirm" if value != "confirm" else "close"
    name = "labels.settings." + key
    target = "labels.settings." + actions[other]
    visible = catalog["ru-RU"][name]
    option = f'<option data-rl="0:{name}" value="{value}">{visible}</option>'
    for replacement in ("", option + option, option.replace(name, target),
                        option.replace(visible, catalog["ru-RU"][target]),
                        option.replace(f'value="{value}"', f'value="{other}"'),
                        option.replace("<option ", "<option hidden "),
                        option.replace("<option ", "<option selected "),
                        option.replace("<option ", "<option disabled ")):
        altered(option, replacement)
    for language, labels in catalog.items():
        original = json.dumps(labels, ensure_ascii=False, separators=(",", ":"))
        swapped = {**labels, name: labels[target], target: labels[name]}
        changed = json.dumps(swapped, ensure_ascii=False, separators=(",", ":"))
        altered(original.replace("<", "\\u003c"), changed.replace("<", "\\u003c"))
for old, new in [
        ('<section class="panel">', '<section class="panel" hidden>'),
        ('<section class="panel">', '<section class="panel" aria-hidden="true">'),
        ('<section class="panel">', '<!--<section class="panel">--><section hidden>'),
        ('for="lastTabClose"', 'for="uiScale"'),
        ('id="lastTabClose"', 'id="lastTabClose" aria-hidden="true"'),
        ('id="lastTabClose"', 'id="lastTabClose" autofocus'),
        ('id="lastTabClose"', 'id="lastTabClose" multiple'),
        ('<p id="lastTabCloseHint"></p>', ''),
        ('<p id="lastTabCloseHint"></p>', '<p id="lastTabCloseHint" hidden></p>'),
        ('<style>', '<style>#lastTabClose{display:none}'),
        ('<head>', '<head><base href="other">'),
        ('rooted://app/inter-rooted.woff2', 'other.woff2')]:
    altered(old, new)
# The history route and bookmark-deletion request share their Windows
# styling, not their permissions. Require the complete inert first paint.
history = "labels.settings.clearBrowsingHistory"
marks = "labels.settings.deleteAllBookmarks"
rows = []
for name, other, key, opposite in (("clearHistory", "clearBookmarks", history, marks),
                                   ("clearBookmarks", "clearHistory", marks, history)):
    visible = catalog["ru-RU"][key]
    row = (f'<button type="button" class="danger-row" id="{name}" '
           'aria-describedby="browserDataHint" disabled>'
           '<span data-icon="trash" aria-hidden="true"></span>'
           f'<span data-rl="0:{key}">{visible}</span>'
           '<span data-icon="chevron" aria-hidden="true"></span></button>')
    rows.append(row)
    for replacement in ("", row + row, row.replace(name, other), row.replace(key, opposite),
                        row.replace(visible, catalog["ru-RU"][opposite]),
                        row.replace(" disabled", ""), row.replace(" disabled", " hidden"),
                        row.replace(" disabled", ' disabled="false"'),
                        row.replace(" disabled", " disabled autofocus"),
                        row.replace("browserDataHint", "settingsStatus"),
                        row.replace('type="button"', 'type="submit"'),
                        row.replace("danger-row", "danger-row primary"),
                        row.replace(" disabled", ' disabled onclick="clear()"')):
        altered(row, replacement)
altered("".join(rows), "".join(reversed(rows)))
for old, new in (
        ('id="browserDataControls" hidden>', 'id="browserDataControls">'),
        ('id="browserDataControls" hidden>', 'id="browserDataControls" hidden style="display:block">'),
        ('id="browser-data"', 'id="other"'), ('<p id="browserDataHint"></p>', ''),
        ('<p id="browserDataHint"></p>', '<p id="browserDataHint">Wrong scope</p>'),
        ('<p id="browserDataStatus" role="status" hidden></p>', ''),
        ('id="browserDataStatus" role="status" hidden>', 'id="browserDataStatus" role="status">'),
        ('id="browserDataStatus" role="status" hidden>', 'id="browserDataStatus" role="alert" hidden>')):
    altered(old, new)


def encode(labels):
    return json.dumps(labels, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")


for key in ("labels.settings.browserData", history, marks, "settings.deleteAllBookmarks",
            "settings.allSavedBookmarksWillBePermanentlyDeleted", "settings.deleteAll",
            "settings.bookmarksDeleted", "common.cancel"):
    for lang, labels in catalog.items():
        # Simulate Cancel displayed over the positive action or vice versa.
        opposite = "settings.deleteAll" if key == "common.cancel" else "common.cancel"
        altered(encode(labels), encode({**labels, key: labels[opposite]}))
    reduced = {lang: {k: v for k, v in labels.items() if k != key} for lang, labels in catalog.items()}
    altered(encode(catalog), encode(reduced))

for num, test in enumerate(tests):
    try:
        settings_receipt(test)
    except ValueError:
        continue
    raise SystemExit("Accepted altered settings payload: " + str(num))
print("PASS", len(tests), "settings readback refusals;",
      sum(len(entries) for entries in catalog.values()), "packaged translations match source")

common = output.with_name("common.js").read_text(encoding="utf-8")
library = output.with_name("data.html").read_text(encoding="utf-8")
data_dialog_receipt(common, library)
substitutions = [
    ("no.autofocus = true;", "yes.autofocus = true;"),
    ("no.onclick = () => finish(false);", "no.onclick = () => finish(true);"),
    ("yes.onclick = () => finish(true);", "yes.onclick = () => finish(false);"),
    ("d.showModal();\n      no.focus();", "d.showModal();\n      yes.focus();"),
    ('d.addEventListener("cancel",', 'd.addEventListener("other",'),
    ("if (dialogOpen) return Promise.resolve(false);", "if (dialogOpen) return Promise.resolve(true);"),
]
for old, new in substitutions:
    if common.count(old) != 1 or library.count(old) != 1:
        raise SystemExit("Unexpected shared dialog: " + old)
    for pair in ((common.replace(old, new), library), (common, library.replace(old, new)),
                 (common.replace(old, new), library.replace(old, new))):
        try:
            data_dialog_receipt(*pair)
        except ValueError:
            continue
        raise SystemExit("Accepted altered shared confirmation: " + old)
print("PASS", 3 * len(substitutions), "confirmation script substitutions rejected across both pages")

node = shutil.which("node")
if node:
    subprocess.run([node, Path(__file__).with_name("test_settings_locale.mjs")],
                   input=json.dumps({"catalog": catalog, "script": script}),
                   text=True, check=True, timeout=10)
else:
    print("SKIP language controller simulation: install Node.js to exercise it")
