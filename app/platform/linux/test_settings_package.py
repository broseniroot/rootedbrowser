"""Verify generated / staged settings separately, without a live session."""
import json
from pathlib import Path
import shutil
import subprocess
import sys

from package import settings_receipt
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
for num, test in enumerate(tests):
    try:
        settings_receipt(test)
    except ValueError:
        continue
    raise SystemExit("Accepted altered settings payload: " + str(num))
print("PASS", len(tests), "settings readback refusals;",
      sum(len(entries) for entries in catalog.values()), "packaged translations match source")

node = shutil.which("node")
if node:
    subprocess.run([node, Path(__file__).with_name("test_settings_locale.mjs")],
                   input=json.dumps({"catalog": catalog, "script": script}),
                   text=True, check=True, timeout=10)
else:
    print("SKIP language controller simulation: install Node.js to exercise it")
