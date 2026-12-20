"""Check the real linked browser entry point, without creating a window/profile."""
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

pilot = Path(sys.argv[1]).resolve()
env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}
checks = 0


def invoke(binary, *args, code, contains=b""):
    global checks
    result = subprocess.run([binary, *args], capture_output=True, timeout=8, env=env)
    if (result.returncode != code or contains not in result.stderr or
            (code and result.stdout)):
        raise SystemExit(f"{args}: rc {result.returncode}, stderr={result.stderr[:220]!r}")
    checks += 1
    return result


for option in ("--keep-site-data", "--keep-site-data=true", "--setup", "--tabs", "--print-setup", "--print-newtab", "--version",
               "--smoke-test", "--expect-dpr=1", "--locale=de-DE", "--ozone-platform=auto",
               "--browse=https://example.test/", "https://example.test/", "--page-error", "--confirm-close", "--confirm-wm-close",
               "--last-tab-close", "--ui-prefs-profile", "--home", "--first-run", "--restore-tabs", "--remember-tabs", "--remember-tabs=yes",
               "--welcome=import", "--import", "--import-bookmarks",
               "--import=/tmp/bookmarks.html", "--no-sandbox"):
    invoke(pilot, "--browse", option, code=2)

for mode in ([], ["--tabs"], ["--smoke-test"], ["--setup"], ["--print-setup"],
             ["--print-newtab"], ["--version"], ["--browse", "--tabs"],
             ["--browse", "--print-newtab"]):
    invoke(pilot, "--local-profile", *mode, code=2)
    invoke(pilot, "--local-profile", "--keep-site-data", *mode, code=2)
    invoke(pilot, "--chat-fixture", *mode, code=2)
    invoke(pilot, "--manual-chat", *mode, code=2)
    invoke(pilot, "--welcome", *mode, code=2)
    invoke(pilot, "--remember-tabs", "--local-profile", *mode, code=2)
for flags in (["--local-profile", "--welcome"], ["--local-profile", "--restore-tabs"], []):
    for order in (["--remember-tabs", *flags], [*flags, "--remember-tabs"]):
        invoke(pilot, "--browse", *order, code=2)

for other in ("--welcome", "--local-profile", "--remember-tabs", "--chat-fixture",
              "--manual-chat", "--manual-chat=true", "--model=anything", "--endpoint=http://example.invalid",
              "--chat-fixture=true", "--chat", "--ai", "--provider=test", "--version"):
    invoke(pilot, "--browse", "--chat-fixture", other, code=2)
    invoke(pilot, other, "--chat-fixture", "--browse", code=2)
    invoke(pilot, "--browse", "--manual-chat", other, code=2)
    invoke(pilot, other, "--manual-chat", "--browse", code=2)

# Exactly one URL after the desktop's separator. Invalid input is
# rejected before display checks, network initialization or profile reads.
for args in (["--"], ["--", "https://example.test/"], ["--tabs", "--", "https://example.test/"],
             ["--browse", "--", "--no-sandbox"], ["--browse", "--", "--type=renderer"],
             ["--browse", "--", "https://one.test/", "https://two.test/"],
             ["--browse", "--", "file:///tmp/no-open"], ["--browse", "--", "rooted://app/newtab.html"],
             ["--browse", "--", "https://user:pass@example.test/"],
             ["--browse", "--", "https://example.test/\\foo"],
             ["--browse", "--", "https://example.test/\nnext"],
             ["--browse", "--", "https://example.test/" + "a" * 8192]):
    invoke(pilot, *args, code=2)
for option in (["--local-profile", "--keep-site-data"], ["--local-profile"], ["--welcome"], ["--local-profile", "--remember-tabs"],
               ["--chat-fixture"], ["--manual-chat"]):
    invoke(pilot, "--browse", *option, "--", "https://example.test/", code=2)

