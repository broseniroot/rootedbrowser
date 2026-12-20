"""Stage a small, positive selection from the generated Windows settings UI.

The full document is never installed. Copy five reviewed settings,
two dormant browser-data actions, their labels and six sidebar links. Do not run the
full settings controller or just cover unsupported forms with CSS.
"""
import argparse
from html.parser import HTMLParser
import json
from pathlib import Path
import re

SOURCE = Path(__file__).resolve().parents[2] / "ui-source"
BODY = '<body class="" data-page="settings">'
MOUNT = '<script>RootedI18n.mount()</script><i id="rooted-translated" hidden></i>'
NAV = ("settings", "design", "history", "bookmarks", "downloads", "shields")
IDS = {"settingsCrumb", "pageTitle", "pageSubtitle", "s-main", "uiLocaleRow",
       "uiLocaleLabel", "uiLocaleHint", "uiLocale", "uiLocaleError", "search",
       "barLabel", "showBar", "uiScale", "uiScaleNote", "uiScaleHint",
       "lastTabClose", "lastTabCloseHint", "settingsStatus", "bookmarkImport", "bookmarkImportHint",
       "browserDataControls", "browser-data", "browserDataHint", "clearHistory", "clearBookmarks",
       "browserDataStatus"}
LAST_TAB = ["confirm", "close", "keep"]
SCALES = ["auto", "80", "90", "110", "125", "150", "175", "200"]
PROVIDERS = ["ddg", "google", "bing", "brave"]


def check(ok, why):
    if not ok:
        raise ValueError("Unsupported ROOTED settings template: " + why)


def once(text, marker):
    check(text.count(marker) == 1, marker[:72])
    return text.index(marker)


def row(text, marker, opening='<div class="setting-row'):
    pos = once(text, marker)
    start = text.rfind(opening, 0, pos)
    check(start >= 0, "missing row")
    depth = 0
    for tag in re.finditer(r'<div\b[^>]*>|</div>', text[start:start + 2048]):
        depth += -1 if tag.group() == "</div>" else 1
        if depth == 0:
            check(start + tag.end() > pos, "wrong row")
            return text[start:start + tag.end()]
    raise ValueError("Unclosed Windows settings row")


IMPORT_LINK = ('<a class="p6-settings-link" href="rooted://import" data-go="import">'
               '<span data-icon="downloads" aria-hidden="true"></span><span>'
               '<strong data-rl="0:labels.settings.importData">Импорт данных</strong>')
IMPORT_HINT = ('<br><small data-rl="0:labels.settings.chromeEdgeBraveFirefoxAndMore">'
               'Chrome, Edge, Brave, Firefox и другие</small></span></a>')
IMPORT_ROW = ('<div class="p6-settings-links" id="bookmarkImport" hidden>' + IMPORT_LINK +
              '<small id="bookmarkImportHint"></small></span></a></div>')


# Scope the two data actions separately from ordinary settings. Rendering a
# new page must not activate either an old click or a Windows page handler.
DATA_LABELS = {"settings.deleteAllBookmarks", "settings.allSavedBookmarksWillBePermanentlyDeleted",
               "settings.deleteAll", "settings.bookmarksDeleted", "common.cancel"}
DATA_HEADING = ('<h2 data-rl="0:labels.settings.browserData" id="browser-data" '
                'class="section-title">Данные браузера</h2>')
DATA_ACTIONS = (("clearHistory", "clearBrowsingHistory", "Очистить историю посещений"),
                ("clearBookmarks", "deleteAllBookmarks", "Удалить все закладки"))


def data_panel(body):
    # Match the complete reviewed Windows panel, including which visible
    # text belongs to which action. Never adopt an extra control by position.
    buttons = "".join(
        f'<button type="button" class="danger-row" id="{name}">'
        '<span data-icon="trash" aria-hidden="true"></span>'
        f'<span data-rl="0:labels.settings.{label}">{title}</span>'
        '<span data-icon="chevron" aria-hidden="true"></span></button>'
        for name, label, title in DATA_ACTIONS)
    source = DATA_HEADING + '<section class="panel">' + buttons + '</section>'
    at = once(body, source)
    panel = body[at:at + len(source)]
    once(body, 'id="browser-data"')
    for name, _, _ in DATA_ACTIONS:
        marker = f'id="{name}"'
        once(body, marker)
        panel = panel.replace(marker, marker + ' aria-describedby="browserDataHint" disabled')
    panel = panel.replace(DATA_HEADING, DATA_HEADING + '<p id="browserDataHint"></p>')
    return ('<div id="browserDataControls" hidden>' + panel +
            '<p id="browserDataStatus" role="status" hidden></p></div>')


