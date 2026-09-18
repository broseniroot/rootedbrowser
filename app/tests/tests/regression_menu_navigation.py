from pathlib import Path

root=Path(__file__).resolve().parents[1]
pages=(root/'ui-source/pages.js').read_text(encoding='utf-8')
css=(root/'ui-source/common.css').read_text(encoding='utf-8')
newtab=(root/'ui-source/newtab-base.html').read_text(encoding='utf-8')
checks={
 'menu opens automation': 'automation: { cmd: "navigate", url: "rooted://automation" }' in pages,
 'menu opens modules': 'modules: { cmd: "navigate", url: "rooted://modules" }' in pages,
 'menu opens design': 'design: { cmd: "navigate", url: "rooted://design" }' in pages,
 'menu shortcut column centered': 'place-self: center;' in css and 'width: 72px;' in css,
 'newtab shortcut true-centered': 'left: 50%; transform: translateX(-50%)' in newtab,
}
for name,ok in checks.items(): print(('PASS' if ok else 'FAIL')+': '+name)
raise SystemExit(0 if all(checks.values()) else 1)
