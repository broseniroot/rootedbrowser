"""Guard user-facing copy and the shared dynamic window/settings icon contract."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
def read(path): return (ROOT / path).read_text(encoding='utf-8')

settings = read('ui/settings.html')
assert 'Высота полосок следует за громкостью сайта и Windows. Если выключить, полоски показывают только форму звука</p>' in settings
for path in ['ui/settings.html', 'ui/design.html', 'ui/omnibox.js']:
    # Comments may describe regressions; visible descriptions must not require
    # familiarity with earlier releases.
    text = re.sub(r'//[^\n]*', '', read(path)) if path.endswith('.js') else re.sub(r'<script\b[^>]*>.*?</script>', '', read(path), flags=re.S)
    assert not re.search(r'как раньше|как прежде|как и было|по-прежнему', text, re.I), path
common = read('ui-source/common.js')
block = common.split('const logo = document.getElementById("aboutLogo");', 1)[1].split('\n  });', 1)[0]
assert 'rooted://app/current-logo.ico?v=' in block
assert 'rooted://app/logo-strip.png' not in block
assert 'settingsChanged' in block and 'visibilitychange' in block and 'pageshow' in block
scheme = read('src/scheme.cc')
assert 'path == "/current-logo.ico"' in scheme and 'RootedCurrentIconPath()' in scheme
assert 'if (file.empty()) return nullptr;' in scheme
assert 'no-store, no-cache, must-revalidate' in scheme
main = read('src/rooted_main.cc')
assert 'g_rootedUiIconPath = pinnedIcon;' in main
assert main.count('std::lock_guard<std::mutex> lock(g_rootedUiIconMutex);') == 2
assert 'return g_rootedUiIconPath;' in main
print('PASS: settings copy, dynamic icon route, live refresh, synchronized path snapshot')
