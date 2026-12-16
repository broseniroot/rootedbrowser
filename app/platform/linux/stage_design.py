"""Install the safe Windows theme, accent and docking controls, not the full editor."""
import importlib.util
from pathlib import Path

# CMake uses isolated Python (-I). Resolve exactly our adjacent build helper.
spec = importlib.util.spec_from_file_location("stage_settings", Path(__file__).with_name("stage_settings.py"))
forms = importlib.util.module_from_spec(spec)
spec.loader.exec_module(forms)
MOUNT, once, check = forms.MOUNT, forms.once, forms.check
BODY = '<body class="design-page" data-page="design">'


# Keep the exact Windows labels and option values as a pair. The neighbouring
# density control is deliberately not in the Linux projection.
DOCK_ROW = ('<div class="design-row"><label data-rl="0:labels.design.tabPosition" '
            'for="tabsPosition">Положение вкладок</label><div class="design-control">'
            '<select id="tabsPosition">'
            '<option data-rl="0:labels.settings.top" value="top">Сверху</option>'
            '<option data-rl="0:labels.design.bottom" value="bottom">Снизу</option>'
            '<option data-rl="0:labels.design.left" value="left">Слева</option>'
            '<option data-rl="0:labels.design.right" value="right">Справа</option>'
            '</select>')
DOCK_CONTROL = DOCK_ROW + '</div></div>'
RECIPE = ('<section class="design-card wide"><div class="design-body">'
          '<label for="designRecipe" data-rl="0:labels.design.themeDocumentJson">Документ темы · JSON</label>'
          '<p id="recipeNote"></p>'
          '<textarea id="designRecipe" class="code-editor" rows="8" maxlength="512" spellcheck="false" '
          'aria-describedby="recipeNote"></textarea>'
          '<div class="editor-toolbar">'
          '<button class="button" id="recipeRead" type="button" disabled></button>'
          '<button class="button" id="recipeApply" type="button" disabled '
          'data-rl="0:labels.design.applyJson">Применить JSON</button>'
          '</div></div></section>')


class Controls(forms.Controls):
    ids_expected = {"designNote", "designStatus", "baseTheme", "baseAccent", "tabsPosition"}
    inputs_expected = [("select", "baseTheme"), ("select", "baseAccent"), ("select", "tabsPosition")]
    options_expected = {"baseTheme": ["dark", "light", "system"],
                        "baseAccent": ["mint", "ice", "sand", "lilac"],
                        "tabsPosition": ["top", "bottom", "left", "right"]}
    # Keep Windows' accessible segmented controls (RootedSelect).
    select_mode = None

    def verify(self, text):
        once(text, RECIPE)
        super().verify(text.replace(RECIPE, ""))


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
    for _, name in Controls.inputs_expected[:2]:
        row = forms.row(body, 'id="' + name + '"', '<div class="design-row">')
        once(row, 'for="' + name + '"')
        kept += row
    once(body, 'id="tabsPosition"')
    once(body, DOCK_ROW)
    kept += DOCK_CONTROL + '</div></section>' + RECIPE + '</div></main>'
    Controls().verify(kept)
    staged_body = BODY.replace("<body ", '<body data-rooted-design-page="1" ')
    return forms.stage_head(head, kept) + staged_body + kept + MOUNT + "</body></html>"


def test(source):
    page = stage(source)
    check(page == stage(source), "non-deterministic staging")
    check(page.count("<script") == 3 and page.count("<select ") == 3, "unexpected controller")
    for name in ("presets", "designName", "errorEditCss", "errorMediaFile", "designJson", "density"):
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
             ('id="tabsPosition"', 'id="tabsPosition" hidden'), (DOCK_ROW, DOCK_ROW.replace('>Справа<', '>Слева<')),
             ('data-go="design"', 'data-go="settings"'),
             ('RootedI18n.mount()', 'missing()'), ('<head>', '<head><script>extra()</script>')]
    for marker, bad in tests:
        check(marker in source, "test marker " + marker)
        try:
            stage(source.replace(marker, bad))
        except ValueError:
            continue
        raise ValueError("Accepted altered design template: " + marker)
    print("PASS three Windows design controls, five routes, EN/RU, deterministic output,",
          len(tests), "drift checks")


if __name__ == "__main__":
    forms.run(stage, test, __doc__)