with tempfile.TemporaryDirectory(prefix="rooted-no-display-") as unavailable:
    state = Path(unavailable) / "state"
    previous = env
    env = dict(env, HOME=unavailable, XDG_STATE_HOME=str(state))
    for extra in ([], ["--locale=ru-RU"], ["--locale=en-US", "--ozone-platform=wayland"]):
        invoke(pilot, "--browse", *extra, "--", code=3)
        invoke(pilot, "--browse", *extra, "--", "https://example.test/a%20b?x=1&y=two", code=3)
        invoke(pilot, "--browse", "--local-profile", *extra, code=3)
        invoke(pilot, "--browse", "--local-profile", "--keep-site-data", *extra, code=3)
        invoke(pilot, "--browse", "--keep-site-data", "--remember-tabs", "--local-profile", *extra, code=3)
        invoke(pilot, "--browse", "--local-profile", "--keep-site-data", "--keep-site-data", *extra, code=2)
        invoke(pilot, "--browse", "--chat-fixture", *extra, code=3)
        invoke(pilot, "--browse", "--manual-chat", *extra, code=3)
        invoke(pilot, "--browse", "--welcome", *extra, code=3)
        invoke(pilot, "--browse", "--local-profile", "--remember-tabs", *extra, code=3)
        invoke(pilot, "--browse", "--welcome", "--local-profile", *extra, code=3)
    if state.exists():
        raise SystemExit("Headless launch touched the local browser store")
    env = previous

for locale in ("en-US", "ru-RU"):
    for backend in ("x11", "wayland"):
        result = invoke(pilot, "--browse", "--locale=" + locale,
                        "--ozone-platform=" + backend, code=3)
        if (b"UNIX sockets" not in result.stderr and
                f"Missing desktop session: {backend}".encode() not in result.stderr):
            raise SystemExit("No actionable desktop precondition diagnostic")

