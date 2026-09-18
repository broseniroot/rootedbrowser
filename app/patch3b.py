import pathlib, sys

ROOT = pathlib.Path('/data/proj/app')

# --- 1. omnibox core test: insert a case right after the privacy case (line based,
# so the exact Cyrillic payload of that line does not need to be reproduced).
p = ROOT / 'tests/omnibox_core_offline.mjs'
lines = p.read_text(encoding='utf-8').split('\n')
marker = 'private inputs never request online completions'
hits = [i for i, l in enumerate(lines) if marker in l]
if len(hits) != 1:
    sys.exit('privacy case not found uniquely: %r' % hits)
new_case = (
    "test('single letters and status codes reach completions like real browsers',()=>{"
    "for(const s of ['\u043e','x','403','40x','\u043a\u0442\u043e'])assert.equal(C.remoteAllowed(s),true,s);"
    "assert.equal(C.remoteAllowed('1234567'),false);assert.equal(C.remoteAllowed('localhost'),false);});"
)
if new_case not in lines:
    lines.insert(hits[0] + 1, new_case)
    p.write_text('\n'.join(lines), encoding='utf-8')
    print('omnibox_core_offline.mjs: case inserted after line', hits[0] + 1)

# --- 2. C++ policy test: allow one letter / status codes, cover the fallback source.
p = ROOT / 'tests/omnibox_policy_offline.cc'
s = p.read_text(encoding='utf-8')
old = 'for(const auto& s:{"weather tomorrow","\u043f\u043e\u0433\u043e\u0434\u0430 \u0437\u0430\u0432\u0442\u0440\u0430","hello world"})assert(OmniboxRemoteAllowed(s));'
if old not in s:
    sys.exit('policy allow-list anchor missing')
new = (
    'for(const auto& s:{"weather tomorrow","\u043f\u043e\u0433\u043e\u0434\u0430 \u0437\u0430\u0432\u0442\u0440\u0430","hello world","\u043e","x","403"})assert(OmniboxRemoteAllowed(s));\n'
    ' assert(!OmniboxSuggestFallbackEndpoint("ddg").empty()&&OmniboxSuggestFallbackEndpoint("ddg")!=OmniboxSuggestEndpoint("ddg"));\n'
    ' assert(!OmniboxSuggestFallbackEndpoint("google").empty()&&OmniboxSuggestFallbackEndpoint("google")!=OmniboxSuggestEndpoint("google"));\n'
    ' assert(OmniboxSuggestFallbackEndpoint("ddg").rfind("https://",0)==0&&OmniboxSuggestFallbackEndpoint("google").rfind("https://",0)==0);'
)
p.write_text(s.replace(old, new), encoding='utf-8')
print('omnibox_policy_offline.cc: allow-list and fallback assertions added')

# --- 3. tidy the gap left by the removed native helper, drop stale declarations.
p = ROOT / 'src/shell.cc'
s = p.read_text(encoding='utf-8')
while '\n\n\n' in s:
    s = s.replace('\n\n\n', '\n\n')
p.write_text(s, encoding='utf-8')
for rel in ['src/desktop_services.h', 'src/shell.h']:
    q = ROOT / rel
    t = q.read_text(encoding='utf-8')
    if 'RootedUnclipPopupWindow' in t:
        q.write_text('\n'.join(l for l in t.split('\n') if 'RootedUnclipPopupWindow' not in l), encoding='utf-8')
        print('removed stale declaration from', rel)

print('--- shell.cc 40-56 ---')
print('\n'.join('%4d %s' % (i + 40, l) for i, l in enumerate(s.split('\n')[39:56])))
print('--- unclip references left ---')
import subprocess
print(subprocess.run(['grep', '-rn', 'RootedUnclipPopupWindow', 'src', 'tests'], cwd=str(ROOT), capture_output=True, text=True).stdout or '(none)')
