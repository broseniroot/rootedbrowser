"""Stage the two shared first-run steps; leave offline welcome.html untouched."""
from hashlib import sha256
from html import escape
import importlib.util
import json
from pathlib import Path
import re

# CMake runs this under Python -I. Use only the adjacent build helper.
spec = importlib.util.spec_from_file_location("stage_settings", Path(__file__).with_name("stage_settings.py"))
forms = importlib.util.module_from_spec(spec)
spec.loader.exec_module(forms)
SOURCE = forms.SOURCE
BODY = '<body class="welcome-page" data-page="welcome">'
MARKER = BODY.replace("<body ", '<body data-rooted-first-run="1" ')
MOUNT = forms.MOUNT
# Pin just the reviewed static markup: no script, style or translated strings.
# Re-review controls, preview and focus order before accepting a new template.
REVIEWED = "628e313aa60240143d1809d107b6291e4e110800865cd1c38686923888bc2ef2"
REQUIRED = {"welcome." + key for key in (
    "title progress language languageHint theme themeHint session.languageHint session.themeHint "
    "back dark light system start next retry error loadError").split()}
REQUIRED.update("welcome.sample." + key for key in (
    "add address appearance bookmarks focus history notes photos reading search settings "
    "shortcuts tab travel").split())
REQUIRED.update("common.good" + key for key in ("Morning", "Afternoon", "Evening", "Night"))
CHARSET = '<meta charset="utf-8"><link rel="expect" href="#rooted-translated" blocking="render">'
VIEWPORT = '<meta name="viewport" content="width=device-width,initial-scale=1">'
OFFLINE = '<meta name="rooted-setup" content="session-only-v1">'
TITLE = '<title data-rl="0:welcome.title">' + escape(json.loads(
    (SOURCE / "locales/welcome/ru-RU.json").read_text(encoding="utf-8"))["welcome.title"]) + "</title>"


def styles(first_run):
    sheets = [(SOURCE / (name + ".css")).read_text(encoding="utf-8")
              for name in ("common", "notifications", "design", "phase6", "workspace", "ui-v2", "welcome")]
    if first_run:
        wizard = sheets[-1]
        forms.once(wizard, 'content:" / 3"')
        # No import controls on this page. Keep the reviewed secondary action's
        # size, focus handling and colours for Cancel. The preview is inert.
        wizard = wizard.replace('content:" / 3"', 'content:" / 2"').replace(
            "#welcomeSkip", "#welcomeCancel").replace("#welcomeLater,", "")
        start = forms.once(wizard, "@container (max-width:22rem)")
        end = forms.once(wizard, "@container (max-width:16rem)")
        forms.check(end > start, "unexpected small-screen rules")
        sheets[-1] = wizard[:start] + wizard[end:]
    return "\n".join(sheets)


def skeleton(first_run):
    lang = "ru" if first_run else "en"
    meta = "" if first_run else "  " + OFFLINE + "\n"
    script = '<script src="common.js"></script>' if first_run else "<script></script>"
    title = TITLE if first_run else "<title>ROOTED</title>"
    return ('<!doctype html>\n<html lang="' + lang + '" data-ui="v2">\n<head>\n  ' +
            CHARSET + '<script></script>\n' + meta + '  ' + VIEWPORT + '\n  ' + title +
            '\n  <style>' + styles(first_run) + '</style>' + script + '\n</head>\n')


def verify_head(head, first_run=True):
    # The i18n runtime and paired catalog are checked separately on read-back.
    plain = re.sub(r"<script>.*?</script>", "<script></script>", head, flags=re.S)
    forms.check(plain == skeleton(first_run), "unexpected first-run styles, scripts or resources")


def reviewed():
    template = (SOURCE / "welcome.html").read_text(encoding="utf-8")
    block = template[forms.once(template, BODY):forms.once(template, "<!--ROOTED_WELCOME-->")]
    forms.check(sha256(block.encode("utf-8")).hexdigest() == REVIEWED, "unreviewed welcome controls")
    return block[len(BODY):]


def selection():
    text = reviewed().replace('<li data-stage="import">3</li>', "")
    for item in ("welcomeLater", "welcomeImport", "welcomeStart"):
        text = "".join(line for line in text.splitlines(keepends=True) if f'id="{item}"' not in line)
    return text.replace('id="welcomeSkip" data-w="skip"', 'id="welcomeCancel"')


class Controls:
    def verify(self, text):
        forms.check(text == selection(), "unexpected first-run form, buttons or preview")


def stage(source):
    start = forms.once(source, BODY)
    head, body = source[:start], source[start + len(BODY):]
    forms.check(body[:forms.once(body, MOUNT)] == reviewed(), "unexpected shared wizard markup")
    verify_head(head, False)
    controls = selection()
    # Extract the common runtime and labels from the generated page. Do not
    # retain its offline marker, import controller or any code after mount.
    head = head.replace('<html lang="en"', '<html lang="ru"').replace(
        '  ' + OFFLINE + '\n', '').replace("<title>ROOTED</title>", TITLE)
    head = head.replace("<style>" + styles(False) + "</style>", "<style>" + styles(True) + "</style>")
    head = forms.stage_head(head, controls, REQUIRED)
    verify_head(head)
    return head + MARKER + controls + MOUNT + "</body></html>"


def test(source):
    page = stage(source)
    forms.check(page == stage(source) and page.count("<script") == 3, "unexpected first-run scripts")
    forms.check(stage(source.replace(MOUNT, MOUNT + "<script>other()</script>")) == page,
                "controller after mount survived")
    tests = [(BODY, BODY.replace("welcome", "other")), (MOUNT, ""), (MOUNT, MOUNT * 2),
             (OFFLINE, ""), ('id="welcomeForm"', 'id="welcomeForm" action="other"'),
             ('id="welcomeChoices"', 'id="welcomeThemes"'), ('value="ru-RU"', 'value="en-US"'),
             ('value="dark"', 'value="light"'), ('name="theme"', 'name="other"'),
             ('aria-describedby="welcomeHint"', ''), ('id="welcomeSkip"', 'id="welcomeCancel"'),
             ('id="welcomeNext" hidden', 'id="welcomeNext" autofocus'),
             ('id="welcomeBack"', 'id="welcomeBack" onclick="go()"'),
             ('type="submit"', 'type="button"'), ('data-stage="import"', 'data-stage="extra"'),
             ('</form>', '<button>extra</button></form>'), ('aria-hidden="true" inert', ''),
             ('id="welcomePreview"', 'id="welcomePreview" tabindex="0"'),
             ('<head>', '<head><base href="other">'), ('<style>', '<style>button{display:none}'),
             ('content:" / 3"', 'content:" / 7"'), ('<title>ROOTED</title>', '<title/>')]
    for marker, changed in tests:
        forms.check(marker in source, "missing first-run test marker")
        try:
            stage(source.replace(marker, changed))
        except ValueError:
            continue
        raise ValueError("accepted altered first-run template: " + marker)
    print("PASS shared first-run form, two steps, five choices, no importer,", len(tests), "drift checks")


if __name__ == "__main__":
    forms.run(stage, test, __doc__)