with tempfile.TemporaryDirectory(prefix="rooted-browse-") as temp:
    copy = Path(temp) / pilot.name
    shutil.copy2(pilot, copy)
    ui = Path(temp) / "ui"
    shutil.copytree(pilot.parent / "ui", ui)
    for name in ("ai.html", "ai.css", "chat_fixture.css", "chat_fixture.js"):
        path = ui / name
        saved = path.read_bytes()
        path.unlink()
        invoke(copy, "--browse", code=3)
        invoke(copy, "--browse", "--chat-fixture", code=4, contains=b"Local chat fixture unavailable")
        invoke(copy, "--browse", "--manual-chat", code=4, contains=b"Manual chat unavailable")
        path.write_bytes(saved)
    path = ui / "ai.html"
    saved = path.read_bytes()
    for marker, replacement in ((b' data-rooted-chat-fixture="1"', b''),
                                (b'id="prompt"', b'id="prompt" onclick="0"'),
                                (b' disabled title=', b' title='),
                                (b' disabled aria-label=', b' aria-label='),
                                (b'id="messages"', b'id="messages" id="messages"'),
                                (b'chat_fixture.js', b'common.js'),
                                (b'</head>', b'<script src="ai.js"></script></head>'),
                                (b'</body>', b'<input type="password"></body>')):
        if marker not in saved:
            raise SystemExit("Missing chat fixture marker")
        path.write_bytes(saved.replace(marker, replacement))
        invoke(copy, "--browse", "--chat-fixture", code=4, contains=b"Local chat fixture unavailable")
        invoke(copy, "--browse", "--manual-chat", code=4, contains=b"Manual chat unavailable")
    path.write_bytes(saved)
    script = ui / "chat_fixture.js"
    controller = script.read_bytes()
    for marker in (b"// rooted-manual-review-v1", b'document.body?.dataset.rootedManual === "1"'):
        assert controller.count(marker) == 1
        script.write_bytes(controller.replace(marker, b""))
        invoke(copy, "--browse", "--manual-chat", code=4, contains=b"Manual chat unavailable")
        invoke(copy, "--browse", code=3)
    script.write_bytes(controller)
    # The shared app.css force-hides overflow on popup bodies. At 200%
    # zoom on a short display this used to hide the transfer actions.
    css = re.sub(r"/\*.*?\*/", "", (ui / "browse.css").read_text(encoding="utf-8"), flags=re.S)
    short = re.search(r"@media\s*\(max-height:\s*190px\)\s*\{(.*?)\n\}", css, re.S)
    panel = re.search(r'html\[data-rooted-browse\]\s+body\[data-page="downloadsPopup"\]\s*\{([^}]+)\}',
                      short.group(1)) if short else None
    if not panel or not re.search(r"overflow-y\s*:\s*auto\s*!important\s*;", panel.group(1)):
        raise SystemExit("Short downloads popup must scroll over the shared overflow lock")
    for name in ("app.js", "common.js", "app.css", "data.html", "greeting.js", "browse.js",
                 "browse.css", "menu.html", "settings.html", "design.html", "shields.html", "error.html", "confirm.html", "first-run.html", "session.html", "import.html", "downloads.js", "downloads.html", "downloads-popup.html",
                 "omnibox-worker.js", "omnibox-core.js", "omnibox-popup.html",
                 "omnibox-popup.js", "omnibox.css", "omnibox.js", "inter-rooted.woff2"):
        path = ui / name
        saved = path.read_bytes()
        path.unlink()
        invoke(copy, "--browse", code=4, contains=b"incompatible UI assets")
        path.write_bytes(saved)
    for name, marker in (("index.html", b'id="omnibox"'), ("browse.js", b"rooted-browse-v1"),
                         ("newtab.html", b'id="searchForm"'), ("data.html", b'id="list"'),
                         ("data.html", b'const request = ++sequence,'),
                         ("data.html", b'R.json({ cmd: history ? "historyList" : "bookmarksList", q: term })'),
                         ("data.html", b'$("clearbtn").onclick = async () => {'),
                         ("data.html", b'await R.query({ cmd: "bookmarkToggle", url: it.u, title: it.t || "" });'),
                         ("data.html", b': { cmd: "bookmarkToggle", url: it.u, title: it.t || "" },'),
                         ("newtab.html", b'async function loadData() {'),
                         ("newtab.html", b"const response = await queryNative({ cmd: 'newtabData' });"),
                         ("newtab.html", b"sourceSites = []; dataState = 'error'; renderStats();"),
                         ("omnibox.js", b"} catch (_) {status='unavailable';rank();}"),
                         ("omnibox.js", b"const fallback=C.suggest({query:input.value,engine,index:[]})[0];"),
                         ("omnibox-popup.html", b'id="suggestion-card"'),
                         ("browse.js", b'engine.dispatchEvent(new Event("rooted-provider"));'),
                         ("omnibox.js", b"let engine='ddg',online=false,"),
                         ("omnibox.js", b"engine=C.engines[data.engine]?data.engine:'ddg';"),
                         ("omnibox.js", b"async function choose(row,newTab=false){"),
                         ("omnibox.js", b"try {await rpc(action);"),
                         ("downloads-popup.html", b'<script src="downloads.js"></script>'),
                         ("downloads.html", b'<script src="rooted://app/downloads.js"></script>'),
                         ("app.js", b"cmd({cmd:'reorderTabs',order})"),
                         ("app.js", b"ctx.native=true;"),
                         ("app.js", b'if(e.detail===0)cmd({cmd:"activateTab",id:t.id});'),
                         ("app.js", b'cmd({ cmd: "activateTab", id: t.id });'),
                         ("app.js", b"cmd({cmd:'activateTab',id:ctx.id});clearTabGesture(ctx);"),
                         ("app.js", b'$("back").onclick = () => cmd({ cmd: "back" });'),
                         ("index.html", b'id="back"'),
                         ("app.js", b'cmd: "menuToggle", anchor: anchorOf("menubtn")'),
                         ("app.js", b'cmd:"aiToggle",anchor:anchorOf("aibtn")'),
                         ("index.html", b'id="menubtn"'),
                         ("settings.html", b'data-rooted-settings="1"'),
                         ("settings.html", b'<div class="p6-settings-links" id="bookmarkImport" hidden>'),
                         ("settings.html", b'href="rooted://import" data-go="import"'),
                         ("settings.html", b'id="bookmarkImportHint"'),
                         ("import.html", b'<body data-rooted-import="1" class="import-page" data-page="import">'),
                         ("import.html", b'id="pageTitle"'),
                         ("import.html", b'id="pageSubtitle"'),
                         ("import.html", b'id="importSummary"'),
                         ("import.html", b'id="importNotice"'),
                         ("import.html", b'id="importBrowsers"'),
                         ("import.html", b'id="importResult"'),
                         ("import.html", b'id="importHtml" type="button" disabled>'),
                         ("import.html", b'id="importStart" type="button" hidden disabled>'),
                         ("import.html", b'id="importCancel" type="button" hidden disabled>'),
                         ("import.html", b'<script src="common.js"></script>'),
                         ("import.html", b'<script>RootedI18n.mount()</script>'),
                         ("settings.html", b'id="browserDataControls" hidden>'),
                         ("settings.html", b'id="browser-data" class="section-title"'),
                         ("settings.html", b'id="browserDataHint"'),
                         ("settings.html", b'id="clearHistory" aria-describedby="browserDataHint" disabled>'),
                         ("settings.html", b'id="clearBookmarks" aria-describedby="browserDataHint" disabled>'),
                         ("settings.html", b'0:labels.settings.clearBrowsingHistory"'),
                         ("settings.html", b'0:labels.settings.deleteAllBookmarks"'),
                         ("settings.html", b'id="browserDataStatus" role="status" hidden>'),
                         ("data.html", b'no.autofocus = true;'),
                         ("common.js", b'no.autofocus = true;'),
                         ("common.js", b'no.onclick = () => finish(false);'),
                         ("common.js", b'yes.onclick = () => finish(true);'),
                         ("common.js", b'd.showModal();\n      no.focus();'),
                         ("common.js", b'd.addEventListener("cancel", (e) => {'),
                         ("settings.html", b'id="uiLocale"'),
                         ("settings.html", b'id="search"'),
                         ("settings.html", b'id="showBar"'),
                         ("settings.html", b'id="uiScale"'),
                         ("settings.html", b'id="uiScaleHint"'),
                         ("settings.html", b'id="uiScaleNote"'),
                         ("settings.html", b'id="lastTabClose"'),
                         ("settings.html", b'id="lastTabCloseHint"'),
                         ("settings.html", b'labels.settings.askBeforeClosingTheWindow" value="confirm"'),
                         ("settings.html", b'labels.settings.closeTheWindowImmediately" value="close"'),
                         ("settings.html", b'labels.settings.keepANewTabOpen" value="keep"'),
                         ("app.js", b'for (const id of closingTabIds) if (!state.tabs.some(t => t.id === id))'),
                         ("app.js", b'const visible = state.tabs.filter(t => !t._closing && !closingTabIds.has(t.id));'),
                         ("app.js", b"window.RootedUI.query({cmd:'closeTab',id:t.id})"),
                         ("settings.html", b'value="200">200 %</option>'),
                         ("settings.html", b'data-rl="0:labels.settings.matchSystem" value="auto"'),
                         ("settings.html", b'<script src="common.js"></script>'),
                         ("design.html", b'data-rooted-design-page="1"'),
                         ("design.html", b'id="baseTheme"'),
                         ("design.html", b'id="baseAccent"'),
                         ("design.html", b'<script src="common.js"></script>'),
                         ("newtab.html", b'id="appearanceDialog"'),
                         ("newtab.html", b'id="resetAppearance"'),
                         ("newtab.html", b'data-theme-choice="system"'),
                         ("newtab.html", b'data-accent-choice="lilac"'),
                         ("newtab.html", b'href="rooted://design"'),
                         ("newtab.html", b'window.RootedUI.setAppearance({theme:prefs.theme,accent:prefs.accent});'),
                         ("newtab.html", b'localStorage.setItem(STORAGE_KEY, JSON.stringify(prefs))'),
                         ("newtab.html", b'<p data-rl="0:labels.newtab.settingsAreSavedOnThisDevice">'),
                         ("menu.html", b'<button class="menu-item" type="button" data-act="design">'),
                         ("menu.html", b'id="menuClose"'),
                         ("error.html", b'<body data-rooted-error="1" class="error-page" data-page="error">'),
                         ("error.html", b'id="errorRetry" type="button" disabled>'),
                         ("error.html", b'id="errorCode"'),
                         ("confirm.html", b'<body data-rooted-confirm="1" class="popup" data-page="confirm">'),
                         ("first-run.html", b'<body data-rooted-first-run="1" class="welcome-page" data-page="welcome">'),
                         ("session.html", b'<body data-rooted-session="1" class="popup session-sheet session-banner" data-page="session">'),
                         ("session.html", b'id="sessionTitle"'),
                         ("session.html", b'id="sessionHosts"'),
                         ("session.html", b'id="sessionSites"'),
                         ("session.html", b'id="sessionHint"'),
                         ("session.html", b'id="count"'),
                         ("session.html", b'id="countWord"'),
                         ("session.html", b'id="no" type="button" disabled>'),
                         ("session.html", b'id="yes" type="button" disabled>'),
                         ("session.html", b'<script src="common.js"></script>'),
                         ("first-run.html", b'id="welcomeForm"'),
                         ("first-run.html", b'id="welcomeChoices"'),
                         ("first-run.html", b'id="welcomeThemes"'),
                         ("first-run.html", b'id="welcomeNext"'),
                         ("first-run.html", b'id="welcomeCancel" hidden>'),
                         ("first-run.html", b'<script src="common.js"></script>'),
                         ("confirm.html", b'id="count"'),
                         ("confirm.html", b'id="downloadsNote" hidden>'),
                         ("confirm.html", b'id="downloads"'),
                         ("confirm.html", b'id="no" type="button" disabled>'),
                         ("confirm.html", b'id="yes" type="button" disabled>'),
                         ("confirm.html", b'<script src="common.js"></script>'),
                         ("error.html", b'<script src="common.js"></script>'),
                         ("menu.html", b'cmd:"popupReady",page:"menu"'),
                         ("menu.html", b'<button class="menu-item" type="button" data-act="newtab">'),
                         ("menu.html", b'<button class="menu-item" type="button" data-act="settings">'),
                         ("app.js", b"cmd({cmd:'moveTabOut',id:ctx.id,"),
                         ("app.js", b"cmd({cmd:'tabContextTarget',id:tab?+tab.dataset.id:0})"),
                         ("downloads.js", b'view.openable=done&&!gone;')):
        path = ui / name
        saved = path.read_bytes()
        if saved.count(marker) != 1:
            raise SystemExit(f"Missing template guard: {name}")
        path.write_bytes(saved.replace(marker, b"missing"))
        invoke(copy, "--browse", code=4, contains=b"incompatible UI assets")
        path.write_bytes(saved)
    file = ui / "settings.html"
    original = file.read_bytes()
    for marker in (b"clearHistory", b"clearBookmarks", b"browserDataStatus", b"browserDataControls"):
        extra = b'<button id="' + marker + b'"></button>'
        file.write_bytes(original.replace(b'</main>', extra + b'</main>'))
        invoke(copy, "--browse", code=4, contains=b"incompatible UI assets")
    file.write_bytes(original)
    file = ui / "import.html"
    original = file.read_bytes()
    for extra in (b'<script src="unexpected.js"></script>', b'<script>unavailable()</script>',
                  b'<button id="importRefresh"></button>', b'<div id="importSummary"></div>',
                  b'<input type="file">', b'<img src="https://example.test/">',
                  b'<SCRIPT>unavailable()</SCRIPT>', b'<BUTTON>extra</BUTTON>',
                  b'<div\nID="importStart"></div>', b'<div\tONCLICK="extra()"></div>',
                  b'<select></select>', b'<textarea></textarea>', b'<svg></svg>',
                  b'<p data-rooted-browse="1"></p>', b'<p onclick="unavailable()"></p>'):
        file.write_bytes(original.replace(b'</main>', extra + b'</main>'))
        invoke(copy, "--browse", "--local-profile", code=4, contains=b"incompatible UI assets")
    file.write_bytes(original)
    # Existing offline modes cannot acquire the browser controls accidentally.
    (ui / "browse.js").unlink()
    (ui / "menu.html").unlink()
    (ui / "settings.html").unlink()
    (ui / "design.html").unlink()
    (ui / "error.html").unlink()
    (ui / "confirm.html").unlink()
    (ui / "first-run.html").unlink()
    (ui / "session.html").unlink()
    (ui / "import.html").unlink()
    invoke(copy, "--tabs", code=3)
    for flag in ("--print-newtab", "--print-setup"):
        for locale in ("en-US", "ru-RU"):
            args = [flag, "--locale=" + locale]
            original = invoke(pilot, *args, code=0).stdout
            if (not original or original != invoke(copy, *args, code=0).stdout or
                    b"data-rooted-browse" in original or b"browse.js" in original):
                raise SystemExit(f"Offline output changed: {args}")

