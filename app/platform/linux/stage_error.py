"""Stage the shared error card without request data or native Windows controllers."""
from html import escape
import importlib.util
import json
from pathlib import Path
import re

# CMake invokes isolated Python. Load this sibling, never a module from cwd.
spec = importlib.util.spec_from_file_location("stage_settings", Path(__file__).with_name("stage_settings.py"))
forms = importlib.util.module_from_spec(spec)
spec.loader.exec_module(forms)
BODY = '<body class="error-page" data-page="error">'
MARKER = BODY.replace("<body ", '<body data-rooted-error="1" ')
MOUNT = forms.MOUNT
RETRY = 'id="errorRetry" type="button"'
LABELS = json.loads((forms.SOURCE / "locales/ru-RU.json").read_text(encoding="utf-8"))


def label(tag, key, attrs=""):
    """Check the generated fallback as well as the translation slot."""
    name = "labels.error." + key
    return f'<{tag} data-rl="0:{name}"{attrs}>{escape(LABELS[name], quote=False)}</{tag}>'


class Controls:
    def verify(self, text):
        # A single inert action, and no unverified attributes, links, labels
        # or placeholders. The tab controller enables Retry only when eligible.
        expected = (
            '<main id="pageError" class="error-overlay" data-error-kind="other" data-error-code="0">'
            '<section class="error-card"><div id="errorIcon" class="error-symbol" aria-hidden="true">!</div>'
            '<div class="error-content">' +
            label("p", "rootedPageLoadError", ' class="error-kicker"') +
            label("h1", "couldnTOpenThePage", ' id="errorTitle"') +
            label("p", "checkYourConnectionAndTryAgain", ' id="errorDescription" class="error-description"') +
            '<div id="errorActions" class="error-actions">' +
            label("button", "tryAgain", f' class="button primary" {RETRY} disabled') +
            '</div><details id="errorDetails">' +
            label("summary", "technicalDetails") +
            '<div class="error-technical"><code id="errorCode"></code></div></details>'
            '</div></section></main>')
        if text != expected:
            raise ValueError("unexpected error controls, fallback text or request fields")


def verify_head(head):
    # Reject new preload destinations, event handlers or opaque styles.
    # Reuse exactly the Windows shared sheets, not the extra browser chrome.
    styles = "\n".join((forms.SOURCE / (name + ".css")).read_text(encoding="utf-8")
                       for name in ("common", "notifications", "design", "phase6", "workspace", "ui-v2"))
    expected = (
        '<!doctype html>\n<html lang="ru" data-ui="v2"><head><meta charset="utf-8">'
        '<link rel="expect" href="#rooted-translated" blocking="render"><script></script>'
        '<meta name="viewport" content="width=device-width,initial-scale=1">' +
        label("title", "pageLoadErrorRooted") +
        '<link rel="preload" href="rooted://app/inter-rooted.woff2" as="font" type="font/woff2" crossorigin>'
        '<style>' + styles + '</style><script src="common.js"></script></head>')
    # stage_head and the package receipt separately verify the i18n runtime.
    if re.sub(r'<script>.*?</script>', '<script></script>', head, count=1, flags=re.S) != expected:
        raise ValueError("unexpected error head, stylesheet or resource links")


def stage(source):
    start = forms.once(source, BODY)
    head, body = source[:start], source[start + len(BODY):]
    kept = body[:forms.once(body, MOUNT)]
    # Strip the complete address block and free-form error text before
    # preparing translations. Nothing after MOUNT belongs to this projection.
    address = ('<div class="error-address">' + label("span", "address") +
               '<p id="errorUrl" class="error-url"></p></div>')
    for field in (address, '<p id="errorText"></p>'):
        forms.once(kept, field)
        kept = kept.replace(field, "")
    forms.once(kept, RETRY)
    kept = kept.replace(RETRY, RETRY + " disabled")
    Controls().verify(kept)
    head = forms.stage_head(head, kept)
    verify_head(head)
    return head + MARKER + kept + MOUNT + "</body></html>"


def test(source):
    page = stage(source)
    if page != stage(source) or page.count("<script") != 3:
        raise ValueError("non-deterministic stage or unexpected controller")
    for field in ('id="errorUrl"', 'id="errorText"', "labels.error.address", "window.__rootedEvent"):
        if field in page:
            raise ValueError("unexpected error field: " + field)
    if stage(source.replace(MOUNT, MOUNT + "<script>extra()</script>")) != page:
        raise ValueError("unexpected post-mount controller")
    tests = [(BODY, BODY.replace('class=', 'hidden class=')), (MOUNT, ""), (MOUNT, MOUNT * 2),
             ('id="pageError"', 'id="other"'), ('id="errorTitle"', 'id="errorTitle" hidden'),
             ('id="errorDescription"', 'id="errorUrl"'), ('id="errorIcon"', 'id="errorIcon" tabindex="1"'),
             ('id="errorText"', 'id="errorDebug"'), ('id="errorUrl"', 'id="errorLocation"'),
             ('id="errorCode"', 'id="errorCode" contenteditable'),
             (RETRY, RETRY + ' onclick="other()"'), (RETRY, RETRY + " disabled"),
             (RETRY, RETRY + ' id="duplicate"'), (RETRY, RETRY.replace("button", "submit")),
             ('</main>', '<a href="other">more</a></main>'),
             ('<head>', '<head><script>extra()</script>'),
             ('<style>', '<style>body{display:none}'), ('rooted://app/inter-rooted.woff2', 'other.woff2')]
    for marker, bad in tests:
        if marker not in source:
            raise ValueError("missing drift fixture " + marker)
        try:
            stage(source.replace(marker, bad))
        except ValueError:
            continue
        raise ValueError("accepted changed error template: " + marker)
    print("PASS shared error card, no address or raw error text, one disabled retry,",
          len(tests), "drift checks")


if __name__ == "__main__":
    forms.run(stage, test, __doc__)
