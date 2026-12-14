"""Stage a small, positive selection from the generated Windows settings UI.

The full document is never installed. Copy three reviewed controls, their
labels, the shared shell's styles and four sidebar links. Do not run the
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
NAV = ("settings", "history", "bookmarks", "downloads")
IDS = {"settingsCrumb", "pageTitle", "pageSubtitle", "s-main", "uiLocaleRow",
       "uiLocaleLabel", "uiLocaleHint", "uiLocale", "uiLocaleError", "search",
       "barLabel", "showBar", "settingsStatus"}
PROVIDERS = ["ddg", "google", "bing", "brave"]


def check(ok, why):
    if not ok:
        raise ValueError("Unsupported ROOTED settings template: " + why)


def once(text, marker):
    check(text.count(marker) == 1, marker[:72])
    return text.index(marker)


def row(text, marker):
    pos = once(text, marker)
    start = text.rfind('<div class="setting-row', 0, pos)
    check(start >= 0, "missing row")
    depth = 0
    for tag in re.finditer(r'<div\b[^>]*>|</div>', text[start:start + 2048]):
        depth += -1 if tag.group() == "</div>" else 1
        if depth == 0:
            check(start + tag.end() > pos, "wrong row")
            return text[start:start + tag.end()]
    raise ValueError("Unclosed Windows settings row")


class Controls(HTMLParser):
    def __init__(self):
        super().__init__()
        self.ids = set()
        self.links = []
        self.options = []
        self.inputs = []

    def handle_starttag(self, tag, attrs):
        check(tag in {"aside", "nav", "a", "div", "main", "header", "h1", "p", "span",
                      "section", "label", "strong", "small", "select", "option", "button"}, tag)
        props = dict(attrs)
        check(len(props) == len(attrs), "duplicate attribute")
        for name in props:
            check(name in {"class", "id", "role", "title", "hidden", "lang", "translate",
                           "value", "for", "type", "href", "data-rl", "data-icon", "data-go",
                           "data-rooted-select"} or name.startswith("aria-"), name)
        if "id" in props:
            check(props["id"] in IDS and props["id"] not in self.ids, "unexpected element")
            self.ids.add(props["id"])
        if tag == "a":
            key = props.get("data-go")
            check(key in NAV and props.get("href") == "rooted://" + key, "sidebar destination")
            self.links.append(key)
        else:
            check("href" not in props and "data-go" not in props, "unexpected link")
        if tag in {"select", "button"}:
            check("hidden" not in props and props.get("aria-hidden") != "true", "hidden control")
            if tag == "select":
                check(props.get("data-rooted-select") == "off", "native select")
            else:
                check(props.get("type") == "button" and props.get("role") == "switch" and
                      props.get("aria-labelledby") == "barLabel" and
                      props.get("aria-checked") in {"true", "false"}, "bookmark switch")
            self.inputs.append((tag, props.get("id")))
        if tag == "option":
            self.options.append(props.get("value"))

    def verify(self, text):
        self.feed(text)
        self.close()
        check(self.ids == IDS and self.links == list(NAV), "controls or routes")
        check(self.inputs == [("select", "uiLocale"), ("select", "search"), ("button", "showBar")],
              "unexpected input")
        check(self.options == ["en-US", "ru-RU", *PROVIDERS], "locale or provider")


def stage(source):
    start = once(source, BODY)
    head, body = source[:start], source[start + len(BODY):]
    once(body, MOUNT)
    sidebar = body[once(body, '<aside class="sidebar">'):once(body, '</aside>')]
    kept = sidebar[:once(sidebar, '<div class="nav-group">')]
    for key in NAV:
        at = once(sidebar, 'data-go="' + key + '"')
        left = sidebar.rfind("<a ", 0, at)
        right = sidebar.find("</a>", at)
        check(0 <= left < at < right, "link bounds")
        kept += sidebar[left:right + 4].replace("nav-link has-toggle", "nav-link")
    kept += "</nav></aside>"
    kept += body[once(body, '<main class="page-main">'):once(body, '<div class="header-actions">')]
    kept += "</header>"
    kept += body[once(body, '<div class="settings-content">'):
                 once(body, '<h2 data-rl="0:labels.settings.personal"')]
    kept += '<section class="panel">'
    for marker in ('id="uiLocaleRow"', 'for="search"', 'id="barLabel"'):
        kept += row(body, marker).replace("<select ", '<select data-rooted-select="off" ')
    kept += ('</section><div id="settingsStatus" role="status" hidden></div>'
             '</section></div></div></main>')
    Controls().verify(kept)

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
    labels = {slot.split(":", 1)[1] for rule in re.findall(r'data-rl="([^"]+)"', kept + head[:500])
              for slot in rule.split()}
    labels.update({"labels.settings.settingsRooted", "settings.locale.label",
                   "settings.locale.hint", "settings.locale.error"})
    for locale, messages in catalog.items():
        check(labels.issubset(messages), "missing " + locale + " labels")
        catalog[locale] = {k: v for k, v in messages.items() if k in labels or k.startswith("common.")}
    payload = json.dumps(catalog, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")
    head = head.replace(translated, prefix + payload + suffix)
    head = head.replace("<script>" + common + "</script>", '<script src="common.js"></script>')
    locale_js = (SOURCE / "settings-locale.js").read_text(encoding="utf-8")
    locale_script = "<script>" + locale_js + "</script>"
    once(body, locale_script)
    staged_body = BODY.replace("<body ", '<body data-rooted-settings="1" ')
    return head + staged_body + kept + MOUNT + locale_script + "</body></html>"


def test(source):
    selected = stage(source)
    check(selected == stage(source), "non-deterministic staging")
    check(selected.count("<script") == 4, "unexpected code")
    for marker in ("mcpCommand", "notify-telegram-token", "aiVoiceDownload", "clearBookmarks",
                   "defaultBrowserOpen", "codecGpu", "displayName"):
        check('id="' + marker + '"' not in selected, "unsupported control")
    check("window.ROOTED_PALETTE=" not in selected, "palette")
    tests = [('id="uiLocaleRow"', 'id="other"'), ('id="barLabel"', 'id="unknown"'),
             ('for="search"', 'for="search" onclick="unsupported"'),
             ('id="showBar"', 'id="showBar" hidden'),
             ('id="showBar" role="switch"', 'id="showBar" role="button"'),
             ('id="uiLocale"', 'id="uiLocale" aria-hidden="true"'),
             ('value="bing"', 'value="other"'), ('value="ddg"', 'value="ddg" disabled'),
             ('id="search"', 'id="search"><input name="unsupported"'),
             ('data-go="history"', 'data-go="settings"'),
             ('RootedI18n.mount()', 'missing()'),
             ('<head>', '<head><script>extra()</script>'),
             ('k: "locale", v: locale', 'k: "unknown", v: locale')]
    for marker, bad in tests:
        check(marker in source, "test marker " + marker)
        try:
            stage(source.replace(marker, bad))
        except ValueError:
            continue
        raise ValueError("Accepted altered settings template: " + marker)
    print("PASS three Windows settings, four fixed routes, EN/RU, deterministic output,",
          len(tests), "drift checks")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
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
    main()
