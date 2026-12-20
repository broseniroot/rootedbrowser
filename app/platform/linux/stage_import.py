"""Project Windows import.html to one inactive, local bookmarks-file picker."""
from html import escape
import importlib.util
import json
from pathlib import Path
import re

spec = importlib.util.spec_from_file_location("stage_settings", Path(__file__).with_name("stage_settings.py"))
forms = importlib.util.module_from_spec(spec)
spec.loader.exec_module(forms)
BODY = '<body class="" data-page="import">'
MARKER = '<body data-rooted-import="1" class="import-page" data-page="import">'
MOUNT = forms.MOUNT
LABELS = json.loads((forms.SOURCE / "locales/ru-RU.json").read_text(encoding="utf-8"))
SHELL = json.loads((forms.SOURCE / "locales/shell/ru-RU.json").read_text(encoding="utf-8"))
LINKS = (("settings", "newtab.settings", "settings"), ("design", "menu.design", "palette"),
         ("history", "newtab.history", "history"), ("bookmarks", "newtab.bookmarksAlt", "bookmark"),
         ("downloads", "index.downloads", "downloads"), ("shields", "settings.shields", "shield"))


def label(key):
    return escape(LABELS["labels." + key], quote=False)


def verify_head(head):
    title = ('<title data-rl="0:labels.import.importDataRooted">' +
             label("import.importDataRooted") + "</title>")
    forms.verify_card_head(head, title)


def sidebar():
    # Verify the selection copied by stage_sidebar, including captions.
    # In particular no web destination, extension, import or profile links.
    source = (forms.SOURCE.parent / "src/version.h").read_text(encoding="utf-8")
    version, = re.findall(r'^#define ROOTED_VERSION_STRING "([0-9.]+)"', source, re.M)
    out = ('<aside class="sidebar"><div class="brand"><span class="brand-text">'
           '<span class="brand-word">Rooted</span><span data-rl="@title:labels.settings.rootedVersion" '
           'class="brand-version" title="' + label("settings.rootedVersion") + '">' + version +
           '</span></span></div><p data-rl="0:labels.settings.settingsAndTools" class="nav-caption">' +
           label("settings.settingsAndTools") + '</p><nav data-rl="@aria-label:labels.newtab.browserSections" '
           'class="nav-list" aria-label="' + label("newtab.browserSections") + '">')
    for route, key, icon in LINKS:
        out += (f'<a data-rl="@title:labels.{key}" class="nav-link" href="rooted://{route}" '
                f'data-go="{route}" title="{label(key)}"><span class="nav-glow" aria-hidden="true"></span>'
                f'<span data-icon="{icon}" aria-hidden="true"></span>'
                f'<span data-rl="0:labels.{key}" class="nav-label">{label(key)}</span></a>')
    return out + "</nav></aside>"


HEADING = ('<main class="page-main"><div class="page-inner"><header class="page-header">'
           '<h1 data-rl="0:labels.settings.importData" id="pageTitle">' +
           label("settings.importData") + '</h1>')
PICK = ('<button data-rl="0:labels.import.bookmarksHtmlFile" class="button" id="importHtml">' +
        label("import.bookmarksHtmlFile") + '</button>')
APPLY = ('<button data-rl="0:labels.import.startImport" class="button primary" id="importStart">' +
         label("import.startImport") + '</button>')
NOTICE = '<div id="importNotice" class="p6-note warning import-warning" hidden></div>'
LIST = '<div id="importBrowsers" class="import-grid" aria-live="polite"></div>'
RESULT = '<div id="importResult" class="import-result" hidden></div>'


def controls():
    return (HEADING + '<p id="pageSubtitle"></p></header>'
            '<section class="import-command"><div><strong data-rl="0:labels.import.localTransfer">' +
            label("import.localTransfer") + '</strong><span id="importSummary"></span></div>'
            '<div class="p7-toolbar">' + PICK.replace('id="importHtml">', 'id="importHtml" type="button" disabled>') +
            '<button data-rl="0:common.cancel" class="button" id="importCancel" '
            'type="button" hidden disabled>' + escape(SHELL["common.cancel"], quote=False) + '</button>' +
            APPLY.replace('id="importStart">', 'id="importStart" type="button" hidden disabled>') +
            '</div></section>' + NOTICE.replace(' hidden>', ' role="alert" hidden>') + LIST +
            RESULT.replace(' hidden>', ' role="status" hidden>') + '</div></main>')


class Controls:
    def verify(self, text):
        forms.check(text == sidebar() + controls(), "unexpected import controls, actions or routes")


def stage(source):
    pos = forms.once(source, BODY)
    head, body = source[:pos], source[pos + len(BODY):]
    body = body[:forms.once(body, MOUNT)]
    for item in (HEADING, PICK + APPLY, NOTICE + LIST, RESULT, 'id="importSummary"',
                 'data-rl="0:labels.import.localTransfer"', 'id="importHtml"', 'id="importStart"'):
        forms.once(body, item)
    # Never copy the Windows source scanner, profile lists, file paths,
    # history or password/cookie controllers. Do not rely on CSS to hide them.
    kept = forms.stage_sidebar(body) + controls()
    Controls().verify(kept)
    head = forms.stage_head(head, kept)
    verify_head(head)
    return head + MARKER + kept + MOUNT + "</body></html>"


def test(source):
    page = stage(source)
    forms.check(page == stage(source) and page.count("<script") == 3, "unstable import output")
    forms.check(stage(source.replace(MOUNT, MOUNT + "<script>other()</script>")) == page,
                "unexpected controller after mount")
    cases = [(BODY, ""), (MOUNT, ""), (MOUNT, MOUNT * 2), (PICK, ""), (PICK, PICK * 2),
             (PICK + APPLY, APPLY + PICK), (APPLY, PICK), (NOTICE, ""), (LIST, ""), (RESULT, ""),
             (HEADING, ""), ('id="importSummary"', 'id="other"'), ('id="importHtml"', 'id="importRefresh"'),
             ('id="importStart"', 'id="importStart" onclick="other()"'),
             ('data-rl="0:labels.import.startImport"', 'data-rl="0:labels.settings.cancel"'),
             ('data-go="design"', 'data-go="other"'), ('href="rooted://settings"', 'href="other"'),
             ('class="nav-caption"', 'class="nav-caption" hidden'), ('<head>', '<head><script>bad()</script>'),
             ('<style>', '<style>button{opacity:0}'), ('rooted://app/inter-rooted.woff2', 'other.woff2')]
    for old, new in cases:
        forms.check(old in source, "missing import test marker")
        try:
            stage(source.replace(old, new))
        except ValueError:
            continue
        raise ValueError("accepted changed import controls: " + old[:50])
    print("PASS shared import shell, only disabled file actions, no browser scan,",
          len(cases), "drift checks")


if __name__ == "__main__":
    forms.run(stage, test, __doc__)
