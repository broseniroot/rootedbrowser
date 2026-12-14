"""Keep the shared close dialog without enabling either action at startup."""
from html import escape
import importlib.util
import json
from pathlib import Path

# CMake invokes isolated Python. Load the adjacent build helper explicitly.
spec = importlib.util.spec_from_file_location("stage_settings", Path(__file__).with_name("stage_settings.py"))
forms = importlib.util.module_from_spec(spec)
spec.loader.exec_module(forms)
BODY = '<body class="popup" data-page="confirm">'
MARKER = BODY.replace("<body ", '<body data-rooted-confirm="1" ')
MOUNT = forms.MOUNT
LABELS = json.loads((forms.SOURCE / "locales/ru-RU.json").read_text(encoding="utf-8"))


def fallback(name):
    return escape(LABELS["labels." + name], quote=False)


def verify_head(head):
    title = ('<title data-rl="0:labels.confirm.closeTheBrowserRooted">' +
             fallback("confirm.closeTheBrowserRooted") + '</title>')
    forms.verify_card_head(head, title)


class Controls:
    def verify(self, text):
        # Keep the two numbers as separate text nodes for translation.
        # Cancel precedes Close; neither may run while the decision is stale.
        expected = (
            '<div class="popup-body"><div class="popup-head"><div class="popup-symbol">'
            '<span data-icon="window" aria-hidden="true"></span></div><div class="popup-copy">'
            '<h1 data-rl="0:labels.confirm.closeTheBrowser">' + fallback("confirm.closeTheBrowser") + '</h1>'
            '<p data-rl="0:labels.confirm.openTabs 2:labels.confirm.allOfThemWillClose">' +
            fallback("confirm.openTabs") + ' <span id="count">?</span>' +
            fallback("confirm.allOfThemWillClose") +
            '<span data-rl="0:labels.confirm.downloadsInProgress 2:labels.confirm.willBeCanceled" '
            'id="downloadsNote" hidden> ' + fallback("confirm.downloadsInProgress") +
            ' <span id="downloads">0</span> ' + fallback("confirm.willBeCanceled") +
            '</span></p></div></div><div class="dialog-actions">'
            '<button data-rl="0:labels.settings.cancel" class="button" id="no" type="button" disabled>' +
            fallback("settings.cancel") + '</button>'
            '<button data-rl="0:labels.index.close" class="button danger" id="yes" type="button" disabled>' +
            fallback("index.close") + '</button></div></div>')
        if text != expected:
            raise ValueError("unexpected confirmation counts, actions or fallback labels")


def stage(source):
    start = forms.once(source, BODY)
    head, body = source[:start], source[start + len(BODY):]
    kept = body[:forms.once(body, MOUNT)]
    for action in ("no", "yes"):
        button = f'id="{action}" type="button"'
        forms.once(kept, button)
        kept = kept.replace(button, button + " disabled")
    Controls().verify(kept)
    head = forms.stage_head(head, kept)
    verify_head(head)
    return head + MARKER + kept + MOUNT + "</body></html>"


def test(source):
    page = stage(source)
    if page != stage(source) or page.count("<script") != 3:
        raise ValueError("unstable dialog or unknown script")
    if stage(source.replace(MOUNT, MOUNT + "<script>other()</script>")) != page:
        raise ValueError("controller survived after mount")
    tests = [(BODY, BODY.replace("popup", "other")), (MOUNT, ""), (MOUNT, MOUNT * 2),
             ('id="count"', 'id="downloads"'), ('id="count">?', 'id="count">1'),
             ('id="downloadsNote" hidden', 'id="downloadsNote"'),
             ('id="downloads">0', 'id="downloads">5'),
             ('2:labels.confirm.willBeCanceled', '1:labels.confirm.willBeCanceled'),
             ('id="no"', 'id="yes"'), ('id="yes"', 'id="yes" autofocus'),
             ('id="yes"', 'id="yes" id="again"'), ('id="no"', 'id="no" disabled'),
             ('id="no"', 'id="no" onclick="other()"'),
             ('type="button"', 'type="submit"'),
             ('</h1>', '</h1><a href="other">more</a>'),
             ('<head>', '<head><script>extra()</script>'), ('<style>', '<style>button{opacity:0}'),
             ('rooted://app/inter-rooted.woff2', 'other.woff2')]
    for marker, bad in tests:
        if marker not in source:
            raise ValueError("missing drift fixture " + marker)
        try:
            stage(source.replace(marker, bad))
        except ValueError:
            continue
        raise ValueError("accepted altered close dialog: " + marker)
    print("PASS shared close card, two counters, Cancel first, both actions inert,",
          len(tests), "drift checks")


if __name__ == "__main__":
    forms.run(stage, test, __doc__)