class Controls(HTMLParser):
    ids_expected = IDS
    inputs_expected = [("select", "uiLocale"), ("select", "search"),
                       ("button", "showBar"), ("select", "uiScale"), ("select", "lastTabClose"),
                       ("button", "clearHistory"), ("button", "clearBookmarks")]
    options_expected = {"uiLocale": ["en-US", "ru-RU"], "search": PROVIDERS,
                        "uiScale": SCALES, "lastTabClose": LAST_TAB}
    select_mode = "off"

    def __init__(self):
        super().__init__()
        self.ids = set()
        self.links = []
        self.options = {}
        self.inside = []
        self.inputs = []

    def handle_starttag(self, tag, attrs):
        data_page = "browserDataControls" in self.ids_expected
        check(tag in {"aside", "nav", "a", "div", "main", "header", "h1", "p", "span",
                      "section", "label", "strong", "small", "select", "option", "button"} or
              (data_page and tag == "h2"), tag)
        self.inside.append(tag)
        props = dict(attrs)
        check(len(props) == len(attrs), "duplicate attribute")
        data_action = (data_page and tag == "button" and
                       props.get("id") in {"clearHistory", "clearBookmarks"})
        for name in props:
            if data_action and name == "disabled":
                continue
            check(name in {"class", "id", "role", "title", "hidden", "lang", "translate",
                           "value", "for", "type", "href", "data-rl", "data-icon", "data-go",
                           "data-rooted-select"} or name.startswith("aria-"), name)
        if "id" in props:
            check(props["id"] in self.ids_expected and props["id"] not in self.ids, "unexpected element")
            self.ids.add(props["id"])
        if tag == "a":
            key = props.get("data-go")
            routes = NAV + (("import",) if "bookmarkImport" in self.ids_expected else ())
            check(key in routes and props.get("href") == "rooted://" + key, "link destination")
            self.links.append(key)
        else:
            check("href" not in props and "data-go" not in props, "unexpected link")
        if tag in {"select", "button"}:
            check("hidden" not in props and props.get("aria-hidden") != "true", "hidden control")
            if tag == "select":
                check(props.get("data-rooted-select") == self.select_mode, "wrong select mode")
                self.options[props.get("id")] = []
            elif data_action:
                check(props == {"type": "button", "class": "danger-row", "id": props["id"],
                                "aria-describedby": "browserDataHint", "disabled": None}, "data action")
            else:
                check(props.get("type") == "button" and props.get("role") == "switch" and
                      props.get("aria-labelledby") == "barLabel" and
                      props.get("aria-checked") in {"true", "false"}, "bookmark switch")
            self.inputs.append((tag, props.get("id")))
        if tag == "option":
            check(len(self.inside) >= 2 and self.inside[-2] == "select", "stray option")
            self.options[self.inputs[-1][1]].append(props.get("value"))

    def handle_endtag(self, tag):
        check(self.inside and self.inside.pop() == tag, "unbalanced " + tag)

    def verify(self, text):
        self.feed(text)
        self.close()
        check(not self.inside, "unfinished tag")
        routes = list(NAV)
        if "bookmarkImport" in self.ids_expected:
            once(text, IMPORT_ROW)
            routes.append("import")
        if "browserDataControls" in self.ids_expected:
            once(text, '<h2 ')
            once(text, '<div id="browserDataControls" hidden>' + DATA_HEADING)
        check(self.ids == self.ids_expected and self.links == routes, "controls or routes")
        check(self.inputs == self.inputs_expected, "unexpected input")
        check(self.options == self.options_expected, "unexpected options")


