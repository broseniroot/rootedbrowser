"""Install only the Windows base theme and accent rows, not its design editor."""
import importlib.util
from pathlib import Path

# CMake uses isolated Python (-I). Resolve exactly our adjacent build helper.
spec = importlib.util.spec_from_file_location("stage_settings", Path(__file__).with_name("stage_settings.py"))
forms = importlib.util.module_from_spec(spec)
spec.loader.exec_module(forms)
MOUNT, once, check = forms.MOUNT, forms.once, forms.check
BODY = '<body class="design-page" data-page="design">'


class Controls(forms.Controls):
    ids_expected = {"designNote", "designStatus", "baseTheme", "baseAccent"}
    inputs_expected = [("select", "baseTheme"), ("select", "baseAccent")]
    options_expected = {"baseTheme": ["dark", "light", "system"],
                        "baseAccent": ["mint", "ice", "sand", "lilac"]}
    # Keep Windows' accessible segmented controls (RootedSelect).
    select_mode = None


def stage(source):
    start = once(source, BODY)
    head, body = source[:start], source[start + len(BODY):]
    once(body, MOUNT)
    kept = forms.stage_sidebar(body)
    kept += body[once(body, '<main class="page-main">'):once(body, '</h1>')]
    kept += '</h1><p id="designNote"></p></header>'
    status = '<div id="designStatus" class="design-status" role="status" hidden></div>'
    once(body, status)
    kept += status + '<section class="design-card wide"><div class="design-body">'
    for _, name in Controls.inputs_expected:
        row = forms.row(body, 'id="' + name + '"', '<div class="design-row">')
        once(row, 'for="' + name + '"')
        kept += row
    kept += '</div></section></div></main>'
    Controls().verify(kept)
    staged_body = BODY.replace("<body ", '<body data-rooted-design-page="1" ')
    return forms.stage_head(head, kept) + staged_body + kept + MOUNT + "</body></html>"


def test(source):
    page = stage(source)
    check(page == stage(source), "non-deterministic staging")
    check(page.count("<script") == 3 and page.count("<select ") == 2, "unexpected controller")
    for name in ("presets", "designName", "errorEditCss", "errorMediaFile", "designJson"):
        check('id="' + name + '"' not in page, "unsupported editor")
    tests = [('id="baseTheme"', 'id="theme"'), ('for="baseAccent"', 'for="other"'),
             ('id="baseAccent"', 'id="baseAccent" hidden'),
             ('id="baseTheme"', 'id="baseTheme" data-rooted-select="off"'),
             ('id="baseTheme"', 'id="baseTheme" id="duplicate"'),
             ('id="baseAccent"', 'id="baseAccent" onchange="extra()"'),
             ('id="baseTheme"', 'id="baseTheme"><input type="file"'),
             ('value="light"', 'value="custom"'), ('value="mint"', 'value="ice"'),
             ('value="sand"', 'value="sand" disabled'),
             ('value="system"', 'value="system"></option><option value="custom"'),
             ('data-go="design"', 'data-go="settings"'),
             ('RootedI18n.mount()', 'missing()'), ('<head>', '<head><script>extra()</script>')]
    for marker, bad in tests:
        check(marker in source, "test marker " + marker)
        try:
            stage(source.replace(marker, bad))
        except ValueError:
            continue
        raise ValueError("Accepted altered design template: " + marker)
    print("PASS two Windows design rows, five routes, EN/RU, deterministic output,",
          len(tests), "drift checks")


if __name__ == "__main__":
    forms.run(stage, test, __doc__)
