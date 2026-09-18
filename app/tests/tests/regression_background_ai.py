from pathlib import Path
from bs4 import BeautifulSoup

root = Path(__file__).resolve().parents[1]
design_html = (root / "ui-source/design.html").read_text(encoding="utf-8")
design_js = (root / "ui-source/design-page.js").read_text(encoding="utf-8")
design_api = (root / "ui-source/design-api.js").read_text(encoding="utf-8")
ai_html = (root / "ui-source/ai.html").read_text(encoding="utf-8")
ai_css = (root / "ui-source/ai.css").read_text(encoding="utf-8")
shell = (root / "src/shell.cc").read_text(encoding="utf-8")

checks = {
    "separate chrome file input": 'id="chromeBackgroundFile"' in design_html,
    "separate newtab file input": 'id="newtabBackgroundFile"' in design_html,
    "separate previews": all(x in design_html for x in ('chromeBackgroundPreview', 'newtabBackgroundPreview')),
    "split writes scoped backgrounds": 'draft.scopes[region].background' in design_js,
    "shared full-window canvas": all(x in design_api for x in ('--rooted-window-width', '--rooted-surface-x', 'geometry.shared')),
    "native pushes offsets": 'set_surface_geometry' in shell,
    "DPI-normalized offsets": '::MulDiv(x, 96, dpi)' in shell and '::MulDiv(h, 96, dpi)' in shell,
    "model controls inside composer": ai_html.find('class="composer-settings"') < ai_html.find('</form>'),
    "unified composer styling": 'Zcode-style unified composer' in ai_css,
}

for name in ('design', 'ai'):
    soup = BeautifulSoup((root / 'ui-source' / f'{name}.html').read_text(encoding='utf-8'), 'html.parser')
    ids = [node.get('id') for node in soup.find_all(attrs={'id': True})]
    checks[f'{name}: unique IDs'] = len(ids) == len(set(ids))

for name, ok in checks.items():
    print(("PASS" if ok else "FAIL") + ": " + name)
raise SystemExit(0 if all(checks.values()) else 1)