def stage_sidebar(body):
    sidebar = body[once(body, '<aside class="sidebar">'):once(body, '</aside>')]
    kept = sidebar[:once(sidebar, '<div class="nav-group">')]
    for key in NAV:
        at = once(sidebar, 'data-go="' + key + '"')
        left = sidebar.rfind("<a ", 0, at)
        right = sidebar.find("</a>", at)
        check(0 <= left < at < right, "link bounds")
        kept += sidebar[left:right + 4].replace("nav-link has-toggle", "nav-link")
    return kept + "</nav></aside>"


def stage_head(head, kept, extra_labels=()):
    # The generated JS catalogs include labels for pages outside this slice.
    # Keep the shared i18n runtime and only the labels this shell needs.
    runtime = (SOURCE / "i18n.js").read_text(encoding="utf-8")
    prefix, suffix = runtime.split("/*ROOTED_MESSAGES*/{}")
    tags = re.findall(r"<script>(.*?)</script>", head, re.S)
    check(len(tags) == 2 and head.lower().count("<script") == 2, "head scripts")
    translated, common = tags
    check(translated.startswith(prefix) and translated.endswith(suffix), "i18n runtime")
    check(common.startswith("(() => {") and "window.RootedUI" in common, "shared shell")
    catalog = json.loads(translated[len(prefix):-len(suffix)])
    check(set(catalog) == {"en-US", "ru-RU"}, "language catalogs")
    title = head[once(head, "<title "):once(head, "</title>")]
    labels = {slot.split(":", 1)[1] for rule in re.findall(r'data-rl="([^"]+)"', kept + title)
              for slot in rule.split()}
    labels.update(extra_labels)
    for locale, messages in catalog.items():
        check(labels.issubset(messages), "missing " + locale + " labels")
        catalog[locale] = {k: v for k, v in messages.items() if k in labels or k.startswith("common.")}
    payload = json.dumps(catalog, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")
    head = head.replace(translated, prefix + payload + suffix)
    head = head.replace("<script>" + common + "</script>", '<script src="common.js"></script>')
    return head


def verify_card_head(head, title):
    # Reject new preload destinations, event handlers or opaque styles.
    # Reuse exactly the Windows shared sheets, not the extra browser chrome.
    styles = "\n".join((SOURCE / (name + ".css")).read_text(encoding="utf-8")
                       for name in ("common", "notifications", "design", "phase6", "workspace", "ui-v2"))
    expected = (
        '<!doctype html>\n<html lang="ru" data-ui="v2"><head><meta charset="utf-8">'
        '<link rel="expect" href="#rooted-translated" blocking="render"><script></script>'
        '<meta name="viewport" content="width=device-width,initial-scale=1">' +
        title +
        '<link rel="preload" href="rooted://app/inter-rooted.woff2" as="font" type="font/woff2" crossorigin>'
        '<style>' + styles + '</style><script src="common.js"></script></head>')
    # stage_head and the package receipt separately verify the i18n runtime.
    if re.sub(r'<script>.*?</script>', '<script></script>', head, count=1, flags=re.S) != expected:
        raise ValueError("unexpected card head, stylesheet or resource links")


def scale_row(body):
    # Keep the Windows scale choices, not its Windows-only label or claims
    # about panels absent in this build. The session hint is set by browse.js.
    block = row(body, 'for="uiScale"')
    note = re.findall(r'<p data-rl="0:labels.settings.changesTabsPanelsMenusAiAnd">[^<>]+</p>', block)
    old = '<option data-rl="0:labels.settings.matchWindows" value="auto">Как в Windows</option>'
    mode = 'id="uiScale" data-search="off"'
    once(block, old)
    once(block, mode)
    once(block, 'data-rl="0:labels.settings.interfaceScale"')
    once(block, 'data-rl="0:labels.settings.takesEffectImmediatelyNoRestartRequired" id="uiScaleNote"')
    check(len(note) == 1, "Windows scale explanation")
    for value in SCALES[1:]:
        once(block, f'<option value="{value}">{value} %</option>')
    block = block.replace(note[0], '<p id="uiScaleHint"></p>')
    block = block.replace(old, '<option data-rl="0:labels.settings.matchSystem" value="auto">Как в системе</option>')
    return block.replace(mode, 'id="uiScale" data-rooted-select="off" aria-describedby="uiScaleHint uiScaleNote"')


def last_tab_row(body):
    block = row(body, 'for="lastTabClose"')
    # A swapped label can change a harmless Keep into a destructive Close.
    # Check both the source and the translation keys, not just select values.
    once(block, '<label class="setting-label" for="lastTabClose">')
    once(block, '<strong data-rl="0:labels.settings.whenTheLastTabCloses">Закрытие последней вкладки</strong>')
    once(block, '<p data-rl="0:labels.settings.chooseWhatHappensWhenYouClose">'
                'Что делать, когда закрывается единственная вкладка окна</p></label>')
    once(block, '<select id="lastTabClose" class="select">')
    options = (("askBeforeClosingTheWindow", "Закрыть окно, но сначала спросить"),
               ("closeTheWindowImmediately", "Закрыть окно сразу"),
               ("keepANewTabOpen", "Оставить новую вкладку"))
    for value, (key, label) in zip(LAST_TAB, options):
        once(block, f'<option data-rl="0:labels.settings.{key}" value="{value}">{label}</option>')
    block = block.replace("</label>", '<p id="lastTabCloseHint"></p></label>')
    return block.replace("<select ", '<select data-rooted-select="off" ')


def stage(source):
    start = once(source, BODY)
    head, body = source[:start], source[start + len(BODY):]
    once(body, MOUNT)
    kept = stage_sidebar(body)
    kept += body[once(body, '<main class="page-main">'):once(body, '<div class="header-actions">')]
    kept += "</header>"
    kept += body[once(body, '<div class="settings-content">'):
                 once(body, '<h2 data-rl="0:labels.settings.personal"')]
    kept += '<section class="panel">'
    for marker in ('id="uiLocaleRow"', 'for="search"', 'id="barLabel"'):
        kept += row(body, marker).replace("<select ", '<select data-rooted-select="off" ')
    kept += scale_row(body)
    kept += last_tab_row(body)
    # Use the Windows settings link, but never offer profile discovery.
    # Keep it entirely hidden until the native ordinary-profile receipt.
    once(body, IMPORT_LINK + IMPORT_HINT)
    kept += IMPORT_ROW + "</section>"
    kept += data_panel(body)
    kept += ('<div id="settingsStatus" role="status" hidden></div>'
             '</section></div></div></main>')
    Controls().verify(kept)

    head = stage_head(head, kept, {"settings.locale.label", "settings.locale.hint",
                                   "settings.locale.error"} | DATA_LABELS)
    locale_js = (SOURCE / "settings-locale.js").read_text(encoding="utf-8")
    locale_script = "<script>" + locale_js + "</script>"
    once(body, locale_script)
    staged_body = BODY.replace("<body ", '<body data-rooted-settings="1" ')
    return head + staged_body + kept + MOUNT + locale_script + "</body></html>"


def test(source):
    selected = stage(source)
    check(selected == stage(source), "non-deterministic staging")
    check(selected.count("<script") == 4, "unexpected code")
    for marker in ("mcpCommand", "notify-telegram-token", "aiVoiceDownload", "importPasswordsCsv",
                   "defaultBrowserOpen", "codecGpu", "displayName"):
        check('id="' + marker + '"' not in selected, "unsupported control")
    check("window.ROOTED_PALETTE=" not in selected, "palette")
    once(selected, IMPORT_ROW)
    once(selected, data_panel(source))
    check(selected.count(' aria-describedby="browserDataHint" disabled>') == 2, "inactive actions")
    check("chromeEdgeBraveFirefoxAndMore" not in selected, "unsupported import sources")
    check("labels.settings.matchWindows" not in selected and
          "labels.settings.changesTabsPanelsMenusAiAnd" not in selected and
          "labels.settings.matchSystem" in selected, "Linux-only scale label")
    tests = [('id="uiLocaleRow"', 'id="other"'), ('id="barLabel"', 'id="unknown"'),
             ('for="search"', 'for="search" onclick="unsupported"'),
             ('for="lastTabClose"', 'for="lastTabClose" onclick="unsupported"'),
             ('id="lastTabClose"', 'id="lastTabClose" hidden'),
             ('askBeforeClosingTheWindow" value="confirm"', 'closeTheWindowImmediately" value="confirm"'),
             ('closeTheWindowImmediately" value="close"', 'closeTheWindowImmediately" value="keep"'),
             ('value="keep">Оставить новую вкладку', 'value="keep">Закрыть окно сразу'),
             ('value="confirm">Закрыть окно, но сначала спросить',
              'value="confirm">Спросить</option><option value="skip">Пропустить'),
             ('id="showBar"', 'id="showBar" hidden'),
             ('id="uiScale" data-search="off"', 'id="uiScale" data-search="on"'),
             ('for="uiScale"', 'for="uiScale" onclick="unsupported"'),
             ('labels.settings.matchWindows" value="auto"', 'other" value="auto"'),
             ('id="uiScaleNote"', 'id="other"'),
             ('value="125">125 %', 'value="125">200 %'),
             ('value="175">175 %', 'value="200">200 %'),
             ('value="80">80 %', 'value="80" hidden>80 %'),
             ('value="90">90 %', 'value="90">90 %</option><option value="100">100 %'),
             ('id="showBar" role="switch"', 'id="showBar" role="button"'),
             ('id="uiLocale"', 'id="uiLocale" aria-hidden="true"'),
             ('value="bing"', 'value="other"'), ('value="ddg"', 'value="ddg" disabled'),
             ('id="search"', 'id="search"><input name="unsupported"'),
             ('data-go="history"', 'data-go="settings"'),
             (IMPORT_LINK, IMPORT_LINK.replace('href="rooted://import"', 'href="rooted://history"')),
             (IMPORT_LINK, IMPORT_LINK.replace('data-go="import"', 'data-go="downloads"')),
             (IMPORT_LINK, IMPORT_LINK.replace("Импорт данных", "Другое действие")),
             (IMPORT_LINK, IMPORT_LINK + '<input type="file">'),
             (IMPORT_HINT, '<script>read()</script>'),
             (DATA_HEADING, DATA_HEADING + DATA_HEADING),
             ('id="browser-data"', 'id="other"'),
             ('id="clearHistory"', 'id="clearBookmarks"'),
             ('id="clearHistory"', 'id="clearHistory" autofocus'),
             ('id="clearBookmarks"', 'id="clearHistory"'),
             ('id="clearBookmarks"', 'id="clearBookmarks" onclick="unsupported"'),
             ('id="clearBookmarks"', 'id="clearBookmarks"><button id="unsupported"'),
             ('labels.settings.clearBrowsingHistory">', 'labels.settings.deleteAllBookmarks">'),
             ('labels.settings.deleteAllBookmarks">', 'labels.settings.clearBrowsingHistory">'),
             ('>Удалить все закладки</span>', '>Очистить историю посещений</span>'),
             ('>Очистить историю посещений</span>', '>Удалить все закладки</span>'),
             ('RootedI18n.mount()', 'missing()'),
             ('<head>', '<head><script>extra()</script>'),
             ('k: "locale", v: locale', 'k: "unknown", v: locale')]
    for label in sorted(DATA_LABELS):
        tests.append((f'"{label}":', f'"unsupported.{label}":'))
    for marker, bad in tests:
        check(marker in source, "test marker " + marker)
        try:
            stage(source.replace(marker, bad))
        except ValueError:
            continue
        raise ValueError("Accepted altered settings template: " + marker)
    print("PASS five Windows settings, two gated data actions, six fixed routes, gated import, EN/RU,",
          len(tests), "drift checks")


def run(stage, test, description):
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--test", action="store_true")
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path, nargs="?")
    args = parser.parse_args()
    source = args.input.read_text(encoding="utf-8")
    if args.test and not args.output:
        test(source)
    elif args.output and not args.test and args.input.resolve() != args.output.resolve():
        selected = stage(source).encode("utf-8")
        if not args.output.exists() or args.output.read_bytes() != selected:
            args.output.write_bytes(selected)
    else:
        parser.error("supply distinct INPUT OUTPUT paths, or --test INPUT")


if __name__ == "__main__":
    run(stage, test, __doc__)