policy = pilot.with_name("test_browse_policy")
if policy.exists():
    # The test binary, not the browser, exposes the prepared templates.
    common = invoke(policy, pilot.parent / "ui", "en-US", "common.js", code=0).stdout
    if b'if (!["menu", "shieldsPopup"].includes(page)) return;' not in common:
        raise SystemExit("Unexpected diagnostic handler in a trusted popup")
    for lang in ("en-US", "ru-RU"):
        for name in ("index.html", "newtab.html", "data.html", "omnibox-popup.html",
                     "downloads.html", "downloads-popup.html", "menu.html", "settings.html", "design.html", "shields.html", "error.html", "confirm.html", "first-run.html", "session.html", "import.html"):
            page = invoke(policy, pilot.parent / "ui", lang, name, code=0).stdout.decode()
            if (f'data-locale="{lang}" data-rooted-browse="1"' not in page or
                    "local-tabs.js" in page or "local-page.js" in page):
                raise SystemExit(f"Unexpected browsing template {lang}/{name}")
            if name == "first-run.html":
                body = page.split('<body data-rooted-first-run="1"', 1)[1]
                if (body.count("<button ") != 4 or
                        re.findall(r'id="welcome(Back|Next|Cancel|Retry)"', body) != ["Back", "Cancel", "Next", "Retry"] or
                        re.findall(r'data-stage="([^"]+)"', body) != ["language", "theme"] or
                        re.findall(r'<input type="radio" value="([^"]+)"', body) !=
                        ["en-US", "ru-RU", "dark", "light", "system"] or
                        "rooted://" in body or "cmd:" in body or 'id="welcomeImport"' in body or
                        re.findall(r'<script src="([^"]+)"', page) != ["common.js", "browse.js"]):
                    raise SystemExit("Unexpected privileges in startup UI")
            if name == "import.html":
                content = page.split('<body data-rooted-import="1"', 1)[1]
                if (re.findall(r'data-go="([^"]+)"', content) !=
                        ["settings", "design", "history", "bookmarks", "downloads", "shields"] or
                        re.findall(r'<script src="([^"]+)"', page) != ["common.js", "browse.js"] or
                        re.findall(r'id="(import[^"]+)" type="button"', content) !=
                        ["importHtml", "importCancel", "importStart"] or "<input" in content or
                        "cmd:" in content or "importScan" in content or "importRefresh" in content or
                        "importCookieTransfer" in content or "importPasswordsCsv" in content):
                    raise SystemExit("Unexpected action in bookmark import")
            if name == "session.html":
                body = page.split('<body data-rooted-session="1"', 1)[1]
                if (body.count("<button ") != 2 or
                        re.findall(r'id="(no|yes)" type="button" disabled>', body) != ["no", "yes"] or
                        re.findall(r'id="([^"]+)"', body) != ["sessionTitle", "sessionNote", "count",
                            "countWord", "sessionHosts", "sessionHint", "sessionSites", "no", "yes",
                            "rooted-translated"] or "cmd:" in body or "rooted://" in body or
                        "<img" in body or "http" in body or "href=" in body or
                        re.findall(r'<script src="([^"]+)"', page) != ["common.js", "browse.js"]):
                    raise SystemExit("Unexpected privileges in saved-tab UI")
            if name == "confirm.html":
                body = page.split('<body data-rooted-confirm="1"', 1)[1]
                if (body.count("<button ") != 2 or
                        re.findall(r'id="(no|yes)" type="button" disabled>', body) != ["no", "yes"] or
                        'id="count"' not in body or 'id="downloadsNote" hidden>' not in body or
                        'id="downloads"' not in body or "rooted://" in body or "cmd:" in body or
                        re.findall(r'<script src="([^"]+)"', page) != ["common.js", "browse.js"]):
                    raise SystemExit("Unexpected privileges in close UI")
            if name == "error.html":
                body = page.split('<body data-rooted-error="1"', 1)[1]
                if (body.count("<button ") != 1 or 'id="errorRetry" type="button" disabled>' not in body or
                        'id="errorCode"' not in body or 'id="errorText"' in body or 'id="errorUrl"' in body or
                        "rooted://" in body or "cmd:" in body or "errorRetry(" in body or
                        re.findall(r'<script src="([^"]+)"', page) != ["common.js", "browse.js"]):
                    raise SystemExit("Unexpected privileges in network error UI")
            if name == "downloads-popup.html":
                if ('data-page="downloadsPopup"' not in page or
                        page.find('href="browse.css"') <= page.find('href="app.css"') or
                        'href="app.css"' not in page):
                    raise SystemExit("Incorrect downloads popup styles or load order")
            if name == "menu.html":
                actions = re.findall(r'<button class="menu-item" type="button" data-act="([^"]+)"', page)
                if actions != ["newtab", "newwindow", "newprivate", "history", "bookmarks", "downloads",
                               "design", "settings"]:
                    raise SystemExit("Unexpected main menu actions")
                if 'id="menuClose"' not in page or 'class="menu-footer"' in page:
                    raise SystemExit("Unexpected menu close or destructive shortcut")
            if name in ("settings.html", "design.html"):
                settings = name == "settings.html"
                marker = 'data-rooted-settings="1"' if settings else 'data-rooted-design-page="1"'
                body = page.split("<body " + marker, 1)[1]
                controls = re.findall(r'<(input|select|button|textarea) [^>]*?id="([^"]+)"', body)
                wanted = ([("select", "uiLocale"), ("select", "search"),
                           ("button", "showBar"), ("select", "uiScale"), ("select", "lastTabClose"),
                           ("button", "clearHistory"), ("button", "clearBookmarks")]
                          if settings else [("select", "baseTheme"), ("select", "baseAccent"),
                                            ("select", "tabsPosition"), ("textarea", "designRecipe"),
                                            ("button", "recipeRead"), ("button", "recipeApply")])
                if controls != wanted:
                    raise SystemExit("Unbound Windows controls in " + name)
                routes = ["settings", "design", "history", "bookmarks", "downloads", "shields"]
                if settings:
                    routes.append("import")
                    if ('id="browserDataControls" hidden>' not in body or
                            body.count('aria-describedby="browserDataHint" disabled>') != 2 or
                            'id="browserDataStatus" role="status" hidden>' not in body):
                        raise SystemExit("Destructive actions must be disabled before Settings loads")
                    if 'id="bookmarkImport" hidden>' not in body:
                        raise SystemExit("Import must be hidden until profile receipt")
                if (re.findall(r'data-go="([^"]+)"', body) != routes
                        or re.findall(r'<script src="([^"]+)"', page) != ["common.js", "browse.js"]):
                    raise SystemExit("Unexpected route or script in " + name)
            if name == "newtab.html":
                if 'id="designNote"' not in page or 'window.RootedUI.setAppearance({theme:prefs' in page:
                    raise SystemExit("New Tab is not bound to session-only appearance")
            if name == "index.html":
                scripts = [page.index(f'<script src="{s}">') for s in
                           ("app.js", "omnibox-core.js", "browse.js", "omnibox.js")]
                if scripts != sorted(scripts):
                    raise SystemExit("Invalid load order for shared omnibox")
    if shutil.which("node"):
        subprocess.run(["node", str(Path(__file__).with_name("test_browse_model.mjs")),
                        str(policy), str(pilot.parent / "ui")], check=True, env=env, timeout=10)
print(f"PASS {checks} native CLI/asset checks (no window)")
