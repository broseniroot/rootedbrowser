"""Require a selected and localized appearance form; reject a full editor."""
import json
from pathlib import Path
import sys

from package import design_receipt, settings_receipt
from stage_design import stage

source, output = map(Path, sys.argv[1:])
original = source.read_text(encoding="utf-8")
text = output.read_text(encoding="utf-8")
if text != stage(original) or text == original:
    raise SystemExit("Runtime UI must contain only the selected appearance form")

catalog = design_receipt(text)
sibling = output.with_name("settings.html").read_text(encoding="utf-8")
settings_receipt(sibling)
tests = [original, sibling]
for old, new in [
        ('data-rooted-design-page="1"', 'data-rooted-design-page="0"'),
        ('id="baseTheme"', 'id="other"'),
        ('id="baseAccent"', 'id="other"'),
        ('id="tabsPosition"', 'id="other"'),
        ('id="recipeApply" type="button" disabled', 'id="recipeApply" type="submit"'),
        ('maxlength="512"', 'maxlength="65536"'),
        ('labels.design.right" value="right">Справа',
         'labels.design.right" value="right">Слева'),
        ('<select ', '<input type="file"><select '),
        ('value="dark"', 'value="autodark"'),
        ('value="system"', 'value="custom"'),
        ('value="lilac"', 'value="other"'),
        ('href="rooted://design"', 'href="rooted://unsupported"'),
        ('<script src="common.js"></script>', '<script src="other.js"></script>'),
        ('<head>', '<head><script>extra()</script>'),
        ('RootedI18n.mount()', 'other()'),
        ('"labels.design.baseTheme"', '"labels.design.other"'),
        ('"labels.design.baseAccent"', '"labels.design.changed"')]:
    if old not in text:
        raise SystemExit("Missing fixture marker: " + old)
    tests.append(text.replace(old, new))
for label in ("labels.design.baseTheme", "labels.design.baseAccent"):
    tests.append(text.replace(catalog["en-US"][label], catalog["ru-RU"][label]))


def encode(obj):
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")


# Removing a shared label in both languages must not evade the pair check.
payload = encode(catalog)
key = next(name for name in catalog["en-US"] if name.startswith("common."))
trimmed = {lang: {k: v for k, v in data.items() if k != key} for lang, data in catalog.items()}
tests.extend([text.replace(payload, encode(trimmed)),
              text.replace(payload, '{"en-US":{},' + payload[1:])])

for num, test in enumerate(tests):
    try:
        design_receipt(test)
    except ValueError:
        continue
    raise SystemExit("Accepted altered appearance payload: " + str(num))
print("PASS", len(tests), "appearance readback refusals;",
      sum(len(entries) for entries in catalog.values()), "packaged translations match source")
