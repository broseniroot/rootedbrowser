"""Stage the shared session banner without navigation or a Windows-only controller."""
from html import escape
import importlib.util
import json
from pathlib import Path

# CMake runs in isolated mode. Load just the adjacent shared staging helper.
spec = importlib.util.spec_from_file_location("stage_settings", Path(__file__).with_name("stage_settings.py"))
forms = importlib.util.module_from_spec(spec)
spec.loader.exec_module(forms)
BODY = '<body class="popup session-sheet session-banner" data-page="session">'
MARKER = BODY.replace("<body ", '<body data-rooted-session="1" ')
MOUNT = forms.MOUNT
LABELS = json.loads((forms.SOURCE / "locales/ru-RU.json").read_text(encoding="utf-8"))


def fallback(key):
    return escape(LABELS["labels.session." + key], quote=False)


def verify_head(head):
    title = ('<title data-rl="0:labels.session.restorePreviousSessionRooted">' +
             fallback("restorePreviousSessionRooted") + "</title>")
    forms.verify_card_head(head, title)


def controls(staged):
    # Windows immediately reopens the tab set. Here the same banner also
    # describes a deferred tab: explain what the current action will do
    # before enabling it. No favicon, link, URL or implicit affirmative action.
    hint = ('<span class="session-hint" id="sessionHint"></span>' if staged else
            '<span data-rl="0:labels.session.thisNewTabWillCloseAfter" class="session-hint"> ' +
            fallback("thisNewTabWillCloseAfter") + "</span>")
    end = ' type="button" disabled>' if staged else ' type="button">'
    return (
        '<div class="session-bar" role="region" aria-labelledby="sessionTitle" aria-describedby="sessionNote">'
        '<div class="session-icon" aria-hidden="true"><span data-icon="session-tabs" aria-hidden="true">'
        '</span></div><div class="session-copy"><h1 data-rl="0:labels.session.continueWhereYouLeftOff" '
        'id="sessionTitle">' + fallback("continueWhereYouLeftOff") +
        '</h1><p id="sessionNote"><span id="count">?</span> '
        '<span data-rl="0:labels.session.tabs" id="countWord">' + fallback("tabs") +
        '</span><span id="sessionHosts"></span>' + hint +
        '</p></div><div class="session-sites" id="sessionSites" aria-hidden="true"></div>'
        '<div class="session-actions"><button data-rl="0:labels.session.notNow" class="button quiet-button" '
        'id="no"' + end + fallback("notNow") +
        '</button><button data-rl="0:labels.session.restore" class="button primary" id="yes"' + end +
        fallback("restore") + '</button></div></div>')


class Controls:
    def verify(self, text):
        forms.check(text == controls(True), "unexpected restoration prompt, actions or labels")


def stage(source):
    pos = forms.once(source, BODY)
    head, body = source[:pos], source[pos + len(BODY):]
    original = body[:forms.once(body, MOUNT)]
    forms.check(original == controls(False), "unexpected session banner markup")
    # Keep the template, not its OSR, automatic tab-opening or icon scripts.
    start = forms.once(original, '<span data-rl="0:labels.session.thisNewTabWillCloseAfter"')
    end = original.index("</span>", start) + len("</span>")
    kept = (original[:start] + '<span class="session-hint" id="sessionHint"></span>' + original[end:])
    kept = kept.replace('type="button">', 'type="button" disabled>')
    Controls().verify(kept)
    head = forms.stage_head(head, kept)
    verify_head(head)
    return head + MARKER + kept + MOUNT + "</body></html>"


def test(source):
    page = stage(source)
    forms.check(page == stage(source) and page.count("<script") == 3, "unstable banner or new script")
    forms.check(stage(source.replace(MOUNT, MOUNT + "<script>other()</script>")) == page,
                "unexpected controller after mount")
    tests = [(BODY, BODY.replace("popup", "other")), (MOUNT, ""), (MOUNT, MOUNT * 2),
             ('role="region"', ''), ('aria-labelledby="sessionTitle"', 'aria-labelledby="count"'),
             ('aria-describedby="sessionNote"', ''), ('id="count">?', 'id="count">8'),
             ('id="countWord"', 'id="count"'), ('id="sessionHosts"></span>', 'id="sessionHosts">x</span>'),
             ('id="sessionSites"', 'id="sessionSites" data-src="other"'),
             ('id="no"', 'id="yes"'), ('id="yes"', 'id="yes" autofocus'),
             ('id="yes"', 'id="yes" id="extra"'), ('id="no"', 'id="no" disabled'),
             ('type="button"', 'type="submit"'), ('type="button"', 'type="button" onclick="other()"'),
             ('0:labels.session.restore"', '0:labels.session.notNow"'),
             ('</h1>', '</h1><a href="other">more</a>'), ('</p>', '<img src="other"></p>'),
             ('<head>', '<head><script>extra()</script>'), ('<style>', '<style>button{opacity:0}'),
             ('rooted://app/inter-rooted.woff2', 'other.woff2')]
    for marker, bad in tests:
        forms.check(marker in source, "missing session test marker " + marker)
        try:
            stage(source.replace(marker, bad))
        except ValueError:
            continue
        raise ValueError("accepted changed session prompt: " + marker)
    print("PASS shared session banner, no host data, Not now first, both actions inert,",
          len(tests), "drift checks")


if __name__ == "__main__":
    forms.run(stage, test, __doc__)
